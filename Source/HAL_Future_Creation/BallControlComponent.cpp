// Copyright Epic Games, Inc. All Rights Reserved.

#include "BallControlComponent.h"
#include "HALWaterCannon.h"
#include "HALTimedBombBall.h"
#include "HALSpecialBall.h"
#include "HALSkillTestDummy.h"
#include "HALBattleTopComponent.h"
#include "HALBullChargeComponent.h"
#include "HALGameFlowPermissions.h"
#include "GameFramework/Pawn.h"
#include "HALAbilitySystemComponent.h"
#include "VehicleRecoveryComponent.h"
#include "HALHookComponent.h"
#include "VehicleKnockbackSettings.h"
#include "VehicleConfigurationTypes.h"
#include "VehicleConfigurationApplication.h"
#include "UObject/UnrealType.h"

#include "BasicBallActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SphereComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"
#include "TimerManager.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarHALBallControlLog(TEXT("hal.BallControlLog"),0,
	TEXT("Authority ball release reason and control-point distance. 0=off, 1=on."));
static TAutoConsoleVariable<int32> CVarHALBallCaptureStart(TEXT("hal.BallCaptureStart"), 1,
	TEXT("Authority sends the ordinary ball's timed capture onset. Disable to compare the legacy presentation."));

UBallControlComponent::UBallControlComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UBallControlComponent::BeginPlay()
{
	Super::BeginPlay();

	if (!VehicleBody || !ControlPoint || !BallConstraint)
	{
		UE_LOG(LogTemp, Error, TEXT("%s is missing required vehicle components."), *GetNameSafe(this));
		return;
	}

	// An unconfigured physics mesh must not acquire balls from a stationary, invalid vehicle.
	if (!VehicleBody->IsSimulatingPhysics())
	{
		UE_LOG(LogTemp, Warning, TEXT("%s requires a simulating vehicle body; ball acquisition is disabled."), *GetNameSafe(this));
		return;
	}

	if (GetOwner()->HasAuthority())
	{
		GetWorld()->GetTimerManager().SetTimer(
			AcquisitionTimerHandle,
			this,
			&ThisClass::EvaluateBallControl,
			FMath::Max(0.01f, AcquisitionCheckInterval),
			true);
	}
}

void UBallControlComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AcquisitionTimerHandle);
	}

	if (GetOwner() && GetOwner()->HasAuthority())
	{
		PrepareForOwnerExit();
	}
	else
	{
		ReleaseConstraint();
		HeldBall = nullptr;
	}

	Super::EndPlay(EndPlayReason);
}

void UBallControlComponent::PrepareForOwnerExit()
{
	AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority()) { return; }
	ABasicBallActor* BallToRelease = HeldBall;
	ReleaseConstraint();
	HeldBall = nullptr;
	if (IsValid(BallToRelease))
	{
		BallToRelease->HandleVehicleExit(Owner);
	}
}

void UBallControlComponent::OnHeldBallDestroyed(const ABasicBallActor* Ball)
{
	if (GetOwner()->HasAuthority() && HeldBall == Ball)
	{
		ReleaseConstraint();
		HeldBall = nullptr;
	}
}

void UBallControlComponent::SetVehicleComponents(
	UPrimitiveComponent* InVehicleBody,
	USceneComponent* InControlPoint,
	UPhysicsConstraintComponent* InBallConstraint)
{
	VehicleBody = InVehicleBody;
	ControlPoint = InControlPoint;
	BallConstraint = InBallConstraint;
}

FVector UBallControlComponent::GetControlTargetLocation(const ABasicBallActor* Ball) const
{
	const FVector Mount = ControlPoint->GetComponentLocation();
	if (!VehicleBody || !Cast<AHALSpecialBall>(Ball)) { return Mount; }
	// The vehicle catalog's hold points clear the nose with a 2.5 m special ball.
	constexpr float AuthoredSpecialBallRadiusCm = 125.f;
	const float ExtraRadius = FMath::Max(0.f, Ball->GetConfiguredSphereRadius() - AuthoredSpecialBallRadiusCm);
	return Mount + VehicleBody->GetForwardVector() * ExtraRadius;
}

