#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALExpandingEnergyArea.h"
#include "../HALEnergyAreaReceiver.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALUltimateEnergy.h"
#include "../HALGameplayTags.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../TestVehiclePawn.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/NetDriver.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/HUD.h"
#include "UObject/UnrealType.h"

namespace
{
	bool HasEnergyDebugText(const APlayerController* PC, const AActor* Target)
	{
		const auto* HUD = PC ? PC->GetHUD() : nullptr;
		const auto* Property = FindFProperty<FArrayProperty>(AHUD::StaticClass(), TEXT("DebugTextList"));
		if (!HUD || !Property) { return false; }
		const auto* Texts = Property->ContainerPtrToValuePtr<TArray<FDebugTextInfo>>(HUD);
		for (const auto& Text : *Texts)
		{ if (Text.SrcActor == Target && Text.DebugText.StartsWith(TEXT("+10.00 Points"))) { return true; } }
		return false;
	}
	class FEnergyNetworkProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		double Deadline = FPlatformTime::Seconds()+100, Complete = -1, EndObserved = -1;
		int32 Stage = 0;
		float EndPoints = -1;
		AHALExpandingEnergyArea *A = nullptr, *B = nullptr;
	public:
		explicit FEnergyNetworkProbe(FAutomationTestBase* InTest) : Test(InTest) {}
		bool Update() override
		{
			if(Complete>0) { return FPlatformTime::Seconds()-Complete>5; }
			if(FPlatformTime::Seconds()>Deadline) { Test->AddError(TEXT("Energy area network timeout: paired listen host/client processes required.")); return true; }
			UWorld* World=nullptr;
			for(const auto& Context:GEngine->GetWorldContexts())
			{ auto* W=Context.World(); if(W && W->IsGameWorld() && (W->GetNetMode()==NM_ListenServer || W->GetNetMode()==NM_Client)) { World=W; break; } }
			if(!World) { return false; }
			const bool Host=World->GetNetMode()==NM_ListenServer;
			AHALPlayerController* PC=nullptr;
			for(auto It=World->GetPlayerControllerIterator();It;++It)
			{ if(auto* C=Cast<AHALPlayerController>(It->Get()); C && C->IsLocalController()) { PC=C; break; } }
			auto* V=PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			auto* ASC=V ? Cast<UHALAbilitySystemComponent>(V->GetAbilitySystemComponent()) : nullptr;
			ATestVehiclePawn* Other=nullptr; UHALAbilitySystemComponent* OtherASC=nullptr;
			for(TActorIterator<ATestVehiclePawn> It(World);It;++It)
			{ if(*It!=V) { Other=*It; OtherASC=Cast<UHALAbilitySystemComponent>(Other->GetAbilitySystemComponent()); if(OtherASC) { break; } } }
			auto* Match=World->GetGameState<AHALMatchGameState>();
			if(!ASC || !OtherASC || !Match || !ASC->IsHealthInitialized() || !OtherASC->IsHealthInitialized()) { return false; }
			if (ASC->GetUltimateEnergyView().FullRechargeSeconds <= 0 || ASC->GetUltimateEnergyView().Cost <= 0
				|| (Host && OtherASC->GetUltimateEnergyView().Cost <= 0)) { return false; }
			auto* OtherState=Cast<APlayerState>(OtherASC->GetOwnerActor());
			const auto Ack=[&](const TCHAR* Name) { return OtherState && OtherState->GetPlayerName()==Name; };
			if(Match->GetMatchPhase()==EHALMatchPhase::WaitingForPlayers)
			{
				if(!Host && Stage==0) { PC->SetName(TEXT("HAL_Energy_Ready")); Stage=-1; }
				if(Host && Ack(TEXT("HAL_Energy_Ready"))) { PC->HALStartMatch(); }
				return false;
			}
			if(Match->GetMatchPhase()!=EHALMatchPhase::Playing) { return false; }
			if (!PC->GetHUD()) { PC->SpawnDefaultHUD(); }
			const float Points=ASC->GetNumericAttribute(UHALUltimateEnergySet::GetEnergyAttribute());
			const float OtherPoints=OtherASC->GetNumericAttribute(UHALUltimateEnergySet::GetEnergyAttribute());
			const bool Active=ASC->HasMatchingGameplayTag(HALGameplayTags::State_Energy_Area);
			const bool OtherActive=OtherASC->HasMatchingGameplayTag(HALGameplayTags::State_Energy_Area);
			if(Host)
			{
				if(Stage==0)
				{
					FPacketSimulationSettings Lag; Lag.PktLag=80; World->GetNetDriver()->SetPacketSimulationSettings(Lag);
					ASC->SetNumericAttributeBase(UHALUltimateEnergySet::GetEnergyAttribute(),50);
					OtherASC->SetNumericAttributeBase(UHALUltimateEnergySet::GetEnergyAttribute(),50); Stage=1;
				}
				else if(Stage==1 && Ack(TEXT("HAL_Energy_Damaged")))
				{
					const auto Spawn=[&]()
					{
						FHALExpandingEnergyAreaConfig C; C.ExpansionSeconds=.25f; C.DurationSeconds=8; C.MaximumRadius=10000; C.HalfHeight=1000;
						const FTransform Pose((V->GetActorLocation()+Other->GetActorLocation())*.5);
						auto* Area=World->SpawnActorDeferred<AHALExpandingEnergyArea>(AHALExpandingEnergyArea::StaticClass(),Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
						if (auto* Debug = FindFProperty<FBoolProperty>(AHALExpandingEnergyArea::StaticClass(),TEXT("bDebugDraw")))
						{ Debug->SetPropertyValue_InContainer(Area,true); }
						Area->ConfigureArea(C); Area->FinishSpawning(Pose); return Area;
					};
					A=Spawn(); B=Spawn();
					Test->TestEqual(TEXT("Spawn does not grant host energy immediately"),ASC->GetNumericAttribute(UHALUltimateEnergySet::GetEnergyAttribute()),Points);
					Test->TestEqual(TEXT("Spawn does not grant remote energy immediately"),OtherASC->GetNumericAttribute(UHALUltimateEnergySet::GetEnergyAttribute()),OtherPoints); Stage=2;
				}
				else if(Stage==2 && Points>=60 && OtherPoints>=60 && Ack(TEXT("HAL_Energy_Pulse")))
				{
					Test->TestTrue(TEXT("Host HUD receives actual energy debug text"),HasEnergyDebugText(PC,V));
					Test->TestTrue(TEXT("Host receives area energy plus natural recharge"),Points>=60.f && Points<=100.f);
					Test->TestTrue(TEXT("Remote owner receives area points on authority"),OtherPoints>=60.f && OtherPoints<=100.f);
					A->Destroy();
					Test->TestEqual(TEXT("Remaining host source retained"),V->FindComponentByClass<UHALEnergyAreaReceiver>()->GetAreaCount(),1);
					Test->TestEqual(TEXT("Remaining client source retained"),Other->FindComponentByClass<UHALEnergyAreaReceiver>()->GetAreaCount(),1); Stage=3;
				}
				else if(Stage==3 && Points>=70 && OtherPoints>=70 && Ack(TEXT("HAL_Energy_Continued"))) { Stage=4; }
				else if(Stage==4 && !Active && !OtherActive && (!IsValid(B) || B->IsActorBeingDestroyed()))
				{ EndPoints=Points; EndObserved=World->GetTimeSeconds(); Stage=5; }
				else if(Stage==5 && World->GetTimeSeconds()-EndObserved>1.5 && Ack(TEXT("HAL_Energy_Ended")))
				{
					Test->TestTrue(TEXT("Natural recharge remains valid after final area expires"),Points>=EndPoints && Points<=HALUltimate::Capacity);
					Test->TestFalse(TEXT("Remote selected energy-area state is gone"),OtherActive);
					Test->TestEqual(TEXT("Host receiver cleared"),V->FindComponentByClass<UHALEnergyAreaReceiver>()->GetAreaCount(),0);
					PC->SetName(TEXT("HAL_Energy_Complete")); Complete=FPlatformTime::Seconds();
				}
			}
			else
			{
				// Energy is owner-only: never require the remote player's private resource on this client.
				if(Stage==-1 && Points>=50 && Points<100 && !Active) { PC->SetName(TEXT("HAL_Energy_Damaged")); Stage=1; }
				else if(Stage==1 && Active && OtherActive && Points>=60 && HasEnergyDebugText(PC,V))
				{
					Test->TestTrue(TEXT("Client receives authority multicast into its real HUD debug list"),HasEnergyDebugText(PC,V));
					Test->TestTrue(TEXT("Owner sees authoritative extra energy"),Points>=60.f && Points<=100.f);
					int32 Areas=0; for(TActorIterator<AHALExpandingEnergyArea> It(World);It;++It)
					{
						if(It->IsActorBeingDestroyed()) { continue; }
						++Areas; Test->TestEqual(TEXT("Area configuration replicated"),It->GetAreaConfig().MaximumRadius,10000.f);
						Test->TestEqual(TEXT("Client reconstructs radius from server clock"),It->GetCurrentRadius(),10000.f);
					}
					Test->TestEqual(TEXT("Both authority fields exist on client"),Areas,2);
					Test->TestEqual(TEXT("Client never authors energy sources"),V->FindComponentByClass<UHALEnergyAreaReceiver>()->GetAreaCount(),0);
					PC->SetName(TEXT("HAL_Energy_Pulse")); Stage=2;
				}
				else if(Stage==2 && Points>=70 && Active && OtherActive) { PC->SetName(TEXT("HAL_Energy_Continued")); Stage=3; }
				else if(Stage==3 && !Active && !OtherActive) { EndPoints=Points; EndObserved=World->GetTimeSeconds(); Stage=4; }
				else if(Stage==4 && World->GetTimeSeconds()-EndObserved>1.5)
				{
					Test->TestTrue(TEXT("Owner resource remains bounded while natural recharge continues"),Points>=EndPoints && Points<=HALUltimate::Capacity);
					PC->SetName(TEXT("HAL_Energy_Ended")); Stage=5;
				}
				else if(Stage==5 && Ack(TEXT("HAL_Energy_Complete"))) { Complete=FPlatformTime::Seconds(); }
			}
			return false;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALEnergyAreaNetworkTest,"HAL.NetworkSmoke.EnergyAreas",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALEnergyAreaNetworkTest::RunTest(const FString& Parameters)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FEnergyNetworkProbe>(this)); return true; }
#endif
