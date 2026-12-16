#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "HALVehicleAbilityTestSupport.h"
#include "../HALVehiclePickup.h"
#include "../HALPickupEffects.h"
#include "../HALBoostAreaReceiver.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
#include "../HALMovementAttributeSet.h"
#include "../HALImpactImmunityEffects.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include <limits>

struct FHALPickupTestAccess
{
	static float Accepted(const AHALVehiclePickup* Item) { return Item->Collection.ActualAmount; }
	static void Refresh(AHALVehiclePickup* Item) { Item->RefreshCandidates(); }
};

namespace
{
	struct FPickupWorld
	{
		UWorld* World;
		AHALPlayerController* PC;
		AHALPlayerState* State;
		AHALMatchGameState* Match;
		ATestVehiclePawn* Vehicle = nullptr;
		UHALAbilitySystemComponent* ASC;
		uint64 LastFrame = MAX_uint64;
		FPickupWorld()
		{
			const auto Options = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
				.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
			World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Options);
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			Match = World->SpawnActor<AHALMatchGameState>(); World->SetGameState(Match);
			PC = World->SpawnActor<AHALPlayerController>(); PC->SetAsLocalPlayerController();
			State = World->SpawnActor<AHALPlayerState>(); State->SetOwner(PC); PC->SetPlayerState(State);
			State->PreInitializeComponents(); State->InitializeComponents(); State->PostInitializeComponents(); State->DispatchBeginPlay();
			ASC = State->GetHALAbilitySystemComponent();
			auto* Class = LoadClass<ATestVehiclePawn>(nullptr, TEXT("/Game/Blueprints/Vehicles/BP_RoundedVehiclePawn.BP_RoundedVehiclePawn_C"));
			FActorSpawnParameters P; P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			if (Class) { Vehicle = World->SpawnActor<ATestVehiclePawn>(Class, FVector(0,0,1000), FRotator::ZeroRotator, P); }
			if (Vehicle)
			{
				FHALVehicleAbilityTestAccess::UseLegacyAbilities(Vehicle);
				// Mark actor initialization complete before BeginPlay. Otherwise InitializeActorsForPlay
				// below repeats PreInitializeComponents on an already-started chassis and asserts.
				Vehicle->PreInitializeComponents(); Vehicle->InitializeComponents(); Vehicle->PostInitializeComponents();
				PC->Possess(Vehicle); Vehicle->DispatchBeginPlay();
				CastChecked<UPrimitiveComponent>(Vehicle->GetRootComponent())->SetSimulatePhysics(false);
			}
			World->InitializeActorsForPlay(FURL(), false); World->SetBegunPlay(true);
			Match->SetMatchPhase(EHALMatchPhase::Playing);
		}
		~FPickupWorld() { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); }
		void HP(float Value) { ASC->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(), Value); }
		float HP() const { return ASC->GetNumericAttribute(UHALHealthAttributeSet::GetCurrentHPAttribute()); }
		bool Ready(FAutomationTestBase* Test) const
		{ return Test->TestNotNull(TEXT("Configured vehicle asset is available"),Vehicle) && Test->TestTrue(TEXT("GAS health initialized"),ASC && ASC->IsHealthInitialized()); }
		void Energy(float Value) { ASC->GrantUltimateEnergy(.001f); ASC->SetNumericAttributeBase(UHALUltimateEnergySet::GetEnergyAttribute(), Value); }
		float Energy() const { return ASC->GetUltimateEnergyView().Energy; }
		AHALVehiclePickup* Item(FHALVehiclePickupConfig Config = {}, FVector Offset = FVector::ZeroVector)
		{
			const FTransform Pose(Vehicle->GetActorLocation()+Offset);
			auto* Item = World->SpawnActorDeferred<AHALVehiclePickup>(AHALVehiclePickup::StaticClass(), Pose, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			Item->ConfigurePickup(Config); Item->FinishSpawning(Pose); return Item;
		}
		int32 Count(TSubclassOf<UGameplayEffect> Definition) const
		{ FGameplayEffectQuery Query; Query.EffectDefinition = Definition; return ASC->GetActiveEffects(Query).Num(); }
		void Skill(TSubclassOf<UGameplayEffect> Definition)
		{
			const auto Spec = ASC->MakeOutgoingSpec(Definition, 1.f, ASC->MakeEffectContext());
			Spec.Data->SetDuration(4.f, true); ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
		}
	};
	class FAdvancePickupWorld : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test; TSharedRef<FPickupWorld> F; float Seconds;
		TOptional<double> Until; double Deadline = 0; TFunction<void()> Check;
	public:
		FAdvancePickupWorld(FAutomationTestBase* T, TSharedRef<FPickupWorld> In, float S, TFunction<void()> Fn)
			: Test(T), F(In), Seconds(S), Check(MoveTemp(Fn)) {}
		bool Update() override
		{
			if (!Until.IsSet()) { Until = F->World->GetTimeSeconds()+Seconds; Deadline=FPlatformTime::Seconds()+30; }
			if (FPlatformTime::Seconds()>Deadline) { Test->AddError(TEXT("Pickup timer timeout")); return true; }
			if (F->World->GetTimeSeconds()+.001>=Until.GetValue()) { Check(); return true; }
			if (F->LastFrame!=GFrameCounter) { F->LastFrame=GFrameCounter; F->World->Tick(LEVELTICK_All,.05f); } return false;
		}
	};
	void After(FAutomationTestBase* T, TSharedRef<FPickupWorld> F, float S, TFunction<void()> Fn)
	{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FAdvancePickupWorld>(T,F,S,MoveTemp(Fn))); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupConfigTest,"HAL.FutureCreation.Pickups.Configuration",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupConfigTest::RunTest(const FString&)
{
	FHALVehiclePickupConfig C;
	TestTrue(TEXT("Default heal valid"),C.IsValid()); C.Amount=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("NaN heal rejected"),C.IsValid());
	C={}; C.Radius=0; TestFalse(TEXT("Zero radius rejected"),C.IsValid());
	C={}; C.Kind=EHALVehiclePickupKind::Boost; C.AccelerationMultiplier=1; C.SpeedLimitMultiplier=1; TestFalse(TEXT("No-op boost rejected"),C.IsValid());
	C={}; C.Kind=EHALVehiclePickupKind::ImpactImmunity; C.DurationSeconds=-1; TestFalse(TEXT("Negative duration rejected"),C.IsValid());
	// Only a supply drop in the air ticks, for its look; a placed or landed item never does.
	TestFalse(TEXT("No Tick unless thrown"),GetDefault<AHALVehiclePickup>()->PrimaryActorTick.bStartWithTickEnabled);
	TestTrue(TEXT("Native item replicates"),GetDefault<AHALVehiclePickup>()->GetIsReplicated());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupHealTest,"HAL.FutureCreation.Pickups.InstantHealClampsAndClaimsOnce",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupHealTest::RunTest(const FString&)
{
	FPickupWorld F; if (!F.Ready(this)) { return false; } F.HP(98);
	auto* Item=F.Item(); TestTrue(TEXT("Spawn overlapping chassis is immediately collected"),Item->IsCollected());
	TestEqual(TEXT("Clamped to MaxHP"),F.HP(),100.f); TestEqual(TEXT("Receipt reports actual two points"),FHALPickupTestAccess::Accepted(Item),2.f);
	TestFalse(TEXT("Repeated transaction rejected"),Item->TryCollect(F.Vehicle));
	F.HP(50); FHALPickupTestAccess::Refresh(Item); TestEqual(TEXT("Consumed item cannot heal again"),F.HP(),50.f);
	TestEqual(TEXT("Consumed query is disabled"),Item->GetPickupBounds()->GetCollisionEnabled(),ECollisionEnabled::NoCollision);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupEligibilityTest,"HAL.FutureCreation.Pickups.FullResourcePhaseDeathRangeAndStationaryRetry",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupEligibilityTest::RunTest(const FString&)
{
	auto F=MakeShared<FPickupWorld>(); if (!F->Ready(this)) { return false; } F->HP(100); auto* Full=F->Item(); TestTrue(TEXT("Full HP still takes the item"),Full->IsCollected());
	TestEqual(TEXT("Full HP receipt is zero"),FHALPickupTestAccess::Accepted(Full),0.f); TestEqual(TEXT("Full HP is unchanged"),F->HP(),100.f);
	F->HP(80);
	After(this,F,.2f,[this,F,Full]
	{
		TestEqual(TEXT("Item taken at full HP never heals later"),F->HP(),80.f);
		F->HP(50); auto* Far=F->Item({},FVector(2000,0,0)); TestFalse(TEXT("Cannot request remote pickup"),Far->TryCollect(F->Vehicle));
		F->Match->SetMatchPhase(EHALMatchPhase::Finished); auto* Ended=F->Item(); TestFalse(TEXT("No post-match pickup"),Ended->IsCollected()); Ended->Destroy();
		F->Match->SetMatchPhase(EHALMatchPhase::Playing); F->HP(0); auto* Dead=F->Item(); TestFalse(TEXT("No resurrection by pickup"),Dead->IsCollected());
	}); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupEnergyTest,"HAL.FutureCreation.Pickups.EnergyUsesAcceptedTransaction",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupEnergyTest::RunTest(const FString&)
{
	FPickupWorld F; if (!F.Ready(this)) { return false; } FHALVehiclePickupConfig C; C.Kind=EHALVehiclePickupKind::Energy;
	F.Energy(98); auto* Item=F.Item(C); TestTrue(TEXT("Energy item collected"),Item->IsCollected());
	TestEqual(TEXT("Capacity preserved"),F.Energy(),100.f); TestEqual(TEXT("Actual accepted points"),FHALPickupTestAccess::Accepted(Item),2.f);
	auto* Full=F.Item(C); TestTrue(TEXT("Full energy still takes the item"),Full->IsCollected());
	TestEqual(TEXT("Full energy receipt is zero"),FHALPickupTestAccess::Accepted(Full),0.f); TestEqual(TEXT("Full energy is unchanged"),F.Energy(),100.f);
	F.Energy(20); FHALPickupTestAccess::Refresh(Full); TestEqual(TEXT("Item taken at full energy never grants later"),F.Energy(),20.f);
	auto* Next=F.Item(C); TestTrue(TEXT("Next item consumed"),Next->IsCollected()); TestEqual(TEXT("No repeated or double grant"),F.Energy(),45.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupBoostTest,"HAL.FutureCreation.Pickups.BoostRefreshExpiryAndSkillIsolation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupBoostTest::RunTest(const FString&)
{
	auto F=MakeShared<FPickupWorld>(); if (!F->Ready(this)) { return false; } F->Skill(UHALMovementBoostEffect::StaticClass());
	FHALVehiclePickupConfig C; C.Kind=EHALVehiclePickupKind::Boost; C.DurationSeconds=.5f;
	auto* A=F->Item(C); TestTrue(TEXT("Boost collected"),A->IsCollected());
	TestEqual(TEXT("Skill plus item additive deltas"),F->ASC->GetNumericAttribute(UHALMovementAttributeSet::GetAccelerationMultiplierDeltaAttribute()),1.f);
	After(this,F,.3f,[this,F,C]
	{
		TestTrue(TEXT("Second boost consumed"),F->Item(C)->IsCollected());
		TestEqual(TEXT("One item layer across sources"),F->Count(UHALPickupBoostEffect::StaticClass()),1);
		TestEqual(TEXT("No strength stacking"),F->ASC->GetNumericAttribute(UHALMovementAttributeSet::GetAccelerationMultiplierDeltaAttribute()),1.f);
	});
	After(this,F,.3f,[this,F] { TestEqual(TEXT("Reapplication refreshes beyond original expiry"),F->Count(UHALPickupBoostEffect::StaticClass()),1); });
	After(this,F,.35f,[this,F]
	{
		TestEqual(TEXT("Item expires independently"),F->Count(UHALPickupBoostEffect::StaticClass()),0);
		TestEqual(TEXT("Skill still active"),F->Count(UHALMovementBoostEffect::StaticClass()),1);
		TestEqual(TEXT("Only skill acceleration remains"),F->ASC->GetNumericAttribute(UHALMovementAttributeSet::GetAccelerationMultiplierDeltaAttribute()),.5f);
	}); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupAreaRefreshTest,"HAL.FutureCreation.Pickups.BoostAreaRefreshAndExit",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupAreaRefreshTest::RunTest(const FString&)
{
	auto F=MakeShared<FPickupWorld>(); if (!F->Ready(this)) { return false; }
	auto* Receiver=F->Vehicle->FindComponentByClass<UHALBoostAreaReceiver>();
	if (!TestNotNull(TEXT("Boost receiver"),Receiver)) { return false; }
	auto* Source=F->World->SpawnActor<AActor>();
	FHALVehiclePickupConfig C; C.Kind=EHALVehiclePickupKind::Boost; C.DurationSeconds=8.f;
	TestTrue(TEXT("Initial item"),F->Item(C)->IsCollected());
	TestTrue(TEXT("Enter shorter zone"),Receiver->RegisterArea(Source,{},.5f));
	TestEqual(TEXT("Old item timer replaced"),F->Count(UHALPickupBoostEffect::StaticClass()),0);
	TestTrue(TEXT("Pickup collected while held"),F->Item(C)->IsCollected());
	TestEqual(TEXT("No second layer"),F->ASC->GetNumericAttribute(UHALMovementAttributeSet::GetAccelerationMultiplierDeltaAttribute()),.5f);
	After(this,F,.7f,[this,F,Receiver,Source]
	{
		TestEqual(TEXT("Held past countdown duration"),Receiver->GetHeldBoostSeconds(),.5f);
		Receiver->UnregisterArea(Source);
		TestEqual(TEXT("Exit grants one timed pickup"),F->Count(UHALPickupBoostEffect::StaticClass()),1);
	});
	After(this,F,.35f,[this,F] { TestEqual(TEXT("Full countdown after exit"),F->Count(UHALPickupBoostEffect::StaticClass()),1); });
	After(this,F,.3f,[this,F]
	{
		TestEqual(TEXT("Original eight seconds discarded"),F->Count(UHALPickupBoostEffect::StaticClass()),0);
		TestEqual(TEXT("Back to baseline"),F->ASC->GetNumericAttribute(UHALMovementAttributeSet::GetAccelerationMultiplierDeltaAttribute()),0.f);
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupImmunityTest,"HAL.FutureCreation.Pickups.ImmunityRefreshAndAvatarCleanup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupImmunityTest::RunTest(const FString&)
{
	auto F=MakeShared<FPickupWorld>(); if (!F->Ready(this)) { return false; } F->Skill(UHALImpactImmunityEffect::StaticClass());
	FHALVehiclePickupConfig C; C.Kind=EHALVehiclePickupKind::ImpactImmunity; C.DurationSeconds=.5f;
	TestTrue(TEXT("Immunity collected"),F->Item(C)->IsCollected());
	TestTrue(TEXT("Immunity repeated"),F->Item(C)->IsCollected());
	TestEqual(TEXT("One item layer"),F->Count(UHALPickupImpactImmunityEffect::StaticClass()),1);
	TestEqual(TEXT("Independent immunity sources"),F->ASC->GetTagCount(HALGameplayTags::State_Combat_ImpactImmune),2);
	After(this,F,.65f,[this,F,C]
	{
		TestEqual(TEXT("Item expired"),F->Count(UHALPickupImpactImmunityEffect::StaticClass()),0);
		TestTrue(TEXT("Skill immunity remains"),F->ASC->HasMatchingGameplayTag(HALGameplayTags::State_Combat_ImpactImmune));
		F->Item(C); F->ASC->ClearAvatarIfCurrent(F->Vehicle);
		TestEqual(TEXT("Avatar loss clears item and skill immunity"),F->ASC->GetTagCount(HALGameplayTags::State_Combat_ImpactImmune),0);
	}); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupReentrantTest,"HAL.FutureCreation.Pickups.ReentrantOverlapCannotDoubleGrant",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPickupReentrantTest::RunTest(const FString&)
{
	FPickupWorld F; if (!F.Ready(this)) { return false; } F.HP(50);
	auto* Item=F.Item({},FVector(2000,0,0)); int32 Notifications=0, ResourceChanges=0;
	const auto Handle=F.ASC->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetCurrentHPAttribute()).AddLambda(
		[this,&F,Item,&Notifications,&ResourceChanges](const FOnAttributeChangeData& Change)
		{
			++Notifications;
			// PostGameplayEffectExecute clamps HP with SetCurrentHP, which can notify again
			// without changing its value. Probe re-entry on every callback; count real changes.
			if (!FMath::IsNearlyEqual(Change.OldValue, Change.NewValue)) { ++ResourceChanges; }
			TestFalse(TEXT("Synchronous health observer cannot re-enter transaction"),Item->TryCollect(F.Vehicle));
		});
	Item->SetActorLocation(F.Vehicle->GetActorLocation());
	F.ASC->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetCurrentHPAttribute()).Remove(Handle);
	TestTrue(TEXT("Synchronous health observer was exercised"),Notifications>0);
	TestEqual(TEXT("One accepted resource change"),ResourceChanges,1);
	TestEqual(TEXT("Exactly one heal"),F.HP(),75.f);
	TestTrue(TEXT("One consumed item"),Item->IsCollected());
	TestFalse(TEXT("Null or unrelated actors cannot claim"),Item->TryCollect(nullptr));
	return true;
}
#endif
