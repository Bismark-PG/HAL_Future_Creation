#include "HALVehiclePresentationComponent.h"
#include "HALMatchAudio.h"
#include "VehicleHealthComponent.h"
#include "HALBattleTopComponent.h"
#include "HALVehiclePresentationConfig.h"
#include "HALVehicleAnimInstance.h"
#include "ArcadeVehicleMovementComponent.h"
#include "VehicleRecoveryComponent.h"
#include "TestVehiclePawn.h"
#include "HALAbilitySystemComponent.h"
#include "AnimationRuntime.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Net/UnrealNetwork.h"
#include "Misc/ScopeExit.h"

UHALVehiclePresentationComponent::UHALVehiclePresentationComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	SetIsReplicatedByDefault(true);
}

void UHALVehiclePresentationComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UHALVehiclePresentationComponent, ObserverSteering, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UHALVehiclePresentationComponent, bObserverDrivingLeanAllowed, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UHALVehiclePresentationComponent, ObserverTireSkidInputs, COND_SkipOwner);
}

void UHALVehiclePresentationComponent::Configure(UHALVehiclePresentationConfig* InConfig, UPrimitiveComponent* InBody,
	UStaticMeshComponent* InFallback, USkeletalMeshComponent* InMesh, bool bPreview)
{
	check(IsInGameThread());
	StopPresentation();
	Body = InBody; Fallback = InFallback; Mesh = InMesh;
	// Even an absent/invalid optional rig retains the configured static fallback path.
	ON_SCOPE_EXIT
	{
		bStatusFXBound = IsValid(Body) && Body->GetOwner() == GetOwner();
		++StatusFXBindingRevision;
		StatusFXBindingsChanged.Broadcast();
	};
	if (!InConfig || !Body || !Fallback || !Mesh) { return; }
	FString Error;
	if (!InConfig->Validate(Error))
	{
		UE_LOG(LogTemp, Warning, TEXT("%s: skeletal presentation fallback (%s): %s"),
			*GetNameSafe(GetOwner()), *GetNameSafe(InConfig), *Error);
		return;
	}
	Config = InConfig;
	bTireSkidReady = Config->TireSkid.bEnabled && Config->TireSkid.Validate(Error);
	if (Config->TireSkid.bEnabled && !bTireSkidReady)
	{ UE_LOG(LogTemp, Warning, TEXT("%s: tire skid disabled: %s"), *GetNameSafe(GetOwner()), *Error); }
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetSimulatePhysics(false);
	Mesh->SetRelativeTransform(Config->RelativeTransform);
	Mesh->SetSkeletalMesh(Config->Mesh);
	Mesh->SetAnimInstanceClass(Config->AnimClass);
	Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Mesh->AddTickPrerequisiteComponent(this);
	for (const auto& Wheel : Config->Wheels)
	{
		ReferenceWheelCenters[uint8(Wheel.Wheel)] = FAnimationRuntime::GetComponentSpaceTransformRefPose(
			Config->Mesh->GetRefSkeleton(), Config->Mesh->GetRefSkeleton().FindBoneIndex(Wheel.SpinBone)).GetLocation();
		ReferenceSuspensions[uint8(Wheel.Wheel)] = FAnimationRuntime::GetComponentSpaceTransformRefPose(
			Config->Mesh->GetRefSkeleton(), Config->Mesh->GetRefSkeleton().FindBoneIndex(Wheel.SuspensionBone));
	}
	bFallbackWasVisible = Fallback->IsVisible();
	bFallbackWasHiddenInGame = Fallback->bHiddenInGame;
	Fallback->SetVisibility(false);
	Fallback->SetHiddenInGame(true);
	Mesh->SetVisibility(true);
	Mesh->SetHiddenInGame(false);
	bConfigured = true;
	ResetPose();
	SetComponentTickEnabled(!bPreview);
}

void UHALVehiclePresentationComponent::BeginPlay()
{
	Super::BeginPlay();
	ResolveBurstMaterial();
	SetComponentTickEnabled(bConfigured);
}

