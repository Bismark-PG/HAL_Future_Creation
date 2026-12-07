#include "HALPickupPad.h"
#include "HALGameFlowPermissions.h"
#include "HALMatchGameState.h"
#include "HALPickupProjectionComponent.h"
#include "BasicBallActor.h"
#include "Algo/RandomShuffle.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALPickupSupply, Log, All);

namespace { constexpr float PickupRetrySeconds = .25f; }

bool UHALPickupSupplyDefinition::IsValid() const
{
	return FMath::IsFinite(FirstDropSeconds) && FirstDropSeconds >= .1f && FirstDropSeconds <= 600.f
		&& FMath::IsFinite(DropInterval) && DropInterval >= .1f && DropInterval <= 600.f
		&& FMath::IsFinite(WarningSeconds) && WarningSeconds >= .1f && WarningSeconds <= 20.f
		&& FMath::IsFinite(BlockedGrace) && BlockedGrace >= 0.f && BlockedGrace <= 10.f
		&& FMath::IsFinite(SpawnClearance) && SpawnClearance >= 3.f && SpawnClearance <= 50.f
		&& FMath::IsFinite(PadDiameter) && PadDiameter >= 50.f && PadDiameter <= 800.f
		&& FMath::IsFinite(PadThickness) && PadThickness >= 1.f && PadThickness <= 10.f
		&& FMath::IsFinite(OrbitDiameter) && OrbitDiameter >= 50.f && OrbitDiameter <= 800.f
		&& FMath::IsFinite(OrbitHeight) && OrbitHeight >= 0.f && OrbitHeight <= 500.f;
}

