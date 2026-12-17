#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALExpandingHealingArea.h"
#include "../HALHealingAreaReceiver.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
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
	bool HasHealingDebugText(const APlayerController* PC, const AActor* Target, float Amount)
	{
		const auto* HUD = PC ? PC->GetHUD() : nullptr;
		const auto* Property = FindFProperty<FArrayProperty>(AHUD::StaticClass(), TEXT("DebugTextList"));
		if (!HUD || !Property) { return false; }
		const auto* Texts = Property->ContainerPtrToValuePtr<TArray<FDebugTextInfo>>(HUD);
		const FString Prefix = FString::Printf(TEXT("+%.2f HP"), Amount);
		for (const auto& Text : *Texts)
		{ if (Text.SrcActor == Target && Text.DebugText.StartsWith(Prefix)) { return true; } }
		return false;
	}
	class FHealingNetworkProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		const float Pulse;
		double Deadline = FPlatformTime::Seconds()+100, Complete = -1, EndObserved = -1;
		int32 Stage = 0;
		float EndHP = -1;
		AHALExpandingHealingArea *A = nullptr, *B = nullptr;
	public:
		explicit FHealingNetworkProbe(FAutomationTestBase* InTest, float InPulse = 5.f) : Test(InTest), Pulse(InPulse) {}
		bool Update() override
		{
			if(Complete>0) { return FPlatformTime::Seconds()-Complete>5; }
			if(FPlatformTime::Seconds()>Deadline) { Test->AddError(TEXT("Healing area network timeout: paired listen host/client processes required.")); return true; }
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
			auto* OtherState=Cast<APlayerState>(OtherASC->GetOwnerActor());
			const auto Ack=[&](const TCHAR* Name) { return OtherState && OtherState->GetPlayerName()==Name; };
			if(Match->GetMatchPhase()==EHALMatchPhase::WaitingForPlayers)
			{
				if(!Host && Stage==0) { PC->SetName(TEXT("HAL_Healing_Ready")); Stage=-1; }
				if(Host && Ack(TEXT("HAL_Healing_Ready"))) { PC->HALStartMatch(); }
				return false;
			}
			if(Match->GetMatchPhase()!=EHALMatchPhase::Playing) { return false; }
			if (!PC->GetHUD()) { PC->SpawnDefaultHUD(); }
			const float HP=ASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute());
			const float OtherHP=OtherASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute());
			const bool Active=ASC->HasMatchingGameplayTag(HALGameplayTags::State_Healing_Area);
			const bool OtherActive=OtherASC->HasMatchingGameplayTag(HALGameplayTags::State_Healing_Area);
			const float FirstHP = 50.f + Pulse;
			const float SecondHP = FirstHP + Pulse;
			if(Host)
			{
				if(Stage==0)
				{
					FPacketSimulationSettings Lag; Lag.PktLag=80; World->GetNetDriver()->SetPacketSimulationSettings(Lag);
					ASC->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),50);
					OtherASC->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),50); Stage=1;
				}
				else if(Stage==1 && Ack(TEXT("HAL_Healing_Damaged")))
				{
					const auto Spawn=[&]()
					{
						FHALExpandingHealingAreaConfig C; C.ExpansionSeconds=.25f; C.DurationSeconds=8; C.MaximumRadius=10000; C.HalfHeight=1000;
						C.Healing.HealPerTick = Pulse;
						const FTransform Pose((V->GetActorLocation()+Other->GetActorLocation())*.5);
						auto* Area=World->SpawnActorDeferred<AHALExpandingHealingArea>(AHALExpandingHealingArea::StaticClass(),Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
						if (auto* Debug = FindFProperty<FBoolProperty>(AHALExpandingHealingArea::StaticClass(),TEXT("bDebugDraw")))
						{ Debug->SetPropertyValue_InContainer(Area,true); }
						Area->ConfigureArea(C); Area->FinishSpawning(Pose); return Area;
					};
					A=Spawn(); B=Spawn();
					Test->TestEqual(TEXT("Host receives no immediate heal"),HP,50.f);
					Test->TestEqual(TEXT("Remote owner receives no immediate heal"),OtherHP,50.f); Stage=2;
				}
				else if(Stage==2 && HP>=FirstHP && OtherHP>=FirstHP && Ack(TEXT("HAL_Healing_Pulse")))
				{
					Test->TestTrue(TEXT("Host HUD receives actual healing debug text"),HasHealingDebugText(PC,V,Pulse));
					Test->TestEqual(TEXT("Host nonstacked first heal"),HP,FirstHP);
					Test->TestEqual(TEXT("Client authority nonstacked first heal"),OtherHP,FirstHP);
					A->Destroy();
					Test->TestEqual(TEXT("Remaining host source retained"),V->FindComponentByClass<UHALHealingAreaReceiver>()->GetAreaCount(),1);
					Test->TestEqual(TEXT("Remaining client source retained"),Other->FindComponentByClass<UHALHealingAreaReceiver>()->GetAreaCount(),1); Stage=3;
				}
				else if(Stage==3 && HP>=SecondHP && OtherHP>=SecondHP && Ack(TEXT("HAL_Healing_Continued"))) { Stage=4; }
				else if(Stage==4 && !Active && !OtherActive && (!IsValid(B) || B->IsActorBeingDestroyed()))
				{ EndHP=HP; EndObserved=World->GetTimeSeconds(); Stage=5; }
				else if(Stage==5 && World->GetTimeSeconds()-EndObserved>1.5 && Ack(TEXT("HAL_Healing_Ended")))
				{
					Test->TestEqual(TEXT("Host has no pulses after final area expires"),HP,EndHP);
					Test->TestEqual(TEXT("Both HP values agree on authority"),OtherHP,HP);
					Test->TestEqual(TEXT("Host receiver cleared"),V->FindComponentByClass<UHALHealingAreaReceiver>()->GetAreaCount(),0);
					PC->SetName(TEXT("HAL_Healing_Complete")); Complete=FPlatformTime::Seconds();
				}
			}
			else
			{
				if(Stage==-1 && HP==50 && OtherHP==50 && !Active) { PC->SetName(TEXT("HAL_Healing_Damaged")); Stage=1; }
				else if(Stage==1 && Active && OtherActive && HP>=FirstHP && OtherHP>=FirstHP && HasHealingDebugText(PC,V,Pulse))
				{
					Test->TestTrue(TEXT("Client receives authority multicast into its real HUD debug list"),HasHealingDebugText(PC,V,Pulse));
					Test->TestEqual(TEXT("Owning client receives one pulse"),HP,FirstHP);
					int32 Areas=0; for(TActorIterator<AHALExpandingHealingArea> It(World);It;++It)
					{
						if(It->IsActorBeingDestroyed()) { continue; }
						++Areas; Test->TestEqual(TEXT("Area configuration replicated"),It->GetAreaConfig().MaximumRadius,10000.f);
						Test->TestEqual(TEXT("Healing amount replicated"),It->GetAreaConfig().Healing.HealPerTick,Pulse);
						Test->TestEqual(TEXT("Client reconstructs radius from server clock"),It->GetCurrentRadius(),10000.f);
					}
					Test->TestEqual(TEXT("Both authority fields exist on client"),Areas,2);
					Test->TestEqual(TEXT("Client never authors healing sources"),V->FindComponentByClass<UHALHealingAreaReceiver>()->GetAreaCount(),0);
					PC->SetName(TEXT("HAL_Healing_Pulse")); Stage=2;
				}
				else if(Stage==2 && HP>=SecondHP && Active && OtherActive) { PC->SetName(TEXT("HAL_Healing_Continued")); Stage=3; }
				else if(Stage==3 && !Active && !OtherActive) { EndHP=HP; EndObserved=World->GetTimeSeconds(); Stage=4; }
				else if(Stage==4 && World->GetTimeSeconds()-EndObserved>1.5)
				{
					Test->TestEqual(TEXT("Client HP stays fixed after replicated removal"),HP,EndHP);
					PC->SetName(TEXT("HAL_Healing_Ended")); Stage=5;
				}
				else if(Stage==5 && Ack(TEXT("HAL_Healing_Complete"))) { Complete=FPlatformTime::Seconds(); }
			}
			return false;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALHealingAreaNetworkTest,"HAL.NetworkSmoke.HealingAreas",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALHealingAreaNetworkTest::RunTest(const FString& Parameters)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHealingNetworkProbe>(this)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFractionalHealingNetworkTest,"HAL.NetworkSmoke.PositiveArea.FractionalHealing",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALFractionalHealingNetworkTest::RunTest(const FString& Parameters)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHealingNetworkProbe>(this,3.75f)); return true; }
#endif