FTransform UHALVehiclePresentationComponent::GetWheelSampleTransform() const
{
	if (!Mesh) { return FTransform::Identity; }
	const auto* Top = GetOwner()->FindComponentByClass<UHALBattleTopComponent>();
	FTransform Unspun;
	return Top && Top->GetUnspunMeshTransform(*Mesh, Unspun) ? Unspun : Mesh->GetComponentTransform();
}

void UHALVehiclePresentationComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	StopPresentation();
	Super::EndPlay(Reason);
}

void UHALVehiclePresentationComponent::StopPresentation()
{
	SparkContactPeers.Reset();
	if (UWorld* World = GetWorld()) { World->GetTimerManager().ClearTimer(SparkSeparationTimer); }
	LastRailSparkTime = -1.;
	HALSound::Loop(GetOwner(),EHALMatchSound::EngineLoop,0.f);
	HALSound::Loop(GetOwner(),EHALMatchSound::SkidLoop,0.f);
	ClearStatusFXBindings();
	ClearTireSkids();
	ClearImpactBursts();
	bTireSkidReady = false;
	SetComponentTickEnabled(false);
	if (bConfigured && Fallback)
	{
		Fallback->SetVisibility(bFallbackWasVisible);
		Fallback->SetHiddenInGame(bFallbackWasHiddenInGame);
	}
	if (Mesh)
	{
		Mesh->RemoveTickPrerequisiteComponent(this);
		Mesh->SetHiddenInGame(true);
		Mesh->SetVisibility(false);
		Mesh->SetAnimInstanceClass(nullptr);
		Mesh->SetSkeletalMesh(nullptr);
	}
	bConfigured = false;
	Config = nullptr;
	ResetPose();
}

void UHALVehiclePresentationComponent::ResetPose()
{
	ClearTireSkids();
	Frame = FHALVehiclePresentationFrame();
	ChassisState = FHALChassisPresentationState();
	// Keep the shot watermark: a delayed confirmation must not restart a cleared/expired shot.
	LaunchState.Pulses.Reset();
	ImpactState.Pulses.Reset(); // Preserve target-instance sequence watermark across pose/config resets.
	LaunchResetLocalTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0;
	for (float& Angle : SpinDegrees) { Angle = 0; }
	for (float& Offset : SuspensionOffsets) { Offset = 0; }
	SuspensionDebugElapsed = 0;
	bHasSample = false;
	PreviousController.Reset();
	bHadWheelSupport=false;
	LastDownwardSpeed=0.f;
	PublishElapsed = 0;
}

bool UHALVehiclePresentationComponent::ReadDrivingLeanAllowed() const
{
	const auto* Pawn = Cast<APawn>(GetOwner());
	if (!Pawn || !Body || Body->GetUpVector().Z <= 0) { return false; }
	if (const auto* Recovery = Pawn->FindComponentByClass<UVehicleRecoveryComponent>(); Recovery && Recovery->IsExecuting()) { return false; }
	if (Pawn->HasAuthority() || Pawn->IsLocallyControlled())
	{
		const auto* Movement = Pawn->FindComponentByClass<UArcadeVehicleMovementComponent>();
		const auto Sample = Movement ? Movement->GetStabilityObservation() : FVehicleStabilityObservation();
		return Sample.bValid && Sample.bNearGround && Sample.bDrivingAllowed && !Sample.Recovery.bActive;
	}
	return bObserverDrivingLeanAllowed;
}

