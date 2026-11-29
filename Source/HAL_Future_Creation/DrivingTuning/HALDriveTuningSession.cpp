#include "HALDriveTuningSession.h"
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "../VehicleDefinition.h"

namespace
{
	using K = EHALDriveKnob;
	using F = EHALDriveField;
	const FHALDriveKnobSpec Specs[] = {
		{TEXT("起步加速"),TEXT("%"),F::ForwardAcceleration,1,50,150,1},
		{TEXT("前进极速"),TEXT("%"),F::MaxForwardSpeed,1,50,150,1},
		{TEXT("刹车力度"),TEXT("%"),F::BrakeDeceleration,1,50,150,1},
		{TEXT("转向响应"),TEXT("%"),F::SteeringAngularAcceleration,1,50,150,1},
		{TEXT("普通抓地"),TEXT("%"),F::LateralGripRate,1,50,150,1},
		{TEXT("手刹甩尾"),TEXT("%"),F::HandbrakeGripRate,1,50,150,1},
		{TEXT("开始减弱的车速"),TEXT("km/h"),F::HighSpeedSteeringStart,.036f,0,200,1},
		{TEXT("极速时保留转向"),TEXT("%"),F::HighSpeedSteeringScale,100,0,100,1},
		{TEXT("普通转动阻尼"),TEXT("1/s"),F::YawDampingRate,1,0,25,.1f},
		{TEXT("手刹转动阻尼"),TEXT("1/s"),F::HandbrakeYawDampingRate,1,0,25,.1f},
		{TEXT("纵向滑行阻力"),TEXT("1/s"),F::CoastingDragRate,1,0,5,.05f},
		{TEXT("完整转向所需车速"),TEXT("km/h"),F::FullSteeringSpeed,.036f,.036f,150,1},
		{TEXT("手刹最低转向"),TEXT("%"),F::HandbrakeMinimumSteeringAuthority,100,0,100,1},
		{TEXT("横向抓地上限"),TEXT("m/s²"),F::MaxLateralGripAcceleration,.01f,0,250,1}
	};
	static_assert(UE_ARRAY_COUNT(Specs) == static_cast<int32>(K::Count));
}

const FHALDriveKnobSpec& FHALDriveTuningSession::Spec(EHALDriveKnob Knob) { return Specs[static_cast<int32>(Knob)]; }

FHALDriveTuningSession::FHALDriveTuningSession(UVehicleDefinition& Source) : Asset(&Source)
#if WITH_EDITOR
	, Writer(Source)
#endif
{ Rebase(); }

void FHALDriveTuningSession::Rebase()
{
	Baseline = FHALDriveTuningValues::From(Asset->Movement);
	Advanced = Trial = Comparison = Baseline;
	for (float& Percent : BasicPercent) { Percent = 100.f; }
}

void FHALDriveTuningSession::SelectTrial(bool bSelectTrial)
{
	bTrial = bSelectTrial;
	if (!bTrial) { Comparison = FHALDriveTuningValues::From(Asset->Movement); }
}

float FHALDriveTuningSession::Read(EHALDriveKnob Knob) const
{
	if (IsBasic(Knob)) { return bTrial ? BasicPercent[static_cast<int32>(Knob)] : 100.f; }
	const auto& S = Spec(Knob);
	return Active().Get(S.Field, 0) * S.DisplayScale;
}

float FHALDriveTuningSession::Maximum(EHALDriveKnob Knob) const
{
	const auto& S = Spec(Knob);
	return IsBasic(Knob) ? S.Max : FMath::Max3(S.Max, Baseline.Get(S.Field,0)*S.DisplayScale, Read(Knob));
}

bool FHALDriveTuningSession::Edit(EHALDriveKnob Knob, float DisplayValue)
{
	if (!bTrial || Knob >= K::Count || !FMath::IsFinite(DisplayValue)) { return false; }
	const auto& S = Spec(Knob);
	const float Value = FMath::Clamp(DisplayValue, S.Min, Maximum(Knob));
	if (FMath::IsNearlyEqual(Value,Read(Knob))) { return false; }
	if (IsBasic(Knob)) { BasicPercent[static_cast<int32>(Knob)] = Value; }
	else
	{
		// The advanced readout is always the effective damping, including the basic drift control.
		const float Factor = Knob == K::DriftDamping ? BasicPercent[static_cast<int32>(K::Drift)]/100.f : 1.f;
		Advanced.Values[static_cast<int32>(S.Field)] = Value / S.DisplayScale * Factor;
	}
	Resolve();
	return true;
}

void FHALDriveTuningSession::Resolve()
{
	static const FHALDriveTuningValues Defaults = FHALDriveTuningValues::From(FArcadeVehicleConfig{});
	Trial = Advanced;
	for (int32 I=0; I<UE_ARRAY_COUNT(BasicPercent); ++I)
	{
		const auto Field = Specs[I].Field;
		const float Ratio = BasicPercent[I] / 100.f;
		const float Base = Baseline.Get(Field, 0);
		const float Strength = I == static_cast<int32>(K::Drift) ? 1.f / Ratio : Ratio;
		const float Unit = Base > 0.f ? Base : Defaults.Get(Field,1);
		Trial.Values[static_cast<int32>(Field)] = FMath::Max(0.f, Base + Unit * (Strength - 1.f));
	}
	Trial.Values[static_cast<int32>(F::HandbrakeYawDampingRate)] =
		Advanced.Get(F::HandbrakeYawDampingRate,0) / (BasicPercent[static_cast<int32>(K::Drift)] / 100.f);
}

bool FHALDriveTuningSession::Save(FString& Message)
{
#if WITH_EDITOR
	if (!bTrial || !HasEdits()) { Message=TEXT("请选择有改动的 B 试调。"); return false; }
	const FArcadeVehicleConfig Before = Asset->Movement;
	FArcadeVehicleConfig Merged = Before;
	if (!Trial.MergeInto(Baseline,Merged,Message)) { return false; }
	if (!Writer.Save(*Asset, [&]{ Asset->Movement = Merged; }, [&]{ Asset->Movement = Before; }, Message)) { return false; }
	Rebase();
	return true;
#else
	Message=TEXT("请在 PIE 或本地未烘焙的 Editor -game 窗口写回 DA。");
	return false;
#endif
}
#endif