AHALPickupPad::AHALPickupPad()
{
	bReplicates = true; bAlwaysRelevant = true; PrimaryActorTick.bCanEverTick = false;
	auto* Anchor = CreateDefaultSubobject<USceneComponent>(TEXT("FloorAnchor"));
	Anchor->SetMobility(EComponentMobility::Static); SetRootComponent(Anchor);
	Surface = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PadSurface")); Surface->SetupAttachment(Anchor);
	Surface->SetMobility(EComponentMobility::Movable); Surface->SetCollisionProfileName(TEXT("NoCollision"));
	Surface->SetGenerateOverlapEvents(false); Surface->SetCanEverAffectNavigation(false); Surface->SetCastShadow(false);
	Orbit = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PadOrbit")); Orbit->SetupAttachment(Anchor);
	Orbit->SetMobility(EComponentMobility::Movable); Orbit->SetCollisionProfileName(TEXT("NoCollision"));
	Orbit->SetGenerateOverlapEvents(false); Orbit->SetCanEverAffectNavigation(false); Orbit->SetCastShadow(false);
	Preview = CreateDefaultSubobject<UHALPickupProjectionComponent>(TEXT("PadPreview")); Preview->SetupAttachment(Anchor);
	Preview->SetPreview(true); Preview->SetProjectionShown(false);
	SetActorEnableCollision(false);
}
bool AHALPickupPad::FitFlat(const FBox& Box, double Diameter, double Thickness, double TopZ, FTransform& OutRelative)
{
	const FVector Size = Box.GetSize();
	if (!Box.IsValid || Size.GetMin() < UE_SMALL_NUMBER) { return false; }
	const int32 Thin = Size.X <= Size.Y && Size.X <= Size.Z ? 0 : Size.Y <= Size.Z ? 1 : 2;
	const double Lateral = Diameter / FMath::Max(Size[(Thin+1)%3], Size[(Thin+2)%3]);
	FVector Scale(Lateral), Axis(FVector::ZeroVector), Face(Box.GetCenter());
	Scale[Thin] = Thickness > 0 ? Thickness / Size[Thin] : Lateral; Axis[Thin] = 1.; Face[Thin] = Box.Max[Thin];
	const FQuat FaceUp = FQuat::FindBetweenNormals(Axis, FVector::UpVector);
	OutRelative = FTransform(FaceUp, FVector::UpVector * TopZ - FaceUp.RotateVector(Scale * Face), Scale);
	return true;
}
void AHALPickupPad::ApplyMesh()
{
	const auto* Config = GetDefault<UHALPickupSupplySettings>()->Supply.LoadSynchronous();
	if (!Config || !Config->IsValid() || !Config->PadMesh) { return; }
	Surface->SetStaticMesh(Config->PadMesh);
	// The plate lies on its thinnest axis whatever the mesh's own orientation; its top sits just proud of the deck finish.
	const double Top = DeckFinishOffset + .2f + Config->PadThickness;
	FTransform Relative;
	if (!FitFlat(Config->PadMesh->GetBoundingBox(), Config->PadDiameter, Config->PadThickness, Top, Relative)) { return; }
	if (!Surface->GetRelativeTransform().Equals(Relative)) { Surface->SetRelativeTransform(Relative); }
	if (!Preview->GetRelativeLocation().Equals(FVector(0, 0, Top))) { Preview->SetRelativeLocation(FVector(0, 0, Top)); }
	Orbit->SetStaticMesh(Config->OrbitMesh);
	if (Config->OrbitMesh && FitFlat(Config->OrbitMesh->GetBoundingBox(), Config->OrbitDiameter, 0., DeckFinishOffset + Config->OrbitHeight, Relative))
	{
		if (Config->OrbitMaterial) { for (int32 Slot = 0; Slot < Orbit->GetNumMaterials(); ++Slot) { Orbit->SetMaterial(Slot, Config->OrbitMaterial); } }
		if (!Orbit->GetRelativeTransform().Equals(Relative)) { Orbit->SetRelativeTransform(Relative); }
	}
}
void AHALPickupPad::OnConstruction(const FTransform& Transform) { Super::OnConstruction(Transform); ApplyMesh(); }
void AHALPickupPad::BeginPlay()
{
	Super::BeginPlay(); if (GetNetMode() != NM_DedicatedServer) { ApplyMesh(); } OnRep_Warning();
}
void AHALPickupPad::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps); DOREPLIFETIME(AHALPickupPad, Warning);
}
void AHALPickupPad::SetWarning(bool bVisible, EHALVehiclePickupKind Kind, float Duration)
{
	check(HasAuthority()); Warning.bVisible = bVisible; Warning.Kind = Kind;
	Warning.StartedAt = GetWorld()->GetTimeSeconds(); Warning.Duration = bVisible ? Duration : 0.f;
	OnRep_Warning(); ForceNetUpdate();
}
void AHALPickupPad::OnRep_Warning()
{
	if (GetNetMode() == NM_DedicatedServer) { return; }
	const auto* State = GetWorld()->GetGameState();
	const double Age = State ? State->GetServerWorldTimeSeconds()-Warning.StartedAt : 0.;
	if (Warning.bVisible && Warning.Duration>0)
	{ HALSound::Phase(this,EHALMatchSound::SupplyIncoming,Warning.StartedAt,GetActorLocation(),GetDefault<UHALPickupSupplySettings>()->Supply.LoadSynchronous()); }
	// The announced pickup's icon blinks over the pad until the item itself arrives with its own steady projection.
	Preview->SetKind(AHALVehiclePickup::ProjectionKind(Warning.Kind)); Preview->SetProjectionShown(Warning.bVisible);
	// Kept for pad materials that read it: 0 means idle, 1..4 identify item kinds.
	Surface->SetCustomPrimitiveDataFloat(0, Warning.bVisible ? static_cast<float>(Warning.Kind)+1.f : 0.f);
	Surface->SetCustomPrimitiveDataFloat(1, GetWorld()->GetTimeSeconds()-FMath::Max(0.,Age));
	Surface->SetCustomPrimitiveDataFloat(2, Warning.Duration);
}
bool AHALPickupPad::FindSpawnCenter(float Radius, float Clearance, FVector& Center) const
{
	if (!FMath::IsFinite(Radius) || Radius<=0 || !FMath::IsFinite(Clearance) || Clearance<3) { return false; }
	const FVector Anchor=GetActorLocation(); const FVector Probe=FVector::UpVector*40.;
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(HALPickupSupplyPad),false,this); FHitResult Ground;
	if (!GetWorld()->LineTraceSingleByObjectType(Ground,Anchor+Probe,Anchor-Probe,FCollisionObjectQueryParams(ECC_WorldStatic),Query)
		|| Ground.ImpactNormal.Z<.9 || FMath::Abs(Ground.ImpactPoint.Z-Anchor.Z)>8.) { return false; }
	Center=Ground.ImpactPoint+FVector::UpVector*(Radius+Clearance);
	if (GetWorld()->OverlapBlockingTestByChannel(Center,FQuat::Identity,ECC_PhysicsBody,FCollisionShape::MakeSphere(Radius+2.f),Query)) { return false; }
	// Pickups are query-only, so a blocking query alone cannot reserve their interaction volumes.
	for (TActorIterator<AHALVehiclePickup> It(GetWorld());It;++It)
	{
		if (!It->IsCollected() && !It->IsActorBeingDestroyed()
			&& FVector::DistSquared(It->GetActorLocation(),Center)<=FMath::Square(Radius+It->GetPickupConfig().Radius+2.f)) { return false; }
	}
	for (TActorIterator<ABasicBallActor> It(GetWorld());It;++It)
	{
		if (!It->IsActorBeingDestroyed() && FVector::DistSquared(It->GetActorLocation(),Center)
			<=FMath::Square(Radius+It->GetPhysicsRoot()->GetScaledSphereRadius()+2.f)) { return false; }
	}
	return true;
}