bool UBallControlComponent::GetControlTargetWorldTransform(FTransform& OutTransform, const ABasicBallActor* Ball) const
{
	if (!IsValid(ControlPoint)) { return false; }
	OutTransform = ControlPoint->GetComponentTransform();
	OutTransform.SetLocation(GetControlTargetLocation(Ball));
	return true;
}

bool UBallControlComponent::GetNormalShotVelocity(FVector& OutVelocity) const
{
	if (!VehicleBody || UHALBattleTopComponent::IsActiveOn(GetOwner()) || UHALBullChargeComponent::IsActiveOn(GetOwner())) { return false; }
	const FVector Forward = VehicleBody->GetForwardVector();
	// Scale driving and drift together. Leave vertical velocity and the launch angle intact.
	OutVelocity = VehicleBody->GetPhysicsLinearVelocity();
	OutVelocity.X *= PlanarVelocityInheritance;
	OutVelocity.Y *= PlanarVelocityInheritance;
	OutVelocity += Forward * LaunchSpeedIncrement;
	const FVector Heading = Forward.GetSafeNormal2D();
	if (!Heading.IsZero())
	{
		// Drift contributes speed. The horizontal chassis heading sets the shot bearing.
		const double HorizontalSpeed = OutVelocity.Size2D();
		OutVelocity.X = Heading.X * HorizontalSpeed;
		OutVelocity.Y = Heading.Y * HorizontalSpeed;
	}
	return true;
}

bool UBallControlComponent::LaunchHeldBall(FVector& OutRecoilDeltaVelocity, double ValidatedYawOffset)
{
	OutRecoilDeltaVelocity = FVector::ZeroVector;
	FVector Velocity;
	if (!GetNormalShotVelocity(Velocity) || !LaunchHeldBallWithVelocity(Velocity, ValidatedYawOffset)) { return false; }
	OutRecoilDeltaVelocity = CalculateRecoilDeltaVelocity().RotateAngleAxis(ValidatedYawOffset, FVector::UpVector);
	return true;
}

bool UBallControlComponent::LaunchBattleTopHeldBall(float LaunchSpeed)
{
	return UHALBattleTopComponent::IsActiveOn(GetOwner()) && LaunchSkillHeldBall(LaunchSpeed);
}

bool UBallControlComponent::LaunchSkillHeldBall(float LaunchSpeed)
{
	if (!VehicleBody || (!UHALBattleTopComponent::IsActiveOn(GetOwner()) && !UHALBullChargeComponent::IsActiveOn(GetOwner()))
		|| !FMath::IsFinite(LaunchSpeed) || LaunchSpeed <= 0.f) { return false; }
	return LaunchHeldBallWithVelocity(VehicleBody->GetForwardVector().GetSafeNormal() * LaunchSpeed);
}

bool UBallControlComponent::LaunchWaterJetHeldBall(AHALWaterCannon& Source, ABasicBallActor& Contact, const FVector& Velocity)
{
	return Source.GetOwner() == GetOwner() && HeldBall == &Contact && Source.AuthorizesBallContact(Contact)
		&& !Velocity.ContainsNaN() && !Velocity.IsNearlyZero() && LaunchHeldBallWithVelocity(Velocity);
}

bool UBallControlComponent::LaunchHeldBallWithVelocity(const FVector& InitialVelocity, double ValidatedYawOffset)
{
	if(UHALHookComponent::BlocksActionsOn(GetOwner())) { return false; }
	AActor* Owner = GetOwner();
	if (UHALAbilitySystemComponent::IsActorStunned(Owner)) { return false; }
	if (const auto* Recovery = Owner ? Owner->FindComponentByClass<UVehicleRecoveryComponent>() : nullptr;
		Recovery && Recovery->IsExecuting()) { return false; }
	if (!Owner
		|| !Owner->HasAuthority()
		|| !IsValid(HeldBall) || !HeldBall->AllowsNormalLaunch()
		|| !VehicleBody
		|| HeldBall->GetBallState() != EBasicBallState::Controlled
		|| HeldBall->GetControlledBy() != Owner)
	{
		return false;
	}

	ABasicBallActor* BallToLaunch = HeldBall;
	ReleaseConstraint();
	if (!BallToLaunch->LaunchFromControl(Owner, Owner, InitialVelocity, ValidatedYawOffset))
	{
		ConfigureConstraint(BallToLaunch);
		return false;
	}

	HeldBall = nullptr;

	return true;
}

