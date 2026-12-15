#pragma once

#include "CoreMinimal.h"
#include "HALImpactTypes.h"
#include "VehicleRecoveryTypes.generated.h"

/** Shared, frozen once per world. Angles are degrees; lengths cm; all times game seconds. */
USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FVehicleRecoveryConfig
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, Category = "Pose") bool bEnabled = true;
	UPROPERTY(EditDefaultsOnly, Category = "Pose", meta = (ClampMin = "0", ClampMax = "80", Units = "deg")) float MaximumGroundSlope = 45;
	UPROPERTY(EditDefaultsOnly, Category = "Pose", meta = (ClampMin = "1", ClampMax = "85", Units = "deg")) float DriveEnterTilt = 50;
	UPROPERTY(EditDefaultsOnly, Category = "Pose", meta = (ClampMin = "1", ClampMax = "89", Units = "deg")) float DriveExitTilt = 65;
	UPROPERTY(EditDefaultsOnly, Category = "Pose", meta = (ClampMin = "0", ClampMax = "1", Units = "s")) float DriveStableSeconds = .1f;
	/** Additional distance below the projected physical proxy bounds. */
	UPROPERTY(EditDefaultsOnly, Category = "Pose", meta = (ClampMin = "0", ClampMax = "100", Units = "cm")) float SupportDistance = 30;
	/** Tilt relative to the support surface. Independent of the ordinary driving hysteresis. */
	UPROPERTY(EditDefaultsOnly, Category = "Eligibility", meta = (ClampMin = "1", ClampMax = "180", Units = "deg")) float MinimumRecoveryTilt = 55;
	/** Supported time before execution. Button presses already count during this window. */
	UPROPERTY(EditDefaultsOnly, Category = "Eligibility", meta = (ClampMin = "0", ClampMax = "10", Units = "s")) float FlippedSeconds = .08f;
	/** Maximum horizontal speed for starting the physical flip. */
	UPROPERTY(EditDefaultsOnly, Category = "Eligibility", meta = (ClampMin = "1", ClampMax = "1000", Units = "cm/s")) float MaximumLinearSpeed = 600;
	/** Tumble about the support plane. Rotation around its normal does not impede the flip. */
	UPROPERTY(EditDefaultsOnly, Category = "Eligibility", meta = (ClampMin = "1", ClampMax = "360", Units = "deg/s")) float MaximumAngularSpeed = 180;
	/** Maximum gap below the projected proxy when starting. The wider drive probe never grants a flip by itself. */
	UPROPERTY(EditDefaultsOnly, Category = "Eligibility", meta = (ClampMin = "0", ClampMax = "30", Units = "cm")) float MaximumSupportGap = 5;
	/** Limit approach or separation speed along the support normal during the stable window. */
	UPROPERTY(EditDefaultsOnly, Category = "Eligibility", meta = (ClampMin = "1", ClampMax = "500", Units = "cm/s")) float MaximumSupportNormalSpeed = 70;
	/** A short bounce or speed spike preserves existing credit, but cannot earn presses or start a flip. */
	UPROPERTY(EditDefaultsOnly, Category = "Eligibility", meta = (ClampMin = "0", ClampMax = ".5", Units = "s")) float SupportGraceSeconds = .35f;
	/** Look ahead this far on descent for a walkable landing. Only opens the tap prompt. */
	UPROPERTY(EditDefaultsOnly, Category = "Recovery Input", meta = (ClampMin = "0", ClampMax = "1", Units = "s")) float InputLeadSeconds = .4f;
	/** Horizontal speed cap for accepting taps. Must be at least Maximum Linear Speed. */
	UPROPERTY(EditDefaultsOnly, Category = "Recovery Input", meta = (ClampMin = "1", ClampMax = "5000", Units = "cm/s")) float MaximumInputLinearSpeed = 1200;
	/** Total angular speed cap for accepting taps, including spin. */
	UPROPERTY(EditDefaultsOnly, Category = "Recovery Input", meta = (ClampMin = "1", ClampMax = "1080", Units = "deg/s")) float MaximumInputAngularSpeed = 360;
	/** Keep a full ring ready for automatic execution before it starts draining. */
	UPROPERTY(EditDefaultsOnly, Category = "Recovery Input", meta = (ClampMin = "0", ClampMax = "5", Units = "s")) float FullBufferSeconds = 1.f;
	UPROPERTY(EditDefaultsOnly, Category = "Recovery Input", meta = (ClampMin = "1", ClampMax = "16")) int32 RequiredPresses = 6;
	/** Idle time after a press before the ring starts draining. */
	UPROPERTY(EditDefaultsOnly, Category = "Recovery Input", meta = (ClampMin = "0", ClampMax = "5", Units = "s")) float PressDecayDelay = .5f;
	/** Time to drain one full segment once the idle delay has elapsed. */
	UPROPERTY(EditDefaultsOnly, Category = "Recovery Input", meta = (ClampMin = ".1", ClampMax = "5", Units = "s")) float SecondsPerLostPress = .5f;
	UPROPERTY(EditDefaultsOnly, Category = "Execution", meta = (ClampMin = ".1", ClampMax = "5", Units = "s")) float MaximumExecutionSeconds = 2;
	UPROPERTY(EditDefaultsOnly, Category = "Execution", meta = (ClampMin = "0", ClampMax = "30", Units = "s")) float CooldownSeconds = 3;
	UPROPERTY(EditDefaultsOnly, Category = "Execution") EHALImpactTier MinimumInterruptTier = EHALImpactTier::Medium;
	UPROPERTY(EditDefaultsOnly, Category = "Execution", meta = (ClampMin = "1", ClampMax = "40", Units = "deg")) float SuccessTilt = 15;
	UPROPERTY(EditDefaultsOnly, Category = "Execution", meta = (ClampMin = "1", ClampMax = "360", Units = "deg/s")) float SuccessAngularSpeed = 60;
	/** PD gains; torque is mass-independent angular acceleration, never a rotation teleport. */
	UPROPERTY(EditDefaultsOnly, Category = "Response", meta = (ClampMin = "1", ClampMax = "100")) float AngularPositionGain = 80;
	UPROPERTY(EditDefaultsOnly, Category = "Response", meta = (ClampMin = "0", ClampMax = "30")) float AngularDampingGain = 8;
	/** Maximum torque acceleration, radians/second squared. */
	UPROPERTY(EditDefaultsOnly, Category = "Response", meta = (ClampMin = "1", ClampMax = "100")) float MaximumAngularAcceleration = 100;
	UPROPERTY(EditDefaultsOnly, Category = "Response", meta = (ClampMin = ".1", ClampMax = "10", Units = "rad/s")) float MaximumRecoveryAngularSpeed = 8;
	/** During a flip, brake only the lift off the supporting face. Zero allows the full contact-induced hop. */
	UPROPERTY(EditDefaultsOnly, Category = "Response", meta = (ClampMin = "0", ClampMax = "8000", Units = "cm/s^2")) float LiftBrakingAcceleration = 1000;
	bool Validate(FString& Error) const;
	FString SignatureKey() const;
	bool GroundIsValid(bool bNear, const FVector& Normal) const;
	bool CanDrive(bool bPreviouslyAllowed, const FVector& Up, const FVector& Normal) const;
	bool IsEligible(bool bNear, const FVector& Up, const FVector& Normal, float Speed, float AngularRadians) const;
	FName EligibilityBlockReason(bool bNear, const FVector& Up, const FVector& Normal, float Speed, float AngularRadians) const;
};

