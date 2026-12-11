#pragma once
#include "CoreMinimal.h"

namespace HALVehicleAim
{
	int16 EncodeYaw(const FVector& Forward);
	/** Bearing only. Both frames refer to the server physics timeline, at the sampled press and at receipt. */
	double ValidateYaw(int16 PressedYawCentidegrees, int32 PressFrame, const FVector& Forward,
		const FVector& AngularVelocityRad, int32 AuthorityFrame, double PhysicsStepSeconds, double PingMilliseconds);
}
