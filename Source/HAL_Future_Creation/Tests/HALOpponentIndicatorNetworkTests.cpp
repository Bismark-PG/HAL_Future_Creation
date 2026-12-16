#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../BasicBallActor.h"
#include "../HALBallComicFXSettings.h"
#include "../HALArenaPortal.h"
#include "../HALElectricWallGimmick.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
#include "../HALIncomingBallWidget.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALPlayerIdentitySettings.h"
#include "../HALPlayerState.h"
#include "../HALRoomComponent.h"
#include "../HALSmokeScreen.h"
#include "../HALSmokeScreenAbility.h"
#include "../HALVehiclePresentationComponent.h"
#include "../TestVehiclePawn.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
	enum ESeatScene { Waiting, Spread, Together, Incoming, Reentry, Concealed, Spectating, Finished };
	const TCHAR* SceneNames[] = {TEXT("Waiting"),TEXT("EdgeSpread"),TEXT("EdgeTogether"),TEXT("EdgeIncoming"),TEXT("EdgeReentry"),TEXT("EdgeSmoke"),TEXT("EdgeSpectating"),TEXT("EdgeDone")};

	void Park(AActor& Actor, FVector Position)
	{
		Actor.SetActorLocationAndRotation(Position, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
		if (auto* Root = Cast<UPrimitiveComponent>(Actor.GetRootComponent()); Root && Root->IsSimulatingPhysics())
		{
			Root->SetPhysicsLinearVelocity(FVector::ZeroVector);
			Root->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
		}
		Actor.ForceNetUpdate();
	}

	class FOpponentMatch : public IAutomationLatentCommand
	{
	public:
		explicit FOpponentMatch(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override;
	private:
		void StageHost(ESeatScene Next, AHALPlayerController& PC, const FHALRoomData& Room);
		bool Observe(const UHALIncomingBallWidget& HUD, const AHALPlayerState& PS, bool Host);
		FAutomationTestBase& Test;
		ESeatScene Scene = Waiting;
		bool Checked = false;
		bool LoggedWait = false;
		double Deadline = FPlatformTime::Seconds()+210., NextPoll = 0., Since = 0.;
		TWeakObjectPtr<ABasicBallActor> Shot;
	};

	void FOpponentMatch::StageHost(ESeatScene Next, AHALPlayerController& PC, const FHALRoomData& Room)
	{
		UWorld* World = PC.GetWorld();
		const FVector Start[] = {{-900,-1550,-65},{-5750,450,-65},{5100,850,-65},{520,-6500,-65}};
		if (Next == Spread)
		{
			// These scripted jumps must not be interpreted as driving across a gate or an electric wall.
			for (TActorIterator<AHALArenaPortal> Gate(World); Gate; ++Gate) { Gate->SetActorTickEnabled(false); }
		}
		if (Next == Together)
		{
			auto* Camera = World->SpawnActor<ACameraActor>(FVector(0,0,2300),FRotator(-90,0,0));
			Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
			Camera->GetCameraComponent()->SetFieldOfView(70);
			PC.SetViewTarget(Camera);
		}
		for (const auto& Member : Room.Members)
		{
			const auto& P = Member->GetRoomData();
			if (Next == Spread) { Park(*P.ReadyAvatar,Start[P.Seat]); }
			if (Next == Together) { Park(*P.ReadyAvatar,{0.,P.Seat==0 ? 0. : 3150.+P.Seat*550.,-65.}); }
			if (Next == Reentry && P.Number == 2) { Park(*P.ReadyAvatar,{0.,500.,-65.}); }
			if (Next==Spread || Next==Together || Next==Reentry)
			{
				if (auto* Car=Cast<ATestVehiclePawn>(P.ReadyAvatar))
				{ for (TActorIterator<AHALElectricWallGimmick> Wall(World);Wall;++Wall) { Wall->RestartPortalSweep(*Car,Car->GetActorLocation(),Car->GetActorLocation()); } }
			}
			if (Next == Concealed && P.Number == 3)
			{
				auto* Smoke = World->SpawnActor<AHALSmokeScreen>();
				Smoke->SetOwner(P.ReadyAvatar);
				Smoke->Start(*GetDefault<UHALSmokeScreenConfig>(),HALSmoke::TargetPosition(*P.ReadyAvatar)-FVector(0,0,60));
			}
		}
		for (TActorIterator<ABasicBallActor> It(World); It; ++It)
		{
			if (!It->IsPrimaryMatchBall()) { continue; }
			if (Next == Spread) { Park(**It,{-1550,-2050,-58}); }
			if (Next == Together) { Park(**It,{0,6200,-58}); }
			if (Next == Incoming)
			{
				const FVector StartPoint(190.,3450.,80.), Velocity(0.,-2950.,0.);
				auto* Ball = World->SpawnActor<ABasicBallActor>(It->GetClass(),StartPoint,FRotator::ZeroRotator);
				const auto* Sender = Room.Members.FindByPredicate([](const auto& M){return M && M->GetRoomData().Number==2;});
				APawn* Launcher = Sender ? (*Sender)->GetRoomData().ReadyAvatar.Get() : nullptr;
				if (Ball && Launcher && Ball->BeginControl(Launcher) && Ball->LaunchFromControl(Launcher,Launcher,Velocity))
				{
					Park(*Ball,StartPoint);
					Ball->GetPhysicsRoot()->SetPhysicsLinearVelocity(Velocity);
					Shot = Ball;
				}
			}
			break;
		}
		if (Next == Reentry && Shot.IsValid()) { Shot->Destroy(); }
		if (Next == Spectating)
		{
			Room.Host->GetHALAbilitySystemComponent()->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),0.f);
		}
		PC.SetName(SceneNames[Next]);
	}

	bool FOpponentMatch::Observe(const UHALIncomingBallWidget& HUD, const AHALPlayerState& PS, bool Host)
	{
		const auto& Marks = HUD.GetOpponentIndicators();
		const int32 Own = PS.GetRoomData().Number;
		const auto* PC = CastChecked<AHALPlayerController>(HUD.GetOwningPlayer());
		if (Scene == Spectating && Host) { return PC->IsRoundSpectating() && Marks.IsEmpty(); }
		if (Scene == Spectating)
		{
			const auto& Match = HUD.GetWorld()->GetGameState<AHALMatchGameState>()->GetRoom()->GetData().Match;
			if (!Match.Players.ContainsByPredicate([](const auto& P){return P.Number==1 && P.Life==EHALRoundLife::Eliminated;})) { return false; }
		}
		if (Host && Scene == Together && !HUD.GetPrimaryIndicator()) { return false; }
		if (Scene == Spread && Marks.Num()<2) { return false; }
		const int32 Expected = Scene==Reentry ? 2 : Scene==Concealed ? 1 : 3;
		if (Host && Scene!=Spread && Marks.Num()!=Expected) { return false; }
		if (!Host && Scene<=Incoming && !Marks.ContainsByPredicate([](const auto& M){ return M.Number==1; })) { return false; }
		FIntPoint View;
		PC->GetViewportSize(View.X,View.Y);
		const FVector2D Size(View);
		const double Short = FMath::Min(View.X,View.Y);
		const double Height = Short * GetDefault<UHALPlayerIdentitySettings>()->OpponentPlateScreenFraction;
		TArray<FBox2D> Seen;
		if (const auto& Ball = HUD.GetPrimaryIndicator())
		{
			const FVector2D Center = Ball->Position * Size, Radius(Short * Ball->SizeFraction * .73);
			Seen.Emplace(Center - Radius, Center + Radius);
		}
		if (Scene == Incoming && Host)
		{
			const auto* Arrow = HUD.GetArrows().FindByPredicate([this](const auto& A){return A.bShown && A.Ball.Get()==Shot.Get();});
			if (!Arrow || !HUD.GetPrimaryIndicator()) { return false; }
			const FVector2D Center=Arrow->Position*Size, Radius(View.Y*GetDefault<UHALBallComicFXSettings>()->Comic.IncomingArrowScreenFraction*.85);
			Seen.Emplace(Center-Radius,Center+Radius);
		}
		const auto& Room=HUD.GetWorld()->GetGameState<AHALMatchGameState>()->GetRoom()->GetData();
		for (const auto& Mark : Marks)
		{
			if (Mark.Number==Own || Mark.Position.X<0. || Mark.Opacity < .95f) { return false; }
			if (Scene == Spectating && Mark.Number==1) { return false; }
			if (Scene == Reentry && Host && Mark.Number==2) { return false; }
			if (Scene == Concealed && Mark.Number==3) { return false; }
			if (Scene == Together && Host && Mark.Direction.X < .97) { return false; }
			const auto* Seat=Room.Match.Find(Mark.PlayerKey);
			if (!Seat || Seat->Number!=Mark.Number || !Seat->Color.Equals(Mark.Color)) { return false; }
			const auto* Member=Room.Members.FindByPredicate([&Mark](const auto& M){return M && M->GetRoomData().PlayerKey==Mark.PlayerKey;});
			FVector2D Pixel;
			if (!Member || !(*Member)->GetRoomData().ReadyAvatar) { return false; }
			if (PC->ProjectWorldLocationToScreen((*Member)->GetRoomData().ReadyAvatar->GetActorLocation(),Pixel,true) &&
				((Pixel-Size*.5).GetSafeNormal() | Mark.Direction) < .97) { return false; }
			const FBox2D Shape = Mark.Footprint(Height);
			const FVector2D Center = Mark.Position * Size;
			const FBox2D Box(Center+Shape.Min,Center+Shape.Max);
			if (Seen.ContainsByPredicate([&Box](const auto& Other){ return Box.Intersect(Other); })) { return false; }
			Seen.Add(Box);
		}
		return true;
	}

	bool FOpponentMatch::Update()
	{
		const double Now = FPlatformTime::Seconds();
		// Once the host's final announcement arrives, its teardown cannot invalidate a completed client check.
		if (Scene == Finished) { return Now-Since > 2.; }
		if (Now > Deadline) { Test.AddError(FString::Printf(TEXT("Four-seat HUD timed out in %s (local check %d)"),SceneNames[Scene],Checked)); return true; }
		if (Now < NextPoll) { return false; }
		NextPoll = Now + .13;
		UWorld* World = nullptr;
		for (const auto& C : GEngine->GetWorldContexts()) { if (C.World() && C.World()->IsGameWorld()) { World=C.World(); break; } }
		auto* PC = World ? Cast<AHALPlayerController>(World->GetFirstPlayerController()) : nullptr;
		auto* PS = PC ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
		auto* GS = World ? World->GetGameState<AHALMatchGameState>() : nullptr;
		auto* Room = GS ? GS->GetRoom() : nullptr;
		if (!Room || !PS || !PC->IsLocalController() || !PS->GetRoomData().PlayerKey.IsValid()) { return false; }
		const auto& Data = Room->GetData();
		const auto& Identity = PS->GetRoomData();
		const bool Host = World->GetNetMode() == NM_ListenServer;
		if (Data.Phase == EHALRoomPhase::Open && !PC->IsRoomRequestPending())
		{
			if (Identity.Phase == EHALRoomPlayerPhase::Selecting)
			{
				const FName DesiredVehicle = Host ? TEXT("Car_03") : TEXT("Car_05");
				if (Identity.VehicleId != DesiredVehicle) { PC->SelectRoomVehicle(DesiredVehicle); }
				else { PC->ConfirmRoomVehicle(); }
			}
			else if (Host && Data.Members.Num()==4 && Room->CheckStart(PC)==EHALRoomResult::Accepted) { PC->RequestStartMatch(); }
			return false;
		}
		if (Data.Phase != EHALRoomPhase::Playing || !Data.Host || Data.Members.Num()!=4) { return false; }
		ESeatScene Announced = Waiting;
		for (int32 I=Spread; I<=Finished; ++I) { if (Data.Host->GetPlayerName()==SceneNames[I]) { Announced=ESeatScene(I); } }
		if (Announced != Scene) { Scene=Announced; Checked=false; LoggedWait=false; Since=Now; }
		if (Scene == Finished) { return false; }
		if (Scene == Waiting)
		{
			if (Host && !Data.Members.ContainsByPredicate([](const auto& M){ return !M || !IsValid(M->GetRoomData().ReadyAvatar); }))
			{ StageHost(Spread,*PC,Data); }
			return false;
		}
		const FString Ack = FString(TEXT("Seen"))+SceneNames[Scene];
		if (!Checked && Now-Since>(Scene==Incoming && Host ? .13 : 1.2))
		{
			if (FParse::Param(FCommandLine::Get(),TEXT("HALSeatRender")))
			{
				const UHALIncomingBallWidget* HUD=nullptr;
				for (TObjectIterator<UHALIncomingBallWidget> It; It; ++It)
				{ if (It->GetWorld()==World && It->GetOwningPlayer()==PC && It->IsInViewport()) { HUD=*It; break; } }
				if (!HUD || !Observe(*HUD,*PS,Host))
				{
					if (!LoggedWait && Now-Since>4.)
					{
						LoggedWait=true;
						UE_LOG(LogTemp,Display,TEXT("Edge fixture waiting: P%d %s marks=%d"),Identity.Number,SceneNames[Scene],HUD ? HUD->GetOpponentIndicators().Num() : -1);
						if (HUD) { for (const auto& M : HUD->GetOpponentIndicators()) { UE_LOG(LogTemp,Display,TEXT("Seat P%d at %s alpha %.2f"),M.Number,*M.Position.ToString(),M.Opacity); } }
						FVector Eye; FRotator Look;
						PC->GetPlayerViewPoint(Eye,Look);
						UE_LOG(LogTemp,Display,TEXT("Edge view %s %s %s"),*GetNameSafe(PC->GetViewTarget()),*Eye.ToCompactString(),*Look.ToCompactString());
						for (const auto& M : Data.Members)
						{
							const auto* Car=M->GetRoomData().ReadyAvatar.Get();
							const auto* Body=Car ? Car->FindComponentByClass<UHALVehiclePresentationComponent>() : nullptr;
							if (Body) { UE_LOG(LogTemp,Display,TEXT("Edge body P%d actor %s visible %s"),M->GetRoomData().Number,*Car->GetActorLocation().ToCompactString(),*Body->GetVisibleVehicleBounds().ToString()); }
						}
					}
					return false;
				}
				Test.AddInfo(FString::Printf(TEXT("P%d %s visible opponents %d"),Identity.Number,SceneNames[Scene],HUD->GetOpponentIndicators().Num()));
				FString Dir;
				if (FParse::Value(FCommandLine::Get(),TEXT("HALSeatShots="),Dir))
				{
					FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("P%d_%s.png"),Identity.Number,SceneNames[Scene]),true,false);
				}
			}
			Checked=true;
		}
		if (Checked && !Host && PS->GetPlayerName()!=Ack) { PC->SetName(Ack); }
		if (Host && Checked && Now-Since>2.3 &&
			!Data.Members.ContainsByPredicate([&](const auto& M){return M!=PS && M->GetPlayerName()!=Ack;}))
		{ StageHost(ESeatScene(int32(Scene)+1),*PC,Data); }
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALOpponentNetworkTest,"HAL.NetworkSmoke.OpponentIndicator.FourSeatMatch",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALOpponentNetworkTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(),TEXT("HALFourSeatFixture")))
	{ AddWarning(TEXT("Use four practice-room processes with -HALFourSeatFixture and -HALSeatRender on rendered peers.")); return true; }
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FOpponentMatch>(*this));
	return true;
}
#endif
