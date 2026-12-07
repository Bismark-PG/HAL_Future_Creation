#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "HALVehicleAbilityTestSupport.h"
#include "../HALExpandingEnergyArea.h"
#include "../HALEnergyAreaReceiver.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
#include "../HALUltimateEnergy.h"
#include "../HALGameplayTags.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALDebugSettings.h"
#include "Components/PrimitiveComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include <limits>

namespace
{
	struct FEnergyWorld
	{
		UWorld* World;
		AHALPlayerState* State;
		AHALPlayerController* PC;
		AHALMatchGameState* Match;
		ATestVehiclePawn* Vehicle=nullptr;
		UHALAbilitySystemComponent* ASC;
		UHALEnergyAreaReceiver* Receiver=nullptr;
		uint64 LastFrame=MAX_uint64;
		float ExitEnergy=0;
		FEnergyWorld()
		{
			const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
				.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
			World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			Match=World->SpawnActor<AHALMatchGameState>(); World->SetGameState(Match);
			PC=World->SpawnActor<AHALPlayerController>(); PC->SetAsLocalPlayerController();
			State=World->SpawnActor<AHALPlayerState>(); State->SetOwner(PC); PC->SetPlayerState(State);
			State->PreInitializeComponents(); State->InitializeComponents(); State->PostInitializeComponents(); State->DispatchBeginPlay();
			ASC=State->GetHALAbilitySystemComponent(); Vehicle=SpawnVehicle();
			if(Vehicle)
			{
				PC->Possess(Vehicle); Vehicle->DispatchBeginPlay();
				Receiver=Vehicle->FindComponentByClass<UHALEnergyAreaReceiver>();
			}
			World->InitializeActorsForPlay(FURL(),false); World->SetBegunPlay(true);
			Match->SetMatchPhase(EHALMatchPhase::Playing);
			SetEnergy(0);
		}
		ATestVehiclePawn* SpawnVehicle()
		{
			auto* Class=LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_RoundedVehiclePawn.BP_RoundedVehiclePawn_C"));
			if(!Class) { return nullptr; }
			FActorSpawnParameters P; P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			auto* V=World->SpawnActor<ATestVehiclePawn>(Class,FVector(0,0,1000),FRotator::ZeroRotator,P);
			auto* D=DuplicateObject<UVehicleDefinition>(V->GetVehicleDefinition(),GetTransientPackage());
			if(!D) { return V; }
			D->SetFlags(RF_Transient); D->ClearFlags(RF_Public|RF_Standalone); D->Abilities={}; D->Abilities.FullRechargeSeconds=600;
			FHALVehicleAbilityTestAccess::UseDefinition(V,D); FHALVehicleAbilityTestAccess::RuntimeConfig(V,D->Abilities);
			V->PreInitializeComponents(); V->InitializeComponents(); V->PostInitializeComponents();
			CastChecked<UPrimitiveComponent>(V->GetRootComponent())->SetSimulatePhysics(false); return V;
		}
		~FEnergyWorld() { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); }
		void SetEnergy(float Value) { ASC->GrantUltimateEnergy(.001f); ASC->SetNumericAttributeBase(UHALUltimateEnergySet::GetEnergyAttribute(),Value); }
		float Energy() const { return ASC->GetUltimateEnergyView().Energy; }
		int32 Markers() const { return ASC->GetTagCount(HALGameplayTags::State_Energy_Area); }
		AHALExpandingEnergyArea* Area(FHALExpandingEnergyAreaConfig C={})
		{
			const FTransform Pose(Vehicle->GetActorLocation());
			auto* A=World->SpawnActorDeferred<AHALExpandingEnergyArea>(AHALExpandingEnergyArea::StaticClass(),Pose,Vehicle,Vehicle,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			A->ConfigureArea(C); A->FinishSpawning(Pose); return A;
		}
	};
	class FAdvanceEnergyWorld : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test; TSharedRef<FEnergyWorld> F; float Seconds;
		TOptional<double> Until; double Deadline=0; TFunction<void()> Check;
	public:
		FAdvanceEnergyWorld(FAutomationTestBase* T,TSharedRef<FEnergyWorld> In,float S,TFunction<void()> Fn):Test(T),F(In),Seconds(S),Check(MoveTemp(Fn)) {}
		bool Update() override
		{
			if(!Until.IsSet()) { Until=F->World->GetTimeSeconds()+Seconds; Deadline=FPlatformTime::Seconds()+30; }
			if(FPlatformTime::Seconds()>Deadline) { Test->AddError(TEXT("Energy area timer timeout")); return true; }
			if(F->World->GetTimeSeconds()+.001>=Until.GetValue()) { Check(); return true; }
			if(F->LastFrame!=GFrameCounter) { F->LastFrame=GFrameCounter; F->World->Tick(LEVELTICK_All,.05f); } return false;
		}
	};
	void After(FAutomationTestBase* T,TSharedRef<FEnergyWorld> F,float S,TFunction<void()> Fn)
	{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FAdvanceEnergyWorld>(T,F,S,MoveTemp(Fn))); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALEnergyAreaConfigTest,"HAL.FutureCreation.EnergyAreas.ConfigurationAndResourceBoundary",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALEnergyAreaConfigTest::RunTest(const FString&)
{
	FHALExpandingEnergyAreaConfig C;
	TestTrue(TEXT("Defaults valid"),C.IsValid()); TestEqual(TEXT("Additional points per period"),C.Energy.EnergyPerTick,10.f);
	TestEqual(TEXT("Initial seed"),C.RadiusAt(0),1.f); TestEqual(TEXT("Expanded radius"),C.RadiusAt(2),500.f);
	TestFalse(TEXT("Hold starts after expansion"),C.IsExpired(5)); TestTrue(TEXT("Total lifetime"),C.IsExpired(7));
	C.Energy.EnergyPerTick=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("NaN rejected"),C.IsValid());
	C={}; C.Energy.PeriodSeconds=0; TestFalse(TEXT("No zero-period timer"),C.IsValid());
	C={}; C.Energy.EnergyPerTick=101; TestFalse(TEXT("Grant above capacity rejected"),C.IsValid());
	const auto* Effect = GetDefault<UHALEnergyAreaEffect>();
	TestEqual(TEXT("Each energy area keeps its own effect"), Effect->GetStackingType(), EGameplayEffectStackingType::None);
	TestTrue(TEXT("State GE never bypasses GrantUltimateEnergy with raw modifiers"),Effect->Modifiers.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALEnergyAreaPeriodicTest,"HAL.FutureCreation.EnergyAreas.PeriodOverlapAndExitPreserveNaturalRecharge",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALEnergyAreaPeriodicTest::RunTest(const FString&)
{
	auto F=MakeShared<FEnergyWorld>(); if(!TestNotNull(TEXT("Vehicle has native energy receiver"),F->Receiver)) { return false; }
	auto* A=F->World->SpawnActor<AActor>(); auto* B=F->World->SpawnActor<AActor>();
	TestTrue(TEXT("Area accepted"),F->Receiver->RegisterArea(A,{})); TestEqual(TEXT("No immediate points"),F->Energy(),0.f);
	After(this,F,.6f,[this,F,A,B]
	{
		TestTrue(TEXT("Before period only slow natural recharge occurs"),F->Energy()<1.f);
		F->Receiver->RegisterArea(B,{}); F->Receiver->UnregisterArea(A);
		for(int32 I=0;I<10;++I) { F->Receiver->RegisterArea(B,{}); }
		TestEqual(TEXT("One marker for multiple / repeated sources"),F->Markers(),1);
	});
	After(this,F,.6f,[this,F,B]
	{
		TestTrue(TEXT("Handoff preserves original timer and never doubles grant"),F->Energy()>=10.f && F->Energy()<11.f);
		F->Receiver->UnregisterArea(B); F->ExitEnergy=F->Energy(); TestEqual(TEXT("Final exit removes own state GE"),F->Markers(),0);
	});
	After(this,F,1.2f,[this,F]
	{
		TestTrue(TEXT("Exit leaves natural recharge running without further area points"),F->Energy()>F->ExitEnergy && F->Energy()<F->ExitEnergy+1.f);
	}); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALEnergyAreaSelectionTest,"HAL.FutureCreation.EnergyAreas.StrongestRecipeDeathAndUnbindCleanup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALEnergyAreaSelectionTest::RunTest(const FString&)
{
	auto F=MakeShared<FEnergyWorld>(); if(!TestNotNull(TEXT("Native receiver exists"),F->Receiver)) { return false; }
	auto* A=F->World->SpawnActor<AActor>(); auto* B=F->World->SpawnActor<AActor>(); FHALEnergyAreaRecipe Strong; Strong.EnergyPerTick=20;
	F->Receiver->RegisterArea(A,{}); F->Receiver->RegisterArea(B,Strong);
	After(this,F,1.2f,[this,F,A,B]
	{
		TestTrue(TEXT("Highest rate wins rather than adding 10 + 20"),F->Energy()>=20.f && F->Energy()<21.f);
		B->Destroy(); F->Receiver->UnregisterArea(A); TestEqual(TEXT("Source destruction and final exit clear marker"),F->Markers(),0);
		F->Receiver->RegisterArea(A,{}); F->Receiver->Unbind(); TestEqual(TEXT("Unbind clears marker"),F->Markers(),0);
		F->Receiver->Bind(F->ASC); TestEqual(TEXT("Same Avatar rebind restores live source"),F->Markers(),1);
		F->ASC->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),0);
		TestEqual(TEXT("Death synchronously clears sources"),F->Receiver->GetAreaCount(),0); TestEqual(TEXT("Death removes marker"),F->Markers(),0);
		F->SetEnergy(12); TestFalse(TEXT("Dead Avatar cannot re-register"),F->Receiver->RegisterArea(A,{}));
	});
	After(this,F,1.2f,[this,F] { TestEqual(TEXT("No natural or area recharge after death"),F->Energy(),12.f); }); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALEnergyAreaLifecycleTest,"HAL.FutureCreation.EnergyAreas.ExpandingBoundsExpiryAndDebugSpawn",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALEnergyAreaLifecycleTest::RunTest(const FString&)
{
	FEnergyWorld F; if(!TestNotNull(TEXT("Native receiver exists"),F.Receiver)) { return false; }
	auto* A=F.Area(); TestEqual(TEXT("Creator qualifies in seed"),F.Receiver->GetAreaCount(),1);
	TestTrue(TEXT("Area replicates"),A->GetIsReplicated()); TestFalse(TEXT("Cannot replace active configuration"),A->ConfigureArea({}));
	const FVector Center=A->GetActorLocation(); F.Vehicle->SetActorLocation(Center+FVector(250,0,0)); A->UpdateArea();
	TestEqual(TEXT("Outside current seed exits"),F.Receiver->GetAreaCount(),0);
	F.World->TimeSeconds += 1.1; A->UpdateArea(); TestEqual(TEXT("Expansion reaches stationary vehicle"),F.Receiver->GetAreaCount(),1);
	F.Vehicle->SetActorLocation(Center+FVector(250,0,201)); A->UpdateArea(); TestEqual(TEXT("Height gate"),F.Receiver->GetAreaCount(),0);
	F.Vehicle->SetActorLocation(Center+FVector(250,0,0)); A->UpdateArea(); F.World->TimeSeconds += 10.; A->UpdateArea();
	TestTrue(TEXT("Expiry destroys area"),A->IsActorBeingDestroyed()); TestEqual(TEXT("Expiry removes marker"),F.Markers(),0);
#if !UE_BUILD_SHIPPING
	auto* D=GetMutableDefault<UHALDebugSettings>(); const auto Previous=D->DefaultEnergyAreaClass; const auto Distance=D->EnergyAreaForwardDistance;
	D->DefaultEnergyAreaClass=AHALExpandingEnergyArea::StaticClass(); D->EnergyAreaForwardDistance=350;
	F.PC->HALSpawnEnergyArea(); int32 Count=0;
	for(TActorIterator<AHALExpandingEnergyArea> It(F.World);It;++It) { if(!It->IsActorBeingDestroyed()) { ++Count; TestTrue(TEXT("Server chooses spawn position"),It->GetActorLocation().Equals(F.Vehicle->GetActorLocation()+F.Vehicle->GetActorForwardVector().GetSafeNormal2D()*350,.01)); } }
	TestEqual(TEXT("One request creates one area"),Count,1);
	D->DefaultEnergyAreaClass.Reset(); F.PC->HALSpawnEnergyArea(); Count=0;
	for(TActorIterator<AHALExpandingEnergyArea> It(F.World);It;++It) { if(!It->IsActorBeingDestroyed()) { ++Count; } }
	TestEqual(TEXT("Empty class has no fallback spawn"),Count,1); D->DefaultEnergyAreaClass=Previous; D->EnergyAreaForwardDistance=Distance;
#endif
	return true;
}

#if ENABLE_DRAW_DEBUG && !UE_BUILD_SHIPPING
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALEnergyAreaDebugTextTest,"HAL.FutureCreation.EnergyAreas.AcceptedPointsDebugTextCapAndPhase",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALEnergyAreaDebugTextTest::RunTest(const FString&)
{
	auto F=MakeShared<FEnergyWorld>(); if(!TestNotNull(TEXT("Native receiver exists"),F->Receiver)) { return false; }
	F->PC->Player=NewObject<ULocalPlayer>(GEngine); auto* HUD=F->World->SpawnActor<AHUD>(); HUD->SetOwner(F->PC); F->PC->MyHUD=HUD;
	const auto* Property=FindFProperty<FArrayProperty>(AHUD::StaticClass(),TEXT("DebugTextList"));
	if(!TestNotNull(TEXT("HUD debug text property exists"),Property)) { return false; }
	auto* Texts=Property->ContainerPtrToValuePtr<TArray<FDebugTextInfo>>(HUD);
	FHALExpandingEnergyAreaConfig C; C.ExpansionSeconds=0; C.DurationSeconds=120;
	auto* A=F->Area(C); auto* B=F->Area(C); A->bDebugDraw=true; B->bDebugDraw=true;
	After(this,F,1.2f,[this,F,Texts]
	{
		if(TestEqual(TEXT("Overlap sends only one debug message"),Texts->Num(),1))
		{ TestTrue(TEXT("Text contains only accepted area points, excluding natural recharge"),(*Texts)[0].DebugText.StartsWith(TEXT("+10.00 Energy"))); }
		F->SetEnergy(98);
	});
	After(this,F,1.2f,[this,F,Texts]
	{
		TestEqual(TEXT("Grant is clamped to real capacity"),F->Energy(),100.f);
		if(TestEqual(TEXT("Partial accepted grant creates one message"),Texts->Num(),2))
		{ TestTrue(TEXT("Partial grant never reports full requested ten"),!(*Texts)[1].DebugText.StartsWith(TEXT("+10.00"))); }
	});
	After(this,F,1.2f,[this,F,Texts]
	{
		TestEqual(TEXT("Full meter creates no zero-point message"),Texts->Num(),2);
		F->Match->SetMatchPhase(EHALMatchPhase::Finished); F->SetEnergy(20);
	});
	After(this,F,1.2f,[this,F,Texts]
	{
		TestEqual(TEXT("Existing resource transaction rejects post-match grants"),F->Energy(),20.f);
		TestEqual(TEXT("Rejected phase produces no text"),Texts->Num(),2);
	}); return true;
}
#endif
#endif
