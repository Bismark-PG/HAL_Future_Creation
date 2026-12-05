#include "HALCameraRehearsal.h"
#if WITH_EDITOR
#include "../HALCameraConfig.h"

namespace
{
	float Ease(float T) { return FMath::SmoothStep(0.f, 1.f, T); }

	FHALCameraStaging Positions(EHALCameraPreset Preset, float T)
	{
		FHALCameraStaging Out;
		constexpr float BodyZ = 64.f;
		const FVector Center(0, 0, BodyZ);
		switch (Preset)
		{
		case EHALCameraPreset::EdgeTurn:
		{
			// Approach the wall, then follow the curve at roughly 80 km/h.
			const float Angle = -1.25f + .34f * T;
			const float R = FHALCameraRehearsal::Radius - 310.f - 1700.f * (1.f - Ease(T / 2.4f));
			Out.Vehicles[0] = Center + FVector(R * FMath::Cos(Angle), R * FMath::Sin(Angle), 0);
			break;
		}
		case EHALCameraPreset::Converge:
		case EHALCameraPreset::BallLaunch:
		{
			Out.VehicleCount = 4;
			Out.bBallVisible = true;
			const bool bShoot = Preset == EHALCameraPreset::BallLaunch;
			const float Gathering = Ease(T / 3.f);
			const float Dispersing = Ease((T - 3.4f) / 3.6f);
			const float R = FMath::Lerp(2850.f, 355.f, Gathering) + (bShoot ? 640.f : 2950.f) * Dispersing;
			for (int32 I = 0; I < Out.VehicleCount; ++I)
			{
				const float Angle = I * HALF_PI + .45f + .55f * Dispersing;
				Out.Vehicles[I] = Center + FVector(R * FMath::Cos(Angle), R * FMath::Sin(Angle), 0);
			}
			const float Flight = FMath::Max(0.f, T - 3.3f);
			Out.Ball = FVector(0, bShoot ? Flight * 1700.f : 0.f, 115.f);
			break;
		}
		case EHALCameraPreset::Punch:
		{
			const float Flight = FMath::Clamp((T - 2.f) / 2.f, 0.f, 1.f);
			Out.PunchExtension = Ease((T - 1.8f) / .2f) * (1.f - Ease((T - 2.05f) / .5f));
			Out.Vehicles[0] = Center + FVector(850.f * FMath::Min(T, 2.f) - 1650.f + 1450.f * Flight,
				380.f * Flight, 1200.f * 4.f * Flight * (1.f - Flight));
			break;
		}
		case EHALCameraPreset::LookReturn:
			Out.Vehicles[0] = Center + FVector(300.f * T - 1200.f, 0, 0);
			Out.bBallVisible = true;
			Out.Ball = FVector(600.f, 1050.f, 115.f);
			if (T >= 1.5f && T < 4.f) { Out.Stick = FVector2D(.9, .18); }
			break;
		default: checkNoEntry();
		}
		return Out;
	}
}

const TCHAR* FHALCameraRehearsal::Name(EHALCameraPreset Preset)
{
	static const TCHAR* Names[] = {TEXT("单车高速贴边转弯"), TEXT("四车靠拢再分散"), TEXT("四车争球后横向击出"),
		TEXT("弹簧拳击飞与落地"), TEXT("右摇杆侧看与回中")};
	return Names[int32(Preset)];
}
const TCHAR* FHALCameraRehearsal::Cue(EHALCameraPreset Preset)
{
	static const TCHAR* Cues[] = {TEXT("2.4 秒贴近护网，随后沿弯道高速行驶"), TEXT("3 秒四车汇合，3.4 秒起向四周散开"),
		TEXT("3.3 秒主球横向离开争球点"), TEXT("2 秒击飞，3 秒到达最高点，4 秒落地"), TEXT("1.5 秒推右摇杆，4 秒松手")};
	return Cues[int32(Preset)];
}
FHALCameraStaging FHALCameraRehearsal::Stage(EHALCameraPreset Preset, float Seconds)
{
	constexpr float Duration = float(LastFrame) / FramesPerSecond;
	Seconds = FMath::Clamp(Seconds, 0.f, Duration);
	FHALCameraStaging Out = Positions(Preset, Seconds);
	const float Before = FMath::Max(0.f, Seconds - .02f), After = FMath::Min(Duration, Seconds + .02f);
	const auto Previous = Positions(Preset, Before);
	const auto Next = Positions(Preset, After);
	Out.OwnVelocity = (Next.Vehicles[0] - Previous.Vehicles[0]) / (After - Before);
	for (int32 I = 0; I < Out.VehicleCount; ++I)
	{
		const FVector Velocity = Next.Vehicles[I] - Previous.Vehicles[I];
		Out.Yaw[I] = Velocity.SizeSquared2D() > .01 ? Velocity.Rotation().Yaw :
			(Out.VehicleCount == 4 ? (Seconds < 4.f ? -Out.Vehicles[I] : Out.Vehicles[I]).Rotation().Yaw : 0.f);
	}
	return Out;
}

void FHALCameraRehearsal::Seek(const UHALCameraConfig& Config, EHALCameraPreset Preset, int32 ToFrame, FVector2D ViewSize, bool bRebuild)
{
	ToFrame = FMath::Clamp(ToFrame, 0, LastFrame);
	if (bRebuild || PreviousConfig != &Config || PreviousPreset != Preset || PreviousSize != ViewSize || ToFrame < Index)
	{
		Index = INDEX_NONE;
		State = {};
		FMemory::Memzero(Weights);
	}
	PreviousConfig = &Config;
	PreviousPreset = Preset;
	PreviousSize = ViewSize;
	constexpr float Dt = 1.f / FramesPerSecond;
	const float Alpha = HALCamera::TargetWeightAlpha(Config, Dt);
	for (; Index < ToFrame;)
	{
		++Index;
		Staging = Stage(Preset, float(Index) / FramesPerSecond);
		const FVector& Own = Staging.Vehicles[0];
		TArray<FHALCameraTarget> Targets;
		auto Add = [&](int32 Slot, const FHALCameraTargetRule& Rule, const FVector& Point, const TCHAR* Label)
		{
			Weights[Slot] = HALCamera::SampleTargetWeight(Rule, Own, Point, Weights[Slot], Alpha);
			Targets.Add({Point, Weights[Slot], Rule.ZoomInfluence, Label, Slot == 0});
		};
		if (Staging.bBallVisible) { Add(0, Config.MainBall, Staging.Ball, TEXT("MainBall")); }
		static const TCHAR* PlayerLabels[] = {TEXT("Own"), TEXT("Player 2"), TEXT("Player 3"), TEXT("Player 4")};
		for (int32 I = 1; I < Staging.VehicleCount; ++I) { Add(I, Config.OtherPlayers, Staging.Vehicles[I], PlayerLabels[I]); }
		Frame = HALCamera::Advance(Config, Own, Targets, ViewSize, Dt, FVector2D::ZeroVector, Staging.Stick,
			true, Config.bDynamicEnabled, State, Staging.OwnVelocity);
	}
}
#endif
