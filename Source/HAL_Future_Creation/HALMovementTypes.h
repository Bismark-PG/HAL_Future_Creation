#pragma once

#include "CoreMinimal.h"
#include "HALOverdriveMotion.h"
#include "HALSideShiftMotion.h"
#include "HALHookMotion.h"
#include "DrivingTuning/HALDriveTuningValues.h"
#include "HALMovementTypes.generated.h"

/** Optional regional yaw acceleration. Zero amplitude preserves the original slippery-area behavior. */
USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALMovementAreaSway
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Sway", meta=(ClampMin="0", ClampMax="12")) float Amplitude = 0;
	UPROPERTY(EditAnywhere, Category="Sway", meta=(ClampMin="0.2", ClampMax="3", Units="s")) float PeriodSeconds = .9f;
	UPROPERTY(EditAnywhere, Category="Sway", meta=(ClampMin="1", ClampMax="6000", Units="cm/s")) float FullSpeed = 700.f;
	UPROPERTY(EditAnywhere, Category="Sway", meta=(ClampMin="0", ClampMax="2", Units="s")) float RampSeconds = .2f;
	bool IsValid() const;
	bool IsStrongerThan(const FHALMovementAreaSway& Other) const;
	bool operator==(const FHALMovementAreaSway& Other) const = default;
};

/** A regional contribution, independent of ordinary additive movement buffs.
 * The authority stamps the recovery curve once; every physics frame evaluates it analytically. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALMovementAreaChannel
{
	GENERATED_BODY()
	UPROPERTY() float OrdinaryDelta = 0;
	UPROPERTY() float Target = 1;
	UPROPERTY() float RecoverySeconds = 0.4f;
	UPROPERTY() float From = 1;
	UPROPERTY() int32 StartFrame = INDEX_NONE;
	UPROPERTY() int32 DurationFrames = 0;
	bool IsValid(bool bStamped) const;
	bool Equals(const FHALMovementAreaChannel& Other) const;
	float RegionalValue(int32 Frame) const;
	float EffectiveValue(int32 Frame) const;
	void Stamp(const FHALMovementAreaChannel* Previous, int32 Frame, float FixedDeltaSeconds);
	void Serialize(FArchive& Ar);
};

/** Authority-selected gravity field. Physics derives local flow from its own replayed position. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALGravityDrive
{
	GENERATED_BODY()
	UPROPERTY() FGuid Source;
	UPROPERTY() FVector Center = FVector::ZeroVector;
	UPROPERTY() float Radius = 1;
	UPROPERTY() float HalfHeight = 1;
	UPROPERTY() float SofteningRadius = 100;
	UPROPERTY() float Inward = 1;
	UPROPERTY() float Tangential = 0;
	UPROPERTY() float Strength = 0;
	UPROPERTY() float SteeringResistance = .75f;
	UPROPERTY() float RampSeconds = .4f;
	UPROPERTY() int32 StartFrame = INDEX_NONE;
	UPROPERTY() int32 RampFrames = 0;
	bool IsValid(bool bStamped) const;
	bool operator==(const FHALGravityDrive& Other) const = default;
	void Stamp(const FHALGravityDrive* Previous, int32 Frame, float FixedDeltaSeconds);
	void Serialize(FArchive& Ar);
	FVector Bend(const FVector& Position, const FVector& Forward, float Steering, int32 Frame) const;
};

/** Absolute parameters for one Avatar; no GAS/UObject data crosses into physics. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALWaterJetDrive
{
	GENERATED_BODY()
	UPROPERTY() FGuid Activation;
	UPROPERTY() float Seconds = 0;
	UPROPERTY() float RecoilAcceleration = 0;
	UPROPERTY() float ForwardLimitScale = 1;
	UPROPERTY() float ReverseLimit = 0;
	UPROPERTY() int32 StartFrame = INDEX_NONE;
	UPROPERTY() int32 Frames = 0;
	bool IsValid(bool bStamped) const;
	bool IsActive(int32 Frame) const;
	float RecoilAt(float ForwardSpeed, float DeltaSeconds) const;
	void Stamp(const FHALWaterJetDrive* Previous, int32 Frame, float FixedDeltaSeconds);
	void Serialize(FArchive& Ar);
	bool operator==(const FHALWaterJetDrive& Other) const = default;
};

/** One authority-triggered spin. The same bounded turn is evaluated at each replayed physics step. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALOilSpinMotion
{
	GENERATED_BODY()
	UPROPERTY() uint32 Sequence = 0;
	UPROPERTY() float SignedDegrees = 0;
	UPROPERTY() float Seconds = 0;
	UPROPERTY() float HandbackSeconds = 0;
	UPROPERTY() int32 StartFrame = INDEX_NONE;
	UPROPERTY() int32 Frames = 0;
	bool IsValid(bool bStamped) const;
	bool IsActive(int32 Frame) const;
	void Stamp(const FHALOilSpinMotion* Previous, int32 Frame, float FixedDeltaSeconds);
	void Serialize(FArchive& Ar);
	float DriverWeight(int32 Frame) const;
	float TargetYawRate(int32 Frame, float FixedDeltaSeconds) const;
	bool operator==(const FHALOilSpinMotion& Other) const = default;
};

USTRUCT()
struct HAL_FUTURE_CREATION_API FHALMovementSnapshot
{
	GENERATED_BODY()
	UPROPERTY() FGuid Epoch;
	UPROPERTY() uint32 Revision = 0;
	UPROPERTY() int32 EffectiveServerFrame = INDEX_NONE;
	UPROPERTY() float AccelerationScale = 1;
	UPROPERTY() float SpeedScale = 1;
	UPROPERTY() bool bControlsBlocked = false;
	UPROPERTY() bool bHandbrakeBlocked = false;
	UPROPERTY() float BattleTopSteeringMultiplier = 1.f;
	UPROPERTY() FHALOverdriveMotion Overdrive;
	UPROPERTY() FHALSideShiftMotion SideShift;
	UPROPERTY() FHALGravityDrive GravityDrive;
	UPROPERTY() FHALHookMotion Hook;
	UPROPERTY() FHALWaterJetDrive WaterJet;
	UPROPERTY() FHALOilSpinMotion OilSpin;
	UPROPERTY() FHALDriveTuningValues DriveTuning;
	UPROPERTY() float GripScale = 1;
	/** Legacy/native callers may supply constant scales. The GAS bridge supplies all three channels. */
	UPROPERTY() bool bHasAreaState = false;
	UPROPERTY() FHALMovementAreaChannel AreaAcceleration;
	UPROPERTY() FHALMovementAreaChannel AreaSpeed;
	UPROPERTY() FHALMovementAreaChannel AreaGrip;
	UPROPERTY() FHALMovementAreaSway AreaSway;
	UPROPERTY() int32 SwayStartFrame = INDEX_NONE;
	UPROPERTY() int32 SwayPeriodFrames = 0;
	UPROPERTY() int32 SwayRampFrames = 0;
	bool IsValidValues() const;
	bool IsValid() const;
	bool IsUnset() const;
	bool Equals(const FHALMovementSnapshot& Other) const;
	void Serialize(FArchive& Ar);
	void Stamp(const FHALMovementSnapshot* Previous, int32 Frame, float FixedDeltaSeconds);
	FVector EvaluateScales(int32 Frame) const;
	float EvaluateSway(int32 Frame, float PlanarSpeed) const;
	static bool CalculateScales(float AccelerationDelta, float SpeedDelta, float& Acceleration, float& Speed);
};

