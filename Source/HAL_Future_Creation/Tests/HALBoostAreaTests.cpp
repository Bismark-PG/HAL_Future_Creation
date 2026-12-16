#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "HALVehicleAbilityTestSupport.h"
#include "../HALExpandingBoostArea.h"
#include "../HALBoostAreaReceiver.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
#include "../HALMovementAttributeSet.h"
#include "../HALMovementBoostEffect.h"
#include "../HALGameplayTags.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALDebugSettings.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include <limits>

namespace
{
	struct FBoostWorld
	{
		UWorld* World;
		AHALPlayerState* State;
		AHALPlayerController* PC;
		AHALMatchGameState* Match;
		ATestVehiclePawn* Vehicle=nullptr;
		UHALAbilitySystemComponent* ASC;
		UHALBoostAreaReceiver* Receiver=nullptr;
		FBoostWorld()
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
				Receiver=Vehicle->FindComponentByClass<UHALBoostAreaReceiver>();
			}
			World->InitializeActorsForPlay(FURL(),false); World->SetBegunPlay(true);
			Match->SetMatchPhase(EHALMatchPhase::Playing);
		}
		ATestVehiclePawn* SpawnVehicle()
		{
			auto* Class=LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_RoundedVehiclePawn.BP_RoundedVehiclePawn_C"));
			if(!Class) { return nullptr; }
			FActorSpawnParameters P; P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			auto* V=World->SpawnActor<ATestVehiclePawn>(Class,FVector(0,0,1000),FRotator::ZeroRotator,P);
			if(!V || !V->GetVehicleDefinition()) { return V; }
			auto* D=DuplicateObject<UVehicleDefinition>(V->GetVehicleDefinition(),GetTransientPackage());
			if(!D) { return V; }
			D->SetFlags(RF_Transient); D->ClearFlags(RF_Public|RF_Standalone); D->Abilities={};
			FHALVehicleAbilityTestAccess::UseDefinition(V,D); FHALVehicleAbilityTestAccess::RuntimeConfig(V,D->Abilities);
			V->PreInitializeComponents(); V->InitializeComponents(); V->PostInitializeComponents();
			CastChecked<UPrimitiveComponent>(V->GetRootComponent())->SetSimulatePhysics(false); return V;
		}
		~FBoostWorld() { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); }
		float Acceleration() const { return ASC->GetNumericAttribute(UHALMovementAttributeSet::GetAccelerationMultiplierDeltaAttribute()); }
		float Speed() const { return ASC->GetNumericAttribute(UHALMovementAttributeSet::GetSpeedLimitMultiplierDeltaAttribute()); }
		int32 Markers() const { return ASC->GetTagCount(HALGameplayTags::State_Movement_BoostArea); }
		AHALExpandingBoostArea* Area(FHALExpandingBoostAreaConfig C={})
		{
			const FTransform Pose(Vehicle->GetActorLocation());
			auto* A=World->SpawnActorDeferred<AHALExpandingBoostArea>(AHALExpandingBoostArea::StaticClass(),Pose,Vehicle,Vehicle,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			A->ConfigureArea(C); A->FinishSpawning(Pose); return A;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBoostAreaConfigTest,"HAL.FutureCreation.BoostAreas.Configuration",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALBoostAreaConfigTest::RunTest(const FString&)
{
    FHALExpandingBoostAreaConfig C;
    TestTrue(TEXT("Defaults valid"), C.IsValid());
    TestEqual(TEXT("Acceleration multiplier"), C.Boost.AccelerationMultiplier, 1.5f);
    TestEqual(TEXT("Speed limit multiplier"), C.Boost.SpeedLimitMultiplier, 1.25f);
    TestEqual(TEXT("Seed radius"), C.RadiusAt(0), 1.f);
    TestEqual(TEXT("Full radius"), C.RadiusAt(2), 500.f);
    TestFalse(TEXT("Hold follows expansion"), C.IsExpired(5)); TestTrue(TEXT("Total lifetime"), C.IsExpired(7));
    C.Boost.AccelerationMultiplier=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("NaN rejected"), C.IsValid());
    C={}; C.Boost.SpeedLimitMultiplier=.9f; TestFalse(TEXT("Slow values rejected"), C.IsValid());
    C={}; C.Boost.SpeedLimitMultiplier=3.1f; TestFalse(TEXT("Over maximum rejected"), C.IsValid());
    const auto* GE=GetDefault<UHALBoostAreaEffect>();
    TestEqual(TEXT("Infinite while occupied"), GE->DurationPolicy, EGameplayEffectDurationType::Infinite);
    TestEqual(TEXT("No aggregation with another receiver's effect"), GE->GetStackingType(), EGameplayEffectStackingType::None);
    TestFalse(TEXT("Does not share item removal tag"), GE->GetAssetTags().HasTagExact(HALGameplayTags::Effect_Movement_Boost));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBoostAreaOverlapTest,"HAL.FutureCreation.BoostAreas.OverlapSelectionPreservesTimedBoost",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALBoostAreaOverlapTest::RunTest(const FString&)
{
    FBoostWorld F; if(!TestNotNull(TEXT("Native boost receiver exists"), F.Receiver)) { return false; }
    auto* A=F.World->SpawnActor<AActor>(); auto* B=F.World->SpawnActor<AActor>();
    TestTrue(TEXT("Entry accepted"), F.Receiver->RegisterArea(A,{},5.f));
    TestEqual(TEXT("Entry immediately modifies acceleration"), F.Acceleration(), .5f);
    TestEqual(TEXT("Entry immediately modifies speed limit"), F.Speed(), .25f);
    F.Receiver->RegisterArea(B,{},3.f);
    for(int32 I=0; I<10; ++I) { F.Receiver->RegisterArea(B,{},3.f); }
    TestEqual(TEXT("Overlap never doubles"), F.Acceleration(), .5f); TestEqual(TEXT("One selected effect"), F.Markers(), 1);
    FHALBoostAreaRecipe Push; Push.AccelerationMultiplier=1.8f; Push.SpeedLimitMultiplier=1.1f;
    FHALBoostAreaRecipe Speed; Speed.AccelerationMultiplier=1.2f; Speed.SpeedLimitMultiplier=1.5f;
    F.Receiver->RegisterArea(A,Push,5.f); F.Receiver->RegisterArea(B,Speed,3.f);
    TestNearlyEqual(TEXT("Maximum acceleration across sources"), F.Acceleration(),.8f);
    TestEqual(TEXT("Maximum speed across sources"), F.Speed(),.5f);
    TestEqual(TEXT("Longest area duration wins"),F.Receiver->GetHeldBoostSeconds(),5.f);
    A->Destroy(); TestNearlyEqual(TEXT("Source destruction falls back"), F.Acceleration(),.2f);
    const auto Spec=F.ASC->MakeOutgoingSpec(UHALMovementBoostEffect::StaticClass(),1,F.ASC->MakeEffectContext());
    const auto Skill=F.ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
    TestNearlyEqual(TEXT("Area coexists with skill"), F.Acceleration(),.7f);
    TestEqual(TEXT("Remaining area defines the countdown"),F.Receiver->GetHeldBoostSeconds(),3.f);
    F.Receiver->UnregisterArea(B);
    TestEqual(TEXT("Final exit removes area marker"), F.Markers(),0);
    TestEqual(TEXT("Countdown keeps the pickup visual"),F.ASC->GetTagCount(HALGameplayTags::State_Visual_Pickup_Boost),1);
    TestNotNull(TEXT("Skill survives exit"), F.ASC->GetActiveGameplayEffect(Skill));
    F.ASC->RemoveActiveGameplayEffect(Skill);
    TestNearlyEqual(TEXT("Last area acceleration survives exit"),F.Acceleration(),.2f);
    TestNearlyEqual(TEXT("Last area speed survives exit"),F.Speed(),.5f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBoostAreaCleanupTest,"HAL.FutureCreation.BoostAreas.UnbindDeathAndIndependentHandleCleanup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALBoostAreaCleanupTest::RunTest(const FString&)
{
    FBoostWorld F; if(!TestNotNull(TEXT("Native boost receiver exists"),F.Receiver)) { return false; }
    auto* A=F.World->SpawnActor<AActor>(); F.Receiver->RegisterArea(A,{},5.f);
    const auto Spec=F.ASC->MakeOutgoingSpec(UHALBoostAreaEffect::StaticClass(),1,F.ASC->MakeEffectContext());
    Spec.Data->SetSetByCallerMagnitude(HALGameplayTags::Data_Movement_BoostAreaAcceleration,.1f);
    Spec.Data->SetSetByCallerMagnitude(HALGameplayTags::Data_Movement_BoostAreaSpeed,.1f);
    const auto Independent=F.ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
    F.Receiver->Unbind(); TestTrue(TEXT("Unbind preserves independent same-class effect"), FMath::IsNearlyEqual(F.Acceleration(),.1f));
    F.Receiver->Bind(F.ASC); TestTrue(TEXT("Same Avatar rebind restores selection"),FMath::IsNearlyEqual(F.Acceleration(),.6f));
    F.ASC->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),0);
    TestEqual(TEXT("Death clears all sources synchronously"),F.Receiver->GetAreaCount(),0);
    TestTrue(TEXT("Death removes receiver-owned effect only"),FMath::IsNearlyEqual(F.Acceleration(),.1f));
    TestNotNull(TEXT("Independent handle retained"),F.ASC->GetActiveGameplayEffect(Independent));
    TestFalse(TEXT("Dead Avatar rejects entry"),F.Receiver->RegisterArea(A,{},5.f));
    F.ASC->RemoveActiveGameplayEffect(Independent);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBoostAreaLifecycleTest,"HAL.FutureCreation.BoostAreas.ExpandingBoundsExpiryAndDebugSpawn",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALBoostAreaLifecycleTest::RunTest(const FString&)
{
    FBoostWorld F; if(!TestNotNull(TEXT("Native receiver exists"),F.Receiver)) { return false; }
    auto* A=F.Area(); TestEqual(TEXT("Creator qualifies"),F.Receiver->GetAreaCount(),1);
    TestTrue(TEXT("Area replicates"),A->GetIsReplicated()); TestFalse(TEXT("Cannot replace live config"),A->ConfigureArea({}));
    const auto Center=A->GetActorLocation(); F.Vehicle->SetActorLocation(Center+FVector(250,0,0)); A->UpdateArea();
    TestEqual(TEXT("Outside current seed"),F.Receiver->GetAreaCount(),0);
    F.World->TimeSeconds+=1.1; A->UpdateArea(); TestEqual(TEXT("Expansion reaches vehicle"),F.Receiver->GetAreaCount(),1);
    F.Vehicle->SetActorLocation(Center+FVector(250,0,201)); A->UpdateArea(); TestEqual(TEXT("Outside height"),F.Receiver->GetAreaCount(),0);
    F.Vehicle->SetActorLocation(Center+FVector(250,0,0)); A->UpdateArea();
    F.World->TimeSeconds+=10; A->UpdateArea(); TestTrue(TEXT("Area expired"),A->IsActorBeingDestroyed());
    TestEqual(TEXT("Expiry starts timed boost"),F.Acceleration(),.5f); TestEqual(TEXT("Expiry removes marker"),F.Markers(),0);
#if !UE_BUILD_SHIPPING
    auto* D=GetMutableDefault<UHALDebugSettings>(); const auto Previous=D->DefaultBoostAreaClass; const auto Distance=D->BoostAreaForwardDistance;
    D->DefaultBoostAreaClass=AHALExpandingBoostArea::StaticClass(); D->BoostAreaForwardDistance=350;
    F.PC->HALSpawnBoostArea(); int32 Count=0;
    for(TActorIterator<AHALExpandingBoostArea> It(F.World); It; ++It)
    {
        if(It->IsActorBeingDestroyed()) { continue; } ++Count;
        TestTrue(TEXT("Server chooses forward location"),It->GetActorLocation().Equals(F.Vehicle->GetActorLocation()+F.Vehicle->GetActorForwardVector().GetSafeNormal2D()*350,.01));
    }
    TestEqual(TEXT("One debug area spawned"),Count,1);
    D->DefaultBoostAreaClass.Reset(); F.PC->HALSpawnBoostArea(); Count=0;
    for(TActorIterator<AHALExpandingBoostArea> It(F.World); It; ++It) { if(!It->IsActorBeingDestroyed()) { ++Count; } }
    TestEqual(TEXT("Missing class has no fallback"),Count,1); D->DefaultBoostAreaClass=Previous; D->BoostAreaForwardDistance=Distance;
#endif
    return true;
}
#endif
