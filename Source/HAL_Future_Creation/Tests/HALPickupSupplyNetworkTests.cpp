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
		auto* Stock=GetDefault<UHALPickupSupplySettings>()->Supply.LoadSynchronous(); if (!Stock || !Stock->IsValid() || Stock->PickupPool.IsEmpty()) { return false; }
		Supply->SetPlaying(false);
		auto* Fast=DuplicateObject<UHALPickupSupplyDefinition>(Stock,Supply);
		Fast->FirstDropSeconds=2.f; Fast->DropInterval=3.f; Fast->FlightSeconds=1.f; Fast->BlockedGrace=1.f;
		// The net-test map has no arena entry: run directly, landing around the two players.
		Supply->Settings=Fast; Supply->Random.Initialize(7); Supply->bRunning=true; Supply->ScheduleCycle(Fast->FirstDropSeconds);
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
		int32 LastItemCount=0, LastPhase=INDEX_NONE, ReportedStage=INDEX_NONE;
		const TCHAR* Role=TEXT("WaitingForWorld");
		TWeakObjectPtr<AHALVehiclePickup> Watched;
		FVector WatchedPoint=FVector::ZeroVector;
	public:
		explicit FPickupSupplyNetworkRun(FAutomationTestBase* T):Test(T) {}
		bool Update() override
		{
			if (Complete>0) { return FPlatformTime::Seconds()-Complete>3; }
			if (FPlatformTime::Seconds()>Deadline)
			{
				Test->AddError(FString::Printf(TEXT("Pickup supply timeout: Role=%s Stage=%d Phase=%d Items=%d; requires paired listen host/client."),
					Role,Stage,LastPhase,LastItemCount)); return true;
			}
			UWorld* World=nullptr;
			for (const auto& C:GEngine->GetWorldContexts())
			{ auto* W=C.World(); if (W && W->IsGameWorld() && (W->GetNetMode()==NM_ListenServer || W->GetNetMode()==NM_Client)) { World=W; break; } }
			if (!World) { return false; }
			const bool Host=World->GetNetMode()==NM_ListenServer;
			Role=Host ? TEXT("Host") : TEXT("Client");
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
			LastPhase=static_cast<int32>(State->GetMatchPhase());
			const auto Ack=[&](const TCHAR* Name) { return Other->GetPlayerName()==Name; };
			if (State->GetMatchPhase()==EHALMatchPhase::WaitingForPlayers)
			{
				if (!Host && Stage==0) { PC->SetName(TEXT("HAL_ItemSupply_Ready")); Stage=-1; }
				if (Host && Ack(TEXT("HAL_ItemSupply_Ready"))) { PC->HALStartMatch(); }
				return false;
			}
			TArray<AHALVehiclePickup*> Items;
			for (TActorIterator<AHALVehiclePickup> It(World);It;++It) { if (!It->IsActorBeingDestroyed()) { Items.Add(*It); } }
			LastItemCount=Items.Num();
			if (ReportedStage!=Stage)
			{
				UE_LOG(LogTemp,Display,TEXT("Pickup supply probe: Role=%s Stage=%d Phase=%d Items=%d"),Role,Stage,LastPhase,LastItemCount);
				ReportedStage=Stage;
			}
			if (Host)
			{
				if (Stage==0)
				{
					FPacketSimulationSettings Lag; Lag.PktLag=80; World->GetNetDriver()->SetPacketSimulationSettings(Lag);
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
				if (Stage==-1 && !Items.IsEmpty() && Items[0]->IsInFlight())
				{
					Watched=Items[0]; WatchedPoint=Items[0]->GetActorLocation();
					Test->TestEqual(TEXT("Flight time replicates"),Items[0]->GetDelivery().Seconds,1.f);
					Test->TestTrue(TEXT("Throw starts away from the landing spot"),FVector::Dist2D(Items[0]->GetDelivery().Origin,WatchedPoint)>1000.);
					Test->TestFalse(TEXT("Client cannot collect by authoring a transaction"),Items[0]->TryCollect(Vehicle)); Stage=1;
				}
				else if (Stage==1 && Watched.IsValid() && !Watched->IsInFlight())
				{
					Test->TestTrue(TEXT("Lands where its cue was"),FVector::Dist2D(Watched->GetActorLocation(),WatchedPoint)<1.); Stage=2;
				}
				else if (Stage==2 && Items.Num()==2)
				{
					Test->TestTrue(TEXT("Two authoritative distinct items replicate"),Items[0]->GetPickupConfig().Kind!=Items[1]->GetPickupConfig().Kind);
					PC->SetName(TEXT("HAL_ItemSupply_Two")); Stage=3;
				}
				else if (Stage==3 && State->GetMatchPhase()==EHALMatchPhase::Finished && Items.IsEmpty())
				{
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
