#include "HALPlayerController.h"
#include "HALDebugSettings.h"
#include "HALExpandingBoostArea.h"
#include "TestVehiclePawn.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"

void AHALPlayerController::HALSpawnBoostArea()
{
#if !UE_BUILD_SHIPPING
	if (!IsLocalController()) { return; }
	if (HasAuthority()) { ServerSpawnDebugBoostArea_Implementation(); }
	else { ServerSpawnDebugBoostArea(); }
#endif
}

void AHALPlayerController::ServerSpawnDebugBoostArea_Implementation()
{
#if !UE_BUILD_SHIPPING
	const auto* Vehicle = Cast<ATestVehiclePawn>(GetPawn());
	const auto* Settings = GetDefault<UHALDebugSettings>();
	AHALExpandingBoostArea* Area = nullptr;
	FString Message;
	if (!HasAuthority() || GetNetMode() == NM_Client || !IsValid(Vehicle)
		|| Vehicle->GetController() != this || !Vehicle->IsConfigurationValid())
	{
		Message = TEXT("HALSpawnBoostArea: no valid possessed vehicle.");
	}
	else if (!FMath::IsFinite(Settings->BoostAreaForwardDistance)
		|| Settings->BoostAreaForwardDistance < 0 || Settings->BoostAreaForwardDistance > 5000)
	{
		Message = TEXT("HALSpawnBoostArea: invalid forward distance in Project Settings > HAL Debug > Boost Area.");
	}
	else
	{
		auto* Class = Settings->DefaultBoostAreaClass.LoadSynchronous();
		const FVector Forward = Vehicle->GetActorForwardVector().GetSafeNormal2D();
		if (!Class || !Class->IsChildOf(AHALExpandingBoostArea::StaticClass())
			|| Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
			|| !Class->GetDefaultObject<AHALExpandingBoostArea>()->GetAreaConfig().IsValid())
		{
			Message = TEXT("HALSpawnBoostArea: missing/invalid area class or defaults in HAL Debug; no fallback spawned.");
		}
		else if (Forward.IsNearlyZero())
		{
			Message = TEXT("HALSpawnBoostArea: vehicle has no horizontal heading.");
		}
		else
		{
			FActorSpawnParameters Params;
			Params.Owner = PlayerState;
			Params.Instigator = GetPawn();
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			const FVector Location = Vehicle->GetActorLocation() + Forward * Settings->BoostAreaForwardDistance;
			Area = GetWorld()->SpawnActor<AHALExpandingBoostArea>(Class, Location, FRotator::ZeroRotator, Params);
			if (IsValid(Area))
			{
				const auto& Config = Area->GetAreaConfig();
				Message = FString::Printf(TEXT("HALSpawnBoostArea: Spawned=%s Class=%s Location=%s Expansion=%.2fs Hold=%.2fs MaxRadius=%.1fcm"),
					*Area->GetName(), *Class->GetName(), *Location.ToCompactString(),
					Config.ExpansionSeconds, Config.DurationSeconds, Config.MaximumRadius);
			}
			else { Message = TEXT("HALSpawnBoostArea: spawn failed."); }
		}
	}
	UE_LOG(LogTemp, Display, TEXT("%s"), *Message);
	ClientDebugBoostAreaResult(Message, IsValid(Area));
#endif
}

void AHALPlayerController::ClientDebugBoostAreaResult_Implementation(const FString& Message, bool bSuccess)
{
#if !UE_BUILD_SHIPPING
	if (!HasAuthority()) { UE_LOG(LogTemp, Display, TEXT("%s"), *Message); }
	if (GEngine) { GEngine->AddOnScreenDebugMessage(INDEX_NONE, 5.f, bSuccess ? FColor::Green : FColor::Yellow, Message); }
#endif
}
