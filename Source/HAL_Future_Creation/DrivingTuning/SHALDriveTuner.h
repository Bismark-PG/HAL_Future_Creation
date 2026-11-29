#pragma once
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "CoreMinimal.h"
class AHALPlayerController;
class FHALDriveTuningSession;
class SWidget;
namespace HALDrivingTuning
{
	TSharedRef<SWidget> MakePanel(AHALPlayerController& Controller, TSharedRef<FHALDriveTuningSession> Session);
}
#endif
