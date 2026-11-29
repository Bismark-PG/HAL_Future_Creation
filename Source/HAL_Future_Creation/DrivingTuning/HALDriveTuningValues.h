#pragma once

#include "CoreMinimal.h"
#include "HALDriveTuningValues.generated.h"

struct FArcadeVehicleConfig;

enum class EHALDriveField : uint8
{
	ForwardAcceleration, MaxForwardSpeed, BrakeDeceleration, SteeringAngularAcceleration,
	LateralGripRate, HandbrakeGripRate, HandbrakeYawDampingRate, HighSpeedSteeringStart,
	HighSpeedSteeringScale, YawDampingRate, CoastingDragRate, FullSteeringSpeed,
	HandbrakeMinimumSteeringAuthority, MaxLateralGripAcceleration, Count
};

/** Empty in ordinary play. A tuning sample contains absolute values for one vehicle and one authority timeline. */
USTRUCT()
struct FHALDriveTuningValues
{
	GENERATED_BODY()
	UPROPERTY() TArray<float> Values;
	static constexpr int32 Count = static_cast<int32>(EHALDriveField::Count);
	static FHALDriveTuningValues From(const FArcadeVehicleConfig& Config);
	float Get(EHALDriveField Field, float Authored) const
	{
		return Values.Num() == Count ? Values[static_cast<int32>(Field)] : Authored;
	}
	bool IsValid() const;
	bool operator==(const FHALDriveTuningValues& Other) const { return Values == Other.Values; }
	bool NetSerialize(FArchive& Ar, UPackageMap*, bool& bSuccess);
	/** Merge only changed fields; reject an independently modified field. */
	bool MergeInto(const FHALDriveTuningValues& Baseline, FArcadeVehicleConfig& Config, FString& Message) const;
};

template<> struct TStructOpsTypeTraits<FHALDriveTuningValues> : TStructOpsTypeTraitsBase2<FHALDriveTuningValues>
{
	enum { WithNetSerializer = true, WithIdenticalViaEquality = true };
};
