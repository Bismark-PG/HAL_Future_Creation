#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALHookComponent.h"
#include "../HALHookDirectionPromptWidget.h"
#include "../HALHookThrow.h"
#include "../HALInputHintSubsystem.h"
#include "../HALVehicleTestGameMode.h"
#include "../HALVehicleTestPlayerController.h"
#include "../TestVehiclePawn.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
	class FHookPromptWindow : public IAutomationLatentCommand
	{
	public:
		explicit FHookPromptWindow(FAutomationTestBase& InTest):Test(InTest) {}
		bool Update() override
		{
			if (FPlatformTime::Seconds()>Deadline)
			{
				Test.AddError(FString::Printf(TEXT("Hook prompt test timed out at stage %d"),Stage));
				return true;
			}
			UWorld* W=GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
			auto* PC=W ? Cast<AHALVehicleTestPlayerController>(W->GetFirstPlayerController()) : nullptr;
			if (!PC || !PC->GetLocalPlayer() || !PC->GetPawn()) { return false; }
			auto* Car=Cast<ATestVehiclePawn>(PC->GetPawn());
			auto* Hints=PC->GetLocalPlayer()->GetSubsystem<UHALInputHintSubsystem>();
			if (!Car || !Hints) { return false; }
			auto& Slate=FSlateApplication::Get();
			const int32 User=PC->GetLocalPlayer()->GetSlateUser()->GetUserIndex();
			auto Key=[&](FKey K)
			{
				FKeyEvent Event(K,FModifierKeysState(),User,false,0,0);
				Slate.ProcessKeyDownEvent(Event);
				Slate.ProcessKeyUpEvent(Event);
			};
			auto Axis=[&](float Value)
			{ Slate.ProcessAnalogInputEvent(FAnalogInputEvent(EKeys::Gamepad_LeftX,FModifierKeysState(),User,false,0,0,Value)); };
			auto* Hook=Car->FindComponentByClass<UHALHookComponent>()->GetOwnedHook();
			const double Now=W->GetTimeSeconds();
			TArray<UUserWidget*> Widgets;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W,Widgets,UHALHookDirectionPromptWidget::StaticClass(),true);
			switch (Stage)
			{
			case 0:
				PC->ApplyTestVehicle(LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_10.BP_VehiclePawn_Car_10_C")));
				// Fred has several PlayerStarts, including one facing an occupied opponent slot.
				// Exercise the ordinary opponent spawn on a known open stretch of its floor.
				if (!PC->GetPawn()) { Test.AddError(TEXT("No test car after selection")); return true; }
				PC->GetPawn()->SetActorLocationAndRotation(FVector(-450,1000,165),FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
				if (auto* Body=Cast<UPrimitiveComponent>(PC->GetPawn()->GetRootComponent()))
				{
					Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
					Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
				}
				PC->ApplyOpponentVehicle(LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_02.BP_VehiclePawn_Car_02_C")));
				if (!Test.TestNotNull(TEXT("Opposing test car in the casting lane"),W->GetAuthGameMode<AHALVehicleTestGameMode>()->GetOpponentVehicle())) { return true; }
				if (PC->IsObservationCameraActive()) { PC->ToggleTestCamera(); }
				Slate.OnApplicationActivationChanged(true);
				Slate.SetUserFocusToGameViewport(User);
				Key(EKeys::LeftShift);
				At=Now; ++Stage; break;
			case 1:
				if (Now-At<.8 || !AHALHookThrow::CanStart(*Car)) { break; }
				Test.TestTrue(TEXT("No direction hint before firing"),Widgets.IsEmpty());
				if (!Test.TestTrue(TEXT("Production Car10 casts its primary ability"),Car->RequestPrimarySkill())) { return true; }
				++Stage; break;
			case 2:
				if (!Hook || Hook->GetPhase()!=EHALHookPhase::Choosing || Widgets.IsEmpty()) { break; }
				Test.TestTrue(TEXT("Only one prompt belongs to the driver; it lets input through"),
					Widgets.Num()==1 && Widgets[0]->GetOwningPlayer()==PC && Widgets[0]->GetVisibility()==ESlateVisibility::HitTestInvisible);
				Test.TestEqual(TEXT("Keyboard is the initial active device"),Hints->GetCurrentInputDevice(),EHALInputHintDevice::KeyboardMouse);
				Photo(TEXT("Keyboard")); At=Now; ++Stage; break;
			case 3:
				if (Now-At<.14) { break; }
				Key(EKeys::Gamepad_RightThumbstick);
				Test.TestEqual(TEXT("Gamepad event switches the same prompt"),Hints->GetCurrentInputDevice(),EHALInputHintDevice::Gamepad);
				Photo(TEXT("Stick")); At=Now; ++Stage; break;
			case 4:
				if (Now-At<.14) { break; }
				Axis(.95f); ++Stage; break;
			case 5:
				if (!Hook || Hook->GetPhase()!=EHALHookPhase::Swinging) { break; }
				Test.TestFalse(TEXT("Accepted stick direction briefly retains the prompt"),Widgets.IsEmpty());
				Photo(TEXT("Confirmed")); Axis(0); ++Stage; break;
			case 6:
				if (Hook) { break; }
				Test.TestTrue(TEXT("No direction hint after releasing the target"),Widgets.IsEmpty());
				return true;
			}
			return false;
		}
	private:
		void Photo(const TCHAR* Name)
		{
			if (!FParse::Param(FCommandLine::Get(),TEXT("HookPromptScreenshots"))) { return; }
			const FString Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Diagnostics/HookDirectionPrompt/Frames"));
			IFileManager::Get().MakeDirectory(*Dir,true);
			FScreenshotRequest::RequestScreenshot(Dir/(FString(Name)+TEXT(".png")),true,false);
		}
		FAutomationTestBase& Test;
		const double Deadline=FPlatformTime::Seconds()+35;
		int32 Stage=0;
		double At=0.;
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALHookPromptWindowTest,"HAL.WindowSmoke.HookThrow.LocalSteeringDevices",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALHookPromptWindowTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHookPromptWindow>(*this));
	return true;
}
#endif
