#include "HALVehiclePresentationComponent.h"
#include "HALImpactBurstSettings.h"
#include "CollisionQueryParams.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "TimerManager.h"

namespace
{
	const FName RailTag(TEXT("ContactSparkRail"));
	TAutoConsoleVariable<int32> ContactSparkLog(TEXT("hal.ContactSparkLog"), 0,
		TEXT("Log authority contact spark events and local Niagara starts."));

	bool IsSparkRail(const UPrimitiveComponent& Surface, const FHALImpactBurstConfig& Settings)
	{
		if (Surface.ComponentHasTag(RailTag) || Surface.GetOwner()->ActorHasTag(RailTag)) { return true; }
		const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(&Surface);
		return Mesh && Mesh->GetStaticMesh() && Mesh->GetStaticMesh() == Settings.RailMesh.Get();
	}
}

void UHALVehiclePresentationComponent::HandleSparkContact(UPrimitiveComponent* Other, const FVector& Impulse, const FHitResult& Hit)
{
	const FHALImpactBurstConfig* Settings = GetBurstConfig();
	if (!Settings || !Settings->bSparks || Settings->SparkSystem.IsNull() || !IsValid(Body) || !IsValid(Other)
		|| !IsValid(Other->GetOwner()) || Other->GetOwner() == GetOwner() || Hit.ImpactPoint.ContainsNaN()
		|| Hit.ImpactNormal.ContainsNaN() || Impulse.ContainsNaN() || FMath::Abs(Hit.ImpactNormal.Z) > .50) { return; }
	const FVector Normal = Hit.ImpactNormal.GetSafeNormal2D();
	if (Normal.IsZero()) { return; }
	const FVector Point = Hit.ImpactPoint;
	if (auto* Peer = Other->GetOwner()->FindComponentByClass<UHALVehiclePresentationComponent>(); Peer && Peer->Body == Other)
	{
		// Either chassis can be the only one notified. Route both callbacks to one authority-side latch.
		if (GetOwner()->GetUniqueID() < Peer->GetOwner()->GetUniqueID())
		{ HandleCarSparkContact(*Other, Point, Normal, Impulse.Size()); }
		else
		{ Peer->HandleCarSparkContact(*Body, Point, -Normal, Impulse.Size()); }
		return;
	}
	if (!IsSparkRail(*Other, *Settings)) { return; }
	const FVector PlanarVelocity = FVector::VectorPlaneProject(Body->GetPhysicsLinearVelocity(), FVector::UpVector);
	const FVector Tangent = FVector::VectorPlaneProject(PlanarVelocity, Normal);
	const float Speed = Tangent.Size();
	if (Speed < Settings->RailMinSpeed || FMath::Abs(PlanarVelocity.GetSafeNormal().Dot(Normal)) > .60) { return; }
	const double Now = GetWorld()->GetTimeSeconds();
	const FVector Location = Body->GetComponentLocation();
	if (LastRailSparkTime >= 0. && (Now - LastRailSparkTime < Settings->RailInterval
		|| FVector::DistSquared2D(Location, LastRailSparkLocation) < FMath::Square(Settings->RailSpacing))) { return; }
	LastRailSparkTime = Now;
	LastRailSparkLocation = Location;
	const FVector Direction = (-Tangent.GetSafeNormal() + Normal * .13).GetSafeNormal();
	const float Strength = FMath::Clamp(Speed / Settings->RailMinSpeed - 1.f, 0.f, 1.f);
	FVector Origin = Point + Normal * 5.;
	// A long guard panel can report either end of the vertical contact patch. Keep the source at body height.
	const auto& Bounds = Body->Bounds;
	Origin.Z = FMath::Clamp(Point.Z, Bounds.Origin.Z - .20 * Bounds.BoxExtent.Z, Bounds.Origin.Z + .55 * Bounds.BoxExtent.Z);
	PublishContactSparks(true, Origin, Direction, Strength);
}

void UHALVehiclePresentationComponent::HandleCarSparkContact(UPrimitiveComponent& Other, const FVector& Point,
	const FVector& Normal, float Impulse)
{
	const FHALImpactBurstConfig* Settings = GetBurstConfig();
	if (!Settings || !Settings->bSparks || SparkContactPeers.Contains(&Other)) { return; }
	const FVector OwnV = Body->GetPhysicsLinearVelocityAtPoint(Point);
	const FVector OtherV = Other.GetPhysicsLinearVelocityAtPoint(Point);
	const FVector Along = FVector::CrossProduct(FVector::UpVector, Normal);
	const double OwnAlong = OwnV.Dot(Along), OtherAlong = OtherV.Dot(Along);
	const float Slip = FMath::Abs(OwnAlong - OtherAlong);
	const float NormalSpeedChange = Impulse / FMath::Max(1.f, FMath::Min(Body->GetMass(), Other.GetMass()));
	const float ContactSpeed = FMath::Max(Slip, NormalSpeedChange);
	if (!FMath::IsFinite(ContactSpeed) || ContactSpeed < Settings->CarMinContactSpeed) { return; }
	SparkContactPeers.Add(&Other);
	if (!GetWorld()->GetTimerManager().IsTimerActive(SparkSeparationTimer))
	{
		GetWorld()->GetTimerManager().SetTimer(SparkSeparationTimer, this, &ThisClass::RearmSeparatedCarContacts, .12f, true);
	}
	// Glances shed sparks behind the faster surface. A square hit sends them sideways out of the pinch.
	const double Travel = FMath::Abs(OwnAlong) >= FMath::Abs(OtherAlong) ? OwnAlong : OtherAlong;
	const FVector Direction = Travel > 0. ? -Along : Along;
	FVector Origin = Point;
	Origin.Z = FMath::Max(Point.Z + 6., FMath::Min(Body->Bounds.GetBox().Max.Z, Other.Bounds.GetBox().Max.Z) + 5.);
	PublishContactSparks(false, Origin, Direction, FMath::Clamp((ContactSpeed - Settings->CarMinContactSpeed) / 850.f, 0.f, 1.f));
}

