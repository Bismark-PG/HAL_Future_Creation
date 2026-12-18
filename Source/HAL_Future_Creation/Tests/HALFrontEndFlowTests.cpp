#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALArcadeEntryWidget.h"
#include "../HALLANRoomBrowserWidget.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALDrivingModeSelectWidget.h"
#include "../HALMenuButtonWidget.h"
#include "../HALNetworkGameInstance.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALMatchGameState.h"
#include "../HALRoomComponent.h"
#include "../TestVehiclePawn.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "HighResScreenshot.h"
#include "Misc/Paths.h"

struct FHALFrontEndTestAccess
{
	static bool Empty(UHALArcadeEntryWidget* W) { return W->RoomBrowser && W->RoomBrowser->Page == UHALLANRoomBrowserWidget::EPage::Empty; }
	static bool OpenManualFromResults(UHALArcadeEntryWidget* W)
	{
		if (!W->RoomBrowser || W->RoomBrowser->Page!=UHALLANRoomBrowserWidget::EPage::Results) { return false; }
		// A live room may have focus on a shared LAN. Never send Enter to a discovered host.
		W->RoomBrowser->Manual();
		return true;
	}
	static bool Address(UHALArcadeEntryWidget* W,const TCHAR* Value)
	{
		if (!W->RoomBrowser || !W->RoomBrowser->Address) { return false; }
		W->RoomBrowser->Address->SetText(FText::FromString(Value));
		return true;
	}
};
namespace
{
	class FFrontEndFlow : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		double Deadline=FPlatformTime::Seconds()+120,Next=FPlatformTime::Seconds()+1;
		int32 Step=0;
		bool CountdownShot=false;
		void Screenshot(const TCHAR* Name)
		{ FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("GameFlow/GF5_20261103")/Name,true,false); }
		void Key(APlayerController* PC,const FKey& K)
		{
			const auto User=PC->GetLocalPlayer()->GetSlateUser();
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(K,FModifierKeysState(),User->GetUserIndex(),false,0,0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(K,FModifierKeysState(),User->GetUserIndex(),false,0,0));
		}
	public:
		explicit FFrontEndFlow(FAutomationTestBase* T):Test(T) {}
		virtual bool Update() override
		{
			const double Now=FPlatformTime::Seconds(); if (Now>Deadline) { Test->AddError(FString::Printf(TEXT("GF5 UI flow timed out at step %d"),Step)); return true; }
			if (Now<Next) { return false; }
			if (Step==10) { return true; }
			UWorld* W=nullptr; for (const auto& C:GEngine->GetWorldContexts()) { if (C.World() && C.World()->IsGameWorld()) { W=C.World(); break; } }
			auto* GI=W?W->GetGameInstance<UHALNetworkGameInstance>():nullptr; auto* PC=GI?GI->GetFirstLocalPlayerController():nullptr;
			if (!PC || !PC->GetLocalPlayer()) { return false; }
			TArray<UUserWidget*> Widgets; UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W,Widgets,UHALArcadeEntryWidget::StaticClass(),true);
			auto* Entry=Widgets.IsEmpty()?nullptr:Cast<UHALArcadeEntryWidget>(Widgets[0]);
			if (Entry && Step<4) { UE_LOG(LogTemp,Verbose,TEXT("GF5 UI step=%d attract=%d"),Step,Entry->IsAttractPage()); }
			if (Step==9 && Entry && !GI->IsTravelLoadingVisible() && Entry->HasUserFocusedDescendants(PC))
			{ Test->TestFalse(TEXT("Return exposes recovery actions, not attract page"),Entry->IsAttractPage()); Test->TestFalse(TEXT("Return clears pending connection"),GI->IsConnecting()); Screenshot(TEXT("GF5_ReturnEntry.png")); Step=10; Next=Now+.6; return false; }
			if (Step==0 && Entry)
			{
				Test->TestFalse(TEXT("Boot directly into main menu"), Entry->IsAttractPage());
				auto* Host = Entry->GetWidgetFromName(TEXT("MainHostButton"));
				auto* Quit = Entry->GetWidgetFromName(TEXT("MainQuitButton"));
				if (!Test->TestTrue(TEXT("Host initially focused"), Host && Host->HasUserFocus(PC)) || !Test->TestNotNull(TEXT("Quit"), Quit)) { return true; }
				Key(PC, EKeys::Up);
				Test->TestTrue(TEXT("Up wraps to Quit"), Quit->HasUserFocus(PC));
				Key(PC, EKeys::Down);
				Test->TestTrue(TEXT("Down wraps to Host"), Host->HasUserFocus(PC));
				Key(PC, EKeys::W);
				Test->TestTrue(TEXT("W wraps to Quit"), Quit->HasUserFocus(PC));
				Key(PC, EKeys::S);
				Test->TestTrue(TEXT("S wraps to Host"), Host->HasUserFocus(PC));
				Key(PC, EKeys::Escape);
				const auto User = PC->GetLocalPlayer()->GetSlateUser();
				const FKeyEvent Accept(EKeys::Enter, FModifierKeysState(), User->GetUserIndex(), false, 0, 0);
				FSlateApplication::Get().ProcessKeyDownEvent(Accept);
				Test->TestFalse(TEXT("Press alone does not host"), GI->IsConnecting());
				Key(PC, EKeys::S);
				FSlateApplication::Get().ProcessKeyUpEvent(Accept);
				Test->TestFalse(TEXT("Focus change cancels held accept"), GI->IsConnecting());
				Key(PC, EKeys::W);
				Step=1; Next=Now+.6; return false;
			}
			if (Step==1 && Entry)
			{ Test->TestFalse(TEXT("Back stays on main menu"),Entry->IsAttractPage()); Screenshot(TEXT("GF5_Connections.png")); Step=2; Next=Now+.6; return false; }
			if (Step==2 && Entry)
			{
				Key(PC, EKeys::Down);
				Key(PC, EKeys::Gamepad_DPad_Down);
				auto* Direct = Entry->GetWidgetFromName(TEXT("MainDirectJoinButton"));
				if (!Test->TestTrue(TEXT("D-pad reaches Direct"), Direct && Direct->HasUserFocus(PC))) { return true; }
				Key(PC, EKeys::Gamepad_FaceButton_Bottom);
				Step=14; Next=Now+.3; return false;
			}
			if (Step==14 && Entry)
			{
				if (!Test->TestTrue(TEXT("Direct opens address input"), FHALFrontEndTestAccess::Address(Entry, TEXT("")))) { return true; }
				Key(PC, EKeys::Escape);
				Test->TestTrue(TEXT("Manual restores Direct"), Entry->GetWidgetFromName(TEXT("MainDirectJoinButton"))->HasUserFocus(PC));
				Key(PC, EKeys::Up);
				Key(PC, EKeys::Enter);
				Step=15; Next=Now+.3; return false;
			}
			if (Step==15 && Entry)
			{
				Key(PC, EKeys::Gamepad_FaceButton_Right);
				auto* Search = Entry->GetWidgetFromName(TEXT("MainSearchButton"));
				if (!Test->TestTrue(TEXT("Browser restores Search"), Search && Search->HasUserFocus(PC))) { return true; }
				Key(PC, EKeys::Enter);
				Step=13; return false;
			}
			if (Step==13 && Entry)
			{
				if (FHALFrontEndTestAccess::Empty(Entry)) { Key(PC,EKeys::Down); Key(PC,EKeys::Enter); }
				else if (!FHALFrontEndTestAccess::OpenManualFromResults(Entry)) { return false; }
				if (!Test->TestTrue(TEXT("Search offers manual address"),FHALFrontEndTestAccess::Address(Entry,TEXT("not-an-address")))) { return true; }
				Key(PC,EKeys::Enter);
				if (!Test->TestTrue(TEXT("Focused address submits checked join"),GI->GetConnectionMessage().ToString().Contains(TEXT("IPv4")))) { return true; }
				Test->TestFalse(TEXT("Invalid join keeps entry usable"),GI->IsConnecting());
				Screenshot(TEXT("GF5_InvalidAddress.png")); Step=11; Next=Now+.6; return false;
			}
			if (Step==11 && Entry)
			{ FHALFrontEndTestAccess::Address(Entry,TEXT("127.0.0.1")); Key(PC,EKeys::Enter); if (!Test->TestTrue(TEXT("Valid join enters pending connection"),GI->IsConnecting())) { return true; } Step=12; Next=Now+.6; return false; }
			if (Step==12 && Entry)
			{ Key(PC,EKeys::Gamepad_FaceButton_Right); Step=3; Next=Now+.8; return false; }
			// Cancelling a join can rebuild the entire entry world. Wait for the new layout and focus.
			if (Step==3 && Entry && !GI->IsTravelLoadingVisible() && Entry->HasUserFocusedDescendants(PC)
				&& Entry->GetCachedGeometry().GetLocalSize().X>0)
			{ if (!Test->TestFalse(TEXT("Cancel clears pending join before hosting"),GI->IsConnecting())) { return true; } Key(PC,EKeys::Gamepad_FaceButton_Bottom); if (!Test->TestTrue(TEXT("Focused Create Room starts actual Host after cancelled join"),GI->IsConnecting())) { return true; } Step=4; Next=Now+.6; return false; }
			auto* P=Cast<AHALPlayerController>(PC); auto* PS=P?P->GetPlayerState<AHALPlayerState>():nullptr;
			auto* S=W->GetGameState<AHALMatchGameState>(); const auto* R=S?S->GetRoom():nullptr;
			Widgets.Reset(); UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W,Widgets,UHALPracticeRoomWidget::StaticClass(),true);
			auto* Room=Widgets.IsEmpty()?nullptr:Cast<UHALPracticeRoomWidget>(Widgets[0]);
			if (!P || !PS || !R || !Room) { return false; }
			if (Step==4 && R->GetData().Phase==EHALRoomPhase::Open && !GI->IsTravelLoadingVisible())
			{ Screenshot(TEXT("GF5_Selection.png")); Key(PC,EKeys::Right); Step=5; Next=Now+.6; return false; }
			if (Step==5 && Room->GetRoomView().bCanConfirm)
			{
				Test->TestTrue(TEXT("Selection screen owns cursor"),P->bShowMouseCursor);
				if (!Room->GetWidgetFromName(TEXT("VehicleSelectionWidget"))) { Key(PC,EKeys::Down); Key(PC,EKeys::Down); }
				Key(PC,EKeys::Enter); Step=14; Next=Now+.6; return false;
			}
			if (Step==14)
			{
				// The authored room asks for a second, distinct press before spawning the vehicle.
				Widgets.Reset();
				UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W,Widgets,UHALDrivingModeSelectWidget::StaticClass(),false);
				for (auto* Dialog : Widgets)
				{
					if (Dialog->GetOwningPlayer()!=PC || !Dialog->IsVisible()) { continue; }
					if (!Test->TestTrue(TEXT("Driving mode selection has focus"),Dialog->HasUserFocus(PC))) { return true; }
					Screenshot(TEXT("GF5_DrivingMode.png"));
					Key(PC,EKeys::Enter);
					break;
				}
				Step=6; Next=Now+.6; return false;
			}
			if (Step==6 && PS->GetRoomData().Phase==EHALRoomPlayerPhase::Ready && !P->bShowMouseCursor)
			{ auto* Vehicle=Cast<ATestVehiclePawn>(P->GetPawn()); if (!Vehicle) { Test->AddError(TEXT("Confirm did not spawn a driving vehicle")); return true; } Test->TestTrue(TEXT("Menu transition cleared vehicle input"),Vehicle->GetCurrentInputCommand().Throttle==0); Screenshot(TEXT("GF5_PracticeHUD.png")); P->ToggleRoomMenu(); Step=7; Next=Now+.6; return false; }
			if (Step==7 && P->bShowMouseCursor && Room->GetRoomView().bCanStart)
			{
				auto* Menu=Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("PracticeMenuWidget")));
				auto* Start=Menu ? Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_StartMatch"))) : nullptr;
				Key(PC,Start ? EKeys::Up : EKeys::Down);
				if (Start && !Test->TestTrue(TEXT("Menu navigation reaches Start"),Start->GetFocusTarget() && Start->GetFocusTarget()->HasUserFocus(PC))) { return true; }
				Key(PC,EKeys::Enter); Step=8; Next=Now+.2; return false;
			}
			if (Step==8)
			{
				if (R->GetData().Phase==EHALRoomPhase::Countdown && !CountdownShot) { Screenshot(TEXT("GF5_Countdown.png")); CountdownShot=true; }
				if (R->GetData().Phase==EHALRoomPhase::Playing)
				{ Test->TestTrue(TEXT("UI host start passed actual loading/countdown"),CountdownShot); Test->TestFalse(TEXT("Match automatically returns gameplay input"),P->bShowMouseCursor); P->LeaveRoom(); Step=9; Next=Now+.5; }
			}
			return false;
		}
	};
}
// Entry completion is checked separately before Room lookup because the old World no longer exists.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFrontEndFlowTest,"HAL.NetworkSmoke.GameFlow.GF5.FrontEnd",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALFrontEndFlowTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFrontEndFlow>(this)); return true; }
#endif
