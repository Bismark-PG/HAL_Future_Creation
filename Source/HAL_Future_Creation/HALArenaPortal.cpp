#include "HALArenaPortal.h"
#include "HALMatchAudio.h"

#include "BallControlComponent.h"
#include "BasicBallActor.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "HALBallComicFXComponent.h"
#include "HALBallPresentationComponent.h"
#include "HALDynamicCameraComponent.h"
#include "HALElectricWallGimmick.h"
#include "HALHomingBall.h"
#include "HALHookComponent.h"
#include "HALMovementEffectBridge.h"
#include "HALSlipperyTrail.h"
#include "HALSmokeScreen.h"
#include "HALTimedBombBall.h"
#include "HALWaterCannon.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsReplicationInterface.h"
#include "TestVehiclePawn.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	// The metal bore of the authored ring is 2800 / 4080 of its outside radius.
	constexpr float MetalBoreRatio = .686f;
	constexpr float PlaneSkin = 4.f;
	constexpr float RearmDistance = 24.f;
	// Material primitive data: four transit events, then normalized road height, radius and half-depth in cm.
	constexpr int32 PulseSlots = 4;
	constexpr float InactiveTime = -100.f;

	bool IsExitClear(const TArray<FOverlapResult>& Overlaps, ECollisionChannel Channel, double Floor)
	{
		for (const auto& Hit : Overlaps)
		{
			const UPrimitiveComponent* Part = Hit.GetComponent();
			if (Part && Part->IsPhysicsCollisionEnabled() && Part->GetCollisionResponseToChannel(Channel) == ECR_Block
				&& Part->Bounds.GetBox().Max.Z > Floor + 3.) { return false; }
		}
		return true;
	}

	bool BodyFits(const UPrimitiveComponent& Body, const FHALPortalCrossing& Pass, const FVector& OffsetToPlane,
		const AActor& Traveller, const ABasicBallActor* Held)
	{
		const FQuat Rotation = Pass.Map.GetRotation() * Body.GetComponentQuat();
		FComponentQueryParams Query(SCENE_QUERY_STAT(PortalExitBody), &Traveller);
		Query.AddIgnoredActor(Held);
		// Check the mouth as well as the remaining fraction of the physical step. Never hop over a parked car.
		for (const FVector& At : {Body.GetComponentLocation() + OffsetToPlane, Body.GetComponentLocation()})
		{
			TArray<FOverlapResult> Hits;
			Body.ComponentOverlapMulti(Hits, Traveller.GetWorld(), Pass.Map.TransformPosition(At), Rotation,
				Body.GetCollisionObjectType(), Query, FCollisionObjectQueryParams::AllObjects);
			if (!IsExitClear(Hits, Body.GetCollisionObjectType(), Pass.Exit->GetActorLocation().Z)) { return false; }
		}
		return true;
	}

	FHALPortalBodyPose MakePose(AActor& Actor, const FTransform& Map, const FVector& StopNormal)
	{
		const auto* Body = CastChecked<UPrimitiveComponent>(Actor.GetRootComponent());
		FHALPortalBodyPose Pose;
		Pose.Actor = &Actor;
		if (const auto* Ball = Cast<ABasicBallActor>(&Actor))
		{
			Pose.LastEntryFlightSegment = Ball->GetBallPresentation()->GetFlightSample().Segment;
			if (Ball->GetPresentationState().CaptureStart.IsValid()) { Pose.EntryCaptureSequence = Ball->GetBallStateSequence(); }
		}
		Pose.Position = Map.TransformPosition(Body->GetComponentLocation());
		Pose.Rotation = (Map.GetRotation() * Body->GetComponentQuat()).Rotator();
		const FVector V = Map.TransformVectorNoScale(Body->GetPhysicsLinearVelocity());
		Pose.Velocity = V - FMath::Min(0., V | StopNormal) * StopNormal;
		Pose.AngularVelocity = Map.TransformVectorNoScale(Body->GetPhysicsAngularVelocityInRadians());
		return Pose;
	}
}

