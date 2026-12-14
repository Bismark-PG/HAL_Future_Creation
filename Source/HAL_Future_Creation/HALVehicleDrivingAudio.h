#pragma once

#include "CoreMinimal.h"

/** Normalised mix from one cosmetic sample. Gear and RPM never feed the physics simulation. */
struct FHALDriveAudioMix
{
	float Idle = 0.f, Mid = 0.f, High = 0.f;
	float IdlePitch = 1.f, MidPitch = 1.f, HighPitch = 1.f;
	float Roll = 0.f, Skid = 0.f, Reverse = 0.f;
	float Landing = 0.f;
	bool bShift = false, bLift = false, bBrakeRelease = false;
};

struct FHALDriveAudioState
{
	FHALDriveAudioMix Advance(float Delta, float Speed, float ReverseSpeed, float SideSpeed, float DownSpeed,
		bool bSupported, bool bThrottle, bool bBrake, bool bHandbrake);

	bool bActive = false;
	bool bForwardThrottleHeld = false, bBrakeLoaded = false;
	bool bSeenGround = false;
	uint8 Gear = 0;
	float Revs = 0.f;
	float DownwardPeak = 0.f;
	float ShiftTime = 0.f;
	float LastSpeed = 0.f;
};
