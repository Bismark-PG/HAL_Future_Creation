#pragma once

#if WITH_EDITOR
#include "CoreMinimal.h"
#include "Widgets/SWidget.h"

class UHALCameraConfig;
class UVehicleDefinition;

namespace HALCameraTuning
{
	/** Shared by the in-game overlay and the editor Tools tab. */
	HAL_FUTURE_CREATION_API TSharedRef<SWidget> MakePanel(UHALCameraConfig* Profile, const UVehicleDefinition* OwnVehicle,
		TAttribute<FVector2D> GameViewSize, FSimpleDelegate Close = {});
	HAL_FUTURE_CREATION_API UHALCameraConfig* DefaultProfile();
}
#endif