AHALArenaPortal::AHALArenaPortal()
{
	bReplicates = true;
	bAlwaysRelevant = true;
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("FloorAnchor")));
	Ring = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Ring"));
	Marker = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FloorMark"));
	Membrane = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HoneycombMembrane"));
	for (auto* Visual : {Ring.Get(), Marker.Get(), Membrane.Get()})
	{
		Visual->SetupAttachment(RootComponent);
		Visual->SetCollisionProfileName(TEXT("NoCollision"));
		Visual->SetGenerateOverlapEvents(false);
		Visual->SetCanEverAffectNavigation(false);
	}
	Marker->SetCastShadow(false);
	Membrane->SetCastShadow(false);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere"));
	Marker->SetStaticMesh(Plane.Object);
	MembraneShape = Sphere.Object;
	LeftFrame = CreateDefaultSubobject<UBoxComponent>(TEXT("LeftMetalFrame"));
	RightFrame = CreateDefaultSubobject<UBoxComponent>(TEXT("RightMetalFrame"));
	for (auto* Side : {LeftFrame.Get(), RightFrame.Get()})
	{
		Side->SetupAttachment(RootComponent);
		Side->SetCollisionProfileName(TEXT("BlockAll"));
		Side->SetGenerateOverlapEvents(false);
		Side->SetCanEverAffectNavigation(false);
	}
}

void AHALArenaPortal::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	Ring->SetStaticMesh(RingAsset);
	if (RingAsset)
	{
		const FBox Box = RingAsset->GetBoundingBox();
		const double Scale = OpeningRadius / FMath::Max(1., Box.GetExtent().Y * MetalBoreRatio);
		Ring->SetRelativeScale3D(FVector(Scale));
		Ring->SetRelativeLocation(FVector(0,0,AxisHeight) - Box.GetCenter()*Scale);
	}
	// Two short jambs fit inside the visible metal; leave the lip and overhead arc cosmetic.
	const double HalfWidth = OpeningRadius * .085;
	for (auto* Side : {LeftFrame.Get(), RightFrame.Get()})
	{
		const float Sign = Side == LeftFrame ? -1.f : 1.f;
		Side->SetRelativeLocation(FVector(0, Sign*(OpeningRadius+HalfWidth), OpeningRadius*.235));
		Side->SetBoxExtent(FVector(OpeningRadius*.095, HalfWidth, OpeningRadius*.235));
	}
	ConfigurePresentation();
}

void AHALArenaPortal::ConfigurePresentation()
{
	Marker->SetMaterial(0, MarkerMaterial);
	Marker->SetVisibility(MarkerMaterial != nullptr);
	Marker->SetRelativeLocation(FVector(0,0,1.5));
	// Keep both arrow stems outside the arch's projected silhouette in the overhead driving camera.
	Marker->SetRelativeScale3D(FVector(OpeningRadius*.0250, OpeningRadius*.0036, 1));
	Marker->SetCustomPrimitiveDataFloat(1, InactiveTime);

	// The 100 cm sphere forms a shallow lens. Its local Y maps to gate right and local X maps up.
	const float Radius = FMath::Max(1.f, OpeningRadius);
	// The sub-millimetre minimum keeps the mesh-to-local transform invertible at the flat setting.
	const float Depth = FMath::Max(.05f, Radius * FMath::Clamp(MembraneBulgePercent, 0.f, 100.f) / 100.f);
	Membrane->SetStaticMesh(MembraneShape);
	Membrane->SetRelativeLocationAndRotation(FVector(0, 0, AxisHeight), FRotator(90., 0., 0.));
	Membrane->SetRelativeScale3D(FVector(Radius, Radius, Depth) / 50.f);
	Membrane->SetMaterial(0, MembraneMaterial);
	Membrane->SetVisibility(MembraneMaterial != nullptr);
	Membrane->SetCustomPrimitiveDataVector3(PulseSlots * 4, FVector(-AxisHeight / Radius, Radius, Depth));
	for (int32 Slot = 0; Slot < PulseSlots; ++Slot)
	{
		Membrane->SetCustomPrimitiveDataVector3(Slot * 4, FVector(InactiveTime, 0, 0));
	}
	NextPulse = 0;
}