UHALPickupSupply::UHALPickupSupply() { PrimaryComponentTick.bCanEverTick = false; }
bool UHALPickupSupply::CanSupply() const
{
	const auto* State=Cast<AHALMatchGameState>(GetOwner());
	return bRunning && Settings && State && State->HasAuthority() && State->GetMatchPhase()==EHALMatchPhase::Playing
		&& !GetWorld()->bIsTearingDown && !GetWorld()->IsInSeamlessTravel() && HALGameFlow::Permissions(GetWorld()).bWorldInteractions;
}
void UHALPickupSupply::ClearSupply()
{
	GetWorld()->GetTimerManager().ClearTimer(Timer);
	if (AnnouncedPad.IsValid()) { AnnouncedPad->SetWarning(false); }
	AnnouncedPad.Reset();
	const auto Owned=MoveTemp(SpawnedPickups); SpawnedPickups.Reset();
	for (const auto& Item:Owned) { if (Item.IsValid()) { Item->Destroy(); } }
	Pads.Reset(); Bag.Reset(); LastDelivered.Reset(); Settings=nullptr;
	NextPad=0; WarningDuration=SpawnRadius=0; RetryUntil=0; bRunning=false;
}
void UHALPickupSupply::SetPlaying(bool bPlaying)
{
	if (!GetOwner()->HasAuthority() || (bPlaying && bRunning)) { return; }
	ClearSupply(); if (!bPlaying) { return; }
	TArray<AHALPickupPad*> Sorted;
	for (TActorIterator<AHALPickupPad> It(GetWorld());It;++It) { if (!It->IsActorBeingDestroyed()) { Sorted.Add(*It); } }
	if (Sorted.IsEmpty()) { return; }
	Settings=GetDefault<UHALPickupSupplySettings>()->Supply.LoadSynchronous();
	if (!Settings || !Settings->IsValid())
	{ UE_LOG(LogHALPickupSupply,Warning,TEXT("Placed pickup pads have no valid configured supply DA.")); Settings=nullptr; return; }
	Sorted.Sort([](const AHALPickupPad& A,const AHALPickupPad& B)
	{ return A.RotationOrder==B.RotationOrder ? A.GetFName().LexicalLess(B.GetFName()) : A.RotationOrder<B.RotationOrder; });
	for (auto* Pad:Sorted) { Pads.Add(Pad); }
	bRunning=true; ScheduleCycle(Settings->FirstDropSeconds);
}
void UHALPickupSupply::ScheduleCycle(float Interval,float MissedWarning)
{
	if (!bRunning || !Settings) { return; }
	WarningDuration=FMath::Clamp(Settings->WarningSeconds,.1f,Interval);
	GetWorld()->GetTimerManager().SetTimer(Timer,this,&ThisClass::BeginCycle,FMath::Max(.001f,Interval-WarningDuration+MissedWarning));
}
void UHALPickupSupply::BeginCycle()
{
	if (!CanSupply()) { if (bRunning && Settings) { ScheduleCycle(Settings->DropInterval); } return; }
	if (Bag.IsEmpty())
	{
		TSet<EHALVehiclePickupKind> Added;
		for (const auto Class:Settings->PickupPool)
		{
			const auto* Item=Class && !Class->HasAnyClassFlags(CLASS_Abstract) ? Class->GetDefaultObject<AHALVehiclePickup>() : nullptr;
			if (!Item || !Item->GetPickupConfig().IsValid() || Added.Contains(Item->GetPickupConfig().Kind)) { continue; }
			Added.Add(Item->GetPickupConfig().Kind); Bag.Add(Class);
		}
		if (Bag.IsEmpty()) { UE_LOG(LogHALPickupSupply,Warning,TEXT("No valid distinct pickup kinds in the supply pool; stopped.")); return; }
		Algo::RandomShuffle(Bag);
		if (Bag.Num()>1 && LastDelivered.IsSet() && Bag.Last()->GetDefaultObject<AHALVehiclePickup>()->GetPickupConfig().Kind==LastDelivered.GetValue())
		{ Bag.Swap(0,Bag.Num()-1); }
	}
	SpawnRadius=Bag.Last()->GetDefaultObject<AHALVehiclePickup>()->GetPickupConfig().Radius;
	RetryUntil=GetWorld()->GetTimeSeconds()+Settings->BlockedGrace; Announce();
}
void UHALPickupSupply::Announce()
{
	if (!CanSupply()) { FinishCycle(); return; }
	for (int32 Step=0;Step<Pads.Num();++Step)
	{
		const int32 Index=(NextPad+Step)%Pads.Num(); auto* Pad=Pads[Index].Get(); FVector Center;
		if (!Pad || Pad->IsActorBeingDestroyed() || !Pad->FindSpawnCenter(SpawnRadius,Settings->SpawnClearance,Center)) { continue; }
		AnnouncedPad=Pad; NextPad=(Index+1)%Pads.Num();
		Pad->SetWarning(true,Bag.Last()->GetDefaultObject<AHALVehiclePickup>()->GetPickupConfig().Kind,WarningDuration);
		RetryUntil=GetWorld()->GetTimeSeconds()+WarningDuration+Settings->BlockedGrace;
		GetWorld()->GetTimerManager().SetTimer(Timer,this,&ThisClass::Deliver,WarningDuration); return;
	}
	if (GetWorld()->GetTimeSeconds()<RetryUntil)
	{ GetWorld()->GetTimerManager().SetTimer(Timer,this,&ThisClass::Announce,PickupRetrySeconds); return; }
	NextPad=Pads.IsEmpty() ? 0 : (NextPad+1)%Pads.Num();
	UE_LOG(LogHALPickupSupply,Verbose,TEXT("All pickup sites occupied; skipped without consuming the bag."));
	ScheduleCycle(Settings->DropInterval,WarningDuration);
}
void UHALPickupSupply::Deliver()
{
	auto* Pad=AnnouncedPad.Get();
	if (!CanSupply() || !Pad || Pad->IsActorBeingDestroyed() || Bag.IsEmpty()) { FinishCycle(); return; }
	FVector Center;
	if (Pad->FindSpawnCenter(SpawnRadius,Settings->SpawnClearance,Center))
	{
		FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto* Item=GetWorld()->SpawnActor<AHALVehiclePickup>(Bag.Last(),Center,FRotator::ZeroRotator,Spawn);
		if (IsValid(Item))
		{
			LastDelivered=Item->GetPickupConfig().Kind; Bag.Pop();
			SpawnedPickups.RemoveAll([](const auto& Entry) { return !Entry.IsValid(); }); SpawnedPickups.Add(Item);
			UE_LOG(LogHALPickupSupply,Log,TEXT("Drop %s Kind=%s Pad=%s Center=%s"),*Item->GetName(),
				*UEnum::GetValueAsString(LastDelivered.GetValue()),*Pad->GetName(),*Center.ToCompactString());
			FinishCycle(); return;
		}
	}
	if (GetWorld()->GetTimeSeconds()<RetryUntil)
	{ GetWorld()->GetTimerManager().SetTimer(Timer,this,&ThisClass::Deliver,PickupRetrySeconds); return; }
	UE_LOG(LogHALPickupSupply,Verbose,TEXT("Announced pickup site stayed occupied; skipped without changing its location or type.")); FinishCycle();
}
void UHALPickupSupply::FinishCycle()
{
	if (AnnouncedPad.IsValid()) { AnnouncedPad->SetWarning(false); } AnnouncedPad.Reset();
	if (bRunning && Settings) { ScheduleCycle(Settings->DropInterval); }
}
void UHALPickupSupply::EndPlay(EEndPlayReason::Type Reason)
{
	if (GetOwner()->HasAuthority()) { ClearSupply(); } Super::EndPlay(Reason);
}
