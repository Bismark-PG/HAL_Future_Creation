#pragma once
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "HALDriveTuningValues.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_EDITOR
#include "../Tuning/HALTuningAssetWriter.h"
#endif
class UVehicleDefinition;

enum class EHALDriveKnob : uint8
{
	Acceleration, Speed, Brake, Steering, Grip, Drift,
	FadeStart, FastSteering, YawDamping, DriftDamping, Coast, FullSteering, Pivot, GripCap, Count
};

struct FHALDriveKnobSpec
{
	const TCHAR* Label;
	const TCHAR* Unit;
	EHALDriveField Field;
	float DisplayScale, Min, Max, Step;
};

class FHALDriveTuningSession
{
public:
	explicit FHALDriveTuningSession(UVehicleDefinition& Source);
	static const FHALDriveKnobSpec& Spec(EHALDriveKnob Knob);
	static bool IsBasic(EHALDriveKnob Knob) { return Knob < EHALDriveKnob::FadeStart; }
	float Read(EHALDriveKnob Knob) const;
	float Maximum(EHALDriveKnob Knob) const;
	bool Edit(EHALDriveKnob Knob, float DisplayValue);
	void SelectTrial(bool bSelectTrial);
	bool IsTrial() const { return bTrial; }
	bool HasEdits() const { return Trial != Baseline; }
	const FHALDriveTuningValues& Active() const { return bTrial ? Trial : Comparison; }
	UVehicleDefinition* Source() const { return Asset.Get(); }
	bool Save(FString& Message);
private:
	void Rebase();
	void Resolve();
	TStrongObjectPtr<UVehicleDefinition> Asset;
#if WITH_EDITOR
	FHALTuningAssetWriter Writer;
#endif
	FHALDriveTuningValues Baseline, Advanced, Trial, Comparison;
	float BasicPercent[static_cast<int32>(EHALDriveKnob::FadeStart)]{};
	bool bTrial = true;
};
#endif
