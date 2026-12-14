#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALDrivingControls.h"
#include "../HALMatchGameMode.h"
#include "../HALMatchGameState.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALMenuButtonWidget.h"
#include "../HALRoomComponent.h"
#include "../HALVehicleTestPlayerController.h"
#include "../TestVehiclePawn.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/Button.h"
#include "Components/PrimitiveComponent.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "UnrealClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SWindow.h"

namespace
{
	TSharedPtr<SButton> FindFredDrivingOption(const TSharedPtr<SWidget>& Widget)
	{
		if (!Widget) { return nullptr; }
		if (Widget->GetTag() == TEXT("HALVehicleTest.DrivingMode")) { return StaticCastSharedPtr<SButton>(Widget); }
		FChildren* Children = Widget->GetChildren();
		for (int32 Index=0; Children && Index<Children->Num(); ++Index)
		{
			if (auto Button = FindFredDrivingOption(Children->GetChildAt(Index))) { return Button; }
		}
		return nullptr;
	}

	class FScreenDrivingWindow : public IAutomationLatentCommand
	{
	public:
		explicit FScreenDrivingWindow(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			if (FPlatformTime::Seconds() > Deadline)
			{
				Test.AddError(FString::Printf(TEXT("Screen driving fixture timed out at stage %d"), Stage));
				return true;
			}
			UGameViewportClient* Viewport = GEngine->GameViewport;
			UWorld* World = Viewport ? Viewport->GetWorld() : nullptr;
			auto* PC = World ? Cast<AHALVehicleTestPlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* Car = PC ? PC->GetPawn<ATestVehiclePawn>() : nullptr;
			if (!Car || !PC->GetLocalPlayer() || World->GetTimeSeconds() < Next) { return false; }
			auto* Settings = UHALDrivingControls::For(PC);
			const FVehicleInputCmd Input = Car->GetCurrentInputCommand();
			auto Key = [PC](const TCHAR* Command) { PC->ConsoleCommand(Command); };
			auto* Body = CastChecked<UPrimitiveComponent>(Car->GetRootComponent());
			const auto Button = FindFredDrivingOption(Viewport->GetWindow());
			switch (Stage)
			{
			case 0:
				if (!Button || !Car->IsLocalInputInitialized()) { return false; }
				Original = Settings->UsesScreenDriving();
				OriginalCarClass = Car->GetClass();
				if (Original) { Button->SimulateClick(); }
				Key(TEXT("Input.+key Gamepad_LeftX 1"));
				break;
			case 1:
				Test.TestTrue(TEXT("Classic stick alone only steers"), Input.Steering>.9f && Input.Throttle==0.f);
				Key(TEXT("Input.-key Gamepad_LeftX"));
				break;
			case 2:
				Button->SimulateClick();
				Test.TestTrue(TEXT("Fred option enables screen driving"), Settings->UsesScreenDriving());
				{
					const auto Slot = FString::Printf(TEXT("HAL_DrivingControls_%d"),PC->GetLocalPlayer()->GetPlatformUserIndex());
					const auto* Saved = Cast<UHALDrivingControlSave>(ULocalPlayerSaveGame::LoadOrCreateSaveGameForLocalPlayer(UHALDrivingControlSave::StaticClass(),PC,Slot));
					Test.TestTrue(TEXT("Freshly loaded preference agrees with the menu"), Saved && Saved->bScreenDriving);
				}
				break;
			case 3:
				{
					FVector CameraAt; FRotator Camera;
					PC->GetPlayerViewPoint(CameraAt,Camera);
					Forward = HALScreenDrive::GroundDirection(FVector2D(0,1),Camera.Quaternion());
					Car->SetActorLocationAndRotation(FVector(-450,1000,165),Forward.Rotation(),false,nullptr,ETeleportType::TeleportPhysics);
					Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
					Body->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
				}
				Key(TEXT("Input.+key Gamepad_LeftY 0.55"));
				break;
			case 4:
				Test.TestTrue(TEXT("Partial stick feeds proportional throttle"), Input.bScreenStick && Input.Throttle>.2f && Input.Throttle<.7f);
				Key(TEXT("Input.+key Gamepad_LeftY 1"));
				break;
			case 5:
				SpeedBeforeBraking = Body->GetPhysicsLinearVelocity().Dot(Forward);
				Test.TestTrue(TEXT("Screen up drives the chassis forwards"), Input.Throttle>.95f && SpeedBeforeBraking>10.);
				Key(TEXT("Input.+key Gamepad_LeftY -1"));
				BrakeStart = World->GetTimeSeconds();
				break;
			case 6:
			{
				const double Speed = Body->GetPhysicsLinearVelocity().Dot(Forward);
				Test.TestTrue(TEXT("Rear stick alone brakes straight while the chassis is still moving forwards"),
					Input.Throttle==0.f && Input.Brake>.95f && FMath::Abs(Input.Steering)<.25f
					&& Speed>0. && Speed<SpeedBeforeBraking);
				break;
			}
			case 7:
				if (Body->GetPhysicsLinearVelocity().Dot(Forward)>=-10. && World->GetTimeSeconds()-BrakeStart<3.) { return false; }
				Test.TestTrue(TEXT("Holding rear stick without A backs up with the original heading"),
					Body->GetPhysicsLinearVelocity().Dot(Forward)<-10. && Car->GetActorForwardVector().Dot(Forward)>.9);
				Key(TEXT("Input.+key Gamepad_LeftY -0.6"));
				Key(TEXT("Input.+key Gamepad_RightShoulder 1"));
				break;
			case 8:
				Test.TestTrue(TEXT("Partial reverse and handbrake can be combined"), Input.Throttle==0.f && Input.Brake>.1f && Input.Brake<.8f && Input.bHandbrake);
				Key(TEXT("Input.-key Gamepad_LeftY"));
				Key(TEXT("Input.-key Gamepad_RightShoulder"));
				break;
			case 9:
				Test.TestTrue(TEXT("Centering the stick releases the automatic brake"), Input.Brake==0.f && Input.Throttle==0.f && !Input.bHandbrake);
				Key(TEXT("Input.+key Gamepad_LeftY -1"));
				break;
			case 10:
				Test.TestTrue(TEXT("Rear stick re-engages reverse from neutral"), Input.Brake>.95f && Input.Throttle==0.f);
				Key(TEXT("Input.+key Gamepad_LeftY 1"));
				break;
			case 11:
				Test.TestTrue(TEXT("Moving the stick forwards releases reverse and gives throttle"), Input.Brake==0.f && Input.Throttle>.95f);
				Key(TEXT("Input.+key Gamepad_FaceButton_Bottom 1"));
				Key(TEXT("Input.+key Gamepad_RightShoulder 1"));
				break;
			case 12:
				Test.TestTrue(TEXT("The brake button overrides forward stick while the handbrake is held"), Input.Throttle==0.f && Input.Brake>.9f && Input.bHandbrake);
				Key(TEXT("Input.-key Gamepad_LeftY"));
				break;
			case 13:
				Test.TestTrue(TEXT("Releasing the stick preserves the held brake button"), !Input.bScreenStick && Input.Brake>.9f);
				Key(TEXT("Input.-key Gamepad_FaceButton_Bottom"));
				Key(TEXT("Input.-key Gamepad_RightShoulder"));
				break;
			case 14:
				Test.TestTrue(TEXT("Stick and buttons released coast with the wheels centered"), Input.Throttle==0 && Input.Brake==0 && Input.Steering==0 && !Input.bHandbrake);
				Key(TEXT("Input.+key W 1"));
				Key(TEXT("Input.+key D 1"));
				break;
			case 15:
				Test.TestTrue(TEXT("Keyboard keeps its throttle and wheel mappings"), !Input.bScreenStick && Input.Throttle>.9f && Input.Steering>.9f);
				Key(TEXT("Input.-key W")); Key(TEXT("Input.-key D"));
				PC->ApplyTestVehicle(LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_07.BP_VehiclePawn_Car_07_C")));
				break;
			case 16:
				{
					FVector CameraAt; FRotator Camera;
					PC->GetPlayerViewPoint(CameraAt,Camera);
					const FVector ScreenDown = HALScreenDrive::GroundDirection(FVector2D(0,-1),Camera.Quaternion());
					Car->SetActorLocationAndRotation(FVector(-450,1000,165),ScreenDown.Rotation(),false,nullptr,ETeleportType::TeleportPhysics);
					Body->SetPhysicsLinearVelocity(ScreenDown*180.);
					Body->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
				}
				Key(TEXT("Input.+key Gamepad_LeftX 1"));
				break;
			case 17:
				Test.TestTrue(TEXT("New Car07 facing screen down drives and turns left on screen-right stick"),
					Input.bScreenStick && Input.Throttle>.95f && Input.Steering<-.5f);
				Key(TEXT("Input.-key Gamepad_LeftX"));
				{
					const auto Class = LoadClass<UHALPracticeRoomWidget>(nullptr,TEXT("/Game/UI/GameFlow/WBP_GF_Room.WBP_GF_Room_C"));
					auto* Room = Class ? CreateWidget<UHALPracticeRoomWidget>(PC,Class) : nullptr;
					if (Test.TestNotNull(TEXT("Production room widget"),Room))
					{
						Room->AddToViewport();
						auto* Menu = Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("PracticeMenuWidget")));
						auto* ModeWidget = Menu ? Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_PadSettings"))) : nullptr;
						auto* Option = ModeWidget ? Cast<UButton>(ModeWidget->GetFocusTarget())
							: Menu ? Cast<UButton>(Menu->GetWidgetFromName(TEXT("DrivingModeButton"))) : nullptr;
						if (Test.TestNotNull(TEXT("Production pause menu contains the mode option"),Option))
						{
							auto* Label = ModeWidget ? Cast<UTextBlock>(ModeWidget->GetWidgetFromName(TEXT("TXT_ActionName"))) : Cast<UTextBlock>(Option->GetContent());
							Test.TestTrue(TEXT("Menu displays the active scheme"), Label && Label->GetText().EqualTo(Settings->OptionLabel()));
							Option->OnClicked.Broadcast();
							Test.TestFalse(TEXT("Same preference changes from production menu"),Settings->UsesScreenDriving());
							Test.TestTrue(TEXT("Menu updates immediately"), Label && Label->GetText().EqualTo(Settings->OptionLabel()));
						}
						Room->RemoveFromParent();
					}
				}
				if (Settings->UsesScreenDriving()!=Original) { Settings->Toggle(); }
				// The temporary room screen took UI-only focus and removed the vehicle mappings.
				PC->ApplyTestVehicle(OriginalCarClass);
				return true;
			}
			++Stage;
			Next = World->GetTimeSeconds() + (Stage==5 ? .85 : .18);
			return false;
		}
	private:
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds()+50.;
		double Next = 0.;
		double SpeedBeforeBraking = 0., BrakeStart = 0.;
		int32 Stage = 0;
		bool Original = false;
		TSubclassOf<ATestVehiclePawn> OriginalCarClass;
		FVector Forward = FVector::ForwardVector;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALScreenDrivingWindowTest, "HAL.WindowSmoke.ScreenDriving.ControlsAndMenus",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALScreenDrivingWindowTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FScreenDrivingWindow>(*this));
	return true;
}

