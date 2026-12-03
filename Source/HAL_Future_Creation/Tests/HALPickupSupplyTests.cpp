#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "../HALPickupPad.h"
#include "../HALSpecialBallPad.h"
#include "../HALMatchBallLifecycle.h"
#include "../HALMatchGameState.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"
#include <limits>

struct FHALPickupSupplyTestAccess
{
	static void Begin(UHALPickupSupply* S) { S->BeginCycle(); }
	static void Deliver(UHALPickupSupply* S) { S->Deliver(); }
	static void ExpireRetry(UHALPickupSupply* S) { S->RetryUntil=-1; }
	static AHALPickupPad* Announced(UHALPickupSupply* S) { return S->AnnouncedPad.Get(); }
	static int32 BagCount(UHALPickupSupply* S) { return S->Bag.Num(); }
	static bool HasTimer(UHALPickupSupply* S) { return S->GetWorld()->GetTimerManager().IsTimerActive(S->Timer); }
	static float Remaining(UHALPickupSupply* S) { return S->GetWorld()->GetTimerManager().GetTimerRemaining(S->Timer); }
	static UClass* Next(UHALPickupSupply* S) { return S->Bag.IsEmpty() ? nullptr : S->Bag.Last().Get(); }
};

namespace
{
	struct FPickupSupplyWorld
	{
		UWorld* World;
		AHALMatchGameState* State;
		UHALPickupSupply* Supply;
		AHALPickupPad *First,*Second;
		TStrongObjectPtr<UHALPickupSupplyDefinition> Config;
		TSoftObjectPtr<UHALPickupSupplyDefinition> Previous;
		FPickupSupplyWorld() : Config(NewObject<UHALPickupSupplyDefinition>())
		{
			auto* Global=GetMutableDefault<UHALPickupSupplySettings>(); Previous=Global->Supply; Global->Supply=Config.Get();
			if (const auto* Stock=GetDefault<UHALMatchBallSettings>()->SpecialBallSupply.LoadSynchronous())
			{ Config->PadMesh=Stock->PadMesh; Config->PadThickness=Stock->PadThickness; }
			if (const auto* Items=Previous.LoadSynchronous()) { Config->PadDiameter=Items->PadDiameter; }
			for (const TCHAR* Name:{TEXT("Healing"),TEXT("Energy"),TEXT("ImpactImmunity"),TEXT("Boost")})
			{
				const FString Path=FString::Printf(TEXT("/Game/Blueprints/Pickups/BP_Pickup_%s.BP_Pickup_%s_C"),Name,Name);
				if (auto* Class=LoadClass<AHALVehiclePickup>(nullptr,*Path)) { Config->PickupPool.Add(Class); }
			}
			const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
				.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false).EnableTraceCollision(true).SetTransactional(false);
			World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL(),false); World->SetBegunPlay(true);
			State=World->SpawnActor<AHALMatchGameState>(); World->SetGameState(State); Supply=State->FindComponentByClass<UHALPickupSupply>();
			Block(FVector(0,0,-20),FVector(4000,4000,20));
			First=World->SpawnActor<AHALPickupPad>(FVector(700,0,0),FRotator::ZeroRotator);
			Second=World->SpawnActor<AHALPickupPad>(FVector(-700,0,0),FRotator::ZeroRotator); Second->RotationOrder=1;
		}
		~FPickupSupplyWorld()
		{
			World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
			GetMutableDefault<UHALPickupSupplySettings>()->Supply=Previous;
		}
		AActor* Block(FVector Center,FVector Extent)
		{
			auto* A=World->SpawnActor<AActor>(); auto* Box=NewObject<UBoxComponent>(A); A->AddInstanceComponent(Box); A->SetRootComponent(Box);
			Box->SetBoxExtent(Extent); Box->SetCollisionProfileName(TEXT("BlockAll")); Box->SetWorldLocation(Center); Box->RegisterComponent(); return A;
		}
		TArray<AHALVehiclePickup*> Items() const
		{
			TArray<AHALVehiclePickup*> Found;
			for (TActorIterator<AHALVehiclePickup> It(World);It;++It) { if (!It->IsActorBeingDestroyed()) { Found.Add(*It); } } return Found;
		}
		bool Ready(FAutomationTestBase* T) const
		{ return T->TestNotNull(TEXT("GameState owns supply"),Supply) && T->TestEqual(TEXT("Four authored pickup classes load"),Config->PickupPool.Num(),4); }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyConfigTest,"HAL.FutureCreation.PickupSupply.ConfigurationAndSharedPlatform",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyConfigTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; }
	TestTrue(TEXT("Defaults valid"),F.Config->IsValid());
	F.Config->FirstDropSeconds=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("NaN clock rejected"),F.Config->IsValid()); F.Config->FirstDropSeconds=15;
	const auto* Stock=GetDefault<UHALMatchBallSettings>()->SpecialBallSupply.LoadSynchronous();
	if (!TestNotNull(TEXT("Existing special-ball supply DA"),Stock)) { return false; }
	const auto* Mesh=F.First->FindComponentByClass<UStaticMeshComponent>();
	TestTrue(TEXT("Same casting mesh"),Mesh->GetStaticMesh()==Stock->PadMesh.Get());
	const FVector Extents=Mesh->GetStaticMesh()->GetBoundingBox().GetExtent()*Mesh->GetComponentScale().GetAbs();
	TestTrue(TEXT("Item pad uses its own visible diameter"),FMath::IsNearlyEqual(2.*FMath::Max(Extents.Y,Extents.Z),double(F.Config->PadDiameter),1.));
	TestEqual(TEXT("Same thickness"),F.Config->PadThickness,Stock->PadThickness);
	TestFalse(TEXT("Platform is nonblocking"),F.First->GetActorEnableCollision());
	TestFalse(TEXT("Supply has no Tick"),F.Supply->PrimaryComponentTick.bCanEverTick);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyCycleTest,"HAL.FutureCreation.PickupSupply.BagsRotationAndOwnedCleanup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyCycleTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; }
	TestFalse(TEXT("Waiting does not schedule drops"),FHALPickupSupplyTestAccess::HasTimer(F.Supply));
	F.State->SetMatchPhase(EHALMatchPhase::Playing);
	TestEqual(TEXT("First warning starts before first due date"),FHALPickupSupplyTestAccess::Remaining(F.Supply),13.5f,.01f);
	F.Supply->SetPlaying(true); TestEqual(TEXT("Repeated start preserves clock"),FHALPickupSupplyTestAccess::Remaining(F.Supply),13.5f,.01f);
	TOptional<EHALVehiclePickupKind> Previous; TSet<EHALVehiclePickupKind> Kinds;
	for (int32 I=0;I<8;++I)
	{
		FHALPickupSupplyTestAccess::Begin(F.Supply); auto* Pad=FHALPickupSupplyTestAccess::Announced(F.Supply);
		if (!TestNotNull(TEXT("One warning chosen"),Pad)) { return false; }
		TestEqual(TEXT("Pads rotate"),Pad,I%2 ? F.Second:F.First);
		FHALPickupSupplyTestAccess::Deliver(F.Supply); auto Items=F.Items();
		if (!TestEqual(TEXT("One item per delivery"),Items.Num(),1)) { return false; }
		const auto Kind=Items[0]->GetPickupConfig().Kind;
		if (I%4==0) { Kinds.Reset(); if (Previous.IsSet()) { TestTrue(TEXT("Bag boundary avoids immediate repeat"),Previous.GetValue()!=Kind); } }
		TestFalse(TEXT("No repeat within four-item bag"),Kinds.Contains(Kind)); Kinds.Add(Kind); Previous=Kind;
		TestEqual(TEXT("Next warning delay"),FHALPickupSupplyTestAccess::Remaining(F.Supply),23.5f,.01f);
		TestFalse(TEXT("Warning clears after delivery"),Pad->GetWarning().bVisible);
		Items[0]->Destroy();
	}
	FHALPickupSupplyTestAccess::Begin(F.Supply); FHALPickupSupplyTestAccess::Deliver(F.Supply);
	auto* Manual=F.World->SpawnActor<AHALVehiclePickup>(FVector(0,1200,150),FRotator::ZeroRotator);
	F.State->SetMatchPhase(EHALMatchPhase::Finished);
	TestFalse(TEXT("End of match stops timer"),FHALPickupSupplyTestAccess::HasTimer(F.Supply));
	auto Remaining=F.Items(); TestEqual(TEXT("Only manual pickup remains"),Remaining.Num(),1);
	TestTrue(TEXT("Manual pickup is not owned by generator"),Remaining.Contains(Manual));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyBlockedTest,"HAL.FutureCreation.PickupSupply.BlockedWarningPreservesBagAndLocation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyBlockedTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; } F.State->SetMatchPhase(EHALMatchPhase::Playing);
	auto* A=F.Block(F.First->GetActorLocation()+FVector(0,0,150),FVector(200,200,100));
	auto* B=F.Block(F.Second->GetActorLocation()+FVector(0,0,150),FVector(200,200,100));
	FHALPickupSupplyTestAccess::Begin(F.Supply);
	TestNull(TEXT("No free site, no warning"),FHALPickupSupplyTestAccess::Announced(F.Supply));
	TestEqual(TEXT("Blocked turn consumes no entry"),FHALPickupSupplyTestAccess::BagCount(F.Supply),4);
	A->Destroy(); B->Destroy(); FHALPickupSupplyTestAccess::Begin(F.Supply);
	auto* Pad=FHALPickupSupplyTestAccess::Announced(F.Supply); if (!TestNotNull(TEXT("Freed site announces"),Pad)) { return false; }
	auto* Class=FHALPickupSupplyTestAccess::Next(F.Supply);
	auto* Late=F.Block(Pad->GetActorLocation()+FVector(0,0,150),FVector(200,200,100));
	FHALPickupSupplyTestAccess::Deliver(F.Supply);
	TestEqual(TEXT("Late blocker prevents hidden overlap spawn"),F.Items().Num(),0);
	TestEqual(TEXT("Announced site does not silently change"),FHALPickupSupplyTestAccess::Announced(F.Supply),Pad);
	FHALPickupSupplyTestAccess::ExpireRetry(F.Supply); FHALPickupSupplyTestAccess::Deliver(F.Supply);
	TestEqual(TEXT("Skipped entry preserved"),FHALPickupSupplyTestAccess::Next(F.Supply),Class);
	Late->Destroy(); FHALPickupSupplyTestAccess::Begin(F.Supply); FHALPickupSupplyTestAccess::Deliver(F.Supply);
	TestEqual(TEXT("Next opportunity delivers the preserved type"),F.Items().Num(),1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyOccupiedTest,"HAL.FutureCreation.PickupSupply.UnclaimedItemsReservePadsAndNoFloorRejects",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyOccupiedTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; } F.State->SetMatchPhase(EHALMatchPhase::Playing);
	for (int32 I=0;I<2;++I) { FHALPickupSupplyTestAccess::Begin(F.Supply); FHALPickupSupplyTestAccess::Deliver(F.Supply); }
	TestEqual(TEXT("One outstanding item per available pad"),F.Items().Num(),2);
	FHALPickupSupplyTestAccess::Begin(F.Supply); FHALPickupSupplyTestAccess::ExpireRetry(F.Supply); FHALPickupSupplyTestAccess::Deliver(F.Supply);
	TestEqual(TEXT("Query-only items still block new drops"),F.Items().Num(),2);
	auto* NoFloor=F.World->SpawnActor<AHALPickupPad>(FVector(5000,0,0),FRotator::ZeroRotator); FVector Center;
	TestFalse(TEXT("No fallback spawn over missing ground"),NoFloor->FindSpawnCenter(140,8,Center));
	F.State->SetMatchPhase(EHALMatchPhase::Finished); TestEqual(TEXT("Owned leftovers reclaimed"),F.Items().Num(),0);
	return true;
}
#endif
