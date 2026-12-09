#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALDrivingControls.h"
#include "../HALHealthAttributeSet.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALRoomComponent.h"
#include "../TestVehiclePawn.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"

namespace
{
	// Run on both ends of a listen practice room with separate local profiles.
	class FPracticeModeRound : public IAutomationLatentCommand
	{
		enum class EStep { Select, Drive, Held, Switched, Released, Steer, Menu, Start, Match, MatchMenu, Knockout, Results, Return, Restored, Done };
		EStep Step = EStep::Select;
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds() + 120.;
		double Next = 0.;
		bool Original = false;
		bool SawCountdown = false;
	public:
		explicit FPracticeModeRound(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			const double Now = FPlatformTime::Seconds();
			if (Now > Deadline) { Test.AddError(FString::Printf(TEXT("Driving mode round timed out at step %d"), int32(Step))); return true; }
			if (Now < Next) { return false; }
			auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
			auto* PC = World ? Cast<AHALPlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* State = World ? World->GetGameState<AHALMatchGameState>() : nullptr;
			if (!PC || !PC->GetLocalPlayer() || !PC->GetLocalPlayer()->GetSlateUser() || !State || !State->GetRoom()->GetData().bPracticeRoom) { return false; }
			TArray<UUserWidget*> Screens;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Screens, UHALPracticeRoomWidget::StaticClass(), true);
			if (Screens.IsEmpty()) { return false; }
			auto* Room = CastChecked<UHALPracticeRoomWidget>(Screens[0]);
			const auto View = Room->GetRoomView();
			const bool Host = World->GetNetMode() == NM_ListenServer;
			const auto* Self = PC->GetPlayerState<AHALPlayerState>();
			auto* Car = PC->GetPawn<ATestVehiclePawn>();
			auto* Controls = UHALDrivingControls::For(PC);
			auto& Slate = FSlateApplication::Get();
			const int32 User = PC->GetLocalPlayer()->GetSlateUser()->GetUserIndex();
			auto Up = [&]()
			{
				const FKeyEvent Key(EKeys::Gamepad_DPad_Up, FModifierKeysState(), User, false, 0, 0);
				Slate.ProcessKeyDownEvent(Key);
				Slate.ProcessKeyUpEvent(Key);
			};
			const auto HasPeer = [&](const TCHAR* Name)
			{
				return State->GetRoom()->GetData().Members.ContainsByPredicate([&](const auto& P)
				{ return P && P != Self && P->GetPlayerName() == Name; });
			};
			auto* Panel = Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("PracticeMenuWidget")));
			auto* Option = Panel ? Cast<UButton>(Panel->GetWidgetFromName(TEXT("DrivingModeButton"))) : nullptr;
			switch (Step)
			{
			case EStep::Select:
				if (PC->IsRoomRequestPending() || !View.bCanSelect) { return false; }
				if (const FName Id(Host ? TEXT("Car_03") : TEXT("Car_09")); View.SelectedVehicleId != Id)
				{ Room->SelectVehicleById(Id); return false; }
				if (!View.bCanConfirm) { return false; }
				Room->ConfirmSelection();
				break;
			case EStep::Drive:
				if (!Car || !Car->IsLocalInputInitialized() || View.bMenuVisible || PC->bShowMouseCursor) { return false; }
				Original = Controls->UsesScreenDriving();
				Controls->SetScreenDriving(!Host);
				Slate.OnApplicationActivationChanged(true);
				Slate.SetUserFocusToGameViewport(User);
				PC->ConsoleCommand(TEXT("Input.+key Gamepad_LeftX 1"));
				PC->ConsoleCommand(TEXT("Input.+key Gamepad_FaceButton_Right 1"));
				break;
			case EStep::Held:
				if (!Car || (Car->GetCurrentInputCommand().Throttle==0.f && FMath::IsNearlyZero(Car->GetCurrentInputCommand().Steering))) { return false; }
				Up();
				break;
			case EStep::Switched:
			{
				if (!Car) { return false; }
				Test.TestEqual(TEXT("One D-pad Up changes only this driver's scheme"), Controls->UsesScreenDriving(), Host);
				const auto Cmd = Car->GetCurrentInputCommand();
				Test.TestTrue(TEXT("Displaced stick coasts after either mode switch"), Cmd.Steering==0.f && Cmd.Throttle==0.f && Cmd.Brake==0.f);
				auto* HUD = Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("PracticeHUDWidget")));
				auto* Guide = HUD ? Cast<UUserWidget>(HUD->GetWidgetFromName(TEXT("DrivingGuide"))) : nullptr;
				const auto* Title = Guide ? Cast<UTextBlock>(Guide->GetWidgetFromName(TEXT("GuideTitle"))) : nullptr;
				const auto* Pedals = Guide ? Cast<UTextBlock>(Guide->GetWidgetFromName(TEXT("PedalKeys"))) : nullptr;
				Test.TestTrue(TEXT("Visible guide names the new mode and its shortcut"), HUD && HUD->IsVisible() && Guide && Guide->IsVisible() && Title
					&& Title->GetText().ToString().Contains(Host ? TEXT("画面方向") : TEXT("ハンドル")) && Title->GetText().ToString().Contains(TEXT("↑")));
				Test.TestTrue(TEXT("Pedal hint agrees with the new mapping"), Pedals && Pedals->GetText().ToString().Contains(Host ? TEXT("逆入力") : TEXT("B")));
				PC->ConsoleCommand(TEXT("Input.-key Gamepad_LeftX"));
				PC->ConsoleCommand(TEXT("Input.-key Gamepad_FaceButton_Right"));
				break;
			}
			case EStep::Released:
				PC->ConsoleCommand(TEXT("Input.+key Gamepad_LeftX 1"));
				break;
			case EStep::Steer:
				if (!Car) { return false; }
				Test.TestTrue(TEXT("Fresh stick input drives the selected mapping"), Host ? Car->GetCurrentInputCommand().bScreenStick : Car->GetCurrentInputCommand().Steering>.9f);
				PC->ConsoleCommand(TEXT("Input.-key Gamepad_LeftX"));
				PC->ToggleRoomMenu();
				break;
			case EStep::Menu:
				if (!View.bMenuVisible || !Option) { return false; }
				Up();
				Test.TestEqual(TEXT("Menu navigation leaves preference intact"), Controls->UsesScreenDriving(), Host);
				Test.TestTrue(TEXT("Practice menu option enabled"), Option->GetIsEnabled());
				Option->OnClicked.Broadcast();
				Test.TestEqual(TEXT("Practice menu also switches"), Controls->UsesScreenDriving(), !Host);
				Option->OnClicked.Broadcast();
				Room->ResumeDriving();
				PC->SetName(TEXT("ModePracticeReady"));
				break;
			case EStep::Start:
				if (Host && (!HasPeer(TEXT("ModePracticeReady")) || !View.bCanStart)) { return false; }
				if (Host) { Room->StartRoomMatch(); }
				break;
			case EStep::Match:
				if (View.Phase == EHALRoomPhase::Countdown && !SawCountdown)
				{
					SawCountdown = true;
					Controls->SetScreenDriving(!Host);
					Test.TestFalse(TEXT("Countdown already locked"), Controls->CanChangeMode());
				}
				if (View.Phase != EHALRoomPhase::Playing || !Car || View.bMenuVisible) { return false; }
				Test.TestTrue(TEXT("Observed the locked countdown on this peer"), SawCountdown);
				Test.TestEqual(TEXT("New match vehicle inherits last practice mode"), Controls->UsesScreenDriving(), Host);
				Up();
				Controls->SetScreenDriving(!Host);
				PC->ToggleRoomMenu();
				break;
			case EStep::MatchMenu:
				if (!View.bMenuVisible || !Option) { return false; }
				Test.TestFalse(TEXT("Formal menu makes mode read-only"), Option->GetIsEnabled());
				Option->OnClicked.Broadcast();
				Test.TestEqual(TEXT("Shortcut, save API and menu cannot change match mode"), Controls->UsesScreenDriving(), Host);
				PC->SetName(TEXT("ModeMatchLocked"));
				break;
			case EStep::Knockout:
				if (Host)
				{
					if (!HasPeer(TEXT("ModeMatchLocked"))) { return false; }
					for (const auto& P : State->GetRoom()->GetData().Members)
					{
						if (P && P != Self) { P->GetHALAbilitySystemComponent()->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(), 0.f); }
					}
				}
				break;
			case EStep::Results:
				if (View.Phase != EHALRoomPhase::Results) { return false; }
				Test.TestTrue(TEXT("Eliminated client has given up the driving pawn"), Host || !Car);
				Controls->Toggle();
				Test.TestTrue(TEXT("Both winner and eliminated driver stay locked through results"),
					!Controls->CanChangeMode() && Controls->UsesScreenDriving()==Host);
				PC->SetName(TEXT("ModeResultsLocked"));
				break;
			case EStep::Return:
				if (Host && !HasPeer(TEXT("ModeResultsLocked"))) { return false; }
				if (Host) { PC->HALReturnToRoom(); }
				break;
			case EStep::Restored:
				if (World->IsInSeamlessTravel() || View.Phase != EHALRoomPhase::Open || !View.bCanSelect) { return false; }
				Test.TestTrue(TEXT("Returned practice room unlocks changes"), Controls->CanChangeMode());
				Controls->SetScreenDriving(!Host);
				Test.TestEqual(TEXT("Next round can choose again"), Controls->UsesScreenDriving(), !Host);
				Controls->SetScreenDriving(Original);
				PC->SetName(TEXT("ModeRestored"));
				break;
			case EStep::Done:
				return !Host || HasPeer(TEXT("ModeRestored"));
			}
			UE_LOG(LogTemp, Display, TEXT("Practice driving mode verified step=%d host=%d phase=%d screen=%d"),
				int32(Step), Host, int32(View.Phase), Controls->UsesScreenDriving());
			Step = static_cast<EStep>(int32(Step)+1);
			Next = Now + .25;
			return false;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPracticeDrivingModesNetworkTest, "HAL.NetworkSmoke.GameFlow.PracticeDrivingModes",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALPracticeDrivingModesNetworkTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPracticeModeRound>(*this));
	return true;
}
#endif
