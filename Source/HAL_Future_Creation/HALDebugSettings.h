#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "HALDebugSettings.generated.h"

class ABasicBallActor;
class UHALMovementBoostEffect;
class AHALBombActor;
class AHALExpandingSlipperyArea;
class AHALExpandingHealingArea;
class AHALExpandingEnergyArea;
class AHALExpandingBoostArea;

/** Development helpers reference authored content; they never replace its tuned values. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "HAL Debug"))
class HAL_FUTURE_CREATION_API UHALDebugSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UHALDebugSettings();
	UPROPERTY(Config, EditAnywhere, Category="Boost Area") TSoftClassPtr<AHALExpandingBoostArea> DefaultBoostAreaClass;
	UPROPERTY(Config, EditAnywhere, Category="Boost Area", meta=(ClampMin="0", ClampMax="5000", Units="cm")) float BoostAreaForwardDistance = 350.f;
	/** Server-selected energy area class; debug clients never submit a class or location. */
	UPROPERTY(Config, EditAnywhere, Category="Energy Area") TSoftClassPtr<AHALExpandingEnergyArea> DefaultEnergyAreaClass;
	UPROPERTY(Config, EditAnywhere, Category="Energy Area", meta=(ClampMin="0", ClampMax="5000", Units="cm")) float EnergyAreaForwardDistance = 350.f;
	/** Development-only native or authored healing area; authority chooses class and position. */
	UPROPERTY(Config, EditAnywhere, Category="Healing Area") TSoftClassPtr<AHALExpandingHealingArea> DefaultHealingAreaClass;
	UPROPERTY(Config, EditAnywhere, Category="Healing Area", meta=(ClampMin="0", ClampMax="5000", Units="cm")) float HealingAreaForwardDistance = 350.f;
	/** Authority-selected native area or authored Blueprint child; its defaults are preserved. */
	UPROPERTY(Config, EditAnywhere, Category="Slippery Area") TSoftClassPtr<AHALExpandingSlipperyArea> DefaultSlipperyAreaClass;
	UPROPERTY(Config, EditAnywhere, Category="Slippery Area", meta=(ClampMin="0", ClampMax="5000", Units="cm")) float SlipperyAreaForwardDistance = 350.f;

	/** Authority-selected GE. Native five-second default; an optional authored child can tune it. */
	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	TSoftClassPtr<UHALMovementBoostEffect> MovementBoostEffectClass;

	UPROPERTY(Config, EditAnywhere, Category = "Ball")
	TSoftClassPtr<ABasicBallActor> DefaultBallClass;

	/** Development only. Native bomb by default; optional lightweight Blueprint prefab. */
	UPROPERTY(Config, EditAnywhere, Category="Bomb") TSoftClassPtr<AHALBombActor> DefaultBombClass;
	UPROPERTY(Config, EditAnywhere, Category="Bomb", meta=(ClampMin="1", ClampMax="5000", Units="cm")) float BombForwardDistance = 350;
	UPROPERTY(Config, EditAnywhere, Category="Bomb", meta=(ClampMin="0", ClampMax="1000", Units="cm")) float BombHeightOffset = 100;

	/** Horizontal distance from the current vehicle root, along its actual heading. */
	UPROPERTY(Config, EditAnywhere, Category = "Ball", meta = (ClampMin = "1", Units = "cm"))
	float BallForwardDistance = 350.0f;

	/** World-up offset from the vehicle root; the Free ball falls normally after spawning. */
	UPROPERTY(Config, EditAnywhere, Category = "Ball", meta = (ClampMin = "0", Units = "cm"))
	float BallHeightOffset = 100.0f;
};
