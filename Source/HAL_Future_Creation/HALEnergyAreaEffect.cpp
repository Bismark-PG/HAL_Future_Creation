#include "HALEnergyAreaEffect.h"
#include "HALGameplayTags.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "GameplayEffectComponents/AssetTagsGameplayEffectComponent.h"

bool FHALEnergyAreaRecipe::IsValid() const
{
	return FMath::IsFinite(EnergyPerTick) && EnergyPerTick >= .01f && EnergyPerTick <= 100.f
		&& FMath::IsFinite(PeriodSeconds) && PeriodSeconds >= .1f && PeriodSeconds <= 60.f;
}
UHALEnergyAreaEffect::UHALEnergyAreaEffect()
{
	DurationPolicy = EGameplayEffectDurationType::Infinite;
	StackingType = EGameplayEffectStackingType::None;
	FInheritedTagContainer Granted; Granted.AddTag(HALGameplayTags::State_Energy_Area);
	auto* Grant = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("EnergyAreaGrantedTags"));
	GEComponents.Add(Grant); Grant->SetAndApplyTargetTagChanges(Granted);
	FInheritedTagContainer Asset; Asset.AddTag(HALGameplayTags::Effect_Scope_Avatar); Asset.AddTag(HALGameplayTags::Effect_Energy_Area);
	auto* Scope = CreateDefaultSubobject<UAssetTagsGameplayEffectComponent>(TEXT("EnergyAreaAssetTags"));
	GEComponents.Add(Scope); Scope->SetAndApplyAssetTagChanges(Asset);
}