/** Only physics memory is replayed. Permission timers, GAS and ball side effects stay on authority GT. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FVehicleRecoveryPhysicsState
{
	GENERATED_BODY()
	UPROPERTY() uint32 Sequence = 0;
	UPROPERTY() bool bActive = false;
	UPROPERTY() FVector TargetUp = FVector::UpVector;
	UPROPERTY() FVector FallbackAxis = FVector::ForwardVector;
	UPROPERTY() float ElapsedSeconds = 0;
	bool IsValid() const;
	bool Equals(const FVehicleRecoveryPhysicsState& Other) const;
	void Serialize(FArchive& Ar);
};

/** Thread-safe observation, not writable gameplay authority. */
struct FVehicleStabilityObservation
{
	int32 PhysicsFrame = INDEX_NONE;
	bool bValid = false, bNearGround = false, bDrivingAllowed = false, bRecoveryHeld = false;
	bool bGrounded = false;
	FVector Up = FVector::UpVector, Forward = FVector::ForwardVector, GroundNormal = FVector::UpVector;
	FVector Velocity = FVector::ZeroVector, AngularVelocity = FVector::ZeroVector, ProxyBottom = FVector::ZeroVector;
	float SupportGap = 0;
	float Speed = 0, AngularSpeed = 0, PoseStableSeconds = 0;
	FVehicleRecoveryPhysicsState Recovery;
};

