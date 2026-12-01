#include "HALPickupEffects.h"
#include "HALGameplayTags.h"
#include "HALHealthAttributeSet.h"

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
}
