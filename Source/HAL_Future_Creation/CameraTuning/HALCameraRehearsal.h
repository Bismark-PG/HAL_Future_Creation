#pragma once

#if WITH_EDITOR
#include "../HALCameraMath.h"

enum class EHALCameraPreset : uint8 { EdgeTurn, Converge, BallLaunch, Punch, LookReturn, Count };

struct FHALCameraStaging
{
	FVector Vehicles[4]{};
	FVector OwnVelocity = FVector::ZeroVector;
	float Yaw[4]{};
	int32 VehicleCount = 1;
	FVector Ball = FVector::ZeroVector;
	FVector2D Stick = FVector2D::ZeroVector;
	bool bBallVisible = false;
	float PunchExtension = -1.f; // hidden outside the punch take, otherwise 0..1
};

/** A fixed-step recording of inputs to the match solver. Seeking also restores its filter history. */
class FHALCameraRehearsal
{
public:
	static constexpr int32 FramesPerSecond = 60;
	static constexpr int32 LastFrame = 8 * FramesPerSecond;
	static constexpr float Radius = 6210.f; // Approximate inner face of the match sideline net, in cm.
	static const TCHAR* Name(EHALCameraPreset Preset);
	static const TCHAR* Cue(EHALCameraPreset Preset);
	static FHALCameraStaging Stage(EHALCameraPreset Preset, float Seconds);

	void Seek(const UHALCameraConfig& Config, EHALCameraPreset Preset, int32 ToFrame, FVector2D ViewSize, bool bRebuild = false);
	const FHALCameraFrame& View() const { return Frame; }
	const FHALCameraStaging& Scene() const { return Staging; }
	int32 Time() const { return Index; }
private:
	int32 Index = INDEX_NONE;
	EHALCameraPreset PreviousPreset = EHALCameraPreset::Count;
	FVector2D PreviousSize = FVector2D::ZeroVector;
	const UHALCameraConfig* PreviousConfig = nullptr;
	FHALCameraState State;
	FHALCameraFrame Frame;
	FHALCameraStaging Staging;
	float Weights[4]{}; // main ball, then the three other vehicles, in match collection order
};
#endif