UENUM(BlueprintType)
enum class EVehicleRecoveryPhase : uint8 { Idle, Eligible, Holding, Executing, Cooldown };

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FVehicleRecoveryStatus
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) EVehicleRecoveryPhase Phase = EVehicleRecoveryPhase::Idle;
	UPROPERTY(BlueprintReadOnly) bool bDrivingAllowed = false;
	UPROPERTY(BlueprintReadOnly) bool bNearGround = false;
	/** Normalized tap progress; retains the existing Blueprint pin. */
	UPROPERTY(BlueprintReadOnly) float HoldProgress = 0;
	UPROPERTY() uint32 AcknowledgedPress = 0;
	UPROPERTY(BlueprintReadOnly) float CooldownRemaining = 0;
	UPROPERTY(BlueprintReadOnly) int64 Sequence = 0;
	UPROPERTY(BlueprintReadOnly) FName LastOutcome;
	/** Authority permission feedback; None while executing or ready to accumulate hold. */
	UPROPERTY(BlueprintReadOnly) FName BlockReason;
};

/** Only Supported contributes to the execution dwell. Grace freezes existing input briefly. */
enum class EVehicleRecoveryWindow : uint8 { Blocked, Grace, Buffer, Supported };

struct FVehicleRecoveryGate
{
	EVehicleRecoveryWindow Window;
	FName Reason;
	bool CanPress() const { return Window == EVehicleRecoveryWindow::Buffer || Window == EVehicleRecoveryWindow::Supported; }
};

/** Pure authority permission clock; never read/replayed by the physics thread. */
struct HAL_FUTURE_CREATION_API FVehicleRecoveryClock
{
	float Flipped = 0, Presses = 0, Cooldown = 0;
	bool bAttemptActive = false;
	bool Advance(const FVehicleRecoveryConfig& Config, EVehicleRecoveryWindow Window, bool bPressed, float DeltaTime);
	void ResetAttempt();
	void Finish(const FVehicleRecoveryConfig& Config) { ResetAttempt(); Cooldown = Config.CooldownSeconds; }
private:
	bool bWasSupported = false;
	float IdleSeconds = 0, UnsupportedSeconds = 0;
};

namespace HALVehicleRecovery
{
	HAL_FUTURE_CREATION_API FVehicleRecoveryGate EvaluateWindow(const FVehicleRecoveryConfig& Config,
		const FVehicleStabilityObservation& Sample, const FVector& PredictedNormal = FVector::ZeroVector);
	HAL_FUTURE_CREATION_API FVector AngularAcceleration(const FVehicleRecoveryConfig& Config,
		const FVehicleRecoveryPhysicsState& State, const FVector& Up, const FVector& AngularVelocity, float DeltaTime);
}
