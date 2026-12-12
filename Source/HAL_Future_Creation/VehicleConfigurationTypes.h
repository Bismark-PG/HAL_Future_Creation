#pragma once
#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "HALCombatTypes.h"
#include "VehicleConfigurationTypes.generated.h"

/** Explicit migration source; Legacy preserves serialized MVP-A tuning. */
UENUM(BlueprintType)
enum class EVehicleConfigurationSource : uint8 { Legacy, Definition };

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FArcadeDriveConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Drive", meta = (ClampMin = "0.0", Units = "cm/s^2"))
	float ForwardAcceleration = 1800.0f;

	UPROPERTY(EditAnywhere, Category = "Drive", meta = (ClampMin = "0.0", Units = "cm/s^2"))
	float ReverseAcceleration = 1200.0f;

	UPROPERTY(EditAnywhere, Category = "Drive", meta = (ClampMin = "0.0", Units = "cm/s^2"))
	float BrakeDeceleration = 2800.0f;

	UPROPERTY(EditAnywhere, Category = "Drive", meta = (ClampMin = "0.0", Units = "cm/s"))
	float MaxForwardSpeed = 2400.0f;

	UPROPERTY(EditAnywhere, Category = "Drive", meta = (ClampMin = "0.0", Units = "cm/s"))
	float MaxReverseSpeed = 900.0f;

	UPROPERTY(EditAnywhere, Category = "Drive", meta = (ClampMin = "0.0", Units = "cm/s"))
	float ReverseEngageSpeed = 80.0f;

	UPROPERTY(EditAnywhere, Category = "Drive", meta = (ClampMin = "0.0"))
	float CoastingDragRate = 0.35f;

	UPROPERTY(EditAnywhere, Category = "Drive", meta = (ClampMin = "0.0"))
	float OverspeedCorrectionRate = 3.0f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FArcadeGripConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Grip", meta = (ClampMin = "0.0"))
	float LateralGripRate = 8.0f;

	UPROPERTY(EditAnywhere, Category = "Grip", meta = (ClampMin = "0.0"))
	float HandbrakeGripRate = 1.8f;

	UPROPERTY(EditAnywhere, Category = "Grip", meta = (ClampMin = "0.0", Units = "cm/s^2"))
	float MaxLateralGripAcceleration = 4500.0f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FArcadeSteeringConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "0.0"))
	float SteeringAngularAcceleration = 4.5f;

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "1.0", Units = "cm/s"))
	float FullSteeringSpeed = 800.0f;

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "0.0", Units = "cm/s"))
	float HighSpeedSteeringStart = 1600.0f;

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HighSpeedSteeringScale = 0.45f;

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "0.0"))
	float HandbrakeSteeringMultiplier = 1.45f;

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HandbrakeMinimumSteeringAuthority = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "0.0", UIMax = "500.0", Units = "cm/s"))
	float HandbrakeReverseSteeringSpeed = 150.0f;

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "0.0"))
	float YawDampingRate = 2.2f;

	UPROPERTY(EditAnywhere, Category = "Steering", meta = (ClampMin = "0.0"))
	float HandbrakeYawDampingRate = 0.8f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FVehicleContactDrivingConfig
{
	GENERATED_BODY()

	/** Maximum chassis friction against a steep fixed surface during a glancing pass. */
	UPROPERTY(EditAnywhere, Category = "Contact Driving", meta = (ClampMin = "0", ClampMax = "1"))
	float RailFrictionCap = 0.06f;

	/** Maximum heading angle from the wall tangent. A square impact keeps its authored friction. */
	UPROPERTY(EditAnywhere, Category = "Contact Driving", meta = (ClampMin = "5", ClampMax = "70", Units = "deg"))
	float RailGlancingAngle = 45.f;

	/** Maximum ground speed for extra steering while pressed against another chassis. */
	UPROPERTY(EditAnywhere, Category = "Contact Driving", meta = (ClampMin = "0", ClampMax = "500", Units = "cm/s"))
	float JamMaxSpeed = 220.f;

	/** Time spent pushing against a vehicle at low speed before steering into a gap gets extra yaw. */
	UPROPERTY(EditAnywhere, Category = "Contact Driving", meta = (ClampMin = "0", ClampMax = "1", Units = "s"))
	float JamDelay = 0.20f;

	/** Target yaw rate at full steering lock when both ends of the chassis can turn. Zero disables assistance. */
	UPROPERTY(EditAnywhere, Category = "Contact Driving", meta = (ClampMin = "0", ClampMax = "4", Units = "rad/s"))
	float JamYawRate = 1.8f;

	/** Limit on the driver's additional turn acceleration while in an open pocket (rad/s²). */
	UPROPERTY(EditAnywhere, Category = "Contact Driving", meta = (ClampMin = "0", ClampMax = "60"))
	float JamYawAcceleration = 30.f;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FArcadeWallEscapeConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Contact Driving")
	FVehicleContactDrivingConfig ContactDriving;

	UPROPERTY(EditAnywhere, Category = "WallEscape")
	bool bEnableWallEscape = true;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.0", Units = "cm/s"))
	float WallEscapeEnterSpeed = 300.0f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.0", Units = "cm/s"))
	float WallEscapeExitSpeed = 450.0f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "1.0", ClampMax = "100.0", Units = "cm"))
	float WallEscapeProbeDistance = 15.0f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float WallEscapeMinimumSteering = 0.2f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float WallEscapeIntoWallThrottleScale = 0.05f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.0", UIMax = "6.0"))
	float WallEscapeTargetYawRate = 2.6f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.0", UIMax = "30.0"))
	float WallEscapeYawResponseRate = 10.0f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.0", UIMax = "40.0"))
	float WallEscapeMaxYawAcceleration = 18.0f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.0", UIMax = "1.0", Units = "s"))
	float WallEscapeBlendInTime = 0.08f;

	UPROPERTY(EditAnywhere, Category = "WallEscape", meta = (ClampMin = "0.0", UIMax = "1.0", Units = "s"))
	float WallEscapeBlendOutTime = 0.2f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FArcadeDebugConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawWallEscapeDebug = false;

	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawGroundDebug = false;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FArcadeGroundConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Ground", meta = (ClampMin = "0.0", Units = "cm"))
	float GroundTraceExtraDistance = 30.0f;

	UPROPERTY(EditAnywhere, Category = "Ground")
	TEnumAsByte<ECollisionChannel> GroundTraceChannel = ECC_Visibility;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FArcadeVehicleConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FArcadeDriveConfig Drive;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FArcadeGripConfig Grip;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FArcadeSteeringConfig Steering;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FArcadeWallEscapeConfig WallEscape;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FArcadeDebugConfig Debug;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FArcadeGroundConfig Ground;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallControlAcquisitionConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Acquisition", meta = (ClampMin = "0.0", Units = "cm"))
	float AcquisitionRadius = 350.0f;

	UPROPERTY(EditAnywhere, Category = "Acquisition", meta = (ClampMin = "0.01", Units = "s"))
	float AcquisitionCheckInterval = 0.05f;

	UPROPERTY(EditAnywhere, Category = "Acquisition")
	TEnumAsByte<ECollisionChannel> LineOfSightTraceChannel = ECC_Visibility;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallControlFollowConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Control", meta = (ClampMin = "0.0", Units = "cm"))
	float MaxControlledDistance = 300.0f;

	UPROPERTY(EditAnywhere, Category = "Control", meta = (ClampMin = "0.0"))
	float ControlPositionStrength = 35.0f;

	UPROPERTY(EditAnywhere, Category = "Control", meta = (ClampMin = "0.0"))
	float ControlVelocityStrength = 8.0f;

	UPROPERTY(EditAnywhere, Category = "Control", meta = (ClampMin = "0.0"))
	float ControlMaxForce = 40000.0f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallControlLaunchConfig
{
	GENERATED_BODY()

	/** Normal shot speed at rest, along the chassis forward axis. */
	UPROPERTY(EditAnywhere, Category = "Launch", meta = (ClampMin = "0.0", Units = "cm/s"))
	float LaunchSpeedIncrement = 2200.0f;

	/** Straight-line shot speed at Drive.MaxForwardSpeed. Faster driving still adds speed.
	 * Zero keeps full vehicle velocity inheritance for existing untuned definitions. */
	UPROPERTY(EditAnywhere, Category = "Launch", meta = (ClampMin = "0.0", Units = "cm/s"))
	float LaunchSpeedAtMaxForwardSpeed = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Launch", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "1000.0", Units = "cm/s"))
	float BaseRecoilDeltaSpeed = 180.0f;

	UPROPERTY(EditAnywhere, Category = "Launch", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "0.5"))
	float MovingRecoilFraction = 0.15f;

	UPROPERTY(EditAnywhere, Category = "Launch", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "1500.0", Units = "cm/s"))
	float MaxRecoilDeltaSpeed = 420.0f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallControlForcedReleaseConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "ForcedRelease", meta = (ClampMin = "0.0"))
	float DropCollisionImpulseThreshold = 100000.0f;

	UPROPERTY(EditAnywhere, Category = "ForcedRelease", meta = (ClampMin = "0.0", Units = "s"))
	float DropReacquireLockDuration = 0.75f;

	UPROPERTY(EditAnywhere, Category = "ForcedRelease", meta = (ClampMin = "0.0"))
	float DropBallImpulse = 18000.0f;

	UPROPERTY(EditAnywhere, Category = "ForcedRelease", meta = (ClampMin = "0.0"))
	float DropBallUpwardImpulse = 6000.0f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallControlDebugConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bDrawAcquisitionDebug = false;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallControlConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallControlAcquisitionConfig Acquisition;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallControlFollowConfig Control;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallControlLaunchConfig Launch;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallControlForcedReleaseConfig ForcedRelease;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallControlDebugConfig Debug;

	bool Validate(FString& Error, float MaxForwardSpeed) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallStateConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "State", meta = (ClampMin = "0.0", Units = "cm/s"))
	float LowSpeedThreshold = 250.0f;

	UPROPERTY(EditAnywhere, Category = "State", meta = (ClampMin = "0.0", Units = "s"))
	float LowSpeedRequiredDuration = 0.5f;

	UPROPERTY(EditAnywhere, Category = "State", meta = (ClampMin = "0.01", Units = "s"))
	float LowSpeedCheckInterval = 0.05f;

	/** Extra release rule while supported by a solid floor or ramp. Zero disables it for this ball type. */
	UPROPERTY(EditAnywhere, Category = "State", meta = (ClampMin = "0", ClampMax = "10000", Units = "cm/s"))
	float GroundRollReleaseSpeed = 0.f;

	/** Continuous time below Ground Roll Release Speed on the ground before this shot becomes Free. */
	UPROPERTY(EditAnywhere, Category = "State", meta = (ClampMin = "0", ClampMax = "5", Units = "s", EditCondition = "GroundRollReleaseSpeed > 0"))
	float GroundRollRequiredDuration = 0.15f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallAcquisitionConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Acquisition", meta = (ClampMin = "0.0", Units = "s"))
	float PostLaunchPickupLockDuration = 0.2f;

	/** Replaces the general post-launch lock only after the ground-roll rule ends the shot. */
	UPROPERTY(EditAnywhere, Category = "Acquisition", meta = (ClampMin = "0", ClampMax = "5", Units = "s"))
	float GroundRollPickupLockDuration = 0.15f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallDamageConfig
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Migration")
	EHALCombatConfigVersion Version = EHALCombatConfigVersion::LegacyFixedDamage;
	UPROPERTY(EditAnywhere, Category = "Damage", meta = (ClampMin = "0.0"))
	float ActionMultiplier = 1.0f;
	UPROPERTY(EditAnywhere, Category = "Damage")
	float ActionMultiplierDelta = 0.0f;
	/** Metadata only in 10-C; later status effects use a separate effect application path. */
	UPROPERTY(EditAnywhere, Category = "Damage")
	FGameplayTagContainer EffectTags;

	UPROPERTY(EditAnywhere, Category = "Damage", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "100.0"))
	float VehicleHitDamage = 25.0f;

	UPROPERTY(EditAnywhere, Category = "Damage", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "5.0"))
	float KnockbackStrengthMultiplier = 1.0f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallDebugConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bLogDamageHits = false;

	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bLogStateChanges = false;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FBallGameplayConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallStateConfig State;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallAcquisitionConfig Acquisition;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallDamageConfig Damage;
	UPROPERTY(EditAnywhere, Category = "Configuration")
	FHALAuthoredImpactConfig Impact;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FBallDebugConfig Debug;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FVehicleInitialHealthConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Health", meta = (ClampMin = "1.0", UIMin = "1.0", UIMax = "500.0"))
	float MaxHP = 100.0f;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FVehicleHealthDebugConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Debug")
	bool bLogHealthChanges = false;

	bool Validate(FString& Error) const;
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FVehicleHealthConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FVehicleInitialHealthConfig Health;

	UPROPERTY(EditAnywhere, Category = "Configuration")
	FVehicleHealthDebugConfig Debug;

	bool Validate(FString& Error) const;
};
