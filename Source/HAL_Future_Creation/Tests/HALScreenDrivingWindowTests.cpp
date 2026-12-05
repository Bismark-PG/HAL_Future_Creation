#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALDrivingControls.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALVehicleTestPlayerController.h"
#include "../TestVehiclePawn.h"
#include "Components/Button.h"
#include "Components/PrimitiveComponent.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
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
				Test.TestTrue(TEXT("Screen up drives the chassis forwards"), Input.Throttle>.95f && Body->GetPhysicsLinearVelocity().Dot(Forward)>10.);
				Key(TEXT("Input.+key Gamepad_LeftY -1"));
				break;
			case 6:
				Test.TestTrue(TEXT("Opposite stick turns under power without engaging reverse"), Input.Throttle>.95f && Input.Brake==0 && FMath::Abs(Input.Steering)>.5f);
				Key(TEXT("Input.+key Gamepad_FaceButton_Bottom 1"));
				Key(TEXT("Input.+key Gamepad_RightShoulder 1"));
				break;
			case 7:
				Test.TestTrue(TEXT("Brake overrides automatic gas while the handbrake is held"), Input.Throttle==0 && Input.Brake>.9f && Input.bHandbrake);
				Key(TEXT("Input.-key Gamepad_RightShoulder"));
				break;
			case 8:
				Test.TestTrue(TEXT("Holding brake drives the tail toward screen down"), Body->GetPhysicsLinearVelocity().Dot(Forward)<-10.);
				Key(TEXT("Input.-key Gamepad_FaceButton_Bottom"));
				Key(TEXT("Input.-key Gamepad_LeftY"));
				break;
			case 9:
				Test.TestTrue(TEXT("Stick and buttons released coast with the wheels centered"), Input.Throttle==0 && Input.Brake==0 && Input.Steering==0 && !Input.bHandbrake);
				Key(TEXT("Input.+key W 1"));
				Key(TEXT("Input.+key D 1"));
				break;
			case 10:
				Test.TestTrue(TEXT("Keyboard keeps its throttle and wheel mappings"), !Input.bScreenStick && Input.Throttle>.9f && Input.Steering>.9f);
				Key(TEXT("Input.-key W")); Key(TEXT("Input.-key D"));
				PC->ApplyTestVehicle(LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_07.BP_VehiclePawn_Car_07_C")));
				break;
			case 11:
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
			case 12:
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
						auto* Option = Menu ? Cast<UButton>(Menu->GetWidgetFromName(TEXT("DrivingModeButton"))) : nullptr;
						if (Test.TestNotNull(TEXT("Production pause menu contains the mode option"),Option))
						{
							auto* Label = Cast<UTextBlock>(Option->GetContent());
							Test.TestTrue(TEXT("Menu displays the active scheme"), Label && Label->GetText().EqualTo(Settings->OptionLabel()));
							Option->OnClicked.Broadcast();
							Test.TestFalse(TEXT("Same preference changes from production menu"),Settings->UsesScreenDriving());
							Test.TestTrue(TEXT("Menu updates immediately"), Label && Label->GetText().EqualTo(Settings->OptionLabel()));
						}
						Room->RemoveFromParent();
					}
				}
				if (Settings->UsesScreenDriving()!=Original) { Settings->Toggle(); }
				return true;
			}
			++Stage;
			Next = World->GetTimeSeconds() + ((Stage==5 || Stage==8) ? .85 : .18);
			return false;
		}
	private:
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds()+50.;
		double Next = 0.;
		int32 Stage = 0;
		bool Original = false;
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
#endif
