#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "HALEnergyAreaEffect.generated.h"

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALEnergyAreaRecipe
{
	GENERATED_BODY()
	/** Additional ultimate points per completed period; independent of natural recharge. */
	UPROPERTY(EditAnywhere, Category="Energy", meta=(ClampMin="0.01", ClampMax="100")) float EnergyPerTick = 10.f;
	UPROPERTY(EditAnywhere, Category="Energy", meta=(ClampMin="0.1", ClampMax="60", Units="s")) float PeriodSeconds = 1.f;
	bool IsValid() const;
	bool operator==(const FHALEnergyAreaRecipe& Other) const { return EnergyPerTick == Other.EnergyPerTick && PeriodSeconds == Other.PeriodSeconds; }
};

/** Avatar-scoped area state only. Grants use the ASC's existing resource transaction, not a raw GE modifier. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALEnergyAreaEffect : public UGameplayEffect
{
	GENERATED_BODY()
public:
	UHALEnergyAreaEffect();
};
