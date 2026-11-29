#include "HALDriveTuningValues.h"
#include "../VehicleConfigurationTypes.h"

namespace
{
	struct FMember
	{
		float (*Read)(const FArcadeVehicleConfig&);
		void (*Write)(FArcadeVehicleConfig&, float);
		float Minimum, Maximum;
	};
#define DRIVE_MEMBER(Path, Min, Max) { [](const FArcadeVehicleConfig& C){ return C.Path; }, \
	[](FArcadeVehicleConfig& C, float V){ C.Path = V; }, Min, Max }
	const FMember Members[] = {
		DRIVE_MEMBER(Drive.ForwardAcceleration,0,MAX_flt), DRIVE_MEMBER(Drive.MaxForwardSpeed,0,MAX_flt),
		DRIVE_MEMBER(Drive.BrakeDeceleration,0,MAX_flt), DRIVE_MEMBER(Steering.SteeringAngularAcceleration,0,MAX_flt),
		DRIVE_MEMBER(Grip.LateralGripRate,0,MAX_flt), DRIVE_MEMBER(Grip.HandbrakeGripRate,0,MAX_flt),
		DRIVE_MEMBER(Steering.HandbrakeYawDampingRate,0,MAX_flt), DRIVE_MEMBER(Steering.HighSpeedSteeringStart,0,MAX_flt),
		DRIVE_MEMBER(Steering.HighSpeedSteeringScale,0,1), DRIVE_MEMBER(Steering.YawDampingRate,0,MAX_flt),
		DRIVE_MEMBER(Drive.CoastingDragRate,0,MAX_flt), DRIVE_MEMBER(Steering.FullSteeringSpeed,1,MAX_flt),
		DRIVE_MEMBER(Steering.HandbrakeMinimumSteeringAuthority,0,1), DRIVE_MEMBER(Grip.MaxLateralGripAcceleration,0,MAX_flt)
	};
#undef DRIVE_MEMBER
	static_assert(UE_ARRAY_COUNT(Members) == FHALDriveTuningValues::Count);
}

FHALDriveTuningValues FHALDriveTuningValues::From(const FArcadeVehicleConfig& Config)
{
	FHALDriveTuningValues Result;
	Result.Values.Reserve(Count);
	for (const auto& Member : Members) { Result.Values.Add(Member.Read(Config)); }
	return Result;
}

bool FHALDriveTuningValues::IsValid() const
{
	if (Values.IsEmpty()) { return true; }
	if (Values.Num() != Count) { return false; }
	for (int32 I=0; I<Count; ++I)
	{
		if (!FMath::IsFinite(Values[I]) || !FMath::IsWithinInclusive(Values[I],Members[I].Minimum,Members[I].Maximum)) { return false; }
	}
	return true;
}

bool FHALDriveTuningValues::NetSerialize(FArchive& Ar, UPackageMap*, bool& bSuccess)
{
	if (Ar.IsSaving() && !IsValid()) { Ar.SetError(); bSuccess=false; return false; }
	uint8 Present = Values.Num() == Count ? 1 : 0;
	Ar.SerializeBits(&Present,1);
	if (Ar.IsLoading()) { Values.SetNum(Present ? Count : 0); }
	for (float& Value : Values) { Ar << Value; }
	bSuccess = !Ar.IsError() && IsValid();
	if (!bSuccess) { Ar.SetError(); }
	return bSuccess;
}

bool FHALDriveTuningValues::MergeInto(const FHALDriveTuningValues& Baseline, FArcadeVehicleConfig& Config, FString& Message) const
{
	if (Values.Num()!=Count || Baseline.Values.Num()!=Count || !IsValid())
	{ Message=TEXT("试调参数无效。"); return false; }
	FArcadeVehicleConfig Merged = Config;
	for (int32 I=0; I<Count; ++I)
	{
		if (Values[I] == Baseline.Values[I]) { continue; }
		if (Members[I].Read(Config) != Baseline.Values[I])
		{ Message=TEXT("车型 DA 中的同一驾驶参数已被修改，试调已保留。"); return false; }
		Members[I].Write(Merged, Values[I]);
	}
	if (!Merged.Validate(Message)) { return false; }
	Config = Merged;
	return true;
}