bool AHALArenaPortal::Contains(const FVector& P, float Margin) const
{
	const FVector Local = GetActorQuat().UnrotateVector(P - GetActorLocation());
	const double R = OpeningRadius - Margin;
	return R > 0 && Local.Y*Local.Y + FMath::Square(Local.Z-AxisHeight) <= R*R;
}

bool AHALArenaPortal::CrossSegment(const FVector& From, const FVector& To, float Radius, FHALPortalCrossing& Out)
{
	if (!IsValid(OtherGate) || OtherGate == this || OtherGate->OtherGate != this) { return false; }
	const FVector Normal = GetActorForwardVector();
	const double A = (From-GetActorLocation()) | Normal, B = (To-GetActorLocation()) | Normal;
	if (A*B > 0. || FMath::IsNearlyZero(A-B) || FMath::IsNearlyZero(A, .0001)) { return false; }
	const double T = A/(A-B);
	const FVector Point = FMath::Lerp(From,To,T);
	if (!Contains(Point,Radius)) { return false; }
	// The floor arrows label travel: local +X is orange and local -X is blue at both gates.
	const FQuat Turn(FVector::UpVector,FMath::DegreesToRadians(OtherGate->GetActorRotation().Yaw-GetActorRotation().Yaw));
	const float EntrySide = A > 0. ? 1.f : -1.f;
	const FVector Translation = OtherGate->GetActorLocation() - EntrySide*PlaneSkin*OtherGate->GetActorForwardVector()
		- Turn.RotateVector(GetActorLocation());
	Out = {this, OtherGate.Get(), Point, FTransform(Turn,Translation), T, EntrySide};
	return OtherGate->Contains(Out.Map.TransformPosition(Point),Radius);
}

void AHALArenaPortal::BeginPlay()
{
	Super::BeginPlay();
	ConfigurePresentation(); // Cooked, placed actors may have serialized component transforms.
	SetActorTickEnabled(HasAuthority());
	if (HasAuthority()) { GetWorld()->GetSubsystem<UHALPortalWorld>()->AddGate(*this); }
}
void AHALArenaPortal::EndPlay(EEndPlayReason::Type Reason)
{
	if (auto* Registry = GetWorld()->GetSubsystem<UHALPortalWorld>()) { Registry->RemoveGate(*this); }
	Super::EndPlay(Reason);
}
void AHALArenaPortal::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	GetWorld()->GetSubsystem<UHALPortalWorld>()->SampleBodies(*this);
}
void AHALArenaPortal::ShowTransit(const FHALPortalCrossing& Pass)
{
	MulticastPass(Pass.Intersection, Pass.Map.TransformPosition(Pass.Intersection));
}

void AHALArenaPortal::MulticastPass_Implementation(FVector_NetQuantize10 EntryPoint, FVector_NetQuantize10 ExitPoint)
{
	if (GetNetMode() == NM_DedicatedServer) { return; }
	const float LocalTime = GetWorld()->GetTimeSeconds();
	HALSound::At(this,EHALMatchSound::PortalEnter,EntryPoint);
	if (IsValid(OtherGate)) { HALSound::At(OtherGate,EHALMatchSound::PortalExit,ExitPoint); }
	PulseMembrane(EntryPoint, LocalTime);
	if (IsValid(OtherGate)) { OtherGate->PulseMembrane(ExitPoint, LocalTime); }
}

void AHALArenaPortal::PulseMembrane(const FVector& WorldPoint, float LocalTime)
{
	const FVector Local = GetActorQuat().UnrotateVector(WorldPoint - GetActorLocation());
	const float Radius = FMath::Max(1.f, OpeningRadius);
	Membrane->SetCustomPrimitiveDataVector3(NextPulse * 4,
		FVector(LocalTime, Local.Y / Radius, (Local.Z - AxisHeight) / Radius));
	NextPulse = (NextPulse + 1) % PulseSlots;
}

void AHALArenaPortal::ShowBlocked(float EntrySide)
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now - LastBlockedFlash < .25) { return; }
	LastBlockedFlash = Now;
	MulticastBlocked(EntrySide > 0.f);
}

