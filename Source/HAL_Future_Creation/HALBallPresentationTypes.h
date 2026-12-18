#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "HALBallPresentationTypes.generated.h"

class AActor;

/** First instant of an ordinary ball's authority grip. Only bridges the wait for solved joint samples. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALBallCaptureStart
{
	GENERATED_BODY()
	UPROPERTY() double ServerSeconds = -1.;
	UPROPERTY() FVector_NetQuantize10 Position = FVector::ZeroVector;
	UPROPERTY() FVector_NetQuantize10 Velocity = FVector::ZeroVector;
	bool IsValid() const { return ServerSeconds >= 0. && FMath::IsFinite(ServerSeconds) && !Position.ContainsNaN() && !Velocity.ContainsNaN(); }
	FVector PositionAt(double Age, double Limit) const;
	bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
};
template<> struct TStructOpsTypeTraits<FHALBallCaptureStart> : TStructOpsTypeTraitsBase2<FHALBallCaptureStart>
{
	enum { WithNetSerializer = true };
};

/** Presentation tuning for held and ballistic balls. Authority still owns the joint, physical launch and hit rules. */
USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALBallPresentationConfig
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Controlled") bool bEnabled = true;
	UPROPERTY(EditAnywhere, Category="Controlled", meta=(ClampMin="5",ClampMax="60")) float SendRateHz = 20;
	UPROPERTY(EditAnywhere, Category="Controlled", meta=(ClampMin="0",ClampMax="0.25",Units="s")) float RelativeBlendSeconds = .05f;
	UPROPERTY(EditAnywhere, Category="Controlled", meta=(ClampMin="0.01",ClampMax="0.5",Units="s")) float HandoffSeconds = .12f;
	/** Closing speed for discontinuities between a confirmed grip and the visible car. Does not cap driving or shots. */
	UPROPERTY(EditAnywhere, Category="Controlled", meta=(ClampMin="500",ClampMax="20000",Units="cm/s")) float CaptureCorrectionSpeed = 3000.f;
	/** After this sample age, hold the last displayed offset for one more such interval while possession still matches. */
	UPROPERTY(EditAnywhere, Category="Controlled", meta=(ClampMin="0.1",ClampMax="2",Units="s")) float StaleSeconds = .5f;
	UPROPERTY(EditAnywhere, Category="Controlled", meta=(ClampMin="0",ClampMax="0.2",Units="s")) float MaximumExtrapolationSeconds = .1f;
	UPROPERTY(EditAnywhere, Category="Controlled", meta=(ClampMin="100",ClampMax="10000",Units="cm")) float MaximumRelativeDistance = 2000;
	/** Minimum speed or abrupt velocity change that warrants fast-flight updates, in cm/s. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="100",ClampMax="5000",Units="cm/s")) float FastFlightSpeed = 650.f;
	/** Maximum periodic samples per second while flying fast. Launches and sharp changes publish immediately. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="10",ClampMax="60")) float FlightSendRateHz = 25.f;
	/** Maximum time to project an unconfirmed trajectory ahead of its last known position. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="0.05",ClampMax="0.35",Units="s")) float FlightExtrapolationSeconds = .20f;
	/** Prioritize rolling physics above this speed without publishing extra flight samples. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="5",ClampMax="500",Units="cm/s")) float RollingPrioritySpeed = 45.f;
	/** Retain scheduling priority as a moving ball settles or becomes free after contact. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="0",ClampMax="1.5",Units="s")) float PriorityTailSeconds = .55f;
	bool Validate(FString& Error) const;
};

/** Presentation sample identity must match the ball's existing gameplay state, never authorizes possession. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALBallRelativePose
{
	GENERATED_BODY()
	UPROPERTY() TObjectPtr<AActor> Holder;
	UPROPERTY() uint32 StateSequence = 0;
	UPROPERTY() int32 PhysicsFrame = INDEX_NONE;
	/** World game time when GT published this PostSolve sample, not a claimed client clock. */
	UPROPERTY() float ServerPublishSeconds = 0;
	UPROPERTY() FVector Position = FVector::ZeroVector;
	UPROPERTY() FQuat Rotation = FQuat::Identity;
	UPROPERTY() FVector LinearVelocity = FVector::ZeroVector;
	UPROPERTY() FVector AngularVelocity = FVector::ZeroVector;
	bool IsValid(float MaximumDistance) const;
	bool IsNewerThan(const FHALBallRelativePose& Previous) const;
};

/** One authoritative flight segment. Guided samples also carry the age and remaining steering angle. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALBallFlightSample
{
	GENERATED_BODY()
	UPROPERTY() uint32 Segment = 0;
	UPROPERTY() uint32 StateSequence = 0;
	UPROPERTY() double ServerSeconds = 0.;
	UPROPERTY() FVector_NetQuantize10 Position = FVector::ZeroVector;
	UPROPERTY() FVector_NetQuantize10 Velocity = FVector::ZeroVector;
	/** A free-ball impact can beat or entirely skip the replicated Free snapshot between grips. */
	UPROPERTY() bool bFreeFlight = false;
	UPROPERTY() float GuidanceAge = -1.f;
	UPROPERTY() float RemainingTurnDegrees = 0.f;
	bool IsGuided() const { return GuidanceAge >= 0.f; }
	bool IsNewerThan(const FHALBallFlightSample& Other) const;
	bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
};

template<> struct TStructOpsTypeTraits<FHALBallFlightSample> : TStructOpsTypeTraitsBase2<FHALBallFlightSample>
{
	enum { WithNetSerializer = true };
};

enum class EHALBallVisualMode : uint8 { Physics, Relative, Handoff, RelativeHold, Flight, FlightHandoff, Capture };

namespace HALBallPresentation
{
	/** All coordinates are cm in the holder's unscaled rigid-body frame. */
	HAL_FUTURE_CREATION_API FTransform Compose(const FTransform& HolderPose, const FTransform& RelativePose);
	HAL_FUTURE_CREATION_API FTransform Extrapolate(const FHALBallRelativePose& Sample, float Age, float Limit);
	HAL_FUTURE_CREATION_API FTransform Blend(const FTransform& A, const FTransform& B, float Alpha);
}
