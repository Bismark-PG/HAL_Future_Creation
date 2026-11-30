#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../BallControlComponent.h"
#include "../HALIncomingBallWidget.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALSpecialBall.h"
#include "../TestVehiclePawn.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPrimaryArrowProjectionTest,"HAL.FutureCreation.Presentation.PrimaryBallIndicator.Projection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPrimaryArrowProjectionTest::RunTest(const FString&)
{
	for (const FIntPoint Size : { FIntPoint(1920,1080), FIntPoint(1024,768), FIntPoint(720,1280) })
	{
		FMinimalViewInfo View;
		View.FOV=90.f; View.AspectRatio=float(Size.X)/Size.Y;
		const FMatrix Projection=View.CalculateProjectionMatrix();
		auto Project = [&](FVector Center) { return FHALPrimaryBallIndicator::Project(Projection,Size,Center,115.f,.052f,true); };
		const double Right=1000./Projection.M[0][0], Top=1000./Projection.M[1][1];
		TestFalse(TEXT("Centered ball is visible"),Project({0,0,1000}).IsSet());
		TestFalse(TEXT("The shell still overlaps the right edge"),Project({Right+30,0,1000}).IsSet());
		for (const FVector2D Side : {FVector2D(1,0),FVector2D(-1,0),FVector2D(0,1),FVector2D(0,-1),FVector2D(1,-1)})
		{
			const auto Arrow=Project({Right*Side.X*2,-Top*Side.Y*2,1000});
			if (!TestTrue(TEXT("Fully offscreen sphere has an arrow"),Arrow.IsSet())) { continue; }
			const FVector2D Expected=(Side*FVector2D(Size)).GetSafeNormal();
			TestTrue(TEXT("Bearing and anchor align in screen pixels"),(Expected|Arrow->Direction)>.999
				&& (Expected|((Arrow->Position-FVector2D(.5))*FVector2D(Size)).GetSafeNormal())>.999);
			TestTrue(TEXT("Glyph stays inside its viewport"),Arrow->Position.X>0 && Arrow->Position.X<1 && Arrow->Position.Y>0 && Arrow->Position.Y<1);
		}
		const auto Behind=Project({Right,-Top,-1000}), Rear=Project({0,0,-1000});
		TestTrue(TEXT("Behind-camera bearing stays on the correct side"),Behind && Behind->Direction.X>0 && Behind->Direction.Y>0);
		TestTrue(TEXT("Directly behind has a stable bottom indication"),Rear && Rear->Direction.Equals(FVector2D(0,1)));
	}
	return true;
}

namespace
{
	enum class EArrowCheck { FirstCamera, SecondCamera, Driving, Held, Launched, Returning, Done };

	class FPrimaryArrowMatch : public IAutomationLatentCommand
	{
	public:
		explicit FPrimaryArrowMatch(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override;
	private:
		FAutomationTestBase& Test;
		EArrowCheck Stage=EArrowCheck::FirstCamera;
		double Deadline=FPlatformTime::Seconds()+95., Since=0.;
		TWeakObjectPtr<ACameraActor> Camera;
		TWeakObjectPtr<ABasicBallActor> Original;
		bool bStagedPickup=false, bSawReturnGap=false;
	};