FVector UBallControlComponent::CalculateRecoilDeltaVelocity() const
{
	if (!VehicleBody || !VehicleBody->IsSimulatingPhysics()) { return FVector::ZeroVector; }
	const FVector LaunchDirection = VehicleBody->GetForwardVector().GetSafeNormal();
	const float CurrentForwardSpeed = FVector::DotProduct(
		VehicleBody->GetPhysicsLinearVelocity(),
		LaunchDirection);
	const float MinimumRecoil = FMath::Max(0.0f, BaseRecoilDeltaSpeed);
	const float MaximumRecoil = FMath::Max(MinimumRecoil, MaxRecoilDeltaSpeed);
	const float SpeedScaledRecoil =
		FMath::Max(CurrentForwardSpeed, 0.0f) * FMath::Max(0.0f, MovingRecoilFraction);
	const float RecoilDeltaSpeed = FMath::Clamp(
		FMath::Max(MinimumRecoil, SpeedScaledRecoil),
		MinimumRecoil,
		MaximumRecoil);

	// Velocity change keeps recoil consistent if later vehicles use different masses.
	return -LaunchDirection * RecoilDeltaSpeed;
}

void UBallControlComponent::HandleVehicleCollision(const FVector& NormalImpulse, const FHitResult& Hit)
{
	if (Cast<AHALTimedBombBall>(HeldBall)) { return; }
	FHALCollisionImpactRules Rules;
	if (GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(Rules)
		&& Rules.Version == EHALImpactVersion::TieredV1) { return; }
	if (!GetOwner()->HasAuthority()
		|| !IsValid(HeldBall)
		|| NormalImpulse.SizeSquared() < FMath::Square(DropCollisionImpulseThreshold))
	{
		return;
	}

	FVector ReleaseDirection = NormalImpulse.GetSafeNormal();
	if (ReleaseDirection.IsNearlyZero())
	{
		ReleaseDirection = Hit.ImpactNormal.GetSafeNormal();
	}
	ReleaseHeldBall(ReleaseDirection, true,TEXT("LegacyImpact"));
}

bool UBallControlComponent::ReleaseFromImpact(const FVector& Direction)
{
	if (!GetOwner()->HasAuthority() || !IsValid(HeldBall)) { return false; }
	ReleaseHeldBall(Direction, true,TEXT("Impact"));
	return true;
}

void UBallControlComponent::ReleaseForRecovery()
{
	if (GetOwner()->HasAuthority()) { ReleaseHeldBall(FVector::ZeroVector,false,TEXT("Recovery")); }
}

void UBallControlComponent::ReleaseForStun()
{
	if (GetOwner()->HasAuthority()) { ReleaseHeldBall(FVector::ZeroVector, false,TEXT("Stun")); }
}

