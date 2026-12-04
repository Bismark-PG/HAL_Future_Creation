#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "HALVehiclePresentationTestSupport.h"
#include "../HALDebugSettings.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALMagnetBeamPresentationComponent.h"
#include "../HALBallComicFXComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "TimerManager.h"

struct FHALCaptureOnsetFixture
{
	// Let both peers see each loose ball at rest, then resume the normal authority scan.
	static void AllowScan(ATestVehiclePawn& Car, bool bAllow)
	{
		auto* Control = Car.FindComponentByClass<UBallControlComponent>();
		auto& Timers = Car.GetWorldTimerManager();
		if (bAllow) { Timers.UnPauseTimer(Control->AcquisitionTimerHandle); }
		else { Timers.PauseTimer(Control->AcquisitionTimerHandle); }
	}
};

namespace
{
	constexpr int32 Trials = 12;
	constexpr double FloorZ = 10000.;
	constexpr double SpawnX = 300.;

	struct FCaptureObservation
	{
		TWeakObjectPtr<ABasicBallActor> Ball;
		FVector Start = FVector::ZeroVector, Direction = FVector::ZeroVector;
		double SettleUntil = 0.;
		int32 Trial = 0;
		bool bMoved = false, bHeld = false, bEffect = false, bEffectInterrupted = false;
	};

