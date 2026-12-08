#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALVehiclePickup.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
#include "../HALUltimateEnergy.h"
#include "../HALGameplayTags.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../TestVehiclePawn.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/NetDriver.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"

namespace
{
	class FPickupNetworkProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		double Deadline = FPlatformTime::Seconds()+100, Complete = -1, Started = -1;
		int32 Stage = 0;
		int32 LastPhase = INDEX_NONE;
		const TCHAR* WaitingFor = TEXT("network world");
		TArray<TWeakObjectPtr<AHALVehiclePickup>> Items;
	public:
		explicit FPickupNetworkProbe(FAutomationTestBase* InTest) : Test(InTest) {}
		bool Update() override
		{
			if (Complete>0) { return FPlatformTime::Seconds()-Complete>3; }
			if (FPlatformTime::Seconds()>Deadline)
			{
				Test->AddError(FString::Printf(TEXT("Pickup network timeout: Stage=%d Phase=%d WaitingFor=%s; paired listen host and client are required."),Stage,LastPhase,WaitingFor)); return true;
			}
			UWorld* World=nullptr;
			for (const auto& Context:GEngine->GetWorldContexts())
			{ auto* W=Context.World(); if(W && W->IsGameWorld() && (W->GetNetMode()==NM_ListenServer || W->GetNetMode()==NM_Client)) { World=W; break; } }
			if (!World) { WaitingFor=TEXT("network world"); return false; }
			const bool Host=World->GetNetMode()==NM_ListenServer;
			AHALPlayerController* PC=nullptr;
			for (auto It=World->GetPlayerControllerIterator();It;++It)
			{ if (auto* P=Cast<AHALPlayerController>(It->Get()); P && P->IsLocalController()) { PC=P; break; } }
			auto* V=PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			auto* ASC=V ? Cast<UHALAbilitySystemComponent>(V->GetAbilitySystemComponent()) : nullptr;
			ATestVehiclePawn* Other=nullptr; UHALAbilitySystemComponent* OtherASC=nullptr;
			for (TActorIterator<ATestVehiclePawn> It(World);It;++It)
			// Other players' controllers are server/owner-only. Their PlayerState is replicated
			// to this client and identifies the remote vehicle without requiring that controller.
			{ if (*It!=V && It->GetPlayerState()) { Other=*It; OtherASC=Cast<UHALAbilitySystemComponent>(Other->GetAbilitySystemComponent()); if (OtherASC) { break; } } }
			auto* Match=World->GetGameState<AHALMatchGameState>();
			if (!ASC || !OtherASC || !Match) { WaitingFor=TEXT("both player-state ASCs and match state"); return false; }
			LastPhase=static_cast<int32>(Match->GetMatchPhase());
			if (!ASC->IsHealthInitialized() || !OtherASC->IsHealthInitialized()) { WaitingFor=TEXT("both health initializations"); return false; }
			if (ASC->GetUltimateEnergyView().Cost<=0 || (Host && OtherASC->GetUltimateEnergyView().Cost<=0))
			{ WaitingFor=TEXT("configured ultimate energy costs"); return false; }
			auto* OtherState=Cast<APlayerState>(OtherASC->GetOwnerActor());
			const auto Ack=[&](const TCHAR* Name) { return OtherState && OtherState->GetPlayerName()==Name; };
			if (Match->GetMatchPhase()==EHALMatchPhase::WaitingForPlayers)
			{
				WaitingFor=TEXT("peer readiness and match start");
				if (!Host && Stage==0) { PC->SetName(TEXT("HAL_Pickup_Ready")); Stage=-1; }
				if (Host && Ack(TEXT("HAL_Pickup_Ready"))) { PC->HALStartMatch(); }
				return false;
			}
			if (Match->GetMatchPhase()!=EHALMatchPhase::Playing) { WaitingFor=TEXT("Playing phase"); return false; }
			WaitingFor=TEXT("pickup replication or peer stage acknowledgment");
			const auto Buffed=[](const UHALAbilitySystemComponent* A)
			{ return A->HasMatchingGameplayTag(HALGameplayTags::State_Movement_Boost) && A->HasMatchingGameplayTag(HALGameplayTags::State_Combat_ImpactImmune); };
			if (Host)
			{
				if (Stage==0)
				{
					FPacketSimulationSettings Lag; Lag.PktLag=80; World->GetNetDriver()->SetPacketSimulationSettings(Lag);
					for (auto* A:{ASC,OtherASC})
					{ A->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),70); A->SetNumericAttributeBase(UHALUltimateEnergySet::GetEnergyAttribute(),40); }
					for (int32 I=0;I<8;++I)
					{
						FHALVehiclePickupConfig C; C.Kind=static_cast<EHALVehiclePickupKind>(I%4); C.DurationSeconds=2.f;
						const FTransform Pose(V->GetActorLocation()+FVector(I*350,0,1500));
						auto* Item=World->SpawnActorDeferred<AHALVehiclePickup>(AHALVehiclePickup::StaticClass(),Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
						Item->ConfigurePickup(C); Item->FinishSpawning(Pose); Items.Add(Item);
					} Stage=1;
				}
				else if (Stage==1 && Ack(TEXT("HAL_Pickup_Visible")))
				{
					for (int32 I=0;I<Items.Num();++I)
					{
						auto* Item=Items[I].Get(); auto* Target=I<4 ? V : Other;
						Item->SetActorLocation(Target->GetActorLocation());
						Test->TestTrue(TEXT("Actual chassis overlap consumes item on server"),Item->IsCollected());
						Test->TestFalse(TEXT("Second vehicle cannot claim the same item"),Item->TryCollect(I<4 ? Other : V));
					}
					Test->TestEqual(TEXT("Host heals exactly once"),ASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute()),95.f);
					Test->TestEqual(TEXT("Remote heals exactly once on authority"),OtherASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute()),95.f);
					Test->TestTrue(TEXT("Both receive their own timed effects"),Buffed(ASC)&&Buffed(OtherASC));
					Started=World->GetTimeSeconds(); Stage=2;
				}
				else if (Stage==2 && Ack(TEXT("HAL_Pickup_Applied"))) { Stage=3; }
				else if (Stage==3 && World->GetTimeSeconds()-Started>2.5 && !Buffed(ASC) && !Buffed(OtherASC) && Ack(TEXT("HAL_Pickup_Expired")))
				{
					Test->TestFalse(TEXT("Host boost expired"),ASC->HasMatchingGameplayTag(HALGameplayTags::State_Movement_Boost));
					Test->TestFalse(TEXT("Remote immunity expired"),OtherASC->HasMatchingGameplayTag(HALGameplayTags::State_Combat_ImpactImmune));
					PC->SetName(TEXT("HAL_Pickup_Complete")); Complete=FPlatformTime::Seconds();
				}
			}
			else
			{
				if (Stage==-1)
				{
					int32 Count=0;
					for (TActorIterator<AHALVehiclePickup> It(World);It;++It)
					{
						if (It->IsCollected()) { continue; } ++Count;
						Test->TestEqual(TEXT("Client pickup query disabled"),It->GetPickupBounds()->GetCollisionEnabled(),ECollisionEnabled::NoCollision);
						Test->TestFalse(TEXT("Client cannot author pickup transaction"),It->TryCollect(V));
					}
					if (Count==8) { PC->SetName(TEXT("HAL_Pickup_Visible")); Stage=1; }
				}
				else if (Stage==1 && Buffed(ASC) && Buffed(OtherASC)
					&& ASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute())==95.f && ASC->GetUltimateEnergyView().Energy>=65.f)
				{
					Test->TestEqual(TEXT("Client sees host authoritative heal"),OtherASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute()),95.f);
					Test->TestTrue(TEXT("Owner receives extra energy through existing replication"),ASC->GetUltimateEnergyView().Energy<=100.f);
					PC->SetName(TEXT("HAL_Pickup_Applied")); Stage=2;
				}
				else if (Stage==2 && !ASC->HasMatchingGameplayTag(HALGameplayTags::State_Movement_Boost)
					&& !ASC->HasMatchingGameplayTag(HALGameplayTags::State_Combat_ImpactImmune)
					&& !OtherASC->HasMatchingGameplayTag(HALGameplayTags::State_Movement_Boost)
					&& !OtherASC->HasMatchingGameplayTag(HALGameplayTags::State_Combat_ImpactImmune))
				{
					int32 Remaining=0; for (TActorIterator<AHALVehiclePickup> It(World);It;++It) { ++Remaining; }
					Test->TestEqual(TEXT("Consumed actors removed on client"),Remaining,0);
					PC->SetName(TEXT("HAL_Pickup_Expired")); Stage=3;
				}
				else if (Stage==3 && Ack(TEXT("HAL_Pickup_Complete"))) { Complete=FPlatformTime::Seconds(); }
			}
			return false;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupNetworkTest,"HAL.NetworkSmoke.VehiclePickups",
	EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPickupNetworkProbe>(this)); return true; }
#endif
