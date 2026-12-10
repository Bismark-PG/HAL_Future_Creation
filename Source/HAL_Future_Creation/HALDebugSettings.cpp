#include "HALDebugSettings.h"
#include "HALMovementBoostEffect.h"
#include "HALBombActor.h"
#include "HALExpandingSlipperyArea.h"
#include "HALExpandingHealingArea.h"
#include "HALExpandingEnergyArea.h"
#include "HALExpandingBoostArea.h"

UHALDebugSettings::UHALDebugSettings()
{
	MovementBoostEffectClass = UHALMovementBoostEffect::StaticClass();
	DefaultBombClass = AHALBombActor::StaticClass();
	DefaultSlipperyAreaClass = AHALExpandingSlipperyArea::StaticClass();
	DefaultHealingAreaClass = AHALExpandingHealingArea::StaticClass();
	DefaultEnergyAreaClass = AHALExpandingEnergyArea::StaticClass();
	DefaultBoostAreaClass = AHALExpandingBoostArea::StaticClass();
}
