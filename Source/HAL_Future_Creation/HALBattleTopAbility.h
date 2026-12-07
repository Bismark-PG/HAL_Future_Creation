#pragma once

#include "HALVehicleUltimateAbility.h"
#include "Engine/DataAsset.h"
#include "GameplayEffect.h"
#include "HALImpactTypes.h"
#include "HALBattleTopFXTypes.h"
#include "HALMatchAudio.h"
#include "HALBattleTopAbility.generated.h"

/** Battle Top gameplay and skill-specific visual tuning. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALBattleTopConfig : public UHALSoundProfile
{
	GENERATED_BODY()
public:
	static constexpr float DefaultSpinRate = 900.f;
	UPROPERTY(EditAnywhere, Category="Timing", meta=(Units="s", ClampMin="0.1", ClampMax="30")) float DurationSeconds = 5.f;
	/** Player steering torque while spinning. 1 uses the vehicle's ordinary steering. */
	UPROPERTY(EditAnywhere, Category="Handling", meta=(ClampMin="0.5", ClampMax="2.0"))
	float SteeringMultiplier = 1.f;
	/** Legacy serialized value; recharge is authored on the vehicle. */
	UPROPERTY() float CooldownSeconds = 20.f;
	UPROPERTY(EditAnywhere, Category="Contact", meta=(ClampMin="0", ClampMax="100")) float ContactDamage = 5.f;
	UPROPERTY(EditAnywhere, Category="Contact", meta=(Units="s",ClampMin="0.05",ClampMax="10")) float TargetCooldownSeconds = .8f;
	UPROPERTY(EditAnywhere, Category="Contact") EHALImpactTier ContactTier = EHALImpactTier::Medium;
	UPROPERTY(EditAnywhere, Category="Contact") EHALImpactPushPreset ContactPush = EHALImpactPushPreset::Long;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(ClampMin="0", ClampMax="2")) float WallReboundScale = 1.15f;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="cm/s", ClampMin="1", ClampMax="6000")) float WallMinimumIncomingSpeed = 250.f;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="cm/s", ClampMin="1", ClampMax="6000")) float WallMaximumReboundSpeed = 2400.f;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="s", ClampMin="0.05", ClampMax="1")) float WallContactRearmSeconds = .15f;
	UPROPERTY(EditAnywhere, Category="Ball", meta=(Units="cm/s", ClampMin="1", ClampMax="12000")) float HeldBallSpeed = 4000.f;
	UPROPERTY(EditAnywhere, Category="Ball", meta=(Units="cm/s", ClampMin="1", ClampMax="12000")) float FreeBallSpeed = 3800.f;
	UPROPERTY(EditAnywhere, Category="Ball", meta=(Units="cm/s", ClampMin="1", ClampMax="12000")) float MaximumBallSpeed = 6000.f;
	/** Cosmetic angular speed. Snapshotted at activation for owners and observers. */
	UPROPERTY(EditAnywhere, Category="Presentation", meta=(Units="deg/s", ClampMin="90", ClampMax="2160"))
	float SpinRate = DefaultSpinRate;
	UPROPERTY(EditAnywhere, Category="Presentation", meta=(Units="s",ClampMin="0",ClampMax="2")) float SpinEnterSeconds = .15f;
	UPROPERTY(EditAnywhere, Category="Presentation", meta=(Units="s",ClampMin="0",ClampMax="2")) float SpinExitSeconds = .2f;
	UPROPERTY(EditAnywhere, Category="Presentation") FHALBattleTopFXConfig FX;
	float ResolveSpinRate() const { return FMath::IsFinite(SpinRate) ? FMath::Clamp(SpinRate, 90.f, 2160.f) : DefaultSpinRate; }
	bool Validate(FString& Error) const;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

UCLASS()
class UHALBattleTopEffect : public UGameplayEffect
{
	GENERATED_BODY()
public:
	UHALBattleTopEffect();
};

UCLASS()
class UHALBattleTopCooldownEffect : public UGameplayEffect
{
	GENERATED_BODY()
public:
	UHALBattleTopCooldownEffect();
};

UCLASS()
class HAL_FUTURE_CREATION_API UHALBattleTopAbility : public UHALVehicleUltimateAbility
{
	GENERATED_BODY()
public:
	UHALBattleTopAbility();
	virtual bool CanActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags,
		FGameplayTagContainer* OptionalRelevantTags) const override;
	virtual EHALUltimateStart StartUltimate(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
protected:
	UPROPERTY(EditDefaultsOnly, Category="Battle Top") TObjectPtr<UHALBattleTopConfig> SkillConfig;
private:
	UHALBattleTopConfig* GetSkillConfig() const;
};
