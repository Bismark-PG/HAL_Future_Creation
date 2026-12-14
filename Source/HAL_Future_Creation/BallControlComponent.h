// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "BallControlComponent.generated.h"

struct FBallControlConfig;

class ABasicBallActor;
class UPhysicsConstraintComponent;
class UPrimitiveComponent;
class USceneComponent;

/** Vehicle-side ball acquisition, control, launch, and forced-release logic. */
UCLASS(ClassGroup = (Vehicle), meta = (BlueprintSpawnableComponent))
class HAL_FUTURE_CREATION_API UBallControlComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBallControlComponent();

	/** Initialization only; never resets gameplay state after BeginPlay. */
	bool ApplyConfiguration(const FBallControlConfig& Config, float MaxForwardSpeed);

#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* Property) const override;
#endif

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	void SetVehicleComponents(
		UPrimitiveComponent* InVehicleBody,
		USceneComponent* InControlPoint,
		UPhysicsConstraintComponent* InBallConstraint);

	bool LaunchHeldBall(FVector& OutRecoilDeltaVelocity, double ValidatedYawOffset = 0.);
	bool GetNormalShotVelocity(FVector& OutVelocity) const;
	bool LaunchBattleTopHeldBall(float LaunchSpeed);
	bool LaunchSkillHeldBall(float LaunchSpeed);
	bool LaunchWaterJetHeldBall(class AHALWaterCannon& Source, ABasicBallActor& Contact, const FVector& Velocity);
	/** The fast lateral maneuver carries the existing joint with the car; shots and combat still release it normally. */
	void SetSideShiftCarry(bool bEnabled);
	/** The same tuned recoil calculation is used by the server and owning client's prediction. */
	FVector CalculateRecoilDeltaVelocity() const;
	/** Explicit server cleanup before the owning Pawn is unpossessed/destroyed. */
	void PrepareForOwnerExit();
	/** Forget this exact destroyed ball even when the holder's acquisition timer is gated by Stun. */
	void OnHeldBallDestroyed(const ABasicBallActor* Ball);
	void HandleVehicleCollision(const FVector& NormalImpulse, const FHitResult& Hit);
	/** Authority-only tier outcome; raw impulse never bypasses resistance in TieredV1. */
	bool ReleaseFromImpact(const FVector& Direction);
	/** Authority execution start: Free + existing reacquire lock, no release impulse or attack payload. */
	void ReleaseForRecovery();
	/** Authority state transition: drop without attack, recoil or additional impulse. */
	void ReleaseForStun();

	UFUNCTION(BlueprintPure, Category = "Ball Control|State")
	ABasicBallActor* GetHeldBall() const { return HeldBall; }

	/** Includes the given ball's nose clearance. Omitting the ball returns the authored mount. */
	bool GetControlTargetWorldTransform(FTransform& OutTransform, const ABasicBallActor* Ball = nullptr) const;

protected:
	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Acquisition", meta = (ClampMin = "0.0", Units = "cm"))
	float AcquisitionRadius = 350.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Acquisition", meta = (ClampMin = "0.01", Units = "s"))
	float AcquisitionCheckInterval = 0.05f;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Acquisition")
	TEnumAsByte<ECollisionChannel> LineOfSightTraceChannel = ECC_Visibility;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Control", meta = (ClampMin = "0.0", Units = "cm"))
	float MaxControlledDistance = 300.0f;

	/** Constraint drive position strength. */
	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Control", meta = (ClampMin = "0.0"))
	float ControlPositionStrength = 35.0f;

	/** Constraint drive velocity damping. */
	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Control", meta = (ClampMin = "0.0"))
	float ControlVelocityStrength = 8.0f;

	/** Maximum force available to the soft control constraint. */
	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Control", meta = (ClampMin = "0.0"))
	float ControlMaxForce = 40000.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Launch", meta = (ClampMin = "0.0", Units = "cm/s"))
	float LaunchSpeedIncrement = 2200.0f;

	/** Derived once from the definition's unmodified drive speed. Legacy Pawns inherit full velocity. */
	double PlanarVelocityInheritance = 1.0;

	/** Minimum backward velocity change applied to the vehicle when launching. */
	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Launch", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "1000.0", Units = "cm/s"))
	float BaseRecoilDeltaSpeed = 180.0f;

	/** At speed, recoil is at least this fraction of the current forward speed. */
	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Launch", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "0.5"))
	float MovingRecoilFraction = 0.15f;

	/** Caps speed-scaled recoil so launching never behaves like an abrupt wall impact. */
	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Launch", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "1500.0", Units = "cm/s"))
	float MaxRecoilDeltaSpeed = 420.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Forced Release", meta = (ClampMin = "0.0"))
	float DropCollisionImpulseThreshold = 100000.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Forced Release", meta = (ClampMin = "0.0", Units = "s"))
	float DropReacquireLockDuration = 0.75f;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Forced Release", meta = (ClampMin = "0.0"))
	float DropBallImpulse = 18000.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Forced Release", meta = (ClampMin = "0.0"))
	float DropBallUpwardImpulse = 6000.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Ball Control|Debug")
	bool bDrawAcquisitionDebug = false;

private:
	friend class AHALTimedBombBall;
	bool MountContactBomb(class AHALTimedBombBall& Bomb, UBallControlComponent* Previous);
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALBullChargeTestAccess;
	friend struct FHALSideShiftTestAccess;
#endif
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALVehicleLifecycleTestAccess;
#endif
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALStunTestAccess;
	friend struct FHALHookTestAccess;
	friend class FHALImpactBallPipelineTest;
	friend class FConfigurationPlayerBallTest;
	friend struct FHALRecoveryTestAccess;
	friend struct FHALBattleTopTestAccess;
	friend struct FHALBallRelativeNetworkAccess;
	friend struct FHALCaptureOnsetFixture;
	friend class FHALMatchBallLifecycleTest;
#endif
	void EvaluateBallControl();
	ABasicBallActor* FindBestCandidate() const;
	bool HasLineOfSightTo(const ABasicBallActor* Candidate) const;
	bool AcquireBall(ABasicBallActor* Candidate);
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALWaterCannonTestAccess;
#endif
	void ConfigureConstraint(ABasicBallActor* Ball);
	FVector GetControlTargetLocation(const ABasicBallActor* Ball) const;
	void ReleaseConstraint();
	void ReleaseHeldBall(const FVector& ReleaseDirection, bool bApplyReleaseImpulse, FName Reason = NAME_None);
	bool LaunchHeldBallWithVelocity(const FVector& InitialVelocity, double ValidatedYawOffset = 0.);
	void DrawAcquisitionDebug(const ABasicBallActor* BestCandidate) const;

	UPROPERTY(Transient)
	TObjectPtr<UPrimitiveComponent> VehicleBody;

	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> ControlPoint;

	UPROPERTY(Transient)
	TObjectPtr<UPhysicsConstraintComponent> BallConstraint;

	UPROPERTY(VisibleInstanceOnly, Category = "Ball Control|State")
	TObjectPtr<ABasicBallActor> HeldBall;

	bool bConstraintActive = false;
	bool bSideShiftCarry = false;
	FTimerHandle AcquisitionTimerHandle;
};