	bool FPrimaryArrowMatch::Update()
	{
		const double Now=FPlatformTime::Seconds();
		if (Now>Deadline) { Test.AddError(FString::Printf(TEXT("Primary arrow timed out at stage %d, gap %d"),int32(Stage),bSawReturnGap)); return true; }
		if (Stage==EArrowCheck::Done)
		{
			if (Since==0.) { Since=Now; }
			if (Now-Since<2.) { return false; }
			if (Camera.IsValid()) { Camera->Destroy(); }
			return true;
		}
		UWorld* World=nullptr;
		for (const auto& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->IsGameWorld() && Context.World()->GetMapName().EndsWith(TEXT("MVPB_Match"))) { World=Context.World(); break; }
		auto* PC=World ? Cast<AHALPlayerController>(World->GetFirstPlayerController()) : nullptr;
		auto* Match=World ? World->GetGameState<AHALMatchGameState>() : nullptr;
		if (!PC || !PC->IsLocalController() || !PC->GetPawn() || !Match || Match->PlayerArray.Num()<2) { return false; }
		const bool bHost=World->IsNetMode(NM_ListenServer);
		auto PeerReached = [&](const TCHAR* Name)
		{
			return Match->PlayerArray.ContainsByPredicate([&](const auto& PS) { return PS && PS->GetPlayerName()==Name; });
		};
		if (Match->GetMatchPhase()==EHALMatchPhase::Finished) { return false; }
		const UHALIncomingBallWidget* HUD=nullptr;
		for (TObjectIterator<UHALIncomingBallWidget> It; It; ++It)
			if (It->GetWorld()==World && It->GetOwningPlayer()==PC && It->IsInViewport()) { HUD=*It; break; }
		if (!HUD) { return false; }
		ABasicBallActor* Ball=nullptr;
		for (TActorIterator<ABasicBallActor> It(World); It; ++It)
			if (It->IsPrimaryMatchBall() && !It->IsActorBeingDestroyed()) { Ball=*It; break; }
		if (!Camera.IsValid())
		{
			if (!Ball) { return false; }
			for (const auto& PS : Match->PlayerArray)
				if (!PS || !PS->GetPawn()) { return false; }
			Camera=World->SpawnActor<ACameraActor>(); Original=Ball;
			if (!Test.TestNotNull(TEXT("Local camera fixture"),Camera.Get())) { return true; }
			Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
			if (bHost)
			{
				for (const auto& PS : Match->PlayerArray)
				{
					auto* Car=PS ? Cast<ATestVehiclePawn>(PS->GetPawn()) : nullptr;
					if (!Test.TestNotNull(TEXT("Two driving peers"),Car)) { return true; }
					const double Sign=Car==PC->GetPawn() ? 1. : -1.;
					Car->SetActorLocationAndRotation(FVector(Sign*5300.,Sign*2900.,-92.),FRotator(0,160.,0),false,nullptr,ETeleportType::TeleportPhysics);
					Car->ForceNetUpdate();
				}
				if (AActor* Holder=Ball->GetControlledBy())
					if (auto* Slot=Holder->FindComponentByClass<UBallControlComponent>()) { Slot->ReleaseForRecovery(); }
				Ball->SetActorLocation(FVector(320.,570.,-76.),false,nullptr,ETeleportType::TeleportPhysics);
				Ball->GetPhysicsRoot()->SetPhysicsLinearVelocity(FVector::ZeroVector);
				Ball->GetPhysicsRoot()->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
				// This unmarked special stays present even during the authoritative primary's return gap.
				World->SpawnActor<AHALExplosiveBall>(FVector(800.,4300.,-60.),FRotator::ZeroRotator);
			}
		}
		auto Next = [&] { Stage=EArrowCheck(int32(Stage)+1); Since=0.; };
		const auto& Arrow=HUD->GetPrimaryIndicator();
		if (Stage==EArrowCheck::FirstCamera || Stage==EArrowCheck::SecondCamera)
		{
			if (!Ball) { return false; }
			const bool bOutside=(Stage==EArrowCheck::FirstCamera)!=bHost;
			const double Sign=bHost ? 1. : -1.;
			if (Since==0.)
			{
				const FRotator Look(-73.,bHost ? 28. : 118.,0.);
				const FVector Right=FRotationMatrix(Look).GetUnitAxis(EAxis::Y);
				Camera->SetActorLocationAndRotation(Ball->GetActorLocation()-Look.Vector()*1500.-Right*(bOutside ? Sign*3000. : 0.),Look);
				PC->SetViewTarget(Camera.Get()); Since=Now;
			}
			if (Now-Since<1.) { return false; }
			Test.TestTrue(TEXT("Each local camera independently hides or points at the same free primary"),
				bOutside ? Arrow && Arrow->Direction.X*Sign>.98 : !Arrow);
			if (Stage==EArrowCheck::SecondCamera && !bHost) { PC->SetName(TEXT("ArrowWarm")); }
			Next();
			return false;
		}
		if (Stage==EArrowCheck::Driving)
		{
			if (Match->GetMatchPhase()==EHALMatchPhase::WaitingForPlayers)
			{
				if (bHost && PeerReached(TEXT("ArrowWarm"))) { PC->HALStartMatch(); }
				return false;
			}
			if (Since==0.) { PC->SetViewTarget(PC->GetPawn()); Since=Now; }
			if (Now-Since<1. || !Ball) { return false; }
			int32 X=0,Y=0; PC->GetViewportSize(X,Y);
			FVector2D Pixel;
			const bool bProjected=PC->ProjectWorldLocationToScreen(Ball->GetVisualMesh()->Bounds.Origin,Pixel,true);
			if (!Test.TestTrue(FString::Printf(TEXT("Normal driving view %dx%d, ball at %s, car at %s"),X,Y,*Pixel.ToString(),*PC->GetPawn()->GetActorLocation().ToCompactString()),
				bProjected && Arrow && ((Pixel-FVector2D(X*.5,Y*.5)).GetSafeNormal()|Arrow->Direction)>.998)) { return true; }
			if (FParse::Param(FCommandLine::Get(),TEXT("HALPrimaryArrowShots")))
			{
				const FString Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("PrimaryBallHUD"));
				IFileManager::Get().MakeDirectory(*Dir,true);
				FScreenshotRequest::RequestScreenshot(Dir/(bHost ? TEXT("HostDriving.png") : TEXT("ClientDriving.png")),true,false);
			}
			if (!bHost) { PC->SetName(TEXT("ArrowReady")); }
			Next();
			return false;
		}
		if (Stage==EArrowCheck::Held)
		{
			if (bHost && !bStagedPickup && PeerReached(TEXT("ArrowReady")) && Ball)
			{
				const APawn* Car=PC->GetPawn();
				const FVector Pickup=Car->GetActorLocation()+Car->GetActorForwardVector().GetSafeNormal2D()*310.+FVector(0,0,60.);
				Ball->SetActorLocation(Pickup,false,nullptr,ETeleportType::TeleportPhysics);
				Ball->GetPhysicsRoot()->SetPhysicsLinearVelocity(FVector::ZeroVector);
				Ball->ForceNetUpdate();
				bStagedPickup=true;
			}
			if (Ball && Ball->GetBallState()==EBasicBallState::Controlled && (bHost ? !Arrow : Arrow.IsSet()))
			{ if (!bHost) { PC->SetName(TEXT("ArrowHeld")); } Next(); }
			return false;
		}
		if (Stage==EArrowCheck::Launched)
		{
			if (bHost && PeerReached(TEXT("ArrowHeld")) && Ball && Ball->GetBallState()==EBasicBallState::Controlled)
			{
				const APawn* Car=PC->GetPawn();
				auto* Slot=Car->FindComponentByClass<UBallControlComponent>();
				FVector Recoil;
				if (!Test.TestTrue(TEXT("Host fires the primary"),Slot && Slot->GetHeldBall()==Ball && Slot->LaunchHeldBall(Recoil))) { return true; }
			}
			if (Ball && Ball->GetBallState()==EBasicBallState::Launched && (bHost || Arrow))
			{ if (!bHost) { PC->SetName(TEXT("ArrowFired")); } Next(); }
			return false;
		}
		if (Stage==EArrowCheck::Returning)
		{
			if (bHost && PeerReached(TEXT("ArrowFired")) && Original.IsValid()) { Original->Destroy(); }
			if (!Ball && !Arrow) { bSawReturnGap=true; }
			if (Ball && Ball!=Original.Get() && Arrow && bSawReturnGap && (!bHost || PeerReached(TEXT("ArrowReturned"))))
			{
				if (!bHost) { PC->SetName(TEXT("ArrowReturned")); }
				Test.AddInfo(TEXT("Marker followed the new primary after disappearing during its return warning.")); Next();
			}
			return false;
		}
		return false;
	}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPrimaryArrowNetworkTest,"HAL.NetworkSmoke.PrimaryBallIndicator.FormalMatch",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALPrimaryArrowNetworkTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(),TEXT("HALPrimaryArrowFixture")))
	{ AddWarning(TEXT("Run with -HALPrimaryArrowFixture on a rendering MVPB_Match listen host and client.")); return true; }
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPrimaryArrowMatch>(*this));
	return true;
}
#endif
