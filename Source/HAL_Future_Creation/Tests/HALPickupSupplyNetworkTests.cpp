#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALPickupPad.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALAbilitySystemComponent.h"
#include "../TestVehiclePawn.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/NetDriver.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"

struct FHALPickupSupplyNetworkAccess
{
	static bool StartFast(UHALPickupSupply* Supply)
	{
		auto* Global=GetMutableDefault<UHALPickupSupplySettings>(); const auto Previous=Global->Supply;
		auto* Stock=Previous.LoadSynchronous(); if (!Stock || !Stock->IsValid() || Stock->PickupPool.IsEmpty()) { return false; }
		Supply->SetPlaying(false);
		auto* Fast=DuplicateObject<UHALPickupSupplyDefinition>(Stock,Supply);
		Fast->FirstDropSeconds=2.f; Fast->DropInterval=3.f; Fast->WarningSeconds=1.f; Fast->BlockedGrace=0.f;
		Global->Supply=Fast; Supply->SetPlaying(true); Global->Supply=Previous;
		return Supply->bRunning;
	}
};

namespace
{
	class FPickupSupplyNetworkRun : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		double Deadline=FPlatformTime::Seconds()+100, Complete=-1;
		int32 Stage=0;
		TOptional<EHALVehiclePickupKind> WarnedKind;
		FVector WarnedPoint=FVector::ZeroVector;
	public:
		explicit FPickupSupplyNetworkRun(FAutomationTestBase* T):Test(T) {}
		bool Update() override
		{
			if (Complete>0) { return FPlatformTime::Seconds()-Complete>3; }
			if (FPlatformTime::Seconds()>Deadline) { Test->AddError(TEXT("Pickup supply requires paired listen host/client; timed out.")); return true; }
			UWorld* World=nullptr;
			for (const auto& C:GEngine->GetWorldContexts())
			{ auto* W=C.World(); if (W && W->IsGameWorld() && (W->GetNetMode()==NM_ListenServer || W->GetNetMode()==NM_Client)) { World=W; break; } }
			if (!World) { return false; }
			const bool Host=World->GetNetMode()==NM_ListenServer;
			AHALPlayerController* PC=nullptr;
			for (auto It=World->GetPlayerControllerIterator();It;++It) { if (auto* P=Cast<AHALPlayerController>(It->Get());P && P->IsLocalController()) { PC=P; break; } }
			if (!PC) { return false; }
			auto* Vehicle=PC ? Cast<ATestVehiclePawn>(PC->GetPawn()):nullptr;
			auto* ASC=Vehicle ? Cast<UHALAbilitySystemComponent>(Vehicle->GetAbilitySystemComponent()):nullptr;
			auto* State=World->GetGameState<AHALMatchGameState>();
			APlayerState* Other=nullptr;
			for (auto It=World->GetPlayerControllerIterator();It;++It) { if (It->Get()!=PC && It->Get()->PlayerState) { Other=It->Get()->PlayerState; break; } }
			if (!Host && State) { for (APlayerState* P:State->PlayerArray) { if (P!=PC->PlayerState) { Other=P; break; } } }
			if (!Vehicle || !ASC || !ASC->IsHealthInitialized() || !State || !Other) { return false; }
			const auto Ack=[&](const TCHAR* Name) { return Other->GetPlayerName()==Name; };
			if (State->GetMatchPhase()==EHALMatchPhase::WaitingForPlayers)
			{
				if (!Host && Stage==0) { PC->SetName(TEXT("HAL_ItemSupply_Ready")); Stage=-1; }
				if (Host && Ack(TEXT("HAL_ItemSupply_Ready"))) { PC->HALStartMatch(); }
				return false;
			}
			TArray<AHALVehiclePickup*> Items;
			for (TActorIterator<AHALVehiclePickup> It(World);It;++It) { if (!It->IsActorBeingDestroyed()) { Items.Add(*It); } }
			TArray<AHALPickupPad*> Pads;
			for (TActorIterator<AHALPickupPad> It(World);It;++It) { if (!It->IsActorBeingDestroyed()) { Pads.Add(*It); } }
			if (Host)
			{
				if (Stage==0)
				{
					FPacketSimulationSettings Lag; Lag.PktLag=80; World->GetNetDriver()->SetPacketSimulationSettings(Lag);
					for (const FVector Offset:{FVector(700,700,0),FVector(-700,-700,0)})
					{
						const FVector P=Vehicle->GetActorLocation()+Offset; FHitResult Ground;
						if (!World->LineTraceSingleByObjectType(Ground,P+FVector(0,0,300),P-FVector(0,0,600),FCollisionObjectQueryParams(ECC_WorldStatic)))
						{ Test->AddError(TEXT("Network fixture needs a floor under both pickup sites.")); return true; }
						auto* Pad=World->SpawnActor<AHALPickupPad>(Ground.ImpactPoint,FRotator::ZeroRotator); Pad->RotationOrder=Pads.Num(); Pads.Add(Pad);
					}
					auto* Supply=State->FindComponentByClass<UHALPickupSupply>();
					if (!Test->TestTrue(TEXT("Independent fast supply starts"),Supply && FHALPickupSupplyNetworkAccess::StartFast(Supply))) { return true; }
					Stage=1;
				}
				else if (Stage==1 && Items.Num()==2 && Ack(TEXT("HAL_ItemSupply_Two")))
				{
					Test->TestTrue(TEXT("Bag supplies distinct kinds"),Items[0]->GetPickupConfig().Kind!=Items[1]->GetPickupConfig().Kind);
					State->SetMatchPhase(EHALMatchPhase::Finished);
					for (const auto* Item:Items) { Test->TestTrue(TEXT("Round end destroys generated leftovers"),Item->IsActorBeingDestroyed()); }
					Stage=2;
				}
				else if (Stage==2 && Ack(TEXT("HAL_ItemSupply_Cleared"))) { PC->SetName(TEXT("HAL_ItemSupply_Complete")); Complete=FPlatformTime::Seconds(); }
			}
			else
			{
				if (Stage==-1 && Pads.Num()==2)
				{
					for (auto* Pad:Pads)
					{
						const auto& Warning=Pad->GetWarning();
						if (!Warning.bVisible) { continue; }
						WarnedKind=Warning.Kind; WarnedPoint=Pad->GetActorLocation();
						Test->TestEqual(TEXT("Warning duration replicates"),Warning.Duration,1.f); Stage=1; break;
					}
				}
				else if (Stage==1 && !Items.IsEmpty())
				{
					Test->TestEqual(TEXT("Delivered kind matches warning"),Items[0]->GetPickupConfig().Kind,WarnedKind.GetValue());
					Test->TestTrue(TEXT("Delivery stays at warned site"),FVector::Dist2D(Items[0]->GetActorLocation(),WarnedPoint)<1.);
					Test->TestFalse(TEXT("Client cannot collect by authoring a transaction"),Items[0]->TryCollect(Vehicle)); Stage=2;
				}
				else if (Stage==2 && Items.Num()==2)
				{
					Test->TestTrue(TEXT("Two authoritative distinct items replicate"),Items[0]->GetPickupConfig().Kind!=Items[1]->GetPickupConfig().Kind);
					PC->SetName(TEXT("HAL_ItemSupply_Two")); Stage=3;
				}
				else if (Stage==3 && State->GetMatchPhase()==EHALMatchPhase::Finished && Items.IsEmpty())
				{
					for (auto* Pad:Pads) { Test->TestFalse(TEXT("Warning cleared with match end"),Pad->GetWarning().bVisible); }
					PC->SetName(TEXT("HAL_ItemSupply_Cleared")); Stage=4;
				}
				else if (Stage==4 && Ack(TEXT("HAL_ItemSupply_Complete"))) { Complete=FPlatformTime::Seconds(); }
			}
			return false;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyNetworkTest,"HAL.NetworkSmoke.PickupSupply",
	EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPickupSupplyNetworkRun>(this)); return true; }
#endif