void UBallControlComponent::EvaluateBallControl()
{
	// The skill dummy cannot acquire or shoot, but it can be tagged with a contact bomb.
	if (const auto* Dummy = Cast<AHALSkillTestDummy>(GetOwner()); Dummy && Cast<AHALTimedBombBall>(HeldBall) && Dummy->CanReceiveSkillEffects()) { return; }
	if (!HALGameFlow::Permissions(GetWorld(),Cast<APawn>(GetOwner())).bBallControl)
	{ if (GetOwner()->HasAuthority()) { ReleaseHeldBall(FVector::ZeroVector,false,TEXT("PhaseControlDisabled")); } return; }
	if (UHALAbilitySystemComponent::IsActorStunned(GetOwner())) { return; }
	if (!GetOwner()->HasAuthority())
	{
		return;
	}
	if (const auto* Recovery = GetOwner()->FindComponentByClass<UVehicleRecoveryComponent>(); Recovery && Recovery->IsExecuting()) { return; }

	if (!IsValid(HeldBall) && bConstraintActive)
	{
		ReleaseConstraint();
	}

	if (IsValid(HeldBall))
	{
		const bool bControlStateValid =
			HeldBall->GetBallState() == EBasicBallState::Controlled
			&& HeldBall->GetControlledBy() == GetOwner();
		if (!bControlStateValid)
		{
			ReleaseConstraint();
			HeldBall = nullptr;
		}
		else if (FVector::DistSquared(HeldBall->GetActorLocation(), GetControlTargetLocation(HeldBall))
			> FMath::Square(MaxControlledDistance))
		{
			ReleaseHeldBall(FVector::ZeroVector, false,TEXT("DistanceExceeded"));
		}
	}

	ABasicBallActor* BestCandidate = nullptr;
	if (!IsValid(HeldBall) && !UHALBattleTopComponent::IsActiveOn(GetOwner()) && !UHALBullChargeComponent::IsActiveOn(GetOwner()))
	{
		BestCandidate = FindBestCandidate();
		if (BestCandidate)
		{
			AcquireBall(BestCandidate);
		}
	}

	if (bDrawAcquisitionDebug)
	{
		DrawAcquisitionDebug(BestCandidate);
	}
}

ABasicBallActor* UBallControlComponent::FindBestCandidate() const
{
	UWorld* World = GetWorld();
	if (!World || !VehicleBody || !ControlPoint)
	{
		return nullptr;
	}

	TArray<FOverlapResult> Overlaps;
	FCollisionObjectQueryParams ObjectQuery;
	ObjectQuery.AddObjectTypesToQuery(ECC_PhysicsBody);
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(BallAcquisitionOverlap), false, GetOwner());

	World->OverlapMultiByObjectType(
		Overlaps,
		VehicleBody->GetComponentLocation(),
		FQuat::Identity,
		ObjectQuery,
		FCollisionShape::MakeSphere(AcquisitionRadius),
		QueryParams);

	const FVector VehicleLocation = VehicleBody->GetComponentLocation();
	const FVector VehicleForward = VehicleBody->GetForwardVector().GetSafeNormal();
	const FVector ControlLocation = ControlPoint->GetComponentLocation();

	ABasicBallActor* BestCandidate = nullptr;
	float BestDistanceSquared = TNumericLimits<float>::Max();
	float BestAlignment = -1.0f;

	for (const FOverlapResult& Overlap : Overlaps)
	{
		ABasicBallActor* Candidate = Cast<ABasicBallActor>(Overlap.GetActor());
		if (!Candidate || !Candidate->CanBeControlledBy(GetOwner()))
		{
			continue;
		}

		const FVector ToCandidate = Candidate->GetActorLocation() - VehicleLocation;
		const FVector CandidateDirection = ToCandidate.GetSafeNormal();
		const float Alignment = FVector::DotProduct(VehicleForward, CandidateDirection);
		if (Alignment < 0.0f || !HasLineOfSightTo(Candidate))
		{
			continue;
		}

		const float DistanceSquared = FVector::DistSquared(Candidate->GetActorLocation(), ControlLocation);
		const bool bIsCloser = DistanceSquared < BestDistanceSquared - 1.0f;
		const bool bSameDistanceBetterAngle =
			FMath::IsNearlyEqual(DistanceSquared, BestDistanceSquared, 1.0f)
			&& Alignment > BestAlignment + KINDA_SMALL_NUMBER;
		const bool bSameScoreStableName =
			FMath::IsNearlyEqual(DistanceSquared, BestDistanceSquared, 1.0f)
			&& FMath::IsNearlyEqual(Alignment, BestAlignment)
			&& (!BestCandidate || Candidate->GetPathName() < BestCandidate->GetPathName());

		if (bIsCloser || bSameDistanceBetterAngle || bSameScoreStableName)
		{
			BestCandidate = Candidate;
			BestDistanceSquared = DistanceSquared;
			BestAlignment = Alignment;
		}
	}

	return BestCandidate;
}

