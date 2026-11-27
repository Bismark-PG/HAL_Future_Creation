#include "HALPlayerController.h"
#include "HALDebugSettings.h"
#include "HALExpandingEnergyArea.h"
#include "TestVehiclePawn.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"

void AHALPlayerController::HALSpawnEnergyArea()
{
#if !UE_BUILD_SHIPPING
	if (!IsLocalController()) { return; }
	if (HasAuthority()) { ServerSpawnDebugEnergyArea_Implementation(); }
	else { ServerSpawnDebugEnergyArea(); }
#endif
}

void AHALPlayerController::ServerSpawnDebugEnergyArea_Implementation()
{
#if !UE_BUILD_SHIPPING
	const auto* Vehicle = Cast<ATestVehiclePawn>(GetPawn());
	const auto* Settings = GetDefault<UHALDebugSettings>();
	AHALExpandingEnergyArea* Area = nullptr;
	FString Message;
	if (!HasAuthority() || GetNetMode() == NM_Client || !IsValid(Vehicle)
		|| Vehicle->GetController() != this || !Vehicle->IsConfigurationValid())
	{
		Message = TEXT("HALSpawnEnergyArea: no valid possessed vehicle.");
	}
	else if (!FMath::IsFinite(Settings->EnergyAreaForwardDistance)
		|| Settings->EnergyAreaForwardDistance < 0 || Settings->EnergyAreaForwardDistance > 5000)
	{
		Message = TEXT("HALSpawnEnergyArea: invalid forward distance in Project Settings > HAL Debug > Energy Area.");
	}
	else
	{
		auto* Class = Settings->DefaultEnergyAreaClass.LoadSynchronous();
		const FVector Forward = Vehicle->GetActorForwardVector().GetSafeNormal2D();
		if (!Class || !Class->IsChildOf(AHALExpandingEnergyArea::StaticClass())
			|| Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
			|| !Class->GetDefaultObject<AHALExpandingEnergyArea>()->GetAreaConfig().IsValid())
		{
			Message = TEXT("HALSpawnEnergyArea: missing/invalid area class or defaults in HAL Debug; no fallback spawned.");
		}
		else if (Forward.IsNearlyZero())
		{
			Message = TEXT("HALSpawnEnergyArea: vehicle has no horizontal heading.");
		}
		else
		{
			FActorSpawnParameters Params;
			Params.Owner = PlayerState;
			Params.Instigator = GetPawn();
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			const FVector Location = Vehicle->GetActorLocation() + Forward * Settings->EnergyAreaForwardDistance;
			Area = GetWorld()->SpawnActor<AHALExpandingEnergyArea>(Class, Location, FRotator::ZeroRotator, Params);
			if (IsValid(Area))
			{
				const auto& Config = Area->GetAreaConfig();
				Message = FString::Printf(TEXT("HALSpawnEnergyArea: Spawned=%s Class=%s Location=%s Expansion=%.2fs Hold=%.2fs MaxRadius=%.1fcm"),
					*Area->GetName(), *Class->GetName(), *Location.ToCompactString(),
					Config.ExpansionSeconds, Config.DurationSeconds, Config.MaximumRadius);
			}
			else { Message = TEXT("HALSpawnEnergyArea: spawn failed."); }
		}
	}
	UE_LOG(LogTemp, Display, TEXT("%s"), *Message);
	ClientDebugEnergyAreaResult(Message, IsValid(Area));
#endif
}

void AHALPlayerController::ClientDebugEnergyAreaResult_Implementation(const FString& Message, bool bSuccess)
{
#if !UE_BUILD_SHIPPING
	if (!HasAuthority()) { UE_LOG(LogTemp, Display, TEXT("%s"), *Message); }
	if (GEngine) { GEngine->AddOnScreenDebugMessage(INDEX_NONE, 5.f, bSuccess ? FColor::Green : FColor::Yellow, Message); }
#endif
}
