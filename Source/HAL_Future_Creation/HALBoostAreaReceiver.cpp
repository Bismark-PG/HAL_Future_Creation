#include "HALBoostAreaReceiver.h"
#include "HALAbilitySystemComponent.h"
#include "HALGameplayTags.h"
#include "HALPickupEffects.h"
#include "HALHealthAttributeSet.h"
#include "HALMovementAttributeSet.h"
#include "TestVehiclePawn.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarHALBoostAreaLog(TEXT("hal.BoostAreaLog"), 0,
	TEXT("Log authority selected acceleration/speed boost area multipliers. 0=off,1=on."));

UHALBoostAreaReceiver::UHALBoostAreaReceiver() { PrimaryComponentTick.bCanEverTick = false; }
bool UHALBoostAreaReceiver::CanReceive() const
{
	const auto* Vehicle = Cast<ATestVehiclePawn>(GetOwner());
	return Vehicle && Vehicle->HasAuthority() && Vehicle->IsConfigurationValid() && !Vehicle->IsActorBeingDestroyed()
		&& ASC && ASC->GetAvatarActor() == Vehicle && ASC->IsHealthInitialized()
		&& ASC->GetSet<UHALMovementAttributeSet>() && ASC->GetSet<UHALHealthAttributeSet>()
		&& ASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute()) > 0;
}
void UHALBoostAreaReceiver::Bind(UHALAbilitySystemComponent* InASC)
{
	if (!GetOwner()->HasAuthority() || !InASC || InASC->GetAvatarActor() != GetOwner()
		|| !InASC->GetSet<UHALMovementAttributeSet>() || !InASC->GetSet<UHALHealthAttributeSet>()) { return; }
	if (ASC == InASC) { Rebuild(); return; }
	Unbind(); ASC = InASC;
	HealthChangedHandle = ASC->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetCurrentHPAttribute())
		.AddUObject(this, &ThisClass::HealthChanged);
	Rebuild();
}
void UHALBoostAreaReceiver::Unbind()
{
	if (ASC)
	{
		ASC->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetCurrentHPAttribute()).Remove(HealthChangedHandle);
		ASC->RemoveActiveGameplayEffect(EffectHandle);
	}
	ASC = nullptr; HeldSeconds = 0.f; EffectHandle = {}; HealthChangedHandle.Reset();
}
bool UHALBoostAreaReceiver::RegisterArea(AActor* Source, const FHALBoostAreaRecipe& Recipe, float DurationSeconds)
{
	if (!FMath::IsFinite(DurationSeconds) || DurationSeconds < .01f || DurationSeconds > 120.f) { return false; }
	if (!CanReceive() || !IsValid(Source) || Source->IsActorBeingDestroyed() || Source->GetWorld() != GetWorld() || !Recipe.IsValid()) { return false; }
	Sources.Add(Source, FSource{Recipe, DurationSeconds}); Source->OnEndPlay.AddUniqueDynamic(this, &ThisClass::SourceEnded);
	Rebuild(); return true;
}
void UHALBoostAreaReceiver::UnregisterArea(AActor* Source)
{
	if (!GetOwner()->HasAuthority() || !Source || !Sources.Remove(Source)) { return; }
	Source->OnEndPlay.RemoveDynamic(this, &ThisClass::SourceEnded); Rebuild();
}
float UHALBoostAreaReceiver::GetHeldBoostSeconds() const
{
	return ASC && ASC->GetActiveGameplayEffect(EffectHandle) ? HeldSeconds : 0.f;
}
void UHALBoostAreaReceiver::Rebuild()
{
	float Longest = 0.f;
	FHALBoostAreaRecipe Selected; Selected.AccelerationMultiplier = Selected.SpeedLimitMultiplier = 1;
	for (auto It = Sources.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || It.Key()->IsActorBeingDestroyed()) { It.RemoveCurrent(); continue; }
		Longest = FMath::Max(Longest, It.Value().DurationSeconds);
		Selected.AccelerationMultiplier = FMath::Max(Selected.AccelerationMultiplier, It.Value().Recipe.AccelerationMultiplier);
		Selected.SpeedLimitMultiplier = FMath::Max(Selected.SpeedLimitMultiplier, It.Value().Recipe.SpeedLimitMultiplier);
	}
	if (!CanReceive() || Sources.IsEmpty())
	{
		// Only a live vehicle leaving its last field starts the countdown. Death/unbind never grant a new buff.
		const float Remaining = GetHeldBoostSeconds();
		if (ASC) { ASC->RemoveActiveGameplayEffect(EffectHandle); }
		EffectHandle = {}; HeldSeconds = 0.f;
		if (Remaining > 0.f && CanReceive())
		{
			UHALPickupBoostEffect::ApplyBoost(*ASC, this, Remaining,
				AppliedRecipe.AccelerationMultiplier, AppliedRecipe.SpeedLimitMultiplier);
		}
		return;
	}
	// Keep the timer full without reapplying a replicated GE on every 20 ms area sample.
	HeldSeconds = Longest;
	if (ASC->GetActiveGameplayEffect(EffectHandle) && AppliedRecipe == Selected) { return; }
	// Replace only the timed pickup layer. Skill boosts use a different GE definition.
	FGameplayEffectQuery Pickup;
	Pickup.EffectDefinition = UHALPickupBoostEffect::StaticClass();
	ASC->RemoveActiveEffects(Pickup);
	ASC->RemoveActiveGameplayEffect(EffectHandle); EffectHandle = {};
	auto Context = ASC->MakeEffectContext(); Context.AddSourceObject(this);
	const auto Spec = ASC->MakeOutgoingSpec(UHALBoostAreaEffect::StaticClass(), 1.f, Context);
	if (!Spec.IsValid()) { return; }
	Spec.Data->SetSetByCallerMagnitude(HALGameplayTags::Data_Movement_BoostAreaAcceleration, Selected.AccelerationMultiplier - 1);
	Spec.Data->SetSetByCallerMagnitude(HALGameplayTags::Data_Movement_BoostAreaSpeed, Selected.SpeedLimitMultiplier - 1);
	EffectHandle = ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
	if (!EffectHandle.IsValid()) { UE_LOG(LogTemp, Error, TEXT("Boost area GE rejected on %s."), *GetNameSafe(GetOwner())); return; }
	AppliedRecipe = Selected;
	if (CVarHALBoostAreaLog.GetValueOnGameThread())
	{
		UE_LOG(LogTemp, Log, TEXT("Boost area: Avatar=%s Sources=%d Acceleration=%.2f SpeedLimit=%.2f"),
			*GetNameSafe(GetOwner()), Sources.Num(), Selected.AccelerationMultiplier, Selected.SpeedLimitMultiplier);
	}
}
void UHALBoostAreaReceiver::HealthChanged(const FOnAttributeChangeData& Data) { if (Data.NewValue <= 0) { ClearForOwnerExit(); } }
void UHALBoostAreaReceiver::SourceEnded(AActor* Actor, EEndPlayReason::Type Reason) { UnregisterArea(Actor); }
void UHALBoostAreaReceiver::ClearForOwnerExit()
{
	for (const auto& Pair : Sources) { if (auto* Source = Pair.Key.Get()) { Source->OnEndPlay.RemoveDynamic(this, &ThisClass::SourceEnded); } }
	Sources.Reset(); Unbind();
}
void UHALBoostAreaReceiver::EndPlay(const EEndPlayReason::Type Reason) { ClearForOwnerExit(); Super::EndPlay(Reason); }