bool UBallControlComponent::HasLineOfSightTo(const ABasicBallActor* Candidate) const
{
	if (!Candidate || !ControlPoint)
	{
		return false;
	}

	FHitResult Hit;
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(BallAcquisitionLineOfSight), false, GetOwner());
	const bool bHit = GetWorld()->LineTraceSingleByChannel(
		Hit,
		ControlPoint->GetComponentLocation(),
		Candidate->GetActorLocation(),
		LineOfSightTraceChannel,
		QueryParams);

	return !bHit || Hit.GetActor() == Candidate;
}

bool UBallControlComponent::AcquireBall(ABasicBallActor* Candidate)
{
	if (const auto* Recovery = GetOwner()->FindComponentByClass<UVehicleRecoveryComponent>(); Recovery && Recovery->IsExecuting()) { return false; }
	if (!IsValid(Candidate)) { return false; }
	FHALBallCaptureStart Start;
	if (CVarHALBallCaptureStart.GetValueOnGameThread() && GetOwner()->HasAuthority() && !Candidate->IsA<AHALSpecialBall>())
	{
		Start.ServerSeconds = GetWorld()->GetTimeSeconds();
		Start.Position = Candidate->GetPhysicsRoot()->GetComponentLocation();
		Start.Velocity = Candidate->GetPhysicsRoot()->GetPhysicsLinearVelocity();
	}
	if (!Candidate->BeginControl(GetOwner(), Start))
	{
		return false;
	}

	HeldBall = Candidate;
	ConfigureConstraint(Candidate);
	if (!bConstraintActive)
	{
		Candidate->ReleaseFromControl(GetOwner(), DropReacquireLockDuration);
		HeldBall = nullptr;
		return false;
	}
	Candidate->SendConfirmedCapture();
	return true;
}

bool UBallControlComponent::MountContactBomb(AHALTimedBombBall& Bomb, UBallControlComponent* Previous)
{
	if (!GetOwner()->HasAuthority() || !VehicleBody || !VehicleBody->IsSimulatingPhysics() || !ControlPoint || !BallConstraint
		|| HeldBall == &Bomb || (Previous && Previous->HeldBall != &Bomb)) { return false; }
	ABasicBallActor* Displaced = HeldBall;
	ReleaseConstraint();
	ConfigureConstraint(&Bomb);
	if (!bConstraintActive)
	{
		if (IsValid(Displaced)) { ConfigureConstraint(Displaced); }
		return false;
	}
	if (Previous) { Previous->ReleaseConstraint(); Previous->HeldBall = nullptr; }
	if (IsValid(Displaced) && Displaced->ReleaseFromControl(GetOwner(), DropReacquireLockDuration))
	{
		Displaced->AddReleaseImpulse(VehicleBody->GetRightVector() * DropBallImpulse + FVector::UpVector * DropBallUpwardImpulse);
	}
	HeldBall = &Bomb;
	return true;
}

void UBallControlComponent::SetSideShiftCarry(bool bEnabled)
{
	if (!GetOwner()->HasAuthority() || bSideShiftCarry == bEnabled) { return; }
	bSideShiftCarry = bEnabled;
	if (bConstraintActive && BallConstraint)
	{
		const auto Motion = bEnabled ? ELinearConstraintMotion::LCM_Locked : ELinearConstraintMotion::LCM_Free;
		BallConstraint->SetLinearXLimit(Motion, 0.f);
		BallConstraint->SetLinearYLimit(Motion, 0.f);
	}
}

