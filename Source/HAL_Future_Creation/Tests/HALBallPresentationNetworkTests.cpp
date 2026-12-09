#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "HALVehiclePresentationTestSupport.h"
#include "../HALBallPresentationComponent.h"
#include "../HALHomingBall.h"
#include "../HALPlayerController.h"
#include "../HALMatchGameState.h"
#include "../HALGameFlowPermissions.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALDebugSettings.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

struct FHALBallRelativeNetworkAccess
{
	static bool Acquire(UBallControlComponent* Control, ABasicBallActor* Ball)
	{
		return Control && Ball && Control->AcquireBall(Ball);
	}
	static FVector PredictedLaunchVelocity(const UHALBallPresentationComponent& View)
	{
		return View.PendingShot ? FVector(View.PredictedFlight.Velocity) : FVector::ZeroVector;
	}
	static const FHALBallFlightSample& ConfirmedFlight(const UHALBallPresentationComponent& View) { return View.AcceptedFlight; }
};

namespace
{
	class FBallRelativeLiveTest : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		double Deadline=FPlatformTime::Seconds()+90,Complete=-1;
		bool bPrepared=false,bSetup=false,bDriving=false,bShot=false,bObservedOwn=false,bObservedRemote=false;
		float DriveStart=0, SpawnTime=0; FVector InitialOwn=FVector::ZeroVector;
		TWeakObjectPtr<ABasicBallActor> OwnBall,RemoteBall;
		const bool bHomingFacing=FParse::Param(FCommandLine::Get(),TEXT("HALHomingFacing"));
		const float ClientSteering = FParse::Param(FCommandLine::Get(), TEXT("HALBallMirrorTurn")) ? -.7f : .7f;
		bool bRequestedDrift=bHomingFacing || FParse::Param(FCommandLine::Get(),TEXT("HALBallDrift"));
		bool bHandbrakeApplied=false, bLostHeldDisplay=false;
		double MaxFacingError=0., MaxCarTurn=0., MaxSlipAngle=0.;
		bool bHeldPhoto=false;
		int32 HostLagMs = 80;
		double PressedYaw = 0.;
		uint32 LaunchStateSequence = 0;
		bool bCheckedConfirmedAim = false;
	public:
		explicit FBallRelativeLiveTest(FAutomationTestBase* T):Test(T)
		{
			FParse::Value(FCommandLine::Get(), TEXT("HALBallLagMs="), HostLagMs);
		}
		virtual bool Update() override
		{
			if (Complete>0) { return FPlatformTime::Seconds()-Complete>4; }
			if (FPlatformTime::Seconds()>Deadline) { Test->AddError(TEXT("Ball relative smoke timed out; paired host/client required.")); return true; }
			UWorld* World=nullptr;
			for (const auto& C:GEngine->GetWorldContexts())
			{ auto* W=C.World(); if (W && W->IsGameWorld() && (W->GetNetMode()==NM_Client || W->GetNetMode()==NM_ListenServer)) { World=W; break; } }
			if (!World) { return false; }
			const bool Host=World->GetNetMode()==NM_ListenServer;
			AHALPlayerController* PC=nullptr;
			for (auto It=World->GetPlayerControllerIterator();It;++It) { if (auto* C=Cast<AHALPlayerController>(It->Get());C && C->IsLocalController()) { PC=C;break; } }
			auto* Own=PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			auto* Match=World->GetGameState<AHALMatchGameState>();
			if (!Own || !Own->GetPlayerState() || !Match) { return false; }
			if (!bPrepared)
			{
				auto* A=World->SpawnActor<AActor>(); auto* Floor=NewObject<UStaticMeshComponent>(A); A->AddInstanceComponent(Floor); A->SetRootComponent(Floor);
				Floor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
				Floor->SetCollisionProfileName(TEXT("BlockAll")); Floor->SetWorldLocation(FVector(0,0,9950)); Floor->SetWorldScale3D(FVector(80,80,1)); Floor->RegisterComponent();
				PC->SetName(Host ? TEXT("HAL_BallRReadyH") : TEXT("HAL_BallRReadyC")); bPrepared=true;
			}
			// Other connected players may observe both drivers in a four-player run.
			ATestVehiclePawn* Other=nullptr;
			for (TActorIterator<ATestVehiclePawn> It(World); It; ++It)
			{
				const APlayerState* State=It->GetPlayerState();
				if (*It!=Own && State && State->GetPlayerName().StartsWith(TEXT("HAL_BallR"))) { Other=*It; break; }
			}
			if (!Other) { return false; }
			const FString OtherName=Other->GetPlayerState()->GetPlayerName();
			if (Match->GetMatchPhase()!=EHALMatchPhase::Playing) { if (Host) { PC->HALStartMatch(); } return false; }
			if (Host && !bSetup)
			{
				if (!HALGameFlow::Permissions(World,Own).bBallControl || !HALGameFlow::Permissions(World,Other).bBallControl
					|| UHALAbilitySystemComponent::IsActorStunned(Own) || UHALAbilitySystemComponent::IsActorStunned(Other)
					|| !Own->IsConfigurationValid() || !Other->IsConfigurationValid()) { return false; }
				FPacketSimulationSettings Lag; Lag.PktLag=HostLagMs; World->GetNetDriver()->SetPacketSimulationSettings(Lag);
				auto* BallClass=bHomingFacing ? AHALHomingBall::StaticClass() : GetDefault<UHALDebugSettings>()->DefaultBallClass.LoadSynchronous();
				if (!BallClass) { Test->AddError(TEXT("Missing configured ball class")); return true; }
				int Index=0;
				for (auto* P:{Own,Other})
				{
					auto* Body=FHALPresentationTestAccess::Body(P);
					const auto Bounds=Body->CalcBounds(FTransform(Body->GetComponentScale()));
					Body->SetWorldLocationAndRotation(FVector(Index++ ? 1000:-1000,0,10000+Bounds.BoxExtent.Z-Bounds.Origin.Z+.5),FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
					Body->SetPhysicsLinearVelocity(FVector::ZeroVector); Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector); P->ForceNetUpdate();
					FTransform Target; P->FindComponentByClass<UBallControlComponent>()->GetControlTargetWorldTransform(Target);
					FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
					const FRotator SpawnRotation(0.,bHomingFacing ? 90. : 0.,0.);
					const FVector Pickup=bHomingFacing ? P->GetActorLocation()+FVector(310,0,60) : Target.GetLocation()+FVector(120,30,0);
					auto* B=World->SpawnActor<ABasicBallActor>(BallClass,Pickup,SpawnRotation,Spawn);
					if (!B) { Test->AddError(TEXT("Failed to spawn the test ball")); return true; }
					if (!bHomingFacing && !FHALBallRelativeNetworkAccess::Acquire(P->FindComponentByClass<UBallControlComponent>(),B))
					{
						Test->AddError(FString::Printf(TEXT("Constrained capture failed for %s: ball %s, state=%d seq=%u ready=%d permission=%d stun=%d locks=%.2f/%.2f now=%.2f carSim=%d ballSim=%d"),
							*P->GetName(),*B->GetName(),int32(B->GetBallState()),B->GetBallStateSequence(),B->IsConfigurationValid(),HALGameFlow::Permissions(World,P).bBallControl,
							UHALAbilitySystemComponent::IsActorStunned(P),B->GetBallRepState().GlobalPickupLockEndServerTime,B->GetBallRepState().ReacquireLockEndServerTime,
							World->GetTimeSeconds(),Body->IsSimulatingPhysics(),B->GetPhysicsRoot()->IsSimulatingPhysics()));
						return true;
					}
					if (P==Own) { OwnBall=B; } else { RemoteBall=B; }
				}
				SpawnTime=World->GetTimeSeconds(); bSetup=true;
			}
			if (!Host)
			{
				for (TActorIterator<ABasicBallActor> It(World);It;++It)
				{
					if (It->GetBallState()!=EBasicBallState::Controlled || (bHomingFacing && !It->IsA<AHALHomingBall>())) { continue; }
					if (It->GetControlledBy()==Own) { OwnBall=*It; } else if (It->GetControlledBy()==Other) { RemoteBall=*It; }
				}
			}
			if (!OwnBall.IsValid() || !RemoteBall.IsValid()) { return false; }
			if (Host && bHomingFacing && (OwnBall->GetControlledBy()!=Own || RemoteBall->GetControlledBy()!=Other))
			{
				if (World->GetTimeSeconds()-SpawnTime<8.f) { return false; }
				for (const auto* P : {Own,Other})
				{
					const auto* B=P==Own ? OwnBall.Get() : RemoteBall.Get();
					Test->AddError(FString::Printf(TEXT("Automatic missile pickup: car=%s ball=%s current=%s eligible=%d distance=%.0f"),
						*GetNameSafe(P), *GetNameSafe(B), *GetNameSafe(P->FindComponentByClass<UBallControlComponent>()->GetHeldBall()),
						B->CanBeControlledBy(P), FVector::Dist(P->GetActorLocation(),B->GetActorLocation())));
				}
				return true;
			}
			auto* Local=OwnBall->FindComponentByClass<UHALBallPresentationComponent>();
			auto* Remote=RemoteBall->FindComponentByClass<UHALBallPresentationComponent>();
			if (!Local || !Remote) { Test->AddError(TEXT("Replicated ball presentation components missing")); return true; }
			if (!Host && Local->GetVisualMode()==EHALBallVisualMode::Relative && Remote->GetVisualMode()==EHALBallVisualMode::Relative)
			{
				bObservedOwn=true; bObservedRemote=true;
				if (!bDriving) { PC->SetName(TEXT("HAL_BallRBoundC")); }
			}
			if (!bDriving && ((Host && OtherName.Contains(TEXT("Bound"))) || (!Host && OtherName.Contains(TEXT("Drive")))))
			{
				bDriving=true; DriveStart=World->GetTimeSeconds(); InitialOwn=Own->GetActorLocation();
				FHALPresentationTestAccess::SetInput(Own,Host ? -ClientSteering : ClientSteering,1);
				if (Host) { PC->SetName(TEXT("HAL_BallRDriveH")); }
			}
			if (!bDriving) { return false; }
			const float Elapsed=World->GetTimeSeconds()-DriveStart;
			if (bRequestedDrift && !bHandbrakeApplied && Elapsed>.6f)
			{
				FHALPresentationTestAccess::SetInput(Own,Host ? -ClientSteering : ClientSteering,1,true);
				bHandbrakeApplied=true;
			}
			if (bHomingFacing && !bShot)
			{
				for (const ABasicBallActor* Pod : {OwnBall.Get(),RemoteBall.Get()})
				{
					const AActor* Holder=Pod->GetControlledBy();
					if (!Holder) { Test->AddError(TEXT("Missile lost its holder during the steering sample")); return true; }
					const double Yaw=Holder->GetActorRotation().Yaw;
					const double Nose=Pod->GetVisualMesh()->GetForwardVector().Rotation().Yaw;
					MaxFacingError=FMath::Max(MaxFacingError,FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw,Nose)));
				}
				MaxCarTurn=FMath::Max(MaxCarTurn,FMath::Abs(Own->GetActorRotation().Yaw));
				const FVector Velocity=Own->GetVelocity();
				if (bHandbrakeApplied && Velocity.Size2D()>100.)
				{
					const double Slip=FMath::Abs(FMath::FindDeltaAngleDegrees(Own->GetActorRotation().Yaw,Velocity.Rotation().Yaw));
					MaxSlipAngle=FMath::Max(MaxSlipAngle,Slip);
					if (!Host && !bHeldPhoto && Slip>15. && FParse::Param(FCommandLine::Get(),TEXT("HALHomingShots")))
					{
						FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("HomingBall/ClientHeldTurn.png")),true,false);
						bHeldPhoto=true;
					}
				}
			}
			if (!Host && !bShot)
			{
				for (const auto* View : {Local,Remote})
				{
					const auto* Ball=CastChecked<ABasicBallActor>(View->GetOwner());
					const auto Mode=View->GetVisualMode();
					// This driver has not fired yet. The remote driver can already have fired on the host;
					// its flight mode is entered only by a newer authoritative event beating possession replication.
					const bool bRemoteRelease = View==Remote && Mode==EHALBallVisualMode::Flight && Ball->GetControlledBy()==Other;
					if (Ball->GetBallState()==EBasicBallState::Controlled && Mode!=EHALBallVisualMode::Relative
						&& Mode!=EHALBallVisualMode::RelativeHold && !bRemoteRelease)
					{ bLostHeldDisplay=true; }
				}
			}
			if (!bShot && Elapsed>2)
			{
				Test->TestTrue(TEXT("Actual driving input moves owning car"),FVector::Dist2D(InitialOwn,Own->GetActorLocation())>100);
				if (Host)
				{ Test->TestTrue(TEXT("Authority sampled both constrained balls"),Local->GetPublishedSampleCount()>10 && Remote->GetPublishedSampleCount()>10); }
				else
				{
					Test->TestTrue(TEXT("Both local and remote holder paths rendered"),bObservedOwn && bObservedRemote);
					Test->TestTrue(TEXT("Repeated physics samples reached client"),Local->GetReceivedSampleCount()>10 && Remote->GetReceivedSampleCount()>10);
					Test->TestTrue(TEXT("Held presentation persists while steering"),Local->GetRelativeDisplayFrames()>30 && Remote->GetRelativeDisplayFrames()>30);
					Test->TestFalse(TEXT("Neither confirmed possession switches back to physics while steering"),bLostHeldDisplay);
					UE_LOG(LogTemp,Display,TEXT("HAL held-ball drive: LocalSamples=%u RemoteSamples=%u LostHeldDisplay=%d Handbrake=%d"),
						Local->GetReceivedSampleCount(),Remote->GetReceivedSampleCount(),bLostHeldDisplay,bHandbrakeApplied);
				}
				if (bHomingFacing)
				{
					FHALPresentationTestAccess::SetInput(Own,0);
					Test->TestTrue(TEXT("Both held missile noses track their respective cars"),MaxFacingError<2.);
					Test->TestTrue(TEXT("Driver changed heading and slid across its forward axis"),MaxCarTurn>15. && MaxSlipAngle>8.);
					Test->AddInfo(FString::Printf(TEXT("Homing held: host=%d max facing error %.2f deg, car turn %.1f, handbrake slip %.1f"),Host,MaxFacingError,MaxCarTurn,MaxSlipAngle));
					Complete=FPlatformTime::Seconds();
					return false;
				}
				PressedYaw = Own->GetActorForwardVector().Rotation().Yaw;
				LaunchStateSequence = OwnBall->GetBallStateSequence() + 1;
				const FVector CarVelocity = FHALPresentationTestAccess::Body(Own)->GetPhysicsLinearVelocity();
				FHALPresentationTestAccess::StartLaunch(Own);
				if (bRequestedDrift)
				{
					const FVector Shot = Host ? FVector(Local->GetFlightSample().Velocity) : FHALBallRelativeNetworkAccess::PredictedLaunchVelocity(*Local);
					const double Slip = FMath::FindDeltaAngleDegrees(PressedYaw, CarVelocity.Rotation().Yaw);
					const double Error = FMath::FindDeltaAngleDegrees(PressedYaw, Shot.Rotation().Yaw);
					Test->AddInfo(FString::Printf(TEXT("Drift shot %s: nose=%.2f slip=%.2f shot=%.2f error=%.2f deg"),
						Host ? TEXT("authority") : TEXT("owner prediction"), PressedYaw, Slip, Shot.Rotation().Yaw, Error));
					Test->TestTrue(TEXT("Shot taken while sliding across the nose"), bHandbrakeApplied && FMath::Abs(Slip) > 5. && CarVelocity.Size2D() > 100.);
					Test->TestTrue(TEXT("Initial shot travels along the nose while drifting"), Shot.Size2D() > 100. && FMath::Abs(Error) < .1);
				}
				FHALPresentationTestAccess::SetInput(Own,0);
				bShot=true;
			}
			if (bShot && bRequestedDrift && !Host && !bCheckedConfirmedAim)
			{
				const auto& Sample = FHALBallRelativeNetworkAccess::ConfirmedFlight(*Local);
				if (Sample.Segment == 1 && Sample.StateSequence == LaunchStateSequence)
				{
					const double ConfirmedYaw = FVector(Sample.Velocity).Rotation().Yaw;
					const double Error = FMath::FindDeltaAngleDegrees(PressedYaw, ConfirmedYaw);
					Test->AddInfo(FString::Printf(TEXT("Drift shot owner confirmation: press=%.2f server=%.2f error=%.3f deg"), PressedYaw, ConfirmedYaw, Error));
					Test->TestTrue(TEXT("The accepted server shot follows the client nose at press"), FMath::Abs(Error) < .1);
					bCheckedConfirmedAim = true;
				}
			}
			const auto ReleaseDisplayed = [](const UHALBallPresentationComponent& View, const ABasicBallActor& Ball)
			{
				return View.GetVisualMode()==EHALBallVisualMode::Physics || (View.GetVisualMode()==EHALBallVisualMode::Flight
					&& View.GetFlightSample().Segment && View.GetFlightSample().StateSequence==Ball.GetBallStateSequence());
			};
			if (bShot && Elapsed>4 && OwnBall->GetBallState()!=EBasicBallState::Controlled && RemoteBall->GetBallState()!=EBasicBallState::Controlled
				&& (Host || (ReleaseDisplayed(*Local,*OwnBall.Get()) && ReleaseDisplayed(*Remote,*RemoteBall.Get()))))
			{
				Test->TestTrue(TEXT("Both ball physics roots remain alive after launch"),OwnBall->GetPhysicsRoot()->IsSimulatingPhysics() && RemoteBall->GetPhysicsRoot()->IsSimulatingPhysics());
				if (bRequestedDrift && !Host) { Test->TestTrue(TEXT("Received the initial authoritative flight of the client's shot"), bCheckedConfirmedAim); }
				if (!Host) { Test->TestEqual(TEXT("Only an active confirmed flight owns the released mesh"),OwnBall->GetVisualMesh()->IsUsingAbsoluteLocation(),Local->GetVisualMode()==EHALBallVisualMode::Flight); }
				UE_LOG(LogTemp,Display,TEXT("HAL BallRelative smoke: Host=%d Complete=1 OwnSamples=%u RemoteSamples=%u OwnRelativeFrames=%u RemoteRelativeFrames=%u Resimulations=%d HostOutgoingLag=%dms"),
					Host,Host ? Local->GetPublishedSampleCount():Local->GetReceivedSampleCount(),Host ? Remote->GetPublishedSampleCount():Remote->GetReceivedSampleCount(),
					Local->GetRelativeDisplayFrames(),Remote->GetRelativeDisplayFrames(),Own->FindComponentByClass<UArcadeVehicleMovementComponent>()->GetResimulationRunCount(),HostLagMs);
				Complete=FPlatformTime::Seconds();
			}
			return false;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBallRelativeNetworkTest,"HAL.NetworkSmoke.BallRelativePresentation",
	EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALBallRelativeNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBallRelativeLiveTest>(this)); return true; }
#endif
