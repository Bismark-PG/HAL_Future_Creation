#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayEffectTypes.h"
#include "HALBoostAreaEffect.h"
#include "HALBoostAreaReceiver.generated.h"

class UHALAbilitySystemComponent;
struct FOnAttributeChangeData;

/** Takes the maximum boost per channel across areas, owns exactly one effect handle. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALBoostAreaReceiver : public UActorComponent
{
	GENERATED_BODY()
public:
	UHALBoostAreaReceiver();
	void Bind(UHALAbilitySystemComponent* InASC);
	void Unbind();
	void ClearForOwnerExit();
	bool RegisterArea(AActor* Source, const FHALBoostAreaRecipe& Recipe);
	void UnregisterArea(AActor* Source);
	int32 GetAreaCount() const { return Sources.Num(); }
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
	bool CanReceive() const;
	void Rebuild();
	void HealthChanged(const FOnAttributeChangeData& Data);
	UFUNCTION() void SourceEnded(AActor* Actor, EEndPlayReason::Type Reason);
	UPROPERTY(Transient) TObjectPtr<UHALAbilitySystemComponent> ASC;
	TMap<TWeakObjectPtr<AActor>, FHALBoostAreaRecipe> Sources;
	FHALBoostAreaRecipe AppliedRecipe;
	FActiveGameplayEffectHandle EffectHandle;
	FDelegateHandle HealthChangedHandle;
};
