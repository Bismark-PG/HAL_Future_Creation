#include "HALBoostAreaEffect.h"
#include "HALMovementAttributeSet.h"
#include "HALGameplayTags.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "GameplayEffectComponents/AssetTagsGameplayEffectComponent.h"

bool FHALBoostAreaRecipe::IsValid() const
{
	return FMath::IsFinite(AccelerationMultiplier) && AccelerationMultiplier >= 1 && AccelerationMultiplier <= 3
		&& FMath::IsFinite(SpeedLimitMultiplier) && SpeedLimitMultiplier >= 1 && SpeedLimitMultiplier <= 3;
}

UHALBoostAreaEffect::UHALBoostAreaEffect()
{
	DurationPolicy = EGameplayEffectDurationType::Infinite;
	FGameplayModifierInfo Acceleration;
	Acceleration.Attribute = UHALMovementAttributeSet::GetAccelerationMultiplierDeltaAttribute();
	Acceleration.ModifierOp = EGameplayModOp::Additive;
	FSetByCallerFloat AccelerationAmount; AccelerationAmount.DataTag = HALGameplayTags::Data_Movement_BoostAreaAcceleration;
	Acceleration.ModifierMagnitude = AccelerationAmount; Modifiers.Add(Acceleration);
	FGameplayModifierInfo Speed;
	Speed.Attribute = UHALMovementAttributeSet::GetSpeedLimitMultiplierDeltaAttribute();
	Speed.ModifierOp = EGameplayModOp::Additive;
	FSetByCallerFloat SpeedAmount; SpeedAmount.DataTag = HALGameplayTags::Data_Movement_BoostAreaSpeed;
	Speed.ModifierMagnitude = SpeedAmount; Modifiers.Add(Speed);
	FInheritedTagContainer Granted;
	Granted.AddTag(HALGameplayTags::State_Movement_Boost);
	Granted.AddTag(HALGameplayTags::State_Movement_BoostArea);
	Granted.AddTag(HALGameplayTags::State_Visual_Pickup_Boost);
	auto* Grant = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("BoostAreaGrantedTags"));
	GEComponents.Add(Grant); Grant->SetAndApplyTargetTagChanges(Granted);
	FInheritedTagContainer Asset;
	Asset.AddTag(HALGameplayTags::Effect_Scope_Avatar);
	Asset.AddTag(HALGameplayTags::Effect_Movement_BoostArea);
	auto* Scope = CreateDefaultSubobject<UAssetTagsGameplayEffectComponent>(TEXT("BoostAreaAssetTags"));
	GEComponents.Add(Scope); Scope->SetAndApplyAssetTagChanges(Asset);
}
