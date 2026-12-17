#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALArenaEffectGenerator.h"
#include "../BasicBallActor.h"
#include "Components/SphereComponent.h"
#include "../HALBlackHole.h"
#include "../HALExpandingSlipperyArea.h"
#include "../HALExpandingHealingArea.h"
#include "../HALExpandingEnergyArea.h"
#include "../HALExpandingBoostArea.h"
#include "../HALElectricSphereGimmick.h"
#include "../HALMatchGameState.h"
#include "../HALMatchFeverDefinition.h"
#include "Components/BoxComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/MaterialBillboardComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/TextRenderComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "TimerManager.h"
#include <limits>

struct FHALArenaGeneratorTestAccess
{
	static void Due(AHALArenaEffectGenerator* G)
	{ G->State.StartedAt=G->ServerNow()-G->State.Duration-.001; G->UpdateGenerator(); }
	static void Pump(AHALArenaEffectGenerator* G) { G->UpdateGenerator(); }
	static void LoseClass(AHALArenaEffectGenerator* G) { G->PendingClass=nullptr; }
	static bool Warning(const AHALArenaEffectGenerator* G) { return G->HintRing->IsVisible(); }
	static int32 BoxTriangles(const AHALArenaEffectGenerator* G) { return G->PillarVisual->GetDynamicMesh()->GetMeshRef().TriangleCount(); }
	static int32 HintTriangles(const AHALArenaEffectGenerator* G) { return G->HintRing->GetDynamicMesh()->GetMeshRef().TriangleCount(); }
	static USceneComponent* MotionRoot(const AHALArenaEffectGenerator* G) { return G->MeshMotionRoot; }
	static void MotionStage(AHALArenaEffectGenerator* G,EHALArenaGeneratorStage Stage,double Age,float Duration=1)
	{ G->State.Stage=Stage; G->State.StartedAt=G->ServerNow()-Age; G->State.Duration=Duration; G->RefreshPresentation(); }
	static void Motion(AHALArenaEffectGenerator* G) { G->UpdateMeshMotion(); }
	static void Fever(AHALArenaEffectGenerator* G, const UHALMatchFeverDefinition* F) { G->ApplyFever(F); }
	static void ClearMotion(AHALArenaEffectGenerator* G) { G->ClearMeshMotion(); }
	static UPrimitiveComponent* Body(const AHALArenaEffectGenerator* G) { return G->PillarBody; }
	static void CollisionStage(AHALArenaEffectGenerator* G,EHALArenaGeneratorStage Stage)
	{ G->State.Stage=Stage; G->UpdatePillarCollision(); }
	static USceneComponent* Text(const AHALArenaEffectGenerator* G) { return G->StageText; }
	static USceneComponent* Ring(const AHALArenaEffectGenerator* G) { return G->HintRing; }
	static UMaterialBillboardComponent* Panel(const AHALArenaEffectGenerator* G) { return G->ForecastPanel; }
};
namespace
{
	struct FGeneratorWorld
	{
		UWorld* World;
		FGeneratorWorld()
		{
			const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false)
				.CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
			World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->TimeSeconds=100; World->InitializeActorsForPlay(FURL(),false); World->SetBegunPlay(true);
		}
		~FGeneratorWorld() { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); }
		AHALArenaEffectGenerator* Spawn(const FHALArenaGeneratorConfig& Config)
		{
			const FTransform Pose(FVector(0,0,10000));
			auto* G=World->SpawnActorDeferred<AHALArenaEffectGenerator>(AHALArenaEffectGenerator::StaticClass(),Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!G->ConfigureGenerator(Config)) { G->Destroy(); return nullptr; }
			G->FinishSpawning(Pose); return G;
		}
	};
	int32 SeedFor(EHALArenaEffect Effect, EHALArenaEffectPool Pool = EHALArenaEffectPool::Traps)
	{
		for (int32 Seed=1;Seed<1000;++Seed) { FRandomStream Random(Seed); if(FHALArenaGeneratorConfig::Draw(Random,Pool)==Effect) { return Seed; } }
		return 1;
	}
	int32 OwnedEffects(UWorld* World, AActor* Owner)
	{
		int32 Count=0; for(TActorIterator<AActor> It(World);It;++It) { if(It->GetOwner()==Owner && !It->IsActorBeingDestroyed()) { ++Count; } } return Count;
	}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALGeneratorFeverTest, "HAL.FutureCreation.MatchFever.GeneratorStages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALGeneratorFeverTest::RunTest(const FString&)
{
	FGeneratorWorld Fixture;
	FHALArenaGeneratorConfig Settings;
	Settings.RollSeconds = 10; Settings.FinishSeconds = 4; Settings.bSolidPillar = true;
	auto* Generator = Fixture.Spawn(Settings);
	if (!TestNotNull(TEXT("Generator"), Generator)) { return false; }
	auto* Fever = NewObject<UHALMatchFeverDefinition>();
	Fever->GimmickWaitMultiplier = .5f;
	using Access = FHALArenaGeneratorTestAccess;
	using Stage = EHALArenaGeneratorStage;
	Access::MotionStage(Generator, Stage::Rolling, 4, 10);
	const double RollStart = Generator->GetGeneratorState().StartedAt;
	Access::Fever(Generator, Fever);
	TestEqual(TEXT("Reel position anchored at the same time"), Generator->GetGeneratorState().StartedAt, RollStart);
	TestEqual(TEXT("Only the remaining roll is halved"), Generator->GetStageRemainingSeconds(), 3.f, .001f);
	Access::MotionStage(Generator, Stage::Hint, .25, 1);
	Access::Fever(Generator, nullptr);
	TestEqual(TEXT("A warning already shown retains its remaining time"), Generator->GetStageRemainingSeconds(), .75f, .001f);
	Access::MotionStage(Generator, Stage::Finished, 2, 4);
	Access::Fever(Generator, Fever);
	TestEqual(TEXT("Return preserves fractional progress"), Generator->GetStageRemainingSeconds(), 1.f, .001f);
	Access::Due(Generator);
	TestTrue(TEXT("Next cycle uses the new roll duration and solid pillar"), Generator->GetGeneratorState().Duration == 5.f && Access::Body(Generator)->IsCollisionEnabled());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALArenaGeneratorConfigTest,"HAL.FutureCreation.ArenaGenerator.ConfigurationAndSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALArenaGeneratorConfigTest::RunTest(const FString& Parameters)
{
	FHALArenaGeneratorConfig C; FString Error;
	TestTrue(TEXT("Native defaults valid"),C.Validate(Error));
	TestTrue(TEXT("Initial slippery height matches selected saved Match reference"),
		(FVector(890,-1210,-190)+C.PlacementOffset(EHALArenaEffect::SlipperyArea)).Equals(FVector(890,-1210,-80)));
	TestTrue(TEXT("Initial black hole height matches saved Match reference"),
		(FVector(890,-1210,-190)+C.PlacementOffset(EHALArenaEffect::BlackHole)).Equals(FVector(890,-1210,0)));
	TestTrue(TEXT("Initial electric height matches saved Match reference"),
		(FVector(890,-1210,-190)+C.PlacementOffset(EHALArenaEffect::ElectricField)).Equals(FVector(890,-1210,0)));
	auto Legacy=C; Legacy.EffectOffset=FVector(0,0,80);
	Legacy.SlipperyAreaOffset=Legacy.BlackHoleOffset=Legacy.ElectricFieldOffset=FVector::ZeroVector;
	for(const auto Effect : {EHALArenaEffect::SlipperyArea,EHALArenaEffect::BlackHole,EHALArenaEffect::ElectricField})
	{ TestTrue(TEXT("Explicit legacy zero offsets still preserve shared placement"),Legacy.PlacementOffset(Effect).Equals(FVector(0,0,80))); }
	TestEqual(TEXT("Slippery warning reads its own radius"),C.PreviewRadius(EHALArenaEffect::SlipperyArea),GetDefault<AHALExpandingSlipperyArea>()->GetAreaConfig().MaximumRadius);
	TestEqual(TEXT("Black hole warning reads its own radius"),C.PreviewRadius(EHALArenaEffect::BlackHole),GetDefault<AHALBlackHole>()->GetBlackHoleConfig().MaximumRadius);
	TestEqual(TEXT("Electric warning reads sphere radius"),C.PreviewRadius(EHALArenaEffect::ElectricField),GetDefault<AHALElectricSphereGimmick>()->GetSphereConfig().Radius);
	C.SpawnDelaySeconds=-1; TestFalse(TEXT("Reject negative delay"),C.Validate(Error));
	C={}; C.RevealSeconds=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("Reject nonfinite phase"),C.Validate(Error));
	C={}; C.BlackHoleClass=nullptr; TestFalse(TEXT("Missing effect does not silently shrink the pool"),C.Validate(Error));
	C={}; C.PillarHalfExtent.Z=0; TestFalse(TEXT("Reject empty pillar"),C.Validate(Error));
	C={}; C.RiseUpSpeed=-1; TestFalse(TEXT("Reject downward rise"),C.Validate(Error));
	C={}; C.RiseOutSpeed=std::numeric_limits<float>::infinity(); TestFalse(TEXT("Reject unbounded push"),C.Validate(Error));
	C={}; C.RiseClearance=-1; TestFalse(TEXT("Reject negative clearance"),C.Validate(Error));
	C={}; C.RiseClearSeconds=-1; TestFalse(TEXT("Reject negative hold"),C.Validate(Error));
	C={}; C.SlipperyAreaOffset.X=std::numeric_limits<double>::quiet_NaN(); TestFalse(TEXT("Reject nonfinite per-effect offset"),C.Validate(Error));
	C={}; C.EffectOffset.Z=9000; C.ElectricFieldOffset.Z=2000; TestFalse(TEXT("Validate combined offsets as well as individual fields"),C.Validate(Error));
	C={}; C.MeshSinkDepth=-1; TestFalse(TEXT("Reject negative mesh sink depth"),C.Validate(Error));
	C={}; C.MeshRotationDegrees=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("Reject nonfinite mesh rotation"),C.Validate(Error));
	FRandomStream A(123),B(123); TSet<EHALArenaEffect> Seen; bool bRepeat=false; EHALArenaEffect Previous=EHALArenaEffect::None;
	for(int32 I=0;I<96;++I)
	{
		const auto Choice=FHALArenaGeneratorConfig::Draw(A); TestTrue(TEXT("Authority seed reproduces the sequence"),Choice==FHALArenaGeneratorConfig::Draw(B));
		Seen.Add(Choice); bRepeat|=Previous==Choice; Previous=Choice;
	}
	TestEqual(TEXT("All three effects can be chosen"),Seen.Num(),3); TestTrue(TEXT("Consecutive repeats are allowed"),bRepeat);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPositiveGeneratorPoolTest,"HAL.FutureCreation.ArenaGenerator.PositivePoolIsolationAndIcons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPositiveGeneratorPoolTest::RunTest(const FString&)
{
	FHALArenaGeneratorConfig C; FString Error;
	TestTrue(TEXT("Existing pillars default to traps"), C.EffectPool==EHALArenaEffectPool::Traps);
	C.EffectPool=EHALArenaEffectPool::PositiveAreas;
	TestTrue(TEXT("Positive native defaults valid"),C.Validate(Error));
	for(int32 Slot=0;Slot<3;++Slot)
	{
		const auto Effect=C.EffectAtSlot(Slot);
		TestTrue(TEXT("Positive slots never contain a trap"),Effect>=EHALArenaEffect::HealingArea && Effect<=EHALArenaEffect::BoostArea);
		TestEqual(TEXT("Slot round trip"),C.EffectSlot(Effect),Slot);
		TestEqual(TEXT("Positive warning radius follows its class"),C.PreviewRadius(Effect),500.f);
	}
	TestEqual(TEXT("Foreign effect has no reel slot"),C.EffectSlot(EHALArenaEffect::BlackHole),INDEX_NONE);
	TestTrue(TEXT("Out of range slot does not invent an effect"),C.EffectAtSlot(3)==EHALArenaEffect::None);
	FRandomStream A(451),B(451); TSet<EHALArenaEffect> Seen; bool bRepeat=false; auto Last=EHALArenaEffect::None;
	for(int32 I=0;I<300;++I)
	{
		const auto Choice=FHALArenaGeneratorConfig::Draw(A,C.EffectPool);
		TestTrue(TEXT("Positive selection uses authority seed"),Choice==FHALArenaGeneratorConfig::Draw(B,C.EffectPool));
		TestTrue(TEXT("No trap can be selected"),C.EffectSlot(Choice)!=INDEX_NONE);
		Seen.Add(Choice); bRepeat|=Last==Choice; Last=Choice;
	}
	TestEqual(TEXT("All three positive choices occur"),Seen.Num(),3); TestTrue(TEXT("Positive repeats are allowed"),bRepeat);
	C.BlackHoleClass=nullptr; TestTrue(TEXT("Inactive trap classes do not invalidate positive mode"),C.Validate(Error));
	C.BoostAreaClass=nullptr; TestFalse(TEXT("Missing boost class never silently shrinks pool"),C.Validate(Error));
	C={}; C.EnergyAreaClass=nullptr; TestTrue(TEXT("Inactive positive classes do not affect old traps"),C.Validate(Error));
	C.EffectPool=EHALArenaEffectPool::PositiveAreas; TestFalse(TEXT("Selected positive class required"),C.Validate(Error));
	C={}; C.EffectPool=EHALArenaEffectPool::PositiveAreas; C.ForecastMaterial=UMaterial::GetDefaultMaterial(MD_Surface);
	TestFalse(TEXT("Positive mode never shows trap placeholder icons"),C.CanShowForecast());
	C.HealingAreaIcon=NewObject<UTexture2D>(); C.EnergyAreaIcon=NewObject<UTexture2D>(); C.BoostAreaIcon=NewObject<UTexture2D>();
	TestTrue(TEXT("Three assigned icons enable positive reel"),C.CanShowForecast());
	TestTrue(TEXT("Positive slots use correct textures"),C.IconAtSlot(0)==C.HealingAreaIcon && C.IconAtSlot(1)==C.EnergyAreaIcon && C.IconAtSlot(2)==C.BoostAreaIcon);
	C.EffectPool=static_cast<EHALArenaEffectPool>(255); TestFalse(TEXT("Unknown pool rejected"),C.Validate(Error));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPositiveGeneratorGateTest,"HAL.FutureCreation.ArenaGenerator.PositiveMatchGateAndCleanup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPositiveGeneratorGateTest::RunTest(const FString&)
{
	FGeneratorWorld F; auto* Match=F.World->SpawnActor<AHALMatchGameState>(); F.World->SetGameState(Match);
	for(const auto Choice:{EHALArenaEffect::HealingArea,EHALArenaEffect::EnergyArea,EHALArenaEffect::BoostArea})
	{
		Match->SetMatchPhase(EHALMatchPhase::WaitingForPlayers);
		FHALArenaGeneratorConfig C; C.EffectPool=EHALArenaEffectPool::PositiveAreas; C.RandomSeed=SeedFor(Choice,C.EffectPool);
		auto* G=F.Spawn(C); if(!TestNotNull(TEXT("Positive generator"),G)) { return false; }
		TestTrue(TEXT("Positive pool waits for Playing"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Waiting);
		Match->SetMatchPhase(EHALMatchPhase::Playing); FHALArenaGeneratorTestAccess::Pump(G);
		for(int32 I=0;I<4;++I) { FHALArenaGeneratorTestAccess::Due(G); }
		auto* Effect=G->GetGeneratorState().ActiveEffect.Get(); if(!TestNotNull(TEXT("Positive effect spawned"),Effect)) { return false; }
		TestTrue(TEXT("Correct positive choice"),G->GetGeneratorState().Effect==Choice && Effect->IsA(C.EffectClass(Choice)));
		Match->SetMatchPhase(EHALMatchPhase::Finished); FHALArenaGeneratorTestAccess::Pump(G);
		TestTrue(TEXT("Round end destroys positive effect and returns to wait"),Effect->IsActorBeingDestroyed() && G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Waiting);
		G->Destroy();
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALArenaGeneratorCycleTest,"HAL.FutureCreation.ArenaGenerator.AuthorityPhasesAndOwnedLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALArenaGeneratorCycleTest::RunTest(const FString& Parameters)
{
	FGeneratorWorld F;
	for(const auto Choice : {EHALArenaEffect::SlipperyArea,EHALArenaEffect::BlackHole,EHALArenaEffect::ElectricField,
		EHALArenaEffect::HealingArea,EHALArenaEffect::EnergyArea,EHALArenaEffect::BoostArea})
	{
		FHALArenaGeneratorConfig C;
		C.EffectPool = Choice >= EHALArenaEffect::HealingArea ? EHALArenaEffectPool::PositiveAreas : EHALArenaEffectPool::Traps;
		C.RandomSeed=SeedFor(Choice,C.EffectPool);
		C.EffectOffset=FVector(10,20,80); C.SlipperyAreaOffset=FVector(100,0,-20);
		C.BlackHoleOffset=FVector(0,200,30); C.ElectricFieldOffset=FVector(-150,-90,120);
		C.HealingAreaOffset=FVector(40,50,60); C.EnergyAreaOffset=FVector(0,70,80); C.BoostAreaOffset=FVector(-10,-20,-30);
		auto* G=F.Spawn(C); if(!TestNotNull(TEXT("Generator spawns"),G)) { return false; }
		TestFalse(TEXT("No Actor Tick"),G->PrimaryActorTick.bCanEverTick);
		TestEqual(TEXT("Visible box geometry has twelve triangles"),FHALArenaGeneratorTestAccess::BoxTriangles(G),12);
		TestTrue(TEXT("Starts with rolling and concealed result"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Rolling && G->GetGeneratorState().Effect==EHALArenaEffect::None);
		TestEqual(TEXT("Rolling creates no gameplay effect"),OwnedEffects(F.World,G),0);
		TestFalse(TEXT("Runtime config cannot overwrite a warning"),G->ConfigureGenerator(C));
		FHALArenaGeneratorTestAccess::Due(G);
		TestTrue(TEXT("Reveals authority's exact choice"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Revealing && G->GetGeneratorState().Effect==Choice);
		const FVector WarnedCenter=G->GetGeneratorState().EffectCenter;
		const FVector ExpectedOffset = Choice==EHALArenaEffect::SlipperyArea?FVector(110,20,60)
			:Choice==EHALArenaEffect::BlackHole?FVector(10,220,110):Choice==EHALArenaEffect::ElectricField?FVector(-140,-70,200)
			:Choice==EHALArenaEffect::HealingArea?FVector(50,70,140):Choice==EHALArenaEffect::EnergyArea?FVector(10,90,160):FVector(0,0,50);
		TestTrue(TEXT("Reveal captures the selected effect's independent XYZ offset"),WarnedCenter.Equals(G->GetActorLocation()+ExpectedOffset));
		TestEqual(TEXT("No effect during reveal"),OwnedEffects(F.World,G),0);
		FHALArenaGeneratorTestAccess::Due(G);
		TestTrue(TEXT("Hint displays a real noncolliding ring"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Hint && FHALArenaGeneratorTestAccess::Warning(G));
		TestEqual(TEXT("Warning ring has geometry"),FHALArenaGeneratorTestAccess::HintTriangles(G),128);
		{
			const auto* RingMesh=Cast<UDynamicMeshComponent>(FHALArenaGeneratorTestAccess::Ring(G));
			const FLinearColor PoolColor=C.EffectPool==EHALArenaEffectPool::PositiveAreas ? FLinearColor(.08f,1.f,.16f) : FLinearColor(1.f,.06f,.04f);
			const auto* Tint = RingMesh ? Cast<UMaterialInstanceDynamic>(RingMesh->GetMaterial(0)) : nullptr;
			FLinearColor Color;
			TestTrue(TEXT("Hint ring uses its own runtime material after travel"),Tint && Tint->GetOuter()==RingMesh
				&& RingMesh->GetColorOverrideMode()==EDynamicMeshComponentColorOverrideMode::None);
			TestTrue(TEXT("Hint ring uses the pool colour (positive green, traps red)"),Tint
				&& Tint->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")),Color) && Color.Equals(PoolColor));
		}
		TestEqual(TEXT("Hint radius matches selected class"),G->GetGeneratorState().WarningRadius,C.PreviewRadius(Choice));
		FHALArenaGeneratorTestAccess::Due(G);
		TestTrue(TEXT("Warning remains through reaction delay"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Delay && FHALArenaGeneratorTestAccess::Warning(G));
		FHALArenaGeneratorTestAccess::Pump(G); TestEqual(TEXT("No premature effect during delay"),OwnedEffects(F.World,G),0);
		// Moving/scaling the pillar after the warning must not move/resize the already announced field.
		G->SetActorLocation(G->GetActorLocation()+FVector(100,0,0)); G->SetActorScale3D(FVector(2));
		FHALArenaGeneratorTestAccess::Due(G);
		auto* Effect=G->GetGeneratorState().ActiveEffect.Get();
		if(!TestNotNull(TEXT("Selected native effect actually spawned"),Effect)) { return false; }
		TestTrue(TEXT("Active owns exactly one effect"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Active && OwnedEffects(F.World,G)==1);
		TestTrue(TEXT("Preserve selected class"),Effect->IsA(C.EffectClass(Choice)));
		TestTrue(TEXT("Actual field matches warned position and unit scale"),Effect->GetActorLocation().Equals(WarnedCenter) && Effect->GetActorScale3D().Equals(FVector::OneVector));
		if(const auto* Hole=Cast<AHALBlackHole>(Effect)) { TestEqual(TEXT("Keep black hole hold duration"),Hole->GetBlackHoleConfig().DurationSeconds,GetDefault<AHALBlackHole>()->GetBlackHoleConfig().DurationSeconds); }
		if(const auto* Area=Cast<AHALExpandingSlipperyArea>(Effect)) { TestEqual(TEXT("Keep slippery handling"),Area->GetAreaConfig().Handling.LateralGripMultiplier,GetDefault<AHALExpandingSlipperyArea>()->GetAreaConfig().Handling.LateralGripMultiplier); }
		if(const auto* Sphere=Cast<AHALElectricSphereGimmick>(Effect)) { TestEqual(TEXT("Keep electric startup stage"),Sphere->GetSphereConfig().BeginSeconds,GetDefault<AHALElectricSphereGimmick>()->GetSphereConfig().BeginSeconds); }
		if(const auto* Area=Cast<AHALExpandingHealingArea>(Effect)) { TestEqual(TEXT("Keep healing recipe"),Area->GetAreaConfig().Healing.HealPerTick,C.HealingAreaClass->GetDefaultObject<AHALExpandingHealingArea>()->GetAreaConfig().Healing.HealPerTick); }
		if(const auto* Area=Cast<AHALExpandingEnergyArea>(Effect)) { TestEqual(TEXT("Keep energy recipe"),Area->GetAreaConfig().Energy.EnergyPerTick,C.EnergyAreaClass->GetDefaultObject<AHALExpandingEnergyArea>()->GetAreaConfig().Energy.EnergyPerTick); }
		if(const auto* Area=Cast<AHALExpandingBoostArea>(Effect)) { TestEqual(TEXT("Keep boost recipe"),Area->GetAreaConfig().Boost.SpeedLimitMultiplier,C.BoostAreaClass->GetDefaultObject<AHALExpandingBoostArea>()->GetAreaConfig().Boost.SpeedLimitMultiplier); }
		FHALArenaGeneratorTestAccess::Due(G); TestEqual(TEXT("No generator timeout or duplicate while effect lives"),OwnedEffects(F.World,G),1);
		Effect->Destroy(); TestTrue(TEXT("Effect EndPlay drives finished stage"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Finished && !G->GetGeneratorState().ActiveEffect);
		FHALArenaGeneratorTestAccess::Due(G); TestTrue(TEXT("Finished returns to next rolling cycle"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Rolling && G->GetGeneratorState().Cycle==2);
		for(int32 I=0;I<4;++I) { FHALArenaGeneratorTestAccess::Due(G); }
		auto* Last=G->GetGeneratorState().ActiveEffect.Get();
		if(!TestNotNull(TEXT("Second cycle spawns"),Last)) { return false; }
		G->Destroy(); TestTrue(TEXT("Removing pillar removes its remaining effect"),Last->IsActorBeingDestroyed());
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALArenaGeneratorGateTest,"HAL.FutureCreation.ArenaGenerator.MatchGateAndFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALArenaGeneratorGateTest::RunTest(const FString& Parameters)
{
	FGeneratorWorld F; auto* Match=F.World->SpawnActor<AHALMatchGameState>(); F.World->SetGameState(Match);
	FHALArenaGeneratorConfig C; auto* G=F.Spawn(C);
	if(!TestNotNull(TEXT("Generator"),G)) { return false; }
	TestTrue(TEXT("Loading/waiting never consumes a cycle"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Waiting && G->GetGeneratorState().Cycle==0);
	Match->SetMatchPhase(EHALMatchPhase::Playing); FHALArenaGeneratorTestAccess::Pump(G);
	for(int32 I=0;I<4;++I) { FHALArenaGeneratorTestAccess::Due(G); }
	auto* Effect=G->GetGeneratorState().ActiveEffect.Get();
	if(!TestNotNull(TEXT("Playing starts generation"),Effect)) { return false; }
	Match->SetMatchPhase(EHALMatchPhase::Finished); FHALArenaGeneratorTestAccess::Pump(G);
	TestTrue(TEXT("Round ending clears owned effect and waits"),Effect->IsActorBeingDestroyed() && G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Waiting);
	Match->SetMatchPhase(EHALMatchPhase::Playing); FHALArenaGeneratorTestAccess::Pump(G);
	for(int32 I=0;I<3;++I) { FHALArenaGeneratorTestAccess::Due(G); }
	FHALArenaGeneratorTestAccess::LoseClass(G); AddExpectedError(TEXT("lost its selected effect class"),EAutomationExpectedErrorFlags::Contains,1);
	FHALArenaGeneratorTestAccess::Due(G);
	TestTrue(TEXT("Spawn failure stops instead of spinning or substituting"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Disabled && !G->GetGeneratorState().ActiveEffect);
	G->Destroy(); Match->SetMatchPhase(EHALMatchPhase::WaitingForPlayers); C.bWaitForMatchStart=false;
	auto* Preview=F.Spawn(C); if(!TestNotNull(TEXT("Optional preview generator"),Preview)) { return false; }
	TestTrue(TEXT("Startup wait can be explicitly disabled"),Preview->GetGeneratorState().Stage==EHALArenaGeneratorStage::Rolling);
	for(int32 I=0;I<4;++I) { FHALArenaGeneratorTestAccess::Due(Preview); }
	auto* PreviewEffect=Preview->GetGeneratorState().ActiveEffect.Get();
	if(!TestNotNull(TEXT("Preview effect"),PreviewEffect)) { return false; }
	Match->SetMatchPhase(EHALMatchPhase::Finished); FHALArenaGeneratorTestAccess::Pump(Preview);
	TestTrue(TEXT("Disabling startup wait still respects round-end cleanup"),PreviewEffect->IsActorBeingDestroyed() && Preview->GetGeneratorState().Stage==EHALArenaGeneratorStage::Waiting);
	return true;
}
namespace
{
	class FGeneratorTimerProbe : public IAutomationLatentCommand
	{
		TSharedRef<FGeneratorWorld> F; FAutomationTestBase& Test; TWeakObjectPtr<AHALArenaEffectGenerator> Generator;
		double Deadline=FPlatformTime::Seconds()+30; uint64 Last=MAX_uint64; uint32 Stages=0; bool bShortened=false;
	public:
		FGeneratorTimerProbe(TSharedRef<FGeneratorWorld> In,FAutomationTestBase& T,AHALArenaEffectGenerator* G):F(In),Test(T),Generator(G) {}
		bool Update() override
		{
			auto* G=Generator.Get(); if(!G || FPlatformTime::Seconds()>Deadline) { Test.AddError(TEXT("Generator timer loop timeout")); return true; }
			if(Last!=GFrameCounter) { Last=GFrameCounter; F->World->Tick(LEVELTICK_All,.05f); }
			const auto& S=G->GetGeneratorState(); Stages|=1u<<uint8(S.Stage);
			if(OwnedEffects(F->World,G)>1) { Test.AddError(TEXT("Generator overlaps owned effects")); return true; }
			if(S.ActiveEffect && !bShortened) { S.ActiveEffect->SetLifeSpan(.2f); bShortened=true; }
			if(S.Cycle>=2)
			{
				for(const auto Stage : {EHALArenaGeneratorStage::Rolling,EHALArenaGeneratorStage::Revealing,EHALArenaGeneratorStage::Hint,EHALArenaGeneratorStage::Delay,EHALArenaGeneratorStage::Active,EHALArenaGeneratorStage::Finished})
				{ Test.TestTrue(TEXT("Real timers observed every cycle phase"),(Stages&(1u<<uint8(Stage)))!=0); }
				G->Destroy(); return true;
			}
			return false;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALArenaGeneratorTimerTest,"HAL.FutureCreation.ArenaGenerator.RealTimerLoop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALArenaGeneratorTimerTest::RunTest(const FString& Parameters)
{
	auto F=MakeShared<FGeneratorWorld>(); FHALArenaGeneratorConfig C;
	C.RollSeconds=C.RevealSeconds=C.HintSeconds=C.SpawnDelaySeconds=C.FinishSeconds=.15f;
	auto* G=F->Spawn(C); if(!TestNotNull(TEXT("Timer generator"),G)) { return false; }
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FGeneratorTimerProbe>(F,*this,G)); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALArenaGeneratorOccupiedTest,"HAL.FutureCreation.ArenaGenerator.OccupiedRiseAndReentry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALArenaGeneratorOccupiedTest::RunTest(const FString& Parameters)
{
	using Access = FHALArenaGeneratorTestAccess;
	using Stage = EHALArenaGeneratorStage;
	FGeneratorWorld Fixture;
	auto* World=Fixture.World;
	auto* BallClass=LoadClass<ABasicBallActor>(nullptr,TEXT("/Game/Blueprints/Balls/BP_BasicBall.BP_BasicBall_C"));
	if (!TestNotNull(TEXT("Configured ball class"),BallClass)) { return false; }
	for (auto Pool : {EHALArenaEffectPool::Traps,EHALArenaEffectPool::PositiveAreas})
	{
		FHALArenaGeneratorConfig Config; Config.EffectPool=Pool;
		auto* G=Fixture.Spawn(Config);
		if (!TestNotNull(TEXT("Pillar created"),G)) { return false; }
		G->SetActorScale3D(FVector(1.5));
		for (int32 I=0; I<2; ++I)
		{
			auto* Source=NewObject<UStaticMeshComponent>(G); G->AddInstanceComponent(Source);
			Source->SetupAttachment(G->GetRootComponent());
			Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
			Source->SetCollisionEnabled(ECollisionEnabled::NoCollision); Source->RegisterComponent();
		}
		Access::MotionStage(G,Stage::Active,0);
		const FVector Center=Access::Body(G)->GetComponentLocation();
		FActorSpawnParameters P; P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto* First=World->SpawnActor<ABasicBallActor>(BallClass,Center,FRotator::ZeroRotator,P);
		auto* Second=World->SpawnActor<ABasicBallActor>(BallClass,Center+FVector(0,50,0),FRotator::ZeroRotator,P);
		const auto Open=[&](){return !G->GetGeneratorState().bPillarSolid && !Access::Body(G)->IsCollisionEnabled();};
		Access::MotionStage(G,Stage::Finished,.4,.5);
		auto* Motion=Access::MotionRoot(G);
		if (!TestNotNull(TEXT("Moving mesh root"),Motion)) { return false; }
		TestTrue(TEXT("Occupied rise never renders the pillar through the body"),
			FMath::IsNearlyEqual(G->GetActorLocation().Z-Motion->GetComponentLocation().Z,600.,.1));
		Access::MotionStage(G,Stage::Finished,0,0);
		TestTrue(TEXT("Even a zero-duration rise cannot close through occupants"),Open());
		First->SetActorLocation(Center+FVector(700,0,0),false,nullptr,ETeleportType::TeleportPhysics);
		World->TimeSeconds+=.6; Access::MotionStage(G,Stage::Rolling,0);
		TestTrue(TEXT("Next draw still waits for the second ball"),Open());
		Second->SetActorLocation(Center-FVector(700,0,0),false,nullptr,ETeleportType::TeleportPhysics);
		Access::MotionStage(G,Stage::Rolling,0);
		World->TimeSeconds+=.1; Access::MotionStage(G,Stage::Rolling,.1);
		TestTrue(TEXT("Briefly clear still leaves the path open"),Open());
		const double Depth=G->GetActorLocation().Z-Motion->GetComponentLocation().Z;
		TestTrue(TEXT("Visuals rise gradually during clearance"),Depth>0. && Depth<600.);
		const float Contact=First->GetPhysicsRoot()->GetScaledSphereRadius()+Config.PillarHalfExtent.X*1.5f;
		First->SetActorLocation(Center+FVector(Contact+10.,0,0),false,nullptr,ETeleportType::TeleportPhysics);
		World->TimeSeconds+=.2; Access::MotionStage(G,Stage::Rolling,.3);
		TestTrue(TEXT("Scaled box margin detects late reentry"),Open());
		First->SetActorLocation(Center+FVector(700,0,0),false,nullptr,ETeleportType::TeleportPhysics);
		Access::MotionStage(G,Stage::Rolling,.3);
		World->TimeSeconds+=.16; Access::MotionStage(G,Stage::Rolling,.46);
		TestTrue(TEXT("Continuous clearance re-arms without restarting the cycle"),G->GetGeneratorState().bPillarSolid && Access::Body(G)->IsCollisionEnabled());
		First->SetActorLocation(Center+FVector(Contact+10.,0,0),false,nullptr,ETeleportType::TeleportPhysics);
		Access::MotionStage(G,Stage::Rolling,.5);
		TestTrue(TEXT("Ordinary approach to solid pillar never opens it"),Access::Body(G)->IsCollisionEnabled());
		First->Destroy(); Second->Destroy(); G->Destroy();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALArenaGeneratorMeshMotionTest,"HAL.FutureCreation.ArenaGenerator.TwoMeshVisualMotion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALArenaGeneratorMeshMotionTest::RunTest(const FString& Parameters)
{
	FGeneratorWorld F; FHALArenaGeneratorConfig C;
	C.RevealSeconds=1; C.HintSeconds=1; C.SpawnDelaySeconds=2; C.MeshRotationDegrees=180; C.bSolidPillar=true;
	auto* Cube=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
	if(!TestNotNull(TEXT("Fixture geometry"),Cube)) { return false; }
	const FTransform Pose(FRotator(0,30,0),FVector(100,200,10000),FVector(3.5,2,1.5));
	TArray<UStaticMeshComponent*> Originals;
	const auto Spawn=[&](bool Enabled,int32 Count)
	{
		auto* G=F.World->SpawnActorDeferred<AHALArenaEffectGenerator>(AHALArenaEffectGenerator::StaticClass(),Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		auto Config=C; Config.bAnimateMeshes=Enabled; G->ConfigureGenerator(Config);
		for(int32 I=0;I<Count;++I)
		{
			auto* M=NewObject<UStaticMeshComponent>(G); G->AddInstanceComponent(M); M->SetupAttachment(G->GetRootComponent());
			M->SetStaticMesh(Cube); M->SetMobility(EComponentMobility::Movable);
			M->SetRelativeTransform(FTransform(FRotator(0,20*I,0),FVector(25*I,10,40+80*I),FVector(.2,.3,.4)));
			M->SetCollisionEnabled(I==0?ECollisionEnabled::QueryOnly:ECollisionEnabled::QueryAndPhysics); M->SetGenerateOverlapEvents(true);
			M->RegisterComponent(); Originals.Add(M);
		}
		G->FinishSpawning(Pose); return G;
	};
	auto* G=Spawn(true,2); auto* Root=FHALArenaGeneratorTestAccess::MotionRoot(G);
	if(!TestNotNull(TEXT("Two authored meshes create a presentation pivot"),Root)) { return false; }
	TArray<USceneComponent*> Copies; Root->GetChildrenComponents(false,Copies);
	TestEqual(TEXT("Only the two authored meshes have animated copies"),Copies.Num(),2);
	TInlineComponentArray<UStaticMeshComponent*> Owned; G->GetComponents(Owned);
	TestEqual(TEXT("Instance-template copies belong to the actor and survive ownership-based collection"),Owned.Num(),4);
	TArray<FTransform> OriginalPoses;
	for(int32 I=0;I<2;++I)
	{
		auto* Source=Originals[I]; OriginalPoses.Add(Source->GetComponentTransform());
		TestFalse(TEXT("Source render is hidden while the animated copy is shown"),Source->IsVisible());
		TestTrue(TEXT("Authored meshes are visual only even when authored with collision"),Source->GetCollisionEnabled()==ECollisionEnabled::NoCollision && !Source->GetGenerateOverlapEvents() && !Source->IsSimulatingPhysics());
		if(Copies.IsValidIndex(I))
		{
			auto* Copy=Cast<UStaticMeshComponent>(Copies[I]);
			if(!TestNotNull(TEXT("Copy remains a static mesh"),Copy)) { return false; }
			TestTrue(TEXT("Copy geometry and material match the source"),Copy->GetStaticMesh()==Source->GetStaticMesh() && Copy->GetMaterial(0)==Source->GetMaterial(0));
			TestTrue(TEXT("Copies cannot collide, simulate or replicate movement"),Copy->GetCollisionEnabled()==ECollisionEnabled::NoCollision && !Copy->IsSimulatingPhysics() && !Copy->GetIsReplicated());
			TestTrue(TEXT("Copy starts at the exact authored pose"),Copy->GetComponentTransform().Equals(OriginalPoses[I],.001));
		}
	}
	FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Revealing,1);
	const auto RevealEnd=Root->GetComponentTransform();
	FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Hint,0);
	TestTrue(TEXT("No pose jump from reveal to hint"),Root->GetComponentTransform().Equals(RevealEnd,.001));
	FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Delay,0);
	TestTrue(TEXT("Halfway sinks 300 world cm despite nonuniform pillar scale"),Root->GetComponentLocation().Equals(Pose.GetLocation()-FVector(0,0,300),.001));
	TestTrue(TEXT("Both meshes turn about the common pillar axis"),Root->GetComponentQuat().Equals(FRotator(0,120,0).Quaternion(),.001));
	const auto Body=FHALArenaGeneratorTestAccess::Body(G)->GetComponentTransform();
	const auto Text=FHALArenaGeneratorTestAccess::Text(G)->GetComponentTransform();
	const auto Ring=FHALArenaGeneratorTestAccess::Ring(G)->GetComponentTransform();
	const auto Center=G->GetGeneratorState().EffectCenter;
	const auto BlocksPath=[&]()
	{
		FCollisionObjectQueryParams Objects; Objects.AddObjectTypesToQuery(ECC_WorldStatic); Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
		FHitResult Hit; const FVector Middle=Pose.GetLocation()+FVector(0,0,150);
		return F.World->LineTraceSingleByObjectType(Hit,Middle-FVector(1000,0,0),Middle+FVector(1000,0,0),Objects) && Hit.GetActor()==G;
	};
	TestTrue(TEXT("Raised and sinking pillar blocks the physical path"),BlocksPath());
	FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Active,100);
	TestTrue(TEXT("Active keeps meshes fully lowered"),Root->GetComponentLocation().Equals(Pose.GetLocation()-FVector(0,0,600),.001));
	TestTrue(TEXT("Motion never relocates the actor or gameplay field"),G->GetActorTransform().Equals(Pose,.001) && G->GetGeneratorState().EffectCenter==Center);
	TestTrue(TEXT("Pillar collider and stage text remain fixed"),FHALArenaGeneratorTestAccess::Body(G)->GetComponentTransform().Equals(Body,.001) && FHALArenaGeneratorTestAccess::Text(G)->GetComponentTransform().Equals(Text,.001));
	TestTrue(TEXT("Warning position is not dragged underground"),FHALArenaGeneratorTestAccess::Ring(G)->GetComponentTransform().Equals(Ring,.001));
	for(int32 I=0;I<2;++I) { TestTrue(TEXT("Original mesh transforms do not rotate or sink"),Originals[I]->GetComponentTransform().Equals(OriginalPoses[I],.001)); }
	TestTrue(TEXT("Underground disables the box while visual meshes stay noncolliding"),FHALArenaGeneratorTestAccess::Body(G)->GetCollisionEnabled()==ECollisionEnabled::NoCollision
		&& Originals[0]->GetCollisionEnabled()==ECollisionEnabled::NoCollision && Originals[1]->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
	TestFalse(TEXT("Vehicles and balls have an unobstructed path while the pillar is underground"),BlocksPath());
	FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Finished,.5,1);
	TestTrue(TEXT("Finished smoothly raises the meshes"),Root->GetComponentLocation().Equals(Pose.GetLocation()-FVector(0,0,300),.001));
	TestFalse(TEXT("Collision stays off throughout rising"),BlocksPath());
	auto* Fever = NewObject<UHALMatchFeverDefinition>();
	Fever->GimmickWaitMultiplier = .5f;
	const auto BeforeFever = Root->GetComponentTransform();
	FHALArenaGeneratorTestAccess::Fever(G,Fever);
	TestTrue(TEXT("Mid-return Fever preserves the two-mesh pose and the physical path stays open"),
		Root->GetComponentTransform().Equals(BeforeFever,.001) && !BlocksPath());
	FHALArenaGeneratorTestAccess::Due(G);
	TestTrue(TEXT("Fever return finishes with the pillar raised and the path blocked"),Root->GetComponentTransform().Equals(Pose,.001) && BlocksPath());
	FHALArenaGeneratorTestAccess::Fever(G,nullptr);
	FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Finished,1,1);
	TestTrue(TEXT("Collision returns only after the meshes are fully raised"),BlocksPath());
	TestTrue(TEXT("Only the box returns to blocking after rising"),FHALArenaGeneratorTestAccess::Body(G)->GetCollisionEnabled()==ECollisionEnabled::QueryAndPhysics
		&& Originals[0]->GetCollisionEnabled()==ECollisionEnabled::NoCollision && Originals[1]->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
	FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Active,0);
	FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Finished,0,0);
	TestTrue(TEXT("Zero finish time restores immediately without dividing by zero"),Root->GetComponentTransform().Equals(Pose,.001));
	TestTrue(TEXT("Zero finish time also restores collision immediately"),BlocksPath());
	for(const auto Stage : {EHALArenaGeneratorStage::Rolling,EHALArenaGeneratorStage::Waiting,EHALArenaGeneratorStage::Disabled})
	{
		FHALArenaGeneratorTestAccess::MotionStage(G,EHALArenaGeneratorStage::Active,0);
		FHALArenaGeneratorTestAccess::MotionStage(G,Stage,0);
		TestTrue(TEXT("Next cycle or cancellation restores authored pose"),Root->GetComponentTransform().Equals(Pose,.001));
		TestTrue(TEXT("Next cycle or cancellation restores collision"),BlocksPath());
	}
	FHALArenaGeneratorTestAccess::ClearMotion(G);
	TestNull(TEXT("Presentation copies are cleaned up"),FHALArenaGeneratorTestAccess::MotionRoot(G));
	Owned.Reset(); G->GetComponents(Owned); TestEqual(TEXT("Cleanup removes only the two owned copies"),Owned.Num(),2);
	for(int32 I=0;I<2;++I) { TestTrue(TEXT("Cleanup restores source rendering"),Originals[I]->IsVisible() && !Originals[I]->bHiddenInGame && Originals[I]->CastShadow); }
	FHALArenaGeneratorTestAccess::CollisionStage(G,EHALArenaGeneratorStage::Active);
	TestFalse(TEXT("Authority collision switching does not depend on a visual pivot"),BlocksPath());
	FHALArenaGeneratorTestAccess::CollisionStage(G,EHALArenaGeneratorStage::Rolling);
	TestTrue(TEXT("Rootless authority also restores collision"),BlocksPath());
	G->Destroy(); Originals.Reset();
	auto* Disabled=Spawn(false,2);
	TestNull(TEXT("Animation can be disabled"),FHALArenaGeneratorTestAccess::MotionRoot(Disabled));
	FHALArenaGeneratorTestAccess::MotionStage(Disabled,EHALArenaGeneratorStage::Active,0);
	TestTrue(TEXT("Disabling animation keeps only the box collision"),Originals[0]->GetCollisionEnabled()==ECollisionEnabled::NoCollision && FHALArenaGeneratorTestAccess::Body(Disabled)->GetCollisionEnabled()==ECollisionEnabled::QueryAndPhysics);
	TestTrue(TEXT("Disabled animation does not hide the authored meshes"),Originals[0]->IsVisible()); Disabled->Destroy(); Originals.Reset();
	auto* Extra=Spawn(true,3);
	TestNull(TEXT("Do not animate an ambiguous set of extra mesh decorations"),FHALArenaGeneratorTestAccess::MotionRoot(Extra)); Extra->Destroy(); Originals.Reset();
	C.MeshSinkDepth=0; auto* NoSink=Spawn(true,2);
	FHALArenaGeneratorTestAccess::MotionStage(NoSink,EHALArenaGeneratorStage::Active,0);
	TestTrue(TEXT("Zero-depth rotation keeps only the box collision"),Originals[0]->GetCollisionEnabled()==ECollisionEnabled::NoCollision && FHALArenaGeneratorTestAccess::Body(NoSink)->GetCollisionEnabled()==ECollisionEnabled::QueryAndPhysics);
	NoSink->Destroy(); Originals.Reset(); C.MeshSinkDepth=600;
	C.bSolidPillar=false; auto* Nonblocking=Spawn(true,2);
	for(const auto Stage : {EHALArenaGeneratorStage::Rolling,EHALArenaGeneratorStage::Active,EHALArenaGeneratorStage::Finished})
	{
		FHALArenaGeneratorTestAccess::MotionStage(Nonblocking,Stage,1,1);
		TestTrue(TEXT("Solid Pillar opt-out keeps both box and meshes noncolliding"),FHALArenaGeneratorTestAccess::Body(Nonblocking)->GetCollisionEnabled()==ECollisionEnabled::NoCollision
			&& Originals[0]->GetCollisionEnabled()==ECollisionEnabled::NoCollision && Originals[1]->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
	}
	Nonblocking->Destroy(); Originals.Reset(); C.bSolidPillar=true;
	auto* Late=Spawn(true,0);
	for(int32 I=0;I<2;++I)
	{
		auto* Mesh=NewObject<UStaticMeshComponent>(Late); Late->AddInstanceComponent(Mesh); Mesh->SetupAttachment(Late->GetRootComponent());
		Mesh->SetStaticMesh(Cube); Mesh->RegisterComponent();
	}
	FHALArenaGeneratorTestAccess::MotionStage(Late,EHALArenaGeneratorStage::Delay,1);
	auto* LateRoot=FHALArenaGeneratorTestAccess::MotionRoot(Late);
	if(TestNotNull(TEXT("Meshes assembled after BeginPlay also initialize presentation"),LateRoot))
	{ TestTrue(TEXT("Late assembly immediately uses the current stage pose"),LateRoot->GetComponentLocation().Equals(Pose.GetLocation()-FVector(0,0,506.25),.001)); }
	Late->Destroy();
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALArenaGeneratorForecastTest,"HAL.FutureCreation.ArenaGenerator.ForecastRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALArenaGeneratorForecastTest::RunTest(const FString& Parameters)
{
	FString Error; FHALArenaGeneratorConfig Bad;
	Bad.ForecastSideScale=0; TestFalse(TEXT("Reject vanishing side icons"),Bad.Validate(Error));
	Bad={}; Bad.ForecastRollSpeed=0; TestFalse(TEXT("Reject a stalled row"),Bad.Validate(Error));
	Bad={}; Bad.ForecastSpacing=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("Reject nonfinite spacing"),Bad.Validate(Error));
	Bad={}; Bad.ForecastIconSize=5; TestFalse(TEXT("Reject unreadably small icons"),Bad.Validate(Error));
	// Pure row motion: continuous with the roll, never backwards, and resting exactly on the authority's result.
	for(const float Speed : {.5f,8.f,30.f}) for(const float Reveal : {0.f,.6f,1.3f,4.f}) for(const float Rolled : {0.f,.07f,1.5f,1.55f,37.3f})
	for(const auto Effect : {EHALArenaEffect::SlipperyArea,EHALArenaEffect::BlackHole,EHALArenaEffect::ElectricField,
		EHALArenaEffect::HealingArea,EHALArenaEffect::EnergyArea,EHALArenaEffect::BoostArea})
	{
		FHALArenaGeneratorConfig C; C.ForecastRollSpeed=Speed; C.RevealSeconds=Reveal;
		C.EffectPool=Effect>=EHALArenaEffect::HealingArea ? EHALArenaEffectPool::PositiveAreas : EHALArenaEffectPool::Traps;
		FHALArenaGeneratorState S; S.Stage=EHALArenaGeneratorStage::Rolling;
		const double RollEnd=AHALArenaEffectGenerator::ForecastPosition(C,S,Rolled);
		S.Stage=EHALArenaGeneratorStage::Revealing; S.Effect=Effect; S.RolledSeconds=Rolled;
		double Previous=AHALArenaEffectGenerator::ForecastPosition(C,S,0); bool bForward=true;
		if(Reveal>0) { TestTrue(TEXT("Reveal starts where the roll stopped"),FMath::IsNearlyEqual(Previous,RollEnd,1e-4)); }
		for(int32 I=1;I<=64;++I)
		{
			const double Now=AHALArenaEffectGenerator::ForecastPosition(C,S,Reveal*I/64.);
			bForward&=Now>=Previous-1e-9; Previous=Now;
		}
		TestTrue(TEXT("Row never scrolls backwards while decelerating"),bForward);
		const double Rest=AHALArenaEffectGenerator::ForecastPosition(C,S,Reveal+10);
		TestTrue(TEXT("Row rests on a whole icon"),FMath::IsNearlyEqual(Rest,FMath::RoundToDouble(Rest),1e-9) && Rest>=RollEnd-1e-4);
		TestEqual(TEXT("Resting icon is the authority's result"),int32(FMath::RoundToInt64(Rest)%3),C.EffectSlot(Effect));
		TestTrue(TEXT("Stop lands within one extra lap"),Rest-RollEnd>=.75-1e-4 && Rest-RollEnd<=Speed*Reveal/1.6+3.75+1e-4);
		if(Speed*Reveal>=10.39)
		{
			// Long enough to fit a lap: leaves the roll at its own speed and then only ever slows down.
			S.Stage=EHALArenaGeneratorStage::Revealing; S.Effect=Effect;
			const double Step=Reveal/200.; double Last=AHALArenaEffectGenerator::ForecastPosition(C,S,0),LastSpeed=Speed*1.02; bool bSlowing=true;
			for(int32 I=1;I<=200;++I)
			{
				const double Now=AHALArenaEffectGenerator::ForecastPosition(C,S,Step*I),V=(Now-Last)/Step;
				bSlowing&=V<=LastSpeed+1e-6; LastSpeed=V; Last=Now;
			}
			const double First=(AHALArenaEffectGenerator::ForecastPosition(C,S,Reveal*1e-4)-AHALArenaEffectGenerator::ForecastPosition(C,S,0))/(Reveal*1e-4);
			TestTrue(TEXT("Reel leaves the roll at its own speed"),FMath::IsNearlyEqual(First,double(Speed),Speed*.02));
			TestTrue(TEXT("Reel only slows down toward the result"),bSlowing);
		}
		for(const auto Later : {EHALArenaEffect::None,Effect})
		for(const auto Stage : {EHALArenaGeneratorStage::Hint,EHALArenaGeneratorStage::Delay,EHALArenaGeneratorStage::Active,EHALArenaGeneratorStage::Finished})
		{
			S.Stage=Stage; S.Effect=Later;
			TestEqual(TEXT("Later stages hold the result or clear with it"),AHALArenaEffectGenerator::ForecastPosition(C,S,.3),Later==Effect ? Rest : 0.);
		}
	}
	FGeneratorWorld F;
	for(const bool bPanel : {false,true}) for(const auto Choice : {EHALArenaEffect::SlipperyArea,EHALArenaEffect::BlackHole,EHALArenaEffect::ElectricField})
	{
		FHALArenaGeneratorConfig C; C.RandomSeed=SeedFor(Choice); C.bAnimateMeshes=false;
		if(bPanel) { C.ForecastMaterial=UMaterial::GetDefaultMaterial(MD_Surface); }
		auto* G=F.Spawn(C); if(!TestNotNull(TEXT("Generator spawns"),G)) { return false; }
		auto* Panel=FHALArenaGeneratorTestAccess::Panel(G); auto* Text=FHALArenaGeneratorTestAccess::Text(G);
		TestFalse(TEXT("Panel never collides"),Panel->IsCollisionEnabled());
		TestTrue(TEXT("Rolling shows the row only when a material is configured"),Panel->IsVisible()==bPanel && Text->IsVisible()!=bPanel);
		TestEqual(TEXT("Row is one camera-facing quad"),Panel->Elements.Num(),bPanel ? 1 : 0);
		if(bPanel) { TestTrue(TEXT("Quad spans the configured row in world cm"),FMath::IsNearlyEqual(Panel->Elements[0].BaseSizeY*2,C.ForecastSpacing*2+C.ForecastIconSize*1.3f,.01f)
			&& FMath::IsNearlyEqual(Panel->Elements[0].BaseSizeX*2,C.ForecastIconSize*2.1f,.01f)); }
		TestEqual(TEXT("No countdown while rolling"),G->GetForecastCountdown(),-1.f);
		TestTrue(TEXT("Rolling conceals the result"),G->GetGeneratorState().Effect==EHALArenaEffect::None);
		FHALArenaGeneratorTestAccess::Due(G);
		TestTrue(TEXT("Reveal records the measured roll"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Revealing
			&& FMath::IsNearlyEqual(G->GetGeneratorState().RolledSeconds,C.RollSeconds+.001f,.01f));
		FHALArenaGeneratorTestAccess::Due(G);
		TestTrue(TEXT("Locked row shows the authority's exact choice"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Hint && G->GetDisplayedEffect()==Choice);
		TestTrue(TEXT("Countdown starts full at the lock"),FMath::IsNearlyEqual(G->GetForecastCountdown(),1.f,.01f));
		FHALArenaGeneratorTestAccess::Due(G);
		TestTrue(TEXT("Countdown spans hint and delay as one bar"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Delay
			&& FMath::IsNearlyEqual(G->GetForecastCountdown(),C.SpawnDelaySeconds/(C.HintSeconds+C.SpawnDelaySeconds),.01f));
		TestTrue(TEXT("Row stays up until the effect spawns"),Panel->IsVisible()==bPanel);
		FHALArenaGeneratorTestAccess::Due(G);
		TestTrue(TEXT("Row hides once the effect is active"),G->GetGeneratorState().Stage==EHALArenaGeneratorStage::Active && !Panel->IsVisible() && Text->IsVisible()!=bPanel);
		TestEqual(TEXT("No countdown while active"),G->GetForecastCountdown(),-1.f);
		G->Destroy();
		TestFalse(TEXT("Removed pillar leaves no row"),Panel->IsVisible());
	}
	return true;
}
#endif
