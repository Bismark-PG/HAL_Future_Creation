#pragma once
#include "CoreMinimal.h"
#include "Camera/CameraTypes.h"

class UHALCameraConfig;
struct FHALCameraTargetRule;
enum class EHALCameraResetReason : uint8
{
	None, Explicit, Configuration, ControllerChanged, OwnerExit, Travel, InvalidProfile, InvalidView, InitialSample, Teleport
};
struct FHALCameraTarget
{
	FVector Position = FVector::ZeroVector;
	float Weight = 0, ZoomInfluence = 0;
	FString Label;
	/** Only the designated primary ball outside the local vehicle's possession affects rear framing. */
	bool bProtectRearBall = false;
};
struct FHALCameraState
{
	FVector AutoFocus = FVector::ZeroVector, PreviousOwn = FVector::ZeroVector;
	FVector2D ManualOffset = FVector2D::ZeroVector;
	FVector2D FilteredDriveVelocity = FVector2D::ZeroVector;
	double RearBallInfluence = 0;
	float Distance = 0, IdleSeconds = 0;
	bool bSeeded = false;
	uint8 InputDevice = 0; // 0 none, 1 mouse, 2 gamepad
};
struct FHALCameraFrame
{
	FMinimalViewInfo View;
	FVector AutoGoal = FVector::ZeroVector, AutoFocus = FVector::ZeroVector, Focus = FVector::ZeroVector;
	FVector2D OwnScreen = FVector2D(.5,.5), ManualOffset = FVector2D::ZeroVector;
	FVector2D Viewport = FVector2D::ZeroVector, SoftSize = FVector2D(.4,.4), HardSize = FVector2D(.6,.6);
	TArray<FHALCameraTarget> Targets;
	float DesiredDistance = 0, Distance = 0, IdleSeconds = 0;
	uint8 InputDevice = 0;
	bool bHardLimited = false, bManualLimited = false, bReturning = false, bDynamic = false, bValid = false;
	int32 MainBallCandidates = 0;
	EHALCameraResetReason ResetReason = EHALCameraResetReason::None;
	bool bLongSample = false;
};
namespace HALCamera
{
	float TargetWeightAlpha(const UHALCameraConfig& Config, float DeltaSeconds);
	float SampleTargetWeight(const FHALCameraTargetRule& Rule, const FVector& Own, const FVector& Position, float Previous, float Alpha);
	HAL_FUTURE_CREATION_API bool IsLoggingEnabled();
	HAL_FUTURE_CREATION_API const TCHAR* ResetReasonName(EHALCameraResetReason Reason);
	/** Clear observation intent without discarding automatic framing history. */
	HAL_FUTURE_CREATION_API void ClearObservationInput(FHALCameraState& State);
	HAL_FUTURE_CREATION_API EHALCameraResetReason GetReseedReason(const UHALCameraConfig& Config,
		const FVector& Own, const FHALCameraState& State);
	HAL_FUTURE_CREATION_API FMinimalViewInfo View(const UHALCameraConfig& Config, const FVector& Focus, float Distance, float Aspect);
	HAL_FUTURE_CREATION_API bool Project(const FMinimalViewInfo& View, const FVector& Point, FVector2D& Screen);
	HAL_FUTURE_CREATION_API FVector ClampOwn(const UHALCameraConfig& Config, const FVector& Focus, float Distance,
		float Aspect, const FVector& Own, const FVector2D& FrameSize, bool& bLimited);
	HAL_FUTURE_CREATION_API float RequiredDistance(const UHALCameraConfig& Config, const FVector& Focus, const FVector& Point, float Aspect);
	HAL_FUTURE_CREATION_API FHALCameraFrame Advance(const UHALCameraConfig& Config, const FVector& Own,
		const TArray<FHALCameraTarget>& Targets, const FVector2D& Viewport, float DeltaSeconds,
		const FVector2D& MouseDelta, const FVector2D& Stick, bool bAcceptInput, bool bDynamic, FHALCameraState& State,
		const FVector& OwnVelocity = FVector::ZeroVector);
}
