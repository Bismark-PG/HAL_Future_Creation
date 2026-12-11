#include "HALHookComponent.h"
#include "HALHookThrow.h"
#include "HALHookThrowAbility.h"
#include "HALVehiclePressAim.h"
#include "HALAbilitySystemComponent.h"
#include "HALGameplayTags.h"
#include "HALPlayerState.h"
#include "TestVehiclePawn.h"
#include "ArcadeVehicleMovementComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "HAL/IConsoleManager.h"

namespace
{
	bool HookInputLogEnabled()
	{ const auto* C=IConsoleManager::Get().FindConsoleVariable(TEXT("hal.HookLog")); return C&&C->GetInt()!=0; }
}

UHALHookComponent::UHALHookComponent() { PrimaryComponentTick.bCanEverTick=false; SetIsReplicatedByDefault(true); }
void UHALHookComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{ Super::GetLifetimeReplicatedProps(OutLifetimeProps); DOREPLIFETIME(UHALHookComponent,OwnedHook); DOREPLIFETIME(UHALHookComponent,CapturingHook); }
bool UHALHookComponent::Claim(AHALHookThrow& Hook)
{ if(!GetOwner()->HasAuthority()||IsValid(CapturingHook)) { return false; } CapturingHook=&Hook; GetOwner()->ForceNetUpdate(); return true; }
void UHALHookComponent::ReleaseClaim(AHALHookThrow& Hook)
{ if(GetOwner()->HasAuthority()&&CapturingHook==&Hook) { CapturingHook=nullptr; GetOwner()->ForceNetUpdate(); } }
void UHALHookComponent::SetOwnedHook(AHALHookThrow* Hook)
{ if(GetOwner()->HasAuthority()) { OwnedHook=Hook; GetOwner()->ForceNetUpdate(); } }
bool UHALHookComponent::BlocksActions() const { return IsValid(OwnedHook)&&OwnedHook->LocksCaster(); }
bool UHALHookComponent::IsPrimaryFor(const UHALAbilitySystemComponent& ASC) const
{
	return ASC.GetActivatableAbilities().ContainsByPredicate([this](const FGameplayAbilitySpec& Spec)
	{
		return Spec.SourceObject == GetOwner() && !Spec.PendingRemove && Spec.Ability && Spec.Ability->IsA<UHALHookThrowAbility>()
			&& Spec.GetDynamicSpecSourceTags().HasTagExact(HALGameplayTags::Input_Ability_Primary);
	});
}

bool UHALHookComponent::RequestCast()
{
	const auto* Car = Cast<ATestVehiclePawn>(GetOwner());
	if (!Car || !Car->IsLocallyControlled() || BlocksActions()) { return false; }
	if (++NextCastSequence == 0) { ++NextCastSequence; }
	if (Car->HasAuthority()) { return ActivateCast(NextCastSequence, INDEX_NONE, MIN_int16); }

	const auto* Movement = Car->FindComponentByClass<UArcadeVehicleMovementComponent>();
	const auto Status = Movement ? Movement->GetMovementEffectStatus() : FHALMovementStatus{};
	ServerRequestCast(NextCastSequence, Status.bReady ? Status.ServerFrame : INDEX_NONE, HALVehicleAim::EncodeYaw(Car->GetActorForwardVector()));
	return true;
}

void UHALHookComponent::ServerRequestCast_Implementation(uint32 Sequence,int32 PressFrame,int16 PressYaw)
{
	ActivateCast(Sequence, PressFrame, PressYaw);
}