void UBallControlComponent::ConfigureConstraint(ABasicBallActor* Ball)
{
	if (!BallConstraint || !VehicleBody || !ControlPoint || !Ball || !Ball->GetPhysicsRoot())
	{
		bConstraintActive = false;
		return;
	}

	const FVector HoldLocation = GetControlTargetLocation(Ball);
	BallConstraint->SetWorldLocation(HoldLocation);
	BallConstraint->SetWorldRotation(VehicleBody->GetComponentRotation());
	const auto PlanarMotion = bSideShiftCarry ? ELinearConstraintMotion::LCM_Locked : ELinearConstraintMotion::LCM_Free;
	BallConstraint->SetLinearXLimit(PlanarMotion, 0.0f);
	BallConstraint->SetLinearYLimit(PlanarMotion, 0.0f);
	BallConstraint->SetLinearZLimit(ELinearConstraintMotion::LCM_Free, 0.0f);
	BallConstraint->SetAngularSwing1Limit(EAngularConstraintMotion::ACM_Free, 0.0f);
	BallConstraint->SetAngularSwing2Limit(EAngularConstraintMotion::ACM_Free, 0.0f);
	BallConstraint->SetAngularTwistLimit(EAngularConstraintMotion::ACM_Free, 0.0f);
	BallConstraint->SetDisableCollision(true);
	// UE's joint Frame2 is the parent. The vehicle must be Frame2 so the ball
	// cannot feed unrecorded constraint impulses into its resimulating body.
	BallConstraint->ConstraintInstance.SetParentDominates(true);
	BallConstraint->SetLinearPositionDrive(true, true, true);
	BallConstraint->SetLinearVelocityDrive(true, true, true);
	BallConstraint->SetLinearDriveAccelerationMode(true);
	BallConstraint->SetLinearDriveParams(
		ControlPositionStrength,
		ControlVelocityStrength,
		ControlMaxForce);
	BallConstraint->SetLinearPositionTarget(FVector::ZeroVector);
	BallConstraint->SetLinearVelocityTarget(FVector::ZeroVector);
	BallConstraint->SetConstrainedComponents(
		Ball->GetPhysicsRoot(),
		NAME_None,
		VehicleBody,
		NAME_None);

	const FVector VehicleLocalControlPoint =
		VehicleBody->GetComponentTransform().InverseTransformPosition(HoldLocation);
	BallConstraint->SetConstraintReferencePosition(EConstraintFrame::Frame1, FVector::ZeroVector);
	BallConstraint->SetConstraintReferencePosition(EConstraintFrame::Frame2, VehicleLocalControlPoint);
	UPrimitiveComponent* ChildComponent = nullptr;
	UPrimitiveComponent* ParentComponent = nullptr;
	FName ChildBone;
	FName ParentBone;
	BallConstraint->GetConstrainedComponents(ChildComponent, ChildBone, ParentComponent, ParentBone);
	if (!ensureMsgf(ChildComponent == Ball->GetPhysicsRoot() && ParentComponent == VehicleBody
		&& BallConstraint->ConstraintInstance.IsValidConstraintInstance(),
		TEXT("%s: controlled ball joint must have ball as child and vehicle as parent."), *GetNameSafe(this)))
	{
		BallConstraint->BreakConstraint();
		bConstraintActive = false;
		return;
	}
	Ball->GetPhysicsRoot()->WakeAllRigidBodies();
	bConstraintActive = true;
}

void UBallControlComponent::ReleaseConstraint()
{
	if (!BallConstraint || !bConstraintActive)
	{
		return;
	}

	BallConstraint->SetDisableCollision(false);
	BallConstraint->BreakConstraint();
	bConstraintActive = false;
}