void AHALArenaPortal::MulticastBlocked_Implementation(bool bFront)
{
	Marker->SetCustomPrimitiveDataFloat(1, GetWorld()->GetTimeSeconds());
	HALSound::At(this,EHALMatchSound::PortalBlocked,GetActorLocation());
	Marker->SetCustomPrimitiveDataFloat(2, bFront ? 1.f : -1.f);
}

void AHALArenaPortal::PlaceBodies(const TArray<FHALPortalBodyPose>& Poses, bool bBlocked)
{
	// A blocked driver can keep applying throttle. Normal movement replication handles that local correction.
	if (bBlocked) { ApplyBodyPoses(Poses,false); }
	else { MulticastTransit(Poses); }
}

void AHALArenaPortal::MulticastTransit_Implementation(const TArray<FHALPortalBodyPose>& Poses)
{
	ApplyBodyPoses(Poses,true);
}

void AHALArenaPortal::ApplyBodyPoses(const TArray<FHALPortalBodyPose>& Poses, bool bCrossed)
{
	for (const auto& Pose : Poses)
	{
		AActor* Actor = Pose.Actor;
		auto* Body = IsValid(Actor) ? Cast<UPrimitiveComponent>(Actor->GetRootComponent()) : nullptr;
		if (!Body) { continue; }
		if (!HasAuthority())
		{
			if (auto* Scene = GetWorld()->GetPhysicsScene())
				if (auto* Replication = Scene->GetPhysicsReplication()) { Replication->RemoveReplicatedTarget(Body); }
		}
		const FVector Before = Body->GetComponentLocation();
		Body->SetWorldLocationAndRotation(Pose.Position,Pose.Rotation,false,nullptr,ETeleportType::TeleportPhysics);
		if (Body->IsSimulatingPhysics())
		{
			Body->SetPhysicsLinearVelocity(Pose.Velocity);
			Body->SetPhysicsAngularVelocityInRadians(Pose.AngularVelocity);
		}
		if (bCrossed)
		{
			if (auto* Car=Cast<ATestVehiclePawn>(Actor); Car && (HasAuthority() || Car->IsLocallyControlled()))
				for (TActorIterator<AHALElectricWallGimmick> It(GetWorld()); It; ++It) { It->RestartPortalSweep(*Car,Before,Pose.Position); }
			if (HasAuthority())
				for (TActorIterator<AHALWaterCannon> It(GetWorld()); It; ++It) { It->RestartPortalSweep(*Actor); }
			if (auto* FX = Actor->FindComponentByClass<UHALBallComicFXComponent>()) { FX->BreakPortalTrail(); }
			if (auto* Display = Actor->FindComponentByClass<UHALBallPresentationComponent>()) { Display->ResetPortalDisplay(Pose.LastEntryFlightSegment, Pose.EntryCaptureSequence); }
			if (auto* Camera = Actor->FindComponentByClass<UHALDynamicCameraComponent>()) { Camera->ResetCamera(); }
		}
		if (HasAuthority() && bCrossed) { Actor->ForceNetUpdate(); }
	}
}