/** Inclusive interval of server frames with immutable, authoritative curve definitions. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALMovementTimeline
{
	GENERATED_BODY()
	static constexpr int32 MaximumEntries = 256;
	/** Version 18 carries Battle Top steering with its handbrake restriction. */
	static constexpr uint8 CurrentFormat = 19;
	UPROPERTY() uint8 FormatVersion = CurrentFormat;
	UPROPERTY() FGuid Epoch;
	UPROPERTY() int32 StartFrame = INDEX_NONE;
	UPROPERTY() int32 EndFrame = INDEX_NONE;
	UPROPERTY() FHALMovementSnapshot Anchor;
	UPROPERTY() TArray<FHALMovementSnapshot> Changes;
	bool IsEmpty() const { return StartFrame == INDEX_NONE; }
	bool Validate() const;
	bool Query(int32 Frame, FHALMovementSnapshot& Out) const;
	bool Append(const FHALMovementSnapshot& Value, int32 WindowFrames);
	bool ExtendTo(int32 Frame, int32 WindowFrames);
	bool Merge(const FHALMovementTimeline& Incoming, int32 WindowFrames);
	void Trim(int32 WindowFrames);
	bool Serialize(FArchive& Ar);
};

/** Thread-safe published diagnostics; never a source of authoritative rules. */
struct FHALMovementStatus
{
	FHALMovementSnapshot Value;
	/** Immutable definition used by the next authority action, distinct from evaluated HUD values. */
	FHALMovementSnapshot Definition;
	int32 ServerFrame = INDEX_NONE;
	int32 LocalFrame = INDEX_NONE;
	int32 HistoryFrames = 0;
	int32 RewindRequests = 0;
	int32 LastRewindFrame = INDEX_NONE;
	bool bReady = false;
	bool bAuthoritative = false;
	bool bReplay = false;
	bool bRecovery = false;
	bool bAreaRecovering = false;
};