void UHALVehiclePresentationComponent::RearmSeparatedCarContacts()
{
	// Hit notifications can go quiet while two bodies are still wedged together, or asleep.
	// Check only pairs that have already sparked, against their actual chassis shapes.
	for (auto It = SparkContactPeers.CreateIterator(); It; ++It)
	{
		UPrimitiveComponent* Peer = It->Get();
		if (!Peer || !IsValid(Body) || !Body->IsCollisionEnabled() || !Peer->IsCollisionEnabled()) { It.RemoveCurrent(); continue; }
		const FVector ToPeer = (Peer->Bounds.Origin - Body->Bounds.Origin).GetSafeNormal();
		const FVector TestLocation = Body->GetComponentLocation() + ToPeer * 8.;
		if (!Peer->ComponentOverlapComponent(Body, TestLocation, Body->GetComponentQuat(), FCollisionQueryParams::DefaultQueryParam))
		{ It.RemoveCurrent(); }
	}
	if (SparkContactPeers.IsEmpty()) { GetWorld()->GetTimerManager().ClearTimer(SparkSeparationTimer); }
}

void UHALVehiclePresentationComponent::PublishContactSparks(bool bRail, const FVector& Point, const FVector& Direction, float Strength)
{
	if (++NextSparkSequence == 0) { ++NextSparkSequence; }
	UE_CLOG(ContactSparkLog.GetValueOnGameThread(), LogTemp, Display,
		TEXT("HAL ContactSparks publish %s car=%s seq=%u point=%s dir=%s"), bRail ? TEXT("rail") : TEXT("cars"),
		*GetNameSafe(GetOwner()), NextSparkSequence, *Point.ToCompactString(), *Direction.ToCompactString());
	MulticastContactSparks(bRail, Point, Direction, HALVehiclePresentation::QuantizeBurstStrength(Strength),
		NextSparkSequence, float(GetLaunchServerTime()));
}

void UHALVehiclePresentationComponent::MulticastContactSparks_Implementation(bool bRail, FVector_NetQuantize Point,
	FVector_NetQuantizeNormal Direction, uint8 Strength, uint16 Sequence, float ServerTime)
{
	const FHALImpactBurstConfig* Settings = GetBurstConfig();
	UWorld* World = GetWorld();
	if (!Settings || !World || !FApp::CanEverRender() || !World->FXSystem.IsValid() || !IsValid(BurstSparkSystem)
		|| GetNetMode() == NM_DedicatedServer || !Sequence || (LastPlayedSparkSequence && int16(Sequence - LastPlayedSparkSequence) <= 0)) { return; }
	LastPlayedSparkSequence = Sequence;
	const double Age = GetLaunchServerTime() - ServerTime;
	// Receipt already proves the authority saw this contact. A hitch or the initial clock sync can
	// leave a client's server-time estimate behind; only a genuinely old, late cue should be skipped.
	if (!FMath::IsFinite(Age) || Age > Settings->MaximumEventAgeSeconds) { return; }
	const float Fraction = Strength / 255.f;
	const int32 Count = HALVehiclePresentation::BurstSparkCount(*Settings, Fraction);
	if (!Count) { return; }
	const FRotator Rotation = Direction.Rotation();
	UNiagaraComponent* FX = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, BurstSparkSystem, Point, Rotation,
		FVector::OneVector, true, false, ENCPoolMethod::ManualRelease, true);
	if (!FX) { return; }
	const float Life = bRail ? .24f : .21f;
	const float Speed = (bRail ? 1840.f : 1460.f) * FMath::Lerp(.90f, 1.14f, Fraction);
	const float Spread = bRail ? .21f : .52f;
	FX->SetRandomSeedOffset(Sequence);
	FX->SetVariableInt(Settings->SparkCountParameter, Count);
	FX->SetVariableLinearColor(TEXT("User.SparkColor"), FLinearColor(1.f, .35f, .045f, .96f));
	FX->SetVariableVec3(TEXT("User.VelocityMin"), FVector(.48f, -Spread, .04f) * Speed);
	FX->SetVariableVec3(TEXT("User.VelocityMax"), FVector(1.f, Spread, .21f) * Speed);
	FX->SetVariableVec3(TEXT("User.Gravity"), FVector(0., 0., -780.));
	FX->SetVariableVec2(TEXT("User.SizeMin"), FVector2D(4.5, bRail ? 39. : 30.));
	FX->SetVariableVec2(TEXT("User.SizeMax"), FVector2D(8., bRail ? 89. : 70.));
	FX->SetVariableFloat(TEXT("User.LifetimeMin"), Life * .74f);
	FX->SetVariableFloat(TEXT("User.LifetimeMax"), Life);
	FX->Activate(true);
	UE_CLOG(ContactSparkLog.GetValueOnGameThread(), LogTemp, Display,
		TEXT("HAL ContactSparks play %s net=%d car=%s seq=%u count=%d age=%.3f"), bRail ? TEXT("rail") : TEXT("cars"),
		int32(GetNetMode()), *GetNameSafe(GetOwner()), Sequence, Count, Age);
	// The shared emitter also supports long-running skills. Retire our one-shot before it can loop.
	FTimerHandle Release;
	World->GetTimerManager().SetTimer(Release, FTimerDelegate::CreateWeakLambda(FX, [FX]()
	{
		if (FX->PoolingMethod == ENCPoolMethod::ManualRelease) { FX->ReleaseToPool(); }
		else { FX->DestroyComponent(); }
	}), Life + .06f, false);
}