void UHALPortalWorld::AddGate(AHALArenaPortal& Gate)
{
	Gates.AddUnique(&Gate);
	if (Gates.Num() != 1) { return; }
	SpawnHandle = GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateWeakLambda(this,[this](AActor* Actor)
	{
		if (Actor->IsA<ATestVehiclePawn>() || Actor->IsA<ABasicBallActor>()) { Previous.Add(Actor,{Actor->GetActorLocation(),Actor->GetVelocity()}); }
	}));
	for (TActorIterator<ATestVehiclePawn> It(GetWorld()); It; ++It) { Previous.Add(*It,{It->GetActorLocation(),It->GetVelocity()}); }
	for (TActorIterator<ABasicBallActor> It(GetWorld()); It; ++It) { Previous.Add(*It,{It->GetActorLocation(),It->GetVelocity()}); }
}
void UHALPortalWorld::RemoveGate(AHALArenaPortal& Gate)
{
	Gates.Remove(&Gate);
	if (Gates.IsEmpty() && SpawnHandle.IsValid())
	{
		GetWorld()->RemoveOnActorSpawnedHandler(SpawnHandle); SpawnHandle.Reset();
		Previous.Reset(); ExitLocks.Reset();
	}
}
bool UHALPortalWorld::FindCrossing(AActor& Actor, const FVector& From, const FVector& To, float Radius, FHALPortalCrossing& Out)
{
	if (Gates.IsEmpty() || !Actor.HasAuthority()) { return false; }
	AHALArenaPortal* Locked = ExitLocks.FindRef(&Actor).Get();
	if (Locked && FMath::Abs((From-Locked->GetActorLocation()) | Locked->GetActorForwardVector()) >= RearmDistance)
	{ ExitLocks.Remove(&Actor); Locked = nullptr; }
	bool Found = false;
	for (const auto& Ref : Gates)
	{
		AHALArenaPortal* Gate = Ref.Get();
		FHALPortalCrossing Candidate;
		if (Gate && Gate != Locked && Gate->CrossSegment(From,To,Radius,Candidate) && (!Found || Candidate.Fraction < Out.Fraction))
		{ Out = Candidate; Found = true; }
	}
	return Found;
}
bool UHALPortalWorld::HasSmallExit(const FHALPortalCrossing& Pass, AActor& Actor, float Radius, const FVector& Lift) const
{
	TArray<FOverlapResult> Hits;
	GetWorld()->OverlapMultiByObjectType(Hits,Pass.Map.TransformPosition(Pass.Intersection)+Lift,FQuat::Identity,
		FCollisionObjectQueryParams::AllObjects,FCollisionShape::MakeSphere(Radius),FCollisionQueryParams(SCENE_QUERY_STAT(PortalExitCore),false,&Actor));
	return IsExitClear(Hits,ECC_PhysicsBody,Pass.Exit->GetActorLocation().Z);
}
void UHALPortalWorld::Commit(AActor& Actor, const FHALPortalCrossing& Pass)
{
	ExitLocks.Add(&Actor,Pass.Exit);
	Pass.Entry->ShowTransit(Pass);
}
void UHALPortalWorld::SampleBodies(AHALArenaPortal& Gate)
{
	if (Gates.IsEmpty() || Gates[0].Get() != &Gate) { return; }
	// Snapshot keys: contact callbacks can spawn or retire a ball during this pass.
	TArray<TWeakObjectPtr<AActor>> Actors;
	Previous.GenerateKeyArray(Actors);
	for (const auto& Ref : Actors)
	{
		if (auto* Vehicle = Cast<ATestVehiclePawn>(Ref.Get()))
		{
			const auto* Slot = Vehicle->FindComponentByClass<UBallControlComponent>();
			SampleBody(*Vehicle, Slot ? Slot->GetHeldBall() : nullptr);
		}
		else if (!Ref.IsValid()) { Previous.Remove(Ref); }
	}
	for (const auto& Ref : Actors)
		if (auto* Ball = Cast<ABasicBallActor>(Ref.Get()))
		{
			if (Ball->GetBallState() == EBasicBallState::Controlled) { Previous.Add(Ball,{Ball->GetActorLocation(),Ball->GetVelocity()}); }
			else { SampleBody(*Ball,nullptr); }
		}
	for (auto It=ExitLocks.CreateIterator(); It; ++It) { if (!It.Key().IsValid() || !It.Value().IsValid()) { It.RemoveCurrent(); } }
}

