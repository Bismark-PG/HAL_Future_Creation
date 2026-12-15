// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL_Future_Creation.h"
#include "Misc/NetworkVersion.h"
#include "Modules/ModuleManager.h"
#if WITH_EDITOR
#include "HALVehicleStatusFXSettings.h"
#include "HALImpactBurstSettings.h"
#include "HALBallComicFXSettings.h"
#include "HALVehicleDoodleStatusComponent.h"
#include "HALStandConfettiCannon.h"
#include "GameDelegates.h"
#endif

class FHALFutureCreationModule : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override
	{
		FDefaultGameModuleImpl::StartupModule();
		// Flight samples distinguish a loose ball from a shot even before the state property arrives.
		// Keep room discovery and the native handshake on the same wire-format version.
		FNetworkVersion::RegisterNetworkCustomVersion(FGuid(0x1A9C6634, 0x46A0402B, 0xAE4CE657, 0x9634C008),
			2, 2, TEXT("HALBallFlight"));
		// Hook press RPC and replicated lateral geometry must agree on both ends of a LAN match.
		FNetworkVersion::RegisterNetworkCustomVersion(FGuid(0xA6B64B71, 0x24D84E47, 0x90F11E5D, 0xCA827D5A),
			1, 1, TEXT("HALHookCast"));
		// The damage pulse and pad warning carry the venue colour and delivery outcome.
		FNetworkVersion::RegisterNetworkCustomVersion(FGuid(0xC0A1494A, 0x64954B81, 0xBB8E1B52, 0x2F5EC5E9),
			1, 1, TEXT("HALArenaResponse"));
#if WITH_EDITOR
		CookHandle = FGameDelegates::Get().GetModifyCookDelegate().AddLambda(
			[](TConstArrayView<const ITargetPlatform*>, TArray<FName>& Packages, TArray<FName>& NeverCook)
			{
				TArray<FName> Roots; FString Error;
				if (!GetDefault<UHALVehicleStatusFXSettings>()->CollectCookPackages(Roots, Error))
				{ UE_LOG(LogTemp, Error, TEXT("Status FX cook configuration invalid: %s"), *Error); return; }
				if (!GetDefault<UHALImpactBurstSettings>()->CollectCookPackages(Roots, Error))
				{ UE_LOG(LogTemp, Error, TEXT("Impact burst cook configuration invalid: %s"), *Error); return; }
				if (!GetDefault<UHALBallComicFXSettings>()->CollectCookPackages(Roots, Error))
				{ UE_LOG(LogTemp, Error, TEXT("Ball comic FX cook configuration invalid: %s"), *Error); return; }
				if (!GetDefault<UHALVehicleDoodleStatusSettings>()->CollectCookPackages(Roots, Error))
				{ UE_LOG(LogTemp, Error, TEXT("Vehicle doodle status cook configuration invalid: %s"), *Error); return; }
				if (!GetDefault<UHALStandShowSettings>()->CollectCookPackages(Roots, Error))
				{ UE_LOG(LogTemp, Error, TEXT("Grandstand show cook configuration invalid: %s"), *Error); return; }
				for (const FName Root : Roots)
				{
					if (NeverCook.Contains(Root)) { UE_LOG(LogTemp, Error, TEXT("Status FX catalog %s is also marked NeverCook."), *Root.ToString()); }
					else { Packages.AddUnique(Root); }
				}
			});
#endif
	}
	virtual void ShutdownModule() override
	{
#if WITH_EDITOR
		FGameDelegates::Get().GetModifyCookDelegate().Remove(CookHandle);
#endif
		FDefaultGameModuleImpl::ShutdownModule();
	}
private:
#if WITH_EDITOR
	FDelegateHandle CookHandle;
#endif
};

IMPLEMENT_PRIMARY_GAME_MODULE(FHALFutureCreationModule, HAL_Future_Creation, "HAL_Future_Creation");
