#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "../HALPickupPad.h"
#include "../HALMatchBallLifecycle.h"
#include "../HALMatchGameState.h"
#include "../BasicBallActor.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"
#include <limits>

struct FHALPickupSupplyTestAccess
{
	static void Begin(UHALPickupSupply* S) { S->BeginCycle(); }
	static void Launch(UHALPickupSupply* S) { S->Launch(); }
	static void ExpireRetry(UHALPickupSupply* S) { S->RetryUntil=-1; }
	static int32 BagCount(UHALPickupSupply* S) { return S->Bag.Num(); }
	static bool HasTimer(UHALPickupSupply* S) { return S->GetWorld()->GetTimerManager().IsTimerActive(S->Timer); }
	static float Remaining(UHALPickupSupply* S) { return S->GetWorld()->GetTimerManager().GetTimerRemaining(S->Timer); }
	static UClass* Next(UHALPickupSupply* S) { return S->Bag.IsEmpty() ? nullptr : S->Bag.Last().Get(); }
	static bool Choose(UHALPickupSupply* S, TConstArrayView<FVector> Players, FVector& Ground, FVector& Launch)
	{
		// Sized like the authored items, without throwing one that would then occupy the floor.
		S->SpawnRadius=350.f;
		return S->ChooseLanding(Players,Ground,Launch);
	}
	static void Seed(UHALPickupSupply* S, int32 Seed) { S->Random.Initialize(Seed); }
	static UHALPickupSupplyDefinition* Settings(UHALPickupSupply* S) { return S->Settings; }
};