float UHALVehiclePresentationComponent::ReadSteering(float DeltaTime, bool bDrivingLeanAllowed)
{
	auto* Pawn = Cast<ATestVehiclePawn>(GetOwner());
	if (!Pawn) { return 0; }
	float Accepted = 0;
	uint8 AcceptedTireSkidInputs = 0;
	if (Pawn->HasAuthority())
	{
		if (Pawn->GetController())
		{
			if (const auto* Movement = Pawn->FindComponentByClass<UArcadeVehicleMovementComponent>())
			{
				const auto Input = Movement->GetPresentationInput();
				Accepted = Input.bValid ? Input.Steering : 0;
				AcceptedTireSkidInputs = Input.bValid ? Input.TireSkidInputs : 0;
			}
		}
		// Cosmetic property updates are bounded to 15 Hz, independent of render rate.
		PublishElapsed += DeltaTime;
		if (PublishElapsed >= 1.f / 15.f)
		{
			PublishElapsed = FMath::Fmod(PublishElapsed, 1.f / 15.f);
			const int8 Quantized = int8(FMath::RoundToInt(FMath::Clamp(Accepted, -1.f, 1.f) * 127.f));
			if (ObserverSteering != Quantized || bObserverDrivingLeanAllowed != bDrivingLeanAllowed
				|| ObserverTireSkidInputs != AcceptedTireSkidInputs)
			{
				ObserverSteering = Quantized;
				bObserverDrivingLeanAllowed = bDrivingLeanAllowed;
				ObserverTireSkidInputs = AcceptedTireSkidInputs;
				Pawn->ForceNetUpdate();
			}
		}
	}
	if (Pawn->IsLocallyControlled())
	{
		const float Local = Pawn->GetCurrentInputCommand().Steering;
		return FMath::IsFinite(Local) ? FMath::Clamp(Local, -1.f, 1.f) : 0;
	}
	return Pawn->HasAuthority() ? Accepted : GetObserverSteering();
}

void UHALVehiclePresentationComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	check(IsInGameThread());
	// World anchored and pose independent: a teleport or configuration reset must not freeze a live burst.
	UpdateImpactBursts(DeltaTime);
	if (!bConfigured || !Config || !Body) { return; }
	const FVector Position = Body->GetComponentLocation();
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const bool bControllerChanged = PreviousController.Get() != (Pawn ? Pawn->GetController() : nullptr);
	if (!FMath::IsFinite(DeltaTime) || DeltaTime <= 0 || DeltaTime > Config->MaxSampleDeltaSeconds
		|| Position.ContainsNaN() || (bHasSample && (bControllerChanged
			|| FVector::DistSquared(Position, PreviousPosition) > FMath::Square(Config->TeleportResetDistanceCm))))
	{
		ResetPose();
		return;
	}
	PreviousController = Pawn ? Pawn->GetController() : nullptr;
	PreviousPosition = Position;
	const bool bDrivingLeanAllowed = ReadDrivingLeanAllowed();
	const float Steering = ReadSteering(DeltaTime, bDrivingLeanAllowed);
	// These external/game-thread physics APIs synchronize access to the rigid body.
	const FVector Velocity = Body->GetPhysicsLinearVelocity();
	const FVector Angular = Body->GetPhysicsAngularVelocityInRadians();
	const FVector CenterOfMass = Body->GetCenterOfMass();
	if (Velocity.ContainsNaN() || Angular.ContainsNaN() || CenterOfMass.ContainsNaN()) { ResetPose(); return; }
	Frame.SteeringDegrees = HALVehiclePresentation::SmoothSteering(Frame.SteeringDegrees,
		Steering * Config->MaxSteeringDegrees, Config->SteeringResponseSeconds, DeltaTime);
	Frame.ForwardSpeedCmPerSecond = FVector::DotProduct(Velocity, Body->GetForwardVector());
	FHALChassisMotionSample ChassisSample;
	ChassisSample.Position = Position;
	ChassisSample.Velocity = Velocity;
	ChassisSample.Rotation = Body->GetComponentQuat();
	ChassisSample.bDrivingAllowed = bDrivingLeanAllowed;
	HALVehiclePresentation::UpdateChassis(Config->Chassis, ChassisSample, DeltaTime, ChassisState);
	Frame.LaunchPitchDegrees = HALVehiclePresentation::AdvanceLaunch(Config->LaunchRebound, DeltaTime, LaunchState);
	const auto Impact = UpdateImpactRebound(DeltaTime);
	Frame.ImpactPitchDegrees = float(Impact.Degrees.X);
	Frame.ImpactRollDegrees = float(Impact.Degrees.Y);
	Frame.ChassisRotation = HALVehiclePresentation::ComposeImpactRotation(Config->Chassis, ChassisState,
		Config->LaunchRebound, Frame.LaunchPitchDegrees, Impact, Frame.CombinedChassisPitchDegrees, Frame.CombinedChassisRollDegrees);
	Frame.ChassisPitchDegrees = ChassisState.PitchDegrees;
	Frame.ChassisRollDegrees = ChassisState.RollDegrees;
	Frame.bDrivingLeanActive = Config->Chassis.bEnabled && bDrivingLeanAllowed;
	const FTransform WheelToWorld = GetWheelSampleTransform();
	for (const auto& Wheel : Config->Wheels)
	{
		const int32 Slot = uint8(Wheel.Wheel);
		auto& Pose = Frame.Wheel(Wheel.Wheel);
		const float Steer = Wheel.bSteers ? Frame.SteeringDegrees : 0;
		Pose.SteeringRotation = HALVehiclePresentation::AxisRotation(Wheel.SteeringAxis, Steer * Wheel.SteeringSign);
		const FVector Point = Mesh ? WheelToWorld.TransformPosition(ReferenceWheelCenters[Slot]) : Position;
		const FVector PointVelocity = Velocity + FVector::CrossProduct(Angular, Point - CenterOfMass);
		const FVector RollingDirection = FQuat(Body->GetUpVector(), FMath::DegreesToRadians(Steer)).RotateVector(Body->GetForwardVector());
		float Speed = FVector::DotProduct(PointVelocity, RollingDirection);
		if (FMath::Abs(Speed) < Config->RollingDeadZoneCmPerSecond) { Speed = 0; }
		if (bHasSample) { SpinDegrees[Slot] = HALVehiclePresentation::AdvanceWheel(SpinDegrees[Slot], Speed, Wheel.RadiusCm, Wheel.SpinSign, DeltaTime); }
		Pose.SpinRotation = HALVehiclePresentation::AxisRotation(Wheel.SpinAxis, SpinDegrees[Slot]);
	}
	UpdateSuspension(DeltaTime);
	UpdateTireSkids(Velocity, bDrivingLeanAllowed);
	const bool bSupported=WheelSupports[0].bHit || WheelSupports[1].bHit || WheelSupports[2].bHit || WheelSupports[3].bHit;
	const float Speed=FMath::Clamp(float(Velocity.Size2D()/2100.),0.f,1.f);
	const uint8 Pedals=ReadTireSkidInputs();
	const bool bReverse=Frame.ForwardSpeedCmPerSecond < -60.f;
	const bool bThrottle=(Pedals & (bReverse ? 2 : 4))!=0;
	const auto* Health=GetOwner()->FindComponentByClass<UVehicleHealthComponent>();
	const bool bRunning=!Health || !Health->IsHealthReady() || Health->GetCurrentHP()>0.f;
	HALSound::Loop(GetOwner(),EHALMatchSound::EngineLoop,bRunning ? .34f+.54f*Speed+.12f*bThrottle : 0.f,(bReverse ? .66f : .73f)+.83f*Speed+.14f*bThrottle,false,Config);
	const float SideSpeed=FMath::Abs(FVector::DotProduct(Velocity,Body->GetRightVector()));
	const float Slip=FMath::Clamp((SideSpeed-100.f)/550.f,0.f,1.f);
	const float Brake=Frame.TireSkidReasons ? FMath::Max(.25f,Speed) : 0.f;
	HALSound::Loop(GetOwner(),EHALMatchSound::SkidLoop,bRunning && bSupported ? FMath::Max(Slip,Brake) : 0.f,.86f+.25f*Speed,false,Config);
	if (bHasSample && bSupported && !bHadWheelSupport && LastDownwardSpeed>170.f)
	{ HALSound::At(GetOwner(),EHALMatchSound::Landing,Position,FMath::Clamp(LastDownwardSpeed/850.f,.2f,1.f),Config); }
	bHadWheelSupport=bSupported;
	LastDownwardSpeed=bSupported ? 0.f : FMath::Max(LastDownwardSpeed,float(-Velocity.Z));
	bHasSample = true;
	Frame.bValid = true;
}