namespace
{
	// Run in Fred, a directly opened listen arena with a peer, or a listen room that travels to the match.
	class FDrivingMenuShortcuts : public IAutomationLatentCommand
	{
	public:
		explicit FDrivingMenuShortcuts(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			const double Now = FPlatformTime::Seconds();
			if (Now > Deadline) { Test.AddError(FString::Printf(TEXT("Menu input timed out at stage %d"), Stage)); return true; }
			if (Now < Next) { return false; }
			auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
			auto* PC = World ? Cast<AHALPlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* State = World ? World->GetGameState<AHALMatchGameState>() : nullptr;
			if (!State || !PC || !PC->GetLocalPlayer() || !PC->GetLocalPlayer()->GetSlateUser()) { return false; }
			auto& Slate = FSlateApplication::Get();
			const int32 User = PC->GetLocalPlayer()->GetSlateUser()->GetUserIndex();
			auto* Preference = UHALDrivingControls::For(PC);
			auto Key = [&](const FKey K)
			{
				const FKeyEvent Event(K,FModifierKeysState(),User,false,0,0);
				Slate.ProcessKeyDownEvent(Event);
				Slate.ProcessKeyUpEvent(Event);
			};
			TArray<UUserWidget*> Widgets;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UHALPracticeRoomWidget::StaticClass(), true);
			auto* Room = Widgets.IsEmpty() ? nullptr : Cast<UHALPracticeRoomWidget>(Widgets[0]);
			auto* Panel = Room ? Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("PracticeMenuWidget"))) : nullptr;
			auto* ModeWidget = Panel ? Cast<UHALMenuButtonWidget>(Panel->GetWidgetFromName(TEXT("BTN_PadSettings"))) : nullptr;
			auto* Option = ModeWidget ? Cast<UButton>(ModeWidget->GetFocusTarget())
				: Panel ? Cast<UButton>(Panel->GetWidgetFromName(TEXT("DrivingModeButton"))) : nullptr;
			const bool Open = Room ? Room->GetRoomView().bMenuVisible : PC->IsLocalDrivingMenuOpen();
			switch (Stage)
			{
			case 0:
				if (World->GetMapName().Contains(TEXT("PracticeRoom")))
				{
					if (!Room) { return false; }
					const auto View = Room->GetRoomView();
					if (!View.bCanConfirm)
					{
						if (View.bCanSelect && View.SelectedVehicleId.IsNone() && !View.Vehicles.IsEmpty())
						{ Room->SelectVehicleById(View.Vehicles[0].VehicleId); }
						return false;
					}
					PC->ConfirmRoomVehicle();
				}
				break;
			case 1:
				if (State->GetMatchPhase() != EHALMatchPhase::Playing)
				{
					if (Room && !Room->GetRoomView().bCanStart) { return false; }
					if (const auto* Mode = World->GetAuthGameMode<AHALMatchGameMode>();
						!Mode || State->PlayerArray.Num() < Mode->GetMinimumPlayersToStart()) { return false; }
					PC->RequestStartMatch();
				}
				break;
			case 2:
				if (!PC->GetPawn() || State->GetMatchPhase()!=EHALMatchPhase::Playing ||
					(Room && (State->GetRoom()->GetData().Phase!=EHALRoomPhase::Playing || Open || PC->bShowMouseCursor))) { return false; }
				Original = Preference->UsesScreenDriving();
				Slate.OnApplicationActivationChanged(true);
				Slate.SetUserFocusToGameViewport(User);
				Key(EKeys::Escape);
				break;
			case 3:
				if (!Test.TestTrue(TEXT("Esc opens the driving menu in the active match or test world"), Open)) { return true; }
				{
					FString ScreenshotPath;
					if (FParse::Value(FCommandLine::Get(),TEXT("DrivingMenuScreenshot="),ScreenshotPath))
					{ FScreenshotRequest::RequestScreenshot(ScreenshotPath,true,false); }
					const auto Focus = Slate.GetUserFocusedWidget(User);
					Test.AddInfo(FString::Printf(TEXT("Active menu: root=%s panel=%s visibility=%d option=%s size=%s focus=%s"),
						*GetNameSafe(Room), *GetNameSafe(Panel), Panel ? int32(Panel->GetVisibility()) : -1, *GetNameSafe(Option),
						Option ? *Option->GetCachedGeometry().GetLocalSize().ToString() : TEXT("-"),
						Focus ? *Focus->ToString() : TEXT("-")));
				}
				if (!Cast<AHALVehicleTestPlayerController>(PC))
				{
					Test.TestFalse(TEXT("A running match locks the preference"), Preference->CanChangeMode());
					if (Room)
					{
						FWidgetPath Path;
						const auto Control = Option ? Option->GetCachedWidget() : nullptr;
						Test.TestTrue(TEXT("Rendered match menu shows the locked option"), Control && !Control->IsEnabled()
							&& Slate.GeneratePathToWidgetUnchecked(Control.ToSharedRef(), Path) && Control->GetCachedGeometry().GetLocalSize().Y>0);
					}
					Preference->SetScreenDriving(!Original);
					break;
				}
				Key(EKeys::Gamepad_FaceButton_Bottom);
				break;
			case 4:
				Test.TestEqual(TEXT("Only the standalone vehicle lab can switch during simulated play"),
					Preference->UsesScreenDriving()!=Original, Cast<AHALVehicleTestPlayerController>(PC)!=nullptr);
				Key(EKeys::Gamepad_Special_Right);
				break;
			case 5:
				if (!Test.TestFalse(TEXT("Gamepad Menu returns to driving"), Open)) { return true; }
				Key(EKeys::Gamepad_Special_Right);
				break;
			case 6:
				if (!Test.TestTrue(TEXT("Gamepad Menu opens the same menu again"), Open)) { return true; }
				Key(EKeys::Escape);
				break;
			case 7:
				Test.TestFalse(TEXT("Escape returns to driving"), Open);
				PC->ConsoleCommand(TEXT("Input.+key W 1"));
				break;
			case 8:
				if (const auto* Car = PC->GetPawn<ATestVehiclePawn>()) { Test.TestTrue(TEXT("Throttle works after closing settings"),Car->GetCurrentInputCommand().Throttle>.9f); }
				PC->ConsoleCommand(TEXT("Input.-key W"));
				Preference->SetScreenDriving(Original);
				return true;
			}
			++Stage;
			Next=Now+.4;
			return false;
		}
	private:
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds()+95;
		double Next = 0;
		int32 Stage = 0;
		bool Original = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALDrivingMenuShortcutsTest, "HAL.WindowSmoke.ScreenDriving.MenuShortcuts",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALDrivingMenuShortcutsTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FDrivingMenuShortcuts>(*this));
	return true;
}
#endif
