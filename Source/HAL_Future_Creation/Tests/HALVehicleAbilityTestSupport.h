#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "../TestVehiclePawn.h"
#include "../VehicleDefinition.h"
#include "../HALGameplayTags.h"
#include "../HALMatchAudio.h"
#include "../HALMovementBoostAbility.h"
#include "../HALImpactImmunityAbility.h"
#include "UObject/UnrealType.h"

struct FHALVehicleAbilityTestAccess
{
	// Consume the mixer entry in a transient test world so a repeated event cannot hide behind its cooldown.
	static bool TakeShot(const AActor* Source, EHALMatchSound Id)
	{
		auto* Mixer = HALSound::Get(Source);
		return Mixer && Mixer->LastShot.Remove(UHALMatchAudio::FVoiceKey(Source, Id)) != 0;
	}
	static constexpr float BattleTopNetworkSpinRate = 540.f;
	static constexpr float BattleTopNetworkSteeringMultiplier = 1.3f;
	static void Pedals(ATestVehiclePawn& Pawn, float Throttle, float Brake)
	{
		Pawn.CurrentInputCommand.Throttle = Throttle;
		Pawn.CurrentInputCommand.Brake = Brake;
		Pawn.PushInputCommand();
	}
	static FHALVehicleAbilityConfig Config(TSubclassOf<UGameplayAbility> Ability)
	{
		FHALVehicleAbilityConfig C; C.Version=EHALVehicleAbilityVersion::VehicleDefinitionV1;
		auto& G=C.Grants.AddDefaulted_GetRef(); G.Ability=Ability; G.InputTag=HALGameplayTags::Input_Ability_Primary; return C;
	}
	static void UseDefinition(ATestVehiclePawn* Pawn,UVehicleDefinition* Definition)
	{ FindFProperty<FObjectProperty>(Pawn->GetClass(),TEXT("Definition"))->SetObjectPropertyValue_InContainer(Pawn,Definition); }
	static UVehicleDefinition* Configure(ATestVehiclePawn* Pawn,TSubclassOf<UGameplayAbility> Ability,FName Name=NAME_None)
	{
		// Only a spawned instance receives a transient copy. Never modifies a BP/CDO or saved DA.
		auto* D=DuplicateObject<UVehicleDefinition>(Pawn->GetVehicleDefinition(),GetTransientPackage(),Name);
		D->SetFlags(RF_Transient); D->ClearFlags(RF_Public|RF_Standalone); D->Abilities=Config(Ability); UseDefinition(Pawn,D); return D;
	}
	static void RuntimeConfig(ATestVehiclePawn* Pawn,const FHALVehicleAbilityConfig& C) { Pawn->RuntimeAbilities=C; }
	/** Old GAS fixtures explicitly exercise the PlayerState fallback, regardless of the saved car's current production skill. */
	static void UseLegacyAbilities(ATestVehiclePawn* Pawn)
	{
		if(!Pawn||!Pawn->GetVehicleDefinition()) { return; }
		auto* D=DuplicateObject<UVehicleDefinition>(Pawn->GetVehicleDefinition(),GetTransientPackage());
		D->SetFlags(RF_Transient); D->ClearFlags(RF_Public|RF_Standalone); D->Abilities={};
		UseDefinition(Pawn,D); RuntimeConfig(Pawn,D->Abilities);
	}
};
#endif
