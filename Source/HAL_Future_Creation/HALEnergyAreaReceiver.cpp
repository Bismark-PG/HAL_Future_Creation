#include "HALEnergyAreaReceiver.h"
#include "HALAbilitySystemComponent.h"
#include "HALExpandingEnergyArea.h"
#include "HALHealthAttributeSet.h"
#include "HALUltimateEnergy.h"
#include "TestVehiclePawn.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarHALEnergyAreaLog(TEXT("hal.EnergyAreaLog"), 0,
	TEXT("Log authority area energy grants and actual accepted points. 0=off,1=on."));

UHALEnergyAreaReceiver::UHALEnergyAreaReceiver() { PrimaryComponentTick.bCanEverTick = false; }
bool UHALEnergyAreaReceiver::CanReceive() const
{
	const auto* Vehicle = Cast<ATestVehiclePawn>(GetOwner());
	return Vehicle && Vehicle->HasAuthority() && Vehicle->IsConfigurationValid() && !Vehicle->IsActorBeingDestroyed()
		&& ASC && ASC->GetAvatarActor() == Vehicle && ASC->IsHealthInitialized()
		&& ASC->GetSet<UHALUltimateEnergySet>() && ASC->GetSet<UHALHealthAttributeSet>()
		&& ASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute()) > 0
		&& ASC->GetUltimateEnergyView().FullRechargeSeconds > 0 && ASC->GetUltimateEnergyView().Cost > 0;
}
void UHALEnergyAreaReceiver::Bind(UHALAbilitySystemComponent* InASC)
{
	if (!GetOwner()->HasAuthority() || !InASC || InASC->GetAvatarActor() != GetOwner()
		|| !InASC->GetSet<UHALUltimateEnergySet>() || !InASC->GetSet<UHALHealthAttributeSet>()) { return; }
	if (ASC == InASC) { Rebuild(); return; }
	Unbind(); ASC = InASC;
	HealthChangedHandle = ASC->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetCurrentHPAttribute())
		.AddUObject(this, &ThisClass::HealthChanged);
	Rebuild();
}
void UHALEnergyAreaReceiver::Unbind()
{
	if (GetWorld()) { GetWorld()->GetTimerManager().ClearTimer(PulseTimer); }
	if (ASC)
	{
		ASC->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetCurrentHPAttribute()).Remove(HealthChangedHandle);
		ASC->RemoveActiveGameplayEffect(EffectHandle);
	}
	ASC = nullptr; EffectHandle = {}; HealthChangedHandle.Reset();
}
bool UHALEnergyAreaReceiver::RegisterArea(AActor* Source, const FHALEnergyAreaRecipe& Recipe)
{
	if (!CanReceive() || !IsValid(Source) || Source->IsActorBeingDestroyed() || Source->GetWorld() != GetWorld() || !Recipe.IsValid()) { return false; }
	Sources.Add(Source, Recipe); Source->OnEndPlay.AddUniqueDynamic(this, &ThisClass::SourceEnded);
	Rebuild(); return true;
}
void UHALEnergyAreaReceiver::UnregisterArea(AActor* Source)
{
	if (!GetOwner()->HasAuthority() || !Source || !Sources.Remove(Source)) { return; }
	Source->OnEndPlay.RemoveDynamic(this, &ThisClass::SourceEnded); Rebuild();
}
void UHALEnergyAreaReceiver::Rebuild()
{
	const FHALEnergyAreaRecipe* Best = nullptr;
	for (auto It = Sources.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || It.Key()->IsActorBeingDestroyed()) { It.RemoveCurrent(); continue; }
		const auto& Recipe = It.Value();
		const double Rate = double(Recipe.EnergyPerTick) / Recipe.PeriodSeconds;
		const double BestRate = Best ? double(Best->EnergyPerTick) / Best->PeriodSeconds : -1.;
		if (!Best || Rate > BestRate || (Rate == BestRate && Recipe.PeriodSeconds < Best->PeriodSeconds)) { Best = &Recipe; }
	}
	if (!CanReceive() || !Best)
	{
		GetWorld()->GetTimerManager().ClearTimer(PulseTimer);
		if (ASC) { ASC->RemoveActiveGameplayEffect(EffectHandle); }
		EffectHandle = {}; return;
	}
	if (ASC->GetActiveGameplayEffect(EffectHandle) && AppliedRecipe == *Best
		&& GetWorld()->GetTimerManager().IsTimerActive(PulseTimer)) { return; }
	GetWorld()->GetTimerManager().ClearTimer(PulseTimer);
	ASC->RemoveActiveGameplayEffect(EffectHandle); EffectHandle = {};
	auto Context = ASC->MakeEffectContext(); Context.AddSourceObject(this);
	const auto Spec = ASC->MakeOutgoingSpec(UHALEnergyAreaEffect::StaticClass(), 1.f, Context);
	if (!Spec.IsValid()) { return; }
	EffectHandle = ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
	if (!EffectHandle.IsValid()) { UE_LOG(LogTemp, Error, TEXT("Energy area state GE rejected on %s."), *GetNameSafe(GetOwner())); return; }
	AppliedRecipe = *Best;
	// Entering and switching to a different recipe both wait a full period. No immediate grant.
	GetWorld()->GetTimerManager().SetTimer(PulseTimer, this, &ThisClass::Pulse, AppliedRecipe.PeriodSeconds, true);
}
void UHALEnergyAreaReceiver::Pulse()
{
	if (!CanReceive() || Sources.IsEmpty() || !ASC->GetActiveGameplayEffect(EffectHandle)) { Rebuild(); return; }
	// Settles natural recharge first, respects phase/death/ownership, clamps capacity and refreshes readiness.
	const float Accepted = ASC->GrantUltimateEnergy(AppliedRecipe.EnergyPerTick);
	if (CVarHALEnergyAreaLog.GetValueOnGameThread())
	{
		UE_LOG(LogTemp, Log, TEXT("Energy area pulse: Avatar=%s Sources=%d Requested=%.2f Accepted=%.2f Energy=%.2f"),
			*GetNameSafe(GetOwner()), Sources.Num(), AppliedRecipe.EnergyPerTick, Accepted, ASC->GetUltimateEnergyView().Energy);
	}
#if !UE_BUILD_SHIPPING
	if (Accepted <= 0) { return; }
	AHALExpandingEnergyArea* DebugArea = nullptr;
	for (const auto& Pair : Sources)
	{
		auto* Area = Cast<AHALExpandingEnergyArea>(Pair.Key.Get());
		if (IsValid(Area) && !Area->IsActorBeingDestroyed() && Area->IsDebugDrawEnabled()
			&& Area->GetCurrentRadius() > 0 && (!DebugArea || Area->GetUniqueID() < DebugArea->GetUniqueID())) { DebugArea = Area; }
	}
	if (DebugArea) { DebugArea->NotifyDebugEnergy(GetOwner(), Accepted, ASC->GetUltimateEnergyView().Energy, HALUltimate::Capacity); }
#endif
}
void UHALEnergyAreaReceiver::HealthChanged(const FOnAttributeChangeData& Data) { if (Data.NewValue <= 0) { ClearForOwnerExit(); } }
void UHALEnergyAreaReceiver::SourceEnded(AActor* Actor, EEndPlayReason::Type Reason) { UnregisterArea(Actor); }
void UHALEnergyAreaReceiver::ClearForOwnerExit()
{
	for (const auto& Pair : Sources) { if (auto* Source = Pair.Key.Get()) { Source->OnEndPlay.RemoveDynamic(this, &ThisClass::SourceEnded); } }
	Sources.Reset(); Unbind();
}
void UHALEnergyAreaReceiver::EndPlay(const EEndPlayReason::Type Reason) { ClearForOwnerExit(); Super::EndPlay(Reason); }