void UBallControlComponent::ReleaseHeldBall(
	const FVector& ReleaseDirection,
	const bool bApplyReleaseImpulse, FName Reason)
{
	ABasicBallActor* BallToRelease = HeldBall;
	if (!IsValid(BallToRelease))
	{
		ReleaseConstraint();
		HeldBall = nullptr;
		return;
	}

	if (CVarHALBallControlLog.GetValueOnGameThread()>0)
	{ UE_LOG(LogTemp,Log,TEXT("HAL BallRelease Vehicle=%s Ball=%s Reason=%s Distance=%.3f Limit=%.3f AddImpulse=%d"),
		*GetNameSafe(GetOwner()),*GetNameSafe(BallToRelease),*Reason.ToString(),
		ControlPoint?FVector::Distance(BallToRelease->GetActorLocation(),GetControlTargetLocation(BallToRelease)):0,
		MaxControlledDistance,bApplyReleaseImpulse); }
	ReleaseConstraint();
	if (BallToRelease->ReleaseFromControl(GetOwner(), DropReacquireLockDuration)
		&& bApplyReleaseImpulse)
	{
		const FVector HorizontalDirection =
			FVector::VectorPlaneProject(ReleaseDirection, FVector::UpVector).GetSafeNormal();
		BallToRelease->AddReleaseImpulse(
			(HorizontalDirection * DropBallImpulse) + (FVector::UpVector * DropBallUpwardImpulse));
	}
	HeldBall = nullptr;
}

void UBallControlComponent::DrawAcquisitionDebug(const ABasicBallActor* BestCandidate) const
{
	UWorld* World = GetWorld();
	if (!World || !VehicleBody)
	{
		return;
	}

	const FVector Origin = VehicleBody->GetComponentLocation();
	const FVector ForwardEnd = Origin + (VehicleBody->GetForwardVector() * AcquisitionRadius);
	DrawDebugSphere(World, Origin, AcquisitionRadius, 32, FColor::Cyan, false, AcquisitionCheckInterval, 0, 1.0f);
	DrawDebugLine(World, Origin, ForwardEnd, FColor::Blue, false, AcquisitionCheckInterval, 0, 3.0f);

	if (BestCandidate)
	{
		DrawDebugLine(
			World,
			Origin,
			BestCandidate->GetActorLocation(),
			FColor::Green,
			false,
			AcquisitionCheckInterval,
			0,
			4.0f);
	}
}

bool UBallControlComponent::ApplyConfiguration(const FBallControlConfig& Config, float MaxForwardSpeed)
{
	FString Error;
	if (HasBegunPlay() || !Config.Validate(Error, MaxForwardSpeed)) { return false; }
	AcquisitionRadius = Config.Acquisition.AcquisitionRadius;
	AcquisitionCheckInterval = Config.Acquisition.AcquisitionCheckInterval;
	LineOfSightTraceChannel = Config.Acquisition.LineOfSightTraceChannel;
	MaxControlledDistance = Config.Control.MaxControlledDistance;
	ControlPositionStrength = Config.Control.ControlPositionStrength;
	ControlVelocityStrength = Config.Control.ControlVelocityStrength;
	ControlMaxForce = Config.Control.ControlMaxForce;
	LaunchSpeedIncrement = Config.Launch.LaunchSpeedIncrement;
	PlanarVelocityInheritance = Config.Launch.LaunchSpeedAtMaxForwardSpeed > 0.f
		? (double(Config.Launch.LaunchSpeedAtMaxForwardSpeed) - LaunchSpeedIncrement) / MaxForwardSpeed
		: 1.0;
	BaseRecoilDeltaSpeed = Config.Launch.BaseRecoilDeltaSpeed;
	MovingRecoilFraction = Config.Launch.MovingRecoilFraction;
	MaxRecoilDeltaSpeed = Config.Launch.MaxRecoilDeltaSpeed;
	DropCollisionImpulseThreshold = Config.ForcedRelease.DropCollisionImpulseThreshold;
	DropReacquireLockDuration = Config.ForcedRelease.DropReacquireLockDuration;
	DropBallImpulse = Config.ForcedRelease.DropBallImpulse;
	DropBallUpwardImpulse = Config.ForcedRelease.DropBallUpwardImpulse;
	bDrawAcquisitionDebug = Config.Debug.bDrawAcquisitionDebug;
	return true;
}

#if WITH_EDITOR
bool UBallControlComponent::CanEditChange(const FProperty* Property) const
{
	if (Property && Property->GetOwnerClass() == StaticClass() && VehicleConfiguration::UsesDefinition(GetOwner())) { return false; }
	return Super::CanEditChange(Property);
}
#endif
