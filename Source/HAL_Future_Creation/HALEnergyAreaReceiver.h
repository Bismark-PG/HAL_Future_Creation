#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayEffectTypes.h"
#include "HALEnergyAreaEffect.h"
#include "HALEnergyAreaReceiver.generated.h"

class UHALAbilitySystemComponent;
struct FOnAttributeChangeData;

/** One selected area timer per Avatar. All accepted points go through GrantUltimateEnergy. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALEnergyAreaReceiver : public UActorComponent
{
	GENERATED_BODY()
public:
	UHALEnergyAreaReceiver();
	void Bind(UHALAbilitySystemComponent* InASC);
	void Unbind();
	void ClearForOwnerExit();
	bool RegisterArea(AActor* Source, const FHALEnergyAreaRecipe& Recipe);
	void UnregisterArea(AActor* Source);
	int32 GetAreaCount() const { return Sources.Num(); }
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
	bool CanReceive() const;
	void Rebuild();
	void Pulse();
	void HealthChanged(const FOnAttributeChangeData& Data);
	UFUNCTION() void SourceEnded(AActor* Actor, EEndPlayReason::Type Reason);
	UPROPERTY(Transient) TObjectPtr<UHALAbilitySystemComponent> ASC;
	TMap<TWeakObjectPtr<AActor>, FHALEnergyAreaRecipe> Sources;
	FHALEnergyAreaRecipe AppliedRecipe;
	FActiveGameplayEffectHandle EffectHandle;
	FTimerHandle PulseTimer;
	FDelegateHandle HealthChangedHandle;
};