void UHALPortalWorld::SampleBody(AActor& Actor, ABasicBallActor* Held)
{
	auto* Body = Cast<UPrimitiveComponent>(Actor.GetRootComponent());
	if (!Body) { return; }
	const auto Last = Previous.FindRef(&Actor);
	const FVector To = Body->GetComponentLocation(), From = Last.Position;
	const FVector Velocity = Body->GetPhysicsLinearVelocity();
	Previous.Add(&Actor,{To,Velocity});
	if (!Body->IsSimulatingPhysics() || From.Equals(To,.0001)) { return; }
	// Other systems may respawn/reposition a body. A discontinuity is not travel through every intervening gate.
	const double StepBudget = 80. + 2.*GetWorld()->GetDeltaSeconds()*FMath::Max(Last.Velocity.Size(),Velocity.Size());
	if (FVector::DistSquared(From,To) > FMath::Square(StepBudget)) { return; }
	auto* Ball = Cast<ABasicBallActor>(&Actor);
	FHALPortalCrossing Pass;
	if (!FindCrossing(Actor,From,To,Ball ? Ball->GetPhysicsRoot()->GetScaledSphereRadius() : 0.f,Pass)) { return; }
	const FVector Offset = Pass.Intersection-To;
	if (!IsValid(Held) || Held->GetControlledBy()!=&Actor) { Held = nullptr; }
	bool Clear = BodyFits(*Body,Pass,Offset,Actor,Held);
	if (Clear && !Ball)
	{
		const FQuat Rotation = Pass.Entry->GetActorQuat().Inverse()*Body->GetComponentQuat();
		const auto Box = Body->CalcBounds(FTransform(Rotation,FVector::ZeroVector,Body->GetComponentScale())).GetBox();
		for (double Y : {Box.Min.Y,Box.Max.Y})
			for (double Z : {Box.Min.Z,Box.Max.Z})
			{
				const FVector Corner = Pass.Intersection + Pass.Entry->GetActorQuat().RotateVector(FVector(0,Y,Z));
				Clear &= Pass.Entry->Contains(Corner) && Pass.Exit->Contains(Pass.Map.TransformPosition(Corner));
			}
	}
	if (Held && Clear)
	{
		Clear = Pass.Exit->Contains(Pass.Map.TransformPosition(Held->GetActorLocation()+Offset),Held->GetPhysicsRoot()->GetScaledSphereRadius())
			&& BodyFits(*Held->GetPhysicsRoot(),Pass,Offset,Actor,Held);
	}
	if (Ball && !Ball->PreparePortalCrossing(Pass.Intersection)) { return; }
	const FVector StopNormal = Pass.EntrySide * Pass.Entry->GetActorForwardVector();
	const FTransform Map = Clear ? Pass.Map : FTransform(Offset+StopNormal*PlaneSkin);
	const FVector Clip = Clear ? FVector::ZeroVector : StopNormal;
	TArray<FHALPortalBodyPose> Poses{MakePose(Actor,Map,Clip)};
	if (Held) { Poses.Add(MakePose(*Held,Map,Clip)); }
	if (Clear)
	{
		if (auto* Car = Cast<ATestVehiclePawn>(&Actor))
		{
			if (auto* Hook = Car->FindComponentByClass<UHALHookComponent>()) { Hook->ClearForOwnerExit(); }
			if (auto* Bridge = Car->FindComponentByClass<UHALMovementEffectBridge>()) { Bridge->TransformSideShift(Map); }
			for (TActorIterator<AHALHomingBall> It(GetWorld()); It; ++It) { if (It->GetLockedVehicle()==Car) { It->DropPortalLock(); } }
			for (TActorIterator<AHALTimedBombBall> It(GetWorld()); It; ++It) { It->ReleasePortalClaspSource(*Car); }
			for (TActorIterator<AHALSlipperyTrail> It(GetWorld()); It; ++It) { It->OnVehiclePortal(*Car); }
			for (TActorIterator<AHALSmokeScreen> It(GetWorld()); It; ++It) { It->OnVehiclePortal(*Car); }
		}
		if (Ball) { Ball->OnPortalCrossed(Map,Map.TransformPosition(Pass.Intersection)); }
		if (Held) { Held->OnPortalCrossed(Map,Map.TransformPosition(Held->GetActorLocation())); }
		Commit(Actor,Pass);
	}
	else { Pass.Entry->ShowBlocked(Pass.EntrySide); }
	Pass.Entry->PlaceBodies(Poses,!Clear);
	for (const auto& Pose : Poses) { Previous.Add(Pose.Actor,{FVector(Pose.Position),FVector(Pose.Velocity)}); }
}
