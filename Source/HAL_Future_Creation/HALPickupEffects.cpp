#include "HALPickupEffects.h"
#include "HALGameplayTags.h"
#include "AbilitySystemComponent.h"
#include "HALHealthAttributeSet.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"

namespace
{
	/** Adds the pickup's own visual tag to the tags its base GE already grants, so the tint follows the real effect. */
	void GrantVisual(const TArray<TObjectPtr<UGameplayEffectComponent>>& Components, const FGameplayTag& Visual)
	{
		for (UGameplayEffectComponent* Component : Components)
		{
			if (auto* Tags = Cast<UTargetTagsGameplayEffectComponent>(Component))
			{
				FInheritedTagContainer Granted = Tags->GetConfiguredTargetTagChanges();
				Granted.AddTag(Visual); Tags->SetAndApplyTargetTagChanges(Granted); return;
			}
		}
		checkNoEntry();
	}
}

UHALPickupImpactImmunityEffect::UHALPickupImpactImmunityEffect()
{
	GrantVisual(GEComponents, HALGameplayTags::State_Visual_Pickup_Guard);
}

UHALPickupHealingEffect::UHALPickupHealingEffect()
{
	DurationPolicy = EGameplayEffectDurationType::Instant;
	FGameplayModifierInfo Heal;
	Heal.Attribute = UHALHealthAttributeSet::GetCurrentHPAttribute();
	Heal.ModifierOp = EGameplayModOp::Additive;
	FSetByCallerFloat Amount; Amount.DataTag = HALGameplayTags::Data_Pickup_Healing;
	Heal.ModifierMagnitude = Amount;
	Modifiers.Add(Heal);
}

UHALPickupBoostEffect::UHALPickupBoostEffect()
{
	// Preserve the base GE's granted tags, Avatar scope and one-stack refresh policy.
	check(Modifiers.Num() == 2);
	FSetByCallerFloat Acceleration; Acceleration.DataTag = HALGameplayTags::Data_Pickup_Acceleration;
	Modifiers[0].ModifierMagnitude = Acceleration;
	FSetByCallerFloat Speed; Speed.DataTag = HALGameplayTags::Data_Pickup_Speed;
	Modifiers[1].ModifierMagnitude = Speed;
	GrantVisual(GEComponents, HALGameplayTags::State_Visual_Pickup_Boost);
}

bool UHALPickupBoostEffect::ApplyBoost(UAbilitySystemComponent& ASC, UObject* Source, float Seconds, float Acceleration, float Speed)
{
	auto Context = ASC.MakeEffectContext();
	Context.AddSourceObject(Source);
	const auto Spec = ASC.MakeOutgoingSpec(StaticClass(), 1.f, Context);
	if (!Spec.IsValid()) { return false; }
	Spec.Data->SetDuration(Seconds, true);
	Spec.Data->SetSetByCallerMagnitude(HALGameplayTags::Data_Pickup_Acceleration, Acceleration - 1.f);
	Spec.Data->SetSetByCallerMagnitude(HALGameplayTags::Data_Pickup_Speed, Speed - 1.f);
	return ASC.ApplyGameplayEffectSpecToSelf(*Spec.Data).IsValid();
}
