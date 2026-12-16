#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "HALImpactImmunityEffects.h"
#include "HALMovementBoostEffect.h"
#include "HALPickupEffects.generated.h"

/** Instant restoration, clamped by the existing health AttributeSet. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALPickupHealingEffect : public UGameplayEffect
{
	GENERATED_BODY()
public:
	UHALPickupHealingEffect();
};

/** Separate definition from skill immunity: items refresh only their own duration. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALPickupImpactImmunityEffect : public UHALImpactImmunityEffect
{
	GENERATED_BODY()
public:
	UHALPickupImpactImmunityEffect();
};

/** Same movement pipeline, separate stacking family from skill boost. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALPickupBoostEffect : public UHALMovementBoostEffect
{
	GENERATED_BODY()
public:
	UHALPickupBoostEffect();
	static bool ApplyBoost(UAbilitySystemComponent& ASC, UObject* Source, float Seconds, float Acceleration, float Speed);
};