bool UHALHookComponent::ActivateCast(uint32 Sequence,int32 PressFrame,int16 PressYaw)
{
	auto* Car = Cast<ATestVehiclePawn>(GetOwner());
	const auto* PS = Car ? Car->GetPlayerState<AHALPlayerState>() : nullptr;
	auto* ASC = PS ? PS->GetHALAbilitySystemComponent() : nullptr;
	if (!Car || !Car->HasAuthority() || !Cast<APlayerController>(Car->GetController()) || Car->GetController()->GetPawn() != Car
		|| !ASC || !PS->AreVehicleAbilitiesReady(Car) || !IsPrimaryFor(*ASC)
		|| !FVehicleNetInputData::IsNewerSequence(Sequence, LastCastController.Get() == Car->GetController() ? LastCastSequence : 0)) { return false; }
	LastCastController = Car->GetController();
	LastCastSequence = Sequence;
	double Offset = 0.;
	const auto* Movement = Car->FindComponentByClass<UArcadeVehicleMovementComponent>();
	const auto* Body = Cast<UPrimitiveComponent>(Car->GetRootComponent());
	if (!Car->IsLocallyControlled() && Movement && Body)
	{
		const auto Status = Movement->GetMovementEffectStatus();
		Offset = HALVehicleAim::ValidateYaw(PressYaw, PressFrame, Body->GetForwardVector(), Body->GetPhysicsAngularVelocityInRadians(),
			Status.bReady ? Status.ServerFrame : INDEX_NONE, GetDefault<UPhysicsSettings>()->AsyncFixedTimeStepSize, PS->GetPingInMilliseconds());
	}
	TGuardValue<double> CastBearing(PressYawOffset, Offset);
	UE_CLOG(HookInputLogEnabled(), LogTemp, Log, TEXT("Hook press owner=%s yaw=%d frame=%d acceptedOffset=%.2f"), *Car->GetName(), int32(PressYaw), PressFrame, Offset);
	return ASC->TryActivateAbilityInput(HALGameplayTags::Input_Ability_Primary);
}

bool UHALHookComponent::BlocksActionsOn(const AActor* Actor)
{ const auto* C=Actor?Actor->FindComponentByClass<UHALHookComponent>():nullptr; return C&&C->BlocksActions(); }
void UHALHookComponent::ObserveSteering(float Value)
{
	const auto* P=Cast<APawn>(GetOwner());
	if(!P||!P->IsLocallyControlled()||!IsValid(OwnedHook)||OwnedHook->GetPhase()!=EHALHookPhase::Choosing) { LocalChoice.Invalidate(); return; }
	if(LocalChoice!=OwnedHook->GetActivation()) { LocalChoice=OwnedHook->GetActivation(); LastSentDirection=2; }
	if(!FMath::IsFinite(Value)||Value<-1||Value>1||FMath::IsNearlyEqual(Value,LastSentDirection,.01f)) { return; }
	LastSentDirection=Value; ++NextDirectionSequence; if(!NextDirectionSequence) { ++NextDirectionSequence; }
	UE_CLOG(HookInputLogEnabled(),LogTemp,Log,TEXT("Hook input Owner=%s Authority=%d Activation=%s Sequence=%u Value=%.2f"),*GetNameSafe(GetOwner()),GetOwner()->HasAuthority(),*LocalChoice.ToString(),NextDirectionSequence,Value);
	ServerDirection(LocalChoice,NextDirectionSequence,Value);
}
void UHALHookComponent::ServerDirection_Implementation(FGuid Activation,uint32 Sequence,float Value)
{
	const auto* P=Cast<APawn>(GetOwner());
	if(!P||!Cast<APlayerController>(P->GetController())||P->GetController()->GetPawn()!=P||!IsValid(OwnedHook)) { return; }
	UE_CLOG(HookInputLogEnabled(),LogTemp,Log,TEXT("Hook authority direction Owner=%s Activation=%s Sequence=%u Value=%.2f Phase=%d"),*GetNameSafe(GetOwner()),*Activation.ToString(),Sequence,Value,int32(OwnedHook->GetPhase()));
	OwnedHook->AcceptDirection(Activation,Sequence,Value);
}
void UHALHookComponent::NotifyExternalLaunch() { if(IsValid(OwnedHook)) { OwnedHook->Interrupt(false); } }
void UHALHookComponent::ClearForOwnerExit()
{
	if(!GetOwner()->HasAuthority()) { return; }
	if(IsValid(OwnedHook)) { OwnedHook->Interrupt(true); }
	if(IsValid(CapturingHook)) { CapturingHook->TargetLost(); }
	OwnedHook=CapturingHook=nullptr;
}
void UHALHookComponent::EndPlay(EEndPlayReason::Type Reason) { ClearForOwnerExit(); Super::EndPlay(Reason); }