	class FCaptureOnsetRun : public IAutomationLatentCommand
	{
	public:
		explicit FCaptureOnsetRun(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			const double Now = FPlatformTime::Seconds(); // Shared Windows performance counter across the paired processes.
			if (FinishedAt > 0.) { return Now - FinishedAt > 3.; }
			if (Now > Deadline) { Test.AddError(TEXT("Capture onset timed out waiting for the paired peers or observations")); return true; }
			UWorld* World = nullptr;
			for (const auto& Context : GEngine->GetWorldContexts())
			{
				auto* W = Context.World();
				if (W && W->IsGameWorld() && (W->GetNetMode() == NM_Client || W->GetNetMode() == NM_ListenServer))
				{ World = W; break; }
			}
			if (!World) { return false; }
			const bool bHost = World->GetNetMode() == NM_ListenServer;
			auto* PC = Cast<AHALPlayerController>(World->GetFirstPlayerController());
			auto* Own = PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			auto* Match = World->GetGameState<AHALMatchGameState>();
			if (!Own || !Own->GetPlayerState() || !Match) { return false; }
			if (!bReady)
			{
				auto* Actor = World->SpawnActor<AActor>();
				auto* Floor = NewObject<UStaticMeshComponent>(Actor);
				Actor->AddInstanceComponent(Floor); Actor->SetRootComponent(Floor);
				Floor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
				Floor->SetCollisionProfileName(TEXT("BlockAll"));
				Floor->SetWorldLocation(FVector(0, 0, FloorZ - 50.)); Floor->SetWorldScale3D(FVector(80, 80, 1)); Floor->RegisterComponent();
				PC->SetName(bHost ? TEXT("OnsetHost") : TEXT("OnsetClient"));
				bReady = true;
			}
			ATestVehiclePawn* Other = nullptr;
			for (TActorIterator<ATestVehiclePawn> It(World); It; ++It)
			{
				if (*It != Own && It->GetPlayerState() && It->GetPlayerState()->GetPlayerName().StartsWith(TEXT("Onset")))
				{ Other = *It; break; }
			}
			if (!Other) { return false; }
			if (Match->GetMatchPhase() != EHALMatchPhase::Playing) { if (bHost) { PC->HALStartMatch(); } return false; }
			ATestVehiclePawn* Cars[] = { bHost ? Own : Other, bHost ? Other : Own };
			if (!bRunning)
			{
				FPacketSimulationSettings Settings;
				if (FParse::Param(FCommandLine::Get(), TEXT("HALCaptureWeakNet")))
				{
					// Calibrate wire delay against the in-game RTT; the two peers' tick intervals also contribute.
					int32 MinimumLagMs = 10;
					FParse::Value(FCommandLine::Get(), TEXT("HALCaptureLagMin="), MinimumLagMs);
					Settings.PktLagMin = FMath::Clamp(MinimumLagMs, 0, 200);
					Settings.PktJitter = 20;
					Settings.PktLoss = 1;
				}
				World->GetNetDriver()->SetPacketSimulationSettings(Settings);
				UE_LOG(LogTemp, Display, TEXT("CaptureOnset network min=%d jitter=%d loss=%d"), Settings.PktLagMin, Settings.PktJitter, Settings.PktLoss);
				if (bHost)
				{
					for (int32 I = 0; I < 2; ++I)
					{
						auto* Body = FHALPresentationTestAccess::Body(Cars[I]);
						const auto Bounds = Body->CalcBounds(FTransform(Body->GetComponentScale()));
						Body->SetWorldLocationAndRotation(FVector(0, I ? 1000 : -1000, FloorZ + Bounds.BoxExtent.Z - Bounds.Origin.Z + .5),
							FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
						Body->SetPhysicsLinearVelocity(FVector::ZeroVector); Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
						Cars[I]->ForceNetUpdate();
					}
				}
				NextTrial = Now + 2.;
				bRunning = true;
			}
			if (bHost && Round < Trials && Now >= NextTrial)
			{
				const auto Class = GetDefault<UHALDebugSettings>()->DefaultBallClass.LoadSynchronous();
				for (int32 I = 0; I < 2; ++I)
				{
					FHALCaptureOnsetFixture::AllowScan(*Cars[I], false);
					if (Spawned[I].IsValid()) { Spawned[I]->Destroy(); }
					FActorSpawnParameters Params; Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
					FVector LoosePosition(SpawnX, (I ? 1000 : -1000) + 175., FloorZ + 50.);
					Spawned[I] = World->SpawnActor<ABasicBallActor>(Class, LoosePosition, FRotator::ZeroRotator, Params);
					if (!Spawned[I].IsValid()) { Test.AddError(TEXT("Configured ordinary ball failed to spawn")); return true; }
					LoosePosition.Z = FloorZ + Spawned[I]->GetPhysicsRoot()->GetScaledSphereRadius();
					Spawned[I]->SetActorLocation(LoosePosition, false, nullptr, ETeleportType::TeleportPhysics);
				}
				++Round; EnableAt = Now + 1.5 + .017 * (Round % 6); NextTrial = EnableAt + 1.2;
			}
			if (bHost && EnableAt > 0. && Now >= EnableAt)
			{
				for (int32 I = 0; I < 2; ++I)
				{
					Spawned[I]->GetPhysicsRoot()->WakeAllRigidBodies();
					FHALCaptureOnsetFixture::AllowScan(*Cars[I], true);
				}
				EnableAt = -1.;
			}
			for (TActorIterator<ABasicBallActor> It(World); It; ++It)
			{
				auto* Ball = *It;
				const FVector Drawn = Ball->GetVisualMesh()->GetComponentLocation();
				if (Drawn.Z < FloorZ - 10. || FMath::Abs(FMath::Abs(Drawn.Y) - 1000.) > 350.) { continue; }
				const int32 Lane = Drawn.Y > 0. ? 1 : 0;
				auto& O = Observations[Lane];
				if (O.Ball.Get() != Ball)
				{
					if (O.Trial && !Complete(O)) { Test.AddError(TEXT("Previous capture lacked visible motion, correct holder, or effect")); }
					O.Ball = Ball; ++O.Trial; O.bMoved = O.bHeld = O.bEffect = O.bEffectInterrupted = false;
					O.SettleUntil = Now + .85;
					Test.TestTrue(TEXT("Loose ball visible before acquisition"), Ball->GetBallState() == EBasicBallState::Free);
				}
				// Discard free-ball settling and the initial proxy transform on both peers.
				if (Now < O.SettleUntil)
				{
					O.Start = Drawn;
					FTransform Target;
					Cars[Lane]->FindComponentByClass<UBallControlComponent>()->GetControlTargetWorldTransform(Target);
					O.Direction = (Target.GetLocation() - Drawn).GetSafeNormal2D();
					continue;
				}
				if (!O.bMoved && FVector::DotProduct(Drawn - O.Start, O.Direction) >= 2.)
				{
					Test.TestTrue(TEXT("Authority motion begins after the grip"), !bHost || Ball->GetBallState() == EBasicBallState::Controlled);
					UE_LOG(LogTemp, Display, TEXT("CaptureOnset motion trial=%d lane=%d stamp=%.6f ping=%.1f start=%s drawn=%s"), O.Trial, Lane, Now, Own->GetPlayerState()->GetPingInMilliseconds(), *O.Start.ToCompactString(), *Drawn.ToCompactString());
					O.bMoved = true;
				}
				if (!O.bHeld && Ball->GetBallState() == EBasicBallState::Controlled)
				{
					Test.TestTrue(TEXT("Ordinary ball has the intended holder"), Ball->GetControlledBy() == Cars[Lane]);
					O.bHeld = Ball->GetControlledBy() == Cars[Lane];
				}
				const auto Phase = Ball->FindComponentByClass<UHALMagnetBeamPresentationComponent>()->GetPhase();
				auto* Comic = Ball->FindComponentByClass<UHALBallComicFXComponent>();
				const bool bEffectShown = (Phase == EHALMagnetBeamPhase::Attach || Phase == EHALMagnetBeamPhase::Hold)
					&& Comic->GetHoldRingPhase() == EHALBallHoldRingPhase::Shown && Comic->IsAimActive();
				if (O.bEffect && !bEffectShown && !O.bEffectInterrupted)
				{
					Test.AddError(TEXT("A confirmed capture lost its effects while the Host still held the ball"));
					O.bEffectInterrupted = true;
				}
				if (!O.bEffect && bEffectShown)
				{
					const auto* Sync = IConsoleManager::Get().FindConsoleVariable(TEXT("hal.BallCaptureStart"));
					if (Sync && Sync->GetInt() != 0)
					{
						const auto& View = Ball->GetPresentationState();
						Test.TestTrue(TEXT("Effect uses this authority grip and its settled world origin"),
							View.Holder == Cars[Lane] && Ball->GetCaptureAge() >= 0.f && View.CaptureStart.Position.Equals(O.Start, 2.));
					}
					UE_LOG(LogTemp, Display, TEXT("CaptureOnset effect trial=%d lane=%d stamp=%.6f age=%.6f"), O.Trial, Lane, Now, Ball->GetCaptureAge());
					O.bEffect = true;
				}
			}
			if (Observations[0].Trial == Trials && Observations[1].Trial == Trials && Complete(Observations[0]) && Complete(Observations[1]))
			{
				UE_LOG(LogTemp, Display, TEXT("CaptureOnset complete trials=%d render=%d"), Trials, int32(FApp::CanEverRender()));
				FinishedAt = Now;
			}
			return false;
		}
	private:
		static bool Complete(const FCaptureObservation& O) { return O.bMoved && O.bHeld && (!FApp::CanEverRender() || O.bEffect); }
		FAutomationTestBase& Test;
		double Deadline = FPlatformTime::Seconds() + 110., FinishedAt = -1., EnableAt = -1., NextTrial = 0.;
		bool bReady = false, bRunning = false;
		int32 Round = 0;
		TWeakObjectPtr<ABasicBallActor> Spawned[2];
		FCaptureObservation Observations[2];
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBallCaptureOnsetNetworkTest, "HAL.NetworkSmoke.BallCaptureOnset",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALBallCaptureOnsetNetworkTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCaptureOnsetRun>(*this));
	return true;
}
#endif
