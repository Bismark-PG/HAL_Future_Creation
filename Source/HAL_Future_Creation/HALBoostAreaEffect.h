#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "HALBoostAreaEffect.generated.h"

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALBoostAreaRecipe
{
	GENERATED_BODY()
	/** Driving acceleration, not an immediate velocity impulse. */
	UPROPERTY(EditAnywhere, Category="Boost", meta=(ClampMin="1", ClampMax="3")) float AccelerationMultiplier = 1.5f;
	UPROPERTY(EditAnywhere, Category="Boost", meta=(ClampMin="1", ClampMax="3")) float SpeedLimitMultiplier = 1.25f;
	bool IsValid() const;
	bool operator==(const FHALBoostAreaRecipe& Other) const = default;
};

/** Holds the pickup boost at full duration until the last area releases the vehicle. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALBoostAreaEffect : public UGameplayEffect
{
	GENERATED_BODY()
public:
	UHALBoostAreaEffect();
};
