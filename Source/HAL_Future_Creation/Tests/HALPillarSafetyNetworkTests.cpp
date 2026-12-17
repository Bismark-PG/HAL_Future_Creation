#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALArenaEffectGenerator.h"
#include "../HALGameplayTags.h"
#include "../HALMatchBallLifecycle.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../TestVehiclePawn.h"
#include "../BasicBallActor.h"
#include "../ArcadeVehicleMovementComponent.h"
#include "AbilitySystemComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"

namespace
{
	// Run the saved Match arena with ListenGameMode on both peers. No map or BP edits.
	class FHALPillarSafetyRun : public IAutomationLatentCommand
	{
		FAutomationTestBase& Test;
		double Deadline=FPlatformTime::Seconds()+65., Placed=-1., Rose=-1., Fell=-1., Done=-1.;
		bool bNamed=false, bSeenLift=false, bSeenFall=false, bSeenReturn=false, bSawBall=false;
		double Peak=0., ProtectedPeak=0.;
		TWeakObjectPtr<AHALArenaEffectGenerator> Red, Green, BallPad;
		TWeakObjectPtr<ABasicBallActor> FreeBall;
		static void Move(ATestVehiclePawn* Car, FVector Point, double Bottom)
		{
			auto* Body=CastChecked<UPrimitiveComponent>(Car->GetRootComponent());
			const auto Box=Body->CalcBounds(FTransform(FQuat::Identity,FVector::ZeroVector,Body->GetComponentScale())).GetBox();
			Point.Z=Bottom-Box.Min.Z;
			Body->SetWorldLocationAndRotation(Point,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
			Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
			Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
			Car->ForceNetUpdate();
		}
	public:
		explicit FHALPillarSafetyRun(FAutomationTestBase& In) : Test(In) {}
		virtual bool Update() override
		{
			if (Done>0.) { return FPlatformTime::Seconds()>Done; }
			if (FPlatformTime::Seconds()>Deadline)
			{
				Test.AddError(FString::Printf(TEXT("Pillar safety timeout: placed=%.2f rise=%.2f fall=%.2f peak=%.1f protected=%.1f observed=%d/%d/%d ball=%d"),
					Placed,Rose,Fell,Peak,ProtectedPeak,bSeenLift,bSeenFall,bSeenReturn,bSawBall));
				return true;
			}
			UWorld* World=nullptr;
			for (const auto& C : GEngine->GetWorldContexts())
			{
				auto* W=C.World();
				if (W && W->IsGameWorld() && (W->IsNetMode(NM_Client) || W->IsNetMode(NM_ListenServer))) { World=W; break; }
			}
			if (!World) { return false; }
			const bool bHost=World->IsNetMode(NM_ListenServer);
			const auto* Arena=GetDefault<UHALMatchBallSettings>()->FindArena(*World);
			if (!Test.TestNotNull(TEXT("Run on the registered Match map"),Arena)) { return true; }
			auto* PC=Cast<AHALPlayerController>(World->GetFirstPlayerController());
			auto* Match=World->GetGameState<AHALMatchGameState>();
			auto* Own=PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			ATestVehiclePawn* Other=nullptr;
			for (TActorIterator<ATestVehiclePawn> It(World);It;++It)
			{ if (*It!=Own && It->GetPlayerState()) { Other=*It; break; } }
			if (!Match || !Own || !Other || !Own->GetPlayerState() || !Own->GetAbilitySystemComponent()) { return false; }
			const double Z=Arena->FloorCenter.Z;
			const double Now=World->GetTimeSeconds();
			const auto Height=[Z](ATestVehiclePawn* Pawn)
			{ return CastChecked<UPrimitiveComponent>(Pawn->GetRootComponent())->Bounds.GetBox().Min.Z-Z; };
			if (!bHost)
			{
				if (!bNamed) { PC->SetName(TEXT("PillarReady")); bNamed=true; }
				if (Match->GetMatchPhase()!=EHALMatchPhase::Playing) { return false; }
				if (Height(Own)<15. && Height(Own)>-10.) { Placed=Now; }
				if (Placed>=0. && !bSeenFall) { Peak=FMath::Max(Peak,Height(Own)); bSeenLift|=Peak>25.; }
				if (bSeenLift && Height(Own)<-180.) { bSeenFall=true; }
				if (bSeenFall && Height(Own)>-8. && Height(Own)<35.)
				{
					PC->SetName(TEXT("PillarDone"));
					Test.AddInfo(FString::Printf(TEXT("Pillar safety client observed rise %.1f cm, fall and return"),Peak));
					Done=FPlatformTime::Seconds()+2.;
				}
				return false;
			}
			if (Other->GetPlayerState()->GetPlayerName()!=TEXT("PillarReady") && Placed<0.) { return false; }
			if (Match->GetMatchPhase()!=EHALMatchPhase::Playing) { PC->HALStartMatch(); return false; }
			if (Placed<0.)
			{
				Red.Reset(); Green.Reset(); BallPad.Reset();
				for (TActorIterator<AHALArenaEffectGenerator> It(World); It; ++It)
				{
					const auto& S=It->GetGeneratorState();
					if (S.Stage!=EHALArenaGeneratorStage::Active || !IsValid(S.ActiveEffect)) { continue; }
					if (S.Effect<=EHALArenaEffect::ElectricField) { Red=*It; }
					else if (!Green.IsValid()) { Green=*It; }
					else { BallPad=*It; }
				}
				if (!Red.IsValid() || !Green.IsValid() || !BallPad.IsValid()) { return false; }
				FPacketSimulationSettings Lag; Lag.PktLag=80; World->GetNetDriver()->SetPacketSimulationSettings(Lag);
				Own->GetAbilitySystemComponent()->AddLooseGameplayTag(HALGameplayTags::State_Combat_ImpactImmune);
				Move(Own,Green->GetActorLocation(),Z+2.);
				Move(Other,Red->GetActorLocation(),Z+2.);
				FActorSpawnParameters Params; Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				auto* Ball=World->SpawnActor<ABasicBallActor>(Arena->PrimaryBallClass.LoadSynchronous(),BallPad->GetActorLocation()+FVector(0,0,85),FRotator::ZeroRotator,Params);
				if (!Test.TestNotNull(TEXT("Free ball on second positive generator"),Ball)) { return true; }
				FreeBall=Ball;
				Placed=Now;
				return false;
			}
			if (Rose<0.)
			{
				if (Now-Placed<.55) { return false; }
				Test.TestTrue(TEXT("Owner car supported before lift"),Other->FindComponentByClass<UArcadeVehicleMovementComponent>()->GetStabilityObservation().bGrounded);
				for (auto* G : {Red.Get(),Green.Get(),BallPad.Get()})
				{
					auto* Effect=G->GetGeneratorState().ActiveEffect.Get();
					if (!Test.TestNotNull(TEXT("Ending a live effect starts rise"),Effect)) { return true; }
					Effect->Destroy();
				}
				Rose=Now;
				return false;
			}
			if (Fell<0.)
			{
				Peak=FMath::Max(Peak,Height(Other)); ProtectedPeak=FMath::Max(ProtectedPeak,Height(Own));
				if (auto* Ball=FreeBall.Get())
				{ bSawBall|=Ball->GetBallState()==EBasicBallState::Free && Ball->GetPhysicsRoot()->GetPhysicsLinearVelocity().Z>200.; }
				if (Now-Rose<1.25) { return false; }
				Test.TestTrue(TEXT("Client vehicle lifted and immune Host stayed grounded"),Peak>35. && ProtectedPeak<15.);
				Test.TestTrue(TEXT("Free ball bounces without becoming an attack"),bSawBall);
				Test.TestTrue(TEXT("Blocked green pad continues the cycle without collision"),
					Green->GetGeneratorState().Stage!=EHALArenaGeneratorStage::Finished && !Green->GetGeneratorState().bPillarSolid
					&& !Green->FindComponentByClass<UBoxComponent>()->IsCollisionEnabled());
				Test.TestTrue(TEXT("Cleared red pad is solid again"),Red->GetGeneratorState().bPillarSolid);
				Test.AddInfo(FString::Printf(TEXT("Pillar safety authority peak %.1f cm, protected %.1f cm, free ball %d"),Peak,ProtectedPeak,bSawBall));
				// Teleport directly below each pad. Both bodies must be rescued beside it, immunity included.
				Move(Own,Green->GetActorLocation(),Z-800.);
				Move(Other,Red->GetActorLocation(),Z-800.);
				Fell=Now;
				return false;
			}
			bSeenReturn|=Height(Own)>-8. && Height(Other)>-8.;
			if (!bSeenReturn || Now-Fell<.9 || Other->GetPlayerState()->GetPlayerName()!=TEXT("PillarDone")) { return false; }
			Test.TestTrue(TEXT("Both cars clear their pillars and stay on the floor"),
				FVector::Dist2D(Own->GetActorLocation(),Green->GetActorLocation())>100. && FVector::Dist2D(Other->GetActorLocation(),Red->GetActorLocation())>100.
				&& Height(Own)>-8. && Height(Other)>-8.);
			Test.TestTrue(TEXT("Green pad closes when protected driver has actually left"),Green->GetGeneratorState().bPillarSolid);
			Own->GetAbilitySystemComponent()->RemoveLooseGameplayTag(HALGameplayTags::State_Combat_ImpactImmune);
			if (FreeBall.IsValid()) { FreeBall->Destroy(); }
			Done=FPlatformTime::Seconds()+4.;
			return false;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPillarSafetyTest,"HAL.NetworkSmoke.PillarSafety.MatchOccupiedRise",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALPillarSafetyTest::RunTest(const FString& Parameters)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALPillarSafetyRun>(*this));
	return true;
}
#endif
