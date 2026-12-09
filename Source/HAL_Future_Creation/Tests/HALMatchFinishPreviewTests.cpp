#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "Misc/AutomationTest.h"
#include "../HALMatchFinishPreview.h"
#include "../HALMatchFinishWidget.h"
#include "../HALChampionStudio.h"
#include "../HALMatchGameState.h"
#include "../HALRoomComponent.h"
#include "../TestVehiclePawn.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Console.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
	class FSoloFinishPlayback : public IAutomationLatentCommand
	{
	public:
		explicit FSoloFinishPlayback(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			if (FPlatformTime::Seconds() > Deadline)
			{ Test.AddError(FString::Printf(TEXT("Solo finish preview timed out at stage %d"), int32(Step))); return true; }
			UWorld* World = nullptr;
			for (const auto& Context : GEngine->GetWorldContexts())
			{
				if (Context.World() && Context.World()->IsGameWorld() && Context.World()->GetNetMode() == NM_Standalone)
				{ World = Context.World(); break; }
			}
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			auto* Car = PC ? PC->GetPawn<ATestVehiclePawn>() : nullptr;
			auto* State = World ? World->GetGameState<AHALMatchGameState>() : nullptr;
			if (!Car || !Car->IsConfigurationValid() || !State) { return false; }
			const auto* Room = State->GetRoom();
			if (Step == EStep::Start)
			{
				Original = Car;
				InitialPhase = Room->GetData().Phase;
				InitialMatchPhase = State->GetMatchPhase();
				if (auto* View = World->GetGameViewport(); View && View->ViewportConsole)
				{ View->ViewportConsole->FakeGotoState(TEXT("Open")); }
				PC->ConsoleCommand(TEXT("hal.TestMatchFinish"), false);
				PC->ConsoleCommand(TEXT("hal.TestMatchFinish"), false);
				TArray<UUserWidget*> Screens;
				UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Screens, UHALMatchFinishWidget::StaticClass(), true);
				if (!Test.TestEqual(TEXT("Repeated console input opens one finish screen"), Screens.Num(), 1)) { return true; }
				Finish = CastChecked<UHALMatchFinishWidget>(Screens[0]);
				Test.TestNotNull(TEXT("Production finish whistle is configured"), Finish->Whistle.Get());
				TActorIterator<AHALVehicleRecall> Hit(World);
				Test.TestTrue(TEXT("Last hit uses the slowed recall with the live car hidden"), Hit && Hit->IsFinalImpact() && Car->IsHidden());
				if (auto* View = World->GetGameViewport(); View && View->ViewportConsole)
				{ Test.TestFalse(TEXT("The console closes for the hit"), View->ViewportConsole->ConsoleActive()); }
				Test.TestTrue(TEXT("Finish is a local presentation"), Finish->GetScreenView().Match.bComplete && !Room->GetData().Match.bComplete);
				if (!Hit) { return true; }
				FinalImpact = *Hit;
				ImpactPose = Hit->GetActorTransform();
				Step = EStep::Roll;
			}
			else if (Step == EStep::Roll && Finish.IsValid() && Finish->Elapsed() >= .14f)
			{
				if (!Test.TestTrue(TEXT("The final hit moves and rolls the visible car before the banner"),
					FinalImpact.IsValid() && FinalImpact->GetActorQuat().AngularDistance(ImpactPose.GetRotation()) > .01
					&& !FinalImpact->GetActorLocation().Equals(ImpactPose.GetLocation(), 1.))) { return true; }
				Shot(World, TEXT("Hit"));
				Step = EStep::Banner;
			}
			else if (Step == EStep::Banner && Finish.IsValid() && Finish->Elapsed() >= .9f)
			{
				Test.TestTrue(TEXT("Finish banner precedes champion reveal"), Finish->Elapsed() < UHALMatchFinishWidget::ChampionAt);
				Shot(World, TEXT("Banner"));
				Step = EStep::Standings;
			}
			else if (Step == EStep::Standings && Finish.IsValid() && Finish->Elapsed() > 2.3f && Finish->IsChampionModelVisible())
			{
				const auto View = Finish->GetScreenView();
				Test.TestTrue(TEXT("Local rehearsal ranks four drivers with the struck car second"), View.Match.RankedPlayers.Num() == 4
					&& View.Match.Reason == EHALMatchEndReason::LastSurvivor && View.Match.RankedPlayers[0].bWinner
					&& View.Match.RankedPlayers[1].Number == View.LocalNumber && View.Match.RankedPlayers[1].FinalRank == 2);
				TActorIterator<AHALChampionStudio> Studio(World);
				auto* Capture = Studio ? Studio->FindComponentByClass<USceneCaptureComponent2D>() : nullptr;
				if (!Test.TestTrue(TEXT("Live champion render has one car"), Capture && Capture->ShowOnlyComponents.Num() == 1 && Capture->ShowOnlyComponents[0].IsValid())) { return true; }
				PortraitCar = Capture->ShowOnlyComponents[0].Get();
				Rotation = PortraitCar->GetComponentQuat();
				Shot(World, TEXT("Winner"));
				Step = EStep::Rotation;
			}
			else if (Step == EStep::Rotation && PortraitCar.IsValid() && Rotation.AngularDistance(PortraitCar->GetComponentQuat()) > FMath::DegreesToRadians(2.))
			{ Test.AddInfo(TEXT("Champion model rotates on the standings screen.")); Step = EStep::Restore; }
			else if (Step == EStep::Restore && !PC->FindComponentByClass<UHALMatchFinishPreview>())
			{
				Test.TestTrue(TEXT("Same car and exact round phase after automatic return"), Original.Get() == Car && !Car->IsHidden()
					&& Room->GetData().Phase == InitialPhase && State->GetMatchPhase() == InitialMatchPhase);
				Test.TestFalse(TEXT("Turntable is released"), bool(TActorIterator<AHALChampionStudio>(World)));
				PC->ConsoleCommand(TEXT("hal.TestMatchFinish"), false);
				Test.TestTrue(TEXT("The driver can replay immediately"), Car->IsHidden());
				PC->ConsoleCommand(TEXT("hal.TestMatchFinish stop"), false);
				Test.TestTrue(TEXT("Manual stop restores car and clears local visuals"), !Car->IsHidden() && !TActorIterator<AHALVehicleRecall>(World)
					&& !PC->FindComponentByClass<UHALMatchFinishPreview>() && !TActorIterator<AHALChampionStudio>(World));
				return true;
			}
			return false;
		}
	private:
		void Shot(UWorld* World, const TCHAR* Stage)
		{
			if (FParse::Param(FCommandLine::Get(), TEXT("HALFinishShots")))
			{
				const FString File = FPaths::ProjectSavedDir() / TEXT("Diagnostics/SoloFinish") / (World->GetMapName() + TEXT("_") + Stage + TEXT(".png"));
				FScreenshotRequest::RequestScreenshot(File, true, false);
			}
		}
		enum class EStep { Start, Roll, Banner, Standings, Rotation, Restore };
		EStep Step = EStep::Start;
		FAutomationTestBase& Test;
		double Deadline = FPlatformTime::Seconds() + 65.;
		TWeakObjectPtr<ATestVehiclePawn> Original;
		TWeakObjectPtr<AHALVehicleRecall> FinalImpact;
		FTransform ImpactPose;
		TWeakObjectPtr<UHALMatchFinishWidget> Finish;
		TWeakObjectPtr<UPrimitiveComponent> PortraitCar;
		FQuat Rotation = FQuat::Identity;
		EHALRoomPhase InitialPhase = EHALRoomPhase::Inactive;
		EHALMatchPhase InitialMatchPhase = EHALMatchPhase::WaitingForPlayers;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMatchFinishPreviewTest, "HAL.RenderSmoke.Match.SoloFinishConsole",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALMatchFinishPreviewTest::RunTest(const FString&)
{
	ADD_LATENT_AUTOMATION_COMMAND(FSoloFinishPlayback(*this));
	return true;
}
#endif