namespace
{
	constexpr double ArenaRadius=3500.;
	struct FPickupSupplyWorld
	{
		UWorld* World;
		AHALMatchGameState* State;
		UHALPickupSupply* Supply;
		TStrongObjectPtr<UHALPickupSupplyDefinition> Config;
		TSoftObjectPtr<UHALPickupSupplyDefinition> Previous;
		TArray<FHALMatchBallArena> PreviousArenas;
		FPickupSupplyWorld() : Config(NewObject<UHALPickupSupplyDefinition>())
		{
			auto* Global=GetMutableDefault<UHALPickupSupplySettings>(); Previous=Global->Supply; Global->Supply=Config.Get();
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
			// Registered after the GameState began play, so only the supply reads it: no primary ball joins the fixture.
			auto* Arenas=&GetMutableDefault<UHALMatchBallSettings>()->Arenas; PreviousArenas=*Arenas;
			FHALMatchBallArena Arena;
			Arena.MatchMap=TSoftObjectPtr<UWorld>(FSoftObjectPath(World->GetOutermost()->GetName()+TEXT(".")+World->GetName()));
			Arena.PrimaryBallClass=TSoftClassPtr<ABasicBallActor>(FSoftObjectPath(TEXT("/Game/Blueprints/Balls/BP_BasicBall.BP_BasicBall_C")));
			Arena.FloorCenter=FVector::ZeroVector; Arena.PlayableRadius=ArenaRadius; Arenas->Add(Arena);
		}
		~FPickupSupplyWorld()
		{
			World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
			GetMutableDefault<UHALPickupSupplySettings>()->Supply=Previous;
			GetMutableDefault<UHALMatchBallSettings>()->Arenas=PreviousArenas;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyConfigTest,"HAL.FutureCreation.PickupSupply.ConfigurationAndFlightPath",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyConfigTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; }
	TestTrue(TEXT("Defaults valid"),F.Config->IsValid());
	F.Config->FirstDropSeconds=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("NaN clock rejected"),F.Config->IsValid()); F.Config->FirstDropSeconds=15;
	F.Config->CandidateCount=0; TestFalse(TEXT("At least one landing try"),F.Config->IsValid()); F.Config->CandidateCount=24;
	F.Config->CrowdBias=1.5f; TestFalse(TEXT("Crowd bias is a fraction"),F.Config->IsValid()); F.Config->CrowdBias=.8f;
	TestFalse(TEXT("Supply has no Tick"),F.Supply->PrimaryComponentTick.bCanEverTick);
	const FVector From(-5000,0,900), To(1000,0,0);
	TestTrue(TEXT("Throw starts at its origin"),AHALVehiclePickup::FlightPoint(From,To,1800,0).Equals(From,.01));
	TestTrue(TEXT("Throw ends on the landing spot"),AHALVehiclePickup::FlightPoint(From,To,1800,1).Equals(To,.01));
	TestTrue(TEXT("Arc peaks its height above the middle"),AHALVehiclePickup::FlightPoint(From,To,1800,.5).Equals((From+To)*.5+FVector(0,0,1800),.01));
	const FVector Launch=UHALPickupSupply::LaunchPoint(FVector(0,0,-200),6000,FVector(2000,0,-200),1500,900,0);
	TestTrue(TEXT("Thrown from outside the nearest edge, at stand height"),Launch.Equals(FVector(7500,0,700),.01));
	const FVector Turned=UHALPickupSupply::LaunchPoint(FVector::ZeroVector,6000,FVector(2000,0,0),1500,900,90);
	TestTrue(TEXT("Spread turns the throw around the arena"),FMath::IsNearlyEqual(Turned.X,0.,.01) && FMath::IsNearlyEqual(Turned.Y,7500.,.01));
	const FVector Crowd[]={FVector(0,0,0),FVector(100,0,0),FVector(5000,0,0)};
	TestTrue(TEXT("A spot among two players beats a spot by one"),UHALPickupSupply::CrowdScore(FVector(50,0,0),Crowd,2500)>UHALPickupSupply::CrowdScore(FVector(5000,0,0),Crowd,2500));
	TestEqual(TEXT("Nobody near counts nothing"),UHALPickupSupply::CrowdScore(FVector(0,20000,0),Crowd,2500),0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyCycleTest,"HAL.FutureCreation.PickupSupply.BagsThrowsAndOwnedCleanup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyCycleTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; }
	TestFalse(TEXT("Waiting does not schedule drops"),FHALPickupSupplyTestAccess::HasTimer(F.Supply));
	F.State->SetMatchPhase(EHALMatchPhase::Playing);
	TestEqual(TEXT("First throw leaves its flight before the first due date"),FHALPickupSupplyTestAccess::Remaining(F.Supply),13.f,.01f);
	F.Supply->SetPlaying(true); TestEqual(TEXT("Repeated start preserves clock"),FHALPickupSupplyTestAccess::Remaining(F.Supply),13.f,.01f);
	TOptional<EHALVehiclePickupKind> Previous; TSet<EHALVehiclePickupKind> Kinds;
	for (int32 I=0;I<8;++I)
	{
		FHALPickupSupplyTestAccess::Begin(F.Supply); auto Items=F.Items();
		if (!TestEqual(TEXT("One item per throw"),Items.Num(),1)) { return false; }
		auto* Item=Items[0];
		const auto Kind=Item->GetPickupConfig().Kind;
		if (I%4==0) { Kinds.Reset(); if (Previous.IsSet()) { TestTrue(TEXT("Bag boundary avoids immediate repeat"),Previous.GetValue()!=Kind); } }
		TestFalse(TEXT("No repeat within four-item bag"),Kinds.Contains(Kind)); Kinds.Add(Kind); Previous=Kind;
		TestEqual(TEXT("Next throw one interval later"),FHALPickupSupplyTestAccess::Remaining(F.Supply),25.f,.01f);
		TestTrue(TEXT("Thrown in, not yet down"),Item->IsInFlight());
		TestEqual(TEXT("Flight time replicates with the item"),Item->GetDelivery().Seconds,F.Config->FlightSeconds);
		TestEqual(TEXT("Nothing can touch it in the air"),Item->GetPickupBounds()->GetCollisionEnabled(),ECollisionEnabled::NoCollision);
		TestTrue(TEXT("Lands on the floor"),FMath::IsNearlyEqual(Item->GetActorLocation().Z,0.,1.));
		TestTrue(TEXT("Lands inside the arena margin"),FVector::Dist2D(Item->GetActorLocation(),FVector::ZeroVector)<=ArenaRadius-F.Config->EdgeMargin+1.);
		TestTrue(TEXT("Thrown from outside the arena"),FVector::Dist2D(Item->GetDelivery().Origin,FVector::ZeroVector)>=ArenaRadius+F.Config->LaunchOutside-1.);
		Item->Destroy();
	}
	FHALPickupSupplyTestAccess::Begin(F.Supply);
	auto* Manual=F.World->SpawnActor<AHALVehiclePickup>(FVector(0,3900,0),FRotator::ZeroRotator);
	TestFalse(TEXT("A placed pickup is on the floor from the start"),Manual->IsInFlight());
	F.State->SetMatchPhase(EHALMatchPhase::Finished);
	TestFalse(TEXT("End of match stops timer"),FHALPickupSupplyTestAccess::HasTimer(F.Supply));
	auto Remaining=F.Items(); TestEqual(TEXT("Only manual pickup remains"),Remaining.Num(),1);
	TestTrue(TEXT("Manual pickup is not owned by generator"),Remaining.Contains(Manual));
	return true;
}

namespace
{
	/** Ticks the real world on successive engine frames until the throw is over. */
	class FPickupLandingRun : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test; TSharedPtr<FPickupSupplyWorld> F; TWeakObjectPtr<AHALVehiclePickup> Item;
		double Ticked=0.; uint64 LastFrame=MAX_uint64; bool bHalfway=false;
	public:
		FPickupLandingRun(FAutomationTestBase* T,TSharedPtr<FPickupSupplyWorld> InF,AHALVehiclePickup* InItem):Test(T),F(MoveTemp(InF)),Item(InItem) {}
		bool Update() override
		{
			if (LastFrame==GFrameCounter) { return false; }
			LastFrame=GFrameCounter; F->World->Tick(LEVELTICK_All,.05f); Ticked+=.05;
			if (!Item.IsValid()) { Test->AddError(TEXT("Thrown item vanished before landing")); return true; }
			const double Flight=F->Config->FlightSeconds;
			if (!bHalfway && Ticked>=Flight*.5)
			{
				bHalfway=true;
				Test->TestTrue(TEXT("Still in the air halfway"),Item->IsInFlight());
				Test->TestEqual(TEXT("Still closed halfway"),Item->GetPickupBounds()->GetCollisionEnabled(),ECollisionEnabled::NoCollision);
			}
			if (Ticked<Flight+.2) { return false; }
			Test->TestFalse(TEXT("Down once its flight is over"),Item->IsInFlight());
			Test->TestEqual(TEXT("Open for collection after landing"),Item->GetPickupBounds()->GetCollisionEnabled(),ECollisionEnabled::QueryOnly);
			Test->TestFalse(TEXT("Still uncollected with nobody there"),Item->IsCollected());
			Test->TestFalse(TEXT("Stops ticking once down"),Item->IsActorTickEnabled());
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyLandingTest,"HAL.FutureCreation.PickupSupply.CollectableOnlyAfterLanding",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyLandingTest::RunTest(const FString&)
{
	auto F=MakeShared<FPickupSupplyWorld>(); if (!F->Ready(this)) { return false; } F->State->SetMatchPhase(EHALMatchPhase::Playing);
	FHALPickupSupplyTestAccess::Begin(F->Supply); auto Items=F->Items();
	if (!TestEqual(TEXT("Thrown"),Items.Num(),1)) { return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FPickupLandingRun(this,F,Items[0]));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyCrowdTest,"HAL.FutureCreation.PickupSupply.PrefersCrowdsAndKeepsClearOfCars",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyCrowdTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; } F.State->SetMatchPhase(EHALMatchPhase::Playing);
	FHALPickupSupplyTestAccess::Seed(F.Supply,1234);
	const auto* Settings=FHALPickupSupplyTestAccess::Settings(F.Supply);
	if (!TestNotNull(TEXT("Supply running"),Settings)) { return false; }
	// Three cars together on the east side, one alone on the west.
	const TArray<FVector> Players={FVector(1800,-300,60),FVector(1800,300,60),FVector(2300,0,60),FVector(-2000,0,60)};
	int32 East=0, West=0, TooClose=0;
	for (int32 Run=0;Run<200;++Run)
	{
		FVector Ground,Launch;
		if (!TestTrue(TEXT("A spot is found on an open floor"),FHALPickupSupplyTestAccess::Choose(F.Supply,Players,Ground,Launch))) { return false; }
		East+=Ground.X>0.; West+=Ground.X<0.;
		for (const FVector& P:Players) { TooClose+=FVector::Dist2D(P,Ground)<Settings->MinVehicleDistance; }
	}
	AddInfo(FString::Printf(TEXT("Landings east=%d west=%d"),East,West));
	TestTrue(TEXT("The crowded side gets most drops"),East>West*2);
	TestTrue(TEXT("The lone player still sometimes gets one"),West>0);
	TestEqual(TEXT("Never right on a car"),TooClose,0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyBlockedTest,"HAL.FutureCreation.PickupSupply.BlockedTurnPreservesBagAndItemsReserveSpots",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyBlockedTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; } F.State->SetMatchPhase(EHALMatchPhase::Playing);
	auto* Lid=F.Block(FVector(0,0,300),FVector(4000,4000,50));
	FHALPickupSupplyTestAccess::Begin(F.Supply);
	TestEqual(TEXT("No free spot, no throw"),F.Items().Num(),0);
	TestEqual(TEXT("Blocked turn consumes no entry"),FHALPickupSupplyTestAccess::BagCount(F.Supply),4);
	auto* Class=FHALPickupSupplyTestAccess::Next(F.Supply);
	FHALPickupSupplyTestAccess::ExpireRetry(F.Supply); FHALPickupSupplyTestAccess::Launch(F.Supply);
	TestEqual(TEXT("Skipped entry preserved"),FHALPickupSupplyTestAccess::Next(F.Supply),Class);
	TestEqual(TEXT("Skip waits one interval"),FHALPickupSupplyTestAccess::Remaining(F.Supply),25.f-F.Config->FlightSeconds,.01f);
	Lid->Destroy();
	FHALPickupSupplyTestAccess::Begin(F.Supply);
	auto Items=F.Items();
	if (!TestEqual(TEXT("Next opportunity throws the preserved type"),Items.Num(),1)) { return false; }
	TestEqual(TEXT("Same class as the skipped turn"),Items[0]->GetClass(),Class);
	for (int32 I=0;I<6;++I) { FHALPickupSupplyTestAccess::Begin(F.Supply); }
	Items=F.Items();
	TestTrue(TEXT("Several items land"),Items.Num()>=3);
	for (int32 A=0;A<Items.Num();++A) { for (int32 B=A+1;B<Items.Num();++B)
	{
		TestTrue(TEXT("Items, even in the air, keep each other's spots free"),FVector::Dist(Items[A]->GetActorLocation(),Items[B]->GetActorLocation())
			>Items[A]->GetPickupConfig().Radius+Items[B]->GetPickupConfig().Radius);
	} }
	F.State->SetMatchPhase(EHALMatchPhase::Finished); TestEqual(TEXT("Owned leftovers reclaimed"),F.Items().Num(),0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupSupplyMapTest,"HAL.FutureCreation.PickupSupply.OnlyArenaAndListedMaps",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupSupplyMapTest::RunTest(const FString&)
{
	FPickupSupplyWorld F; if (!F.Ready(this)) { return false; }
	GetMutableDefault<UHALMatchBallSettings>()->Arenas=F.PreviousArenas;
	F.State->SetMatchPhase(EHALMatchPhase::Playing);
	TestFalse(TEXT("An unlisted map without an arena gets no drops"),FHALPickupSupplyTestAccess::HasTimer(F.Supply));
	F.State->SetMatchPhase(EHALMatchPhase::Finished);
	auto& Extra=GetMutableDefault<UHALPickupSupplySettings>()->ExtraMaps; const auto Saved=Extra;
	ON_SCOPE_EXIT { GetMutableDefault<UHALPickupSupplySettings>()->ExtraMaps=Saved; };
	FHALPickupExtraMap Entry;
	Entry.Map=TSoftObjectPtr<UWorld>(FSoftObjectPath(F.World->GetOutermost()->GetName()+TEXT(".")+F.World->GetName()));
	Extra.Add(Entry);
	F.State->SetMatchPhase(EHALMatchPhase::Playing);
	TestTrue(TEXT("A listed map gets drops"),FHALPickupSupplyTestAccess::HasTimer(F.Supply));
	FHALPickupSupplyTestAccess::Begin(F.Supply);
	TestEqual(TEXT("Without an arena and without players there is nowhere to land"),F.Items().Num(),0);
	F.State->SetMatchPhase(EHALMatchPhase::Finished);

	// A copy of a match map borrows that map's arena: same floor, thrown from outside the real edge.
	auto& Arenas=GetMutableDefault<UHALMatchBallSettings>()->Arenas;
	FHALMatchBallArena Original;
	Original.MatchMap=TSoftObjectPtr<UWorld>(FSoftObjectPath(TEXT("/Game/Maps/PickupSupplyOriginal.PickupSupplyOriginal")));
	Original.PrimaryBallClass=TSoftClassPtr<ABasicBallActor>(FSoftObjectPath(TEXT("/Game/Blueprints/Balls/BP_BasicBall.BP_BasicBall_C")));
	Original.PlayableRadius=ArenaRadius; Arenas.Add(Original);
	Extra.Last().ArenaOf=Original.MatchMap;
	F.State->SetMatchPhase(EHALMatchPhase::Playing);
	FHALPickupSupplyTestAccess::Begin(F.Supply);
	const auto Items=F.Items();
	if (TestEqual(TEXT("A borrowed arena takes drops without players"),Items.Num(),1))
	{
		TestTrue(TEXT("Lands inside the borrowed arena"),FVector::Dist2D(Items[0]->GetActorLocation(),FVector::ZeroVector)<=ArenaRadius-F.Config->EdgeMargin+1.);
		TestTrue(TEXT("Thrown from outside the borrowed arena"),FVector::Dist2D(Items[0]->GetDelivery().Origin,FVector::ZeroVector)>=ArenaRadius+F.Config->LaunchOutside-1.);
	}

	// A fixed side holds for every landing spot, including those on the far side of the arena.
	Extra.Last().bFixedEntrySide=true; Extra.Last().EntrySideYaw=0.f;
	bool bFarLanding=false;
	for (int32 Seed=0;Seed<40;++Seed)
	{
		FHALPickupSupplyTestAccess::Seed(F.Supply,Seed);
		FVector Ground,Launch;
		if (!TestTrue(TEXT("Fixed side still finds a spot"),FHALPickupSupplyTestAccess::Choose(F.Supply,{},Ground,Launch))) { break; }
		bFarLanding|=Ground.X<-500.;
		TestTrue(TEXT("Always thrown from the +X side, within the spread"),
			FMath::Abs(FMath::RadiansToDegrees(FMath::Atan2(Launch.Y,Launch.X)))<=F.Config->LaunchSpread+.1);
		TestTrue(TEXT("Still from outside the arena"),Launch.Size2D()>=ArenaRadius+F.Config->LaunchOutside-1.);
	}
	TestTrue(TEXT("Some drops cross the arena"),bFarLanding);

	// Near-player drops land around the car every time, never on it, and still come from the fixed side.
	Extra.Last().bDropNearPlayers=true; Extra.Last().NearPlayersRadius=1200.f;
	const TArray<FVector> Car={FVector(1000,500,60)};
	for (int32 Seed=0;Seed<40;++Seed)
	{
		FHALPickupSupplyTestAccess::Seed(F.Supply,Seed);
		FVector Ground,Launch;
		if (!TestTrue(TEXT("Near-player drops find a spot"),FHALPickupSupplyTestAccess::Choose(F.Supply,Car,Ground,Launch))) { break; }
		const double Gap=FVector::Dist2D(Ground,Car[0]);
		TestTrue(TEXT("Lands within the radius of the car"),Gap<=Extra.Last().NearPlayersRadius+1.);
		TestTrue(TEXT("But never on the car"),Gap>=F.Config->MinVehicleDistance-1.);
		TestTrue(TEXT("Near drops keep the fixed side"),FMath::Abs(FMath::RadiansToDegrees(FMath::Atan2(Launch.Y,Launch.X)))<=F.Config->LaunchSpread+.1);
	}
	FVector Anywhere,From;
	TestTrue(TEXT("With nobody on the floor drops fall back to the whole arena"),FHALPickupSupplyTestAccess::Choose(F.Supply,{},Anywhere,From));

	// The shipped pickup test map is such a copy, and drops around the car.
	const auto* Test=Saved.FindByPredicate([](const FHALPickupExtraMap& Each)
	{ return Each.Map.ToSoftObjectPath().GetLongPackageName()==TEXT("/Game/Maps/PickupTest/PickupTest"); });
	TestTrue(TEXT("PickupTest borrows a registered arena"),Test && F.PreviousArenas.ContainsByPredicate([Test](const FHALMatchBallArena& Each)
	{ return Each.IsValid() && Each.MatchMap.ToSoftObjectPath()==Test->ArenaOf.ToSoftObjectPath(); }));
	TestTrue(TEXT("PickupTest drops near the car, well clear of it"),Test && Test->bDropNearPlayers
		&& Test->NearPlayersRadius>F.Config->MinVehicleDistance*1.5f);
	return true;
}
#endif
