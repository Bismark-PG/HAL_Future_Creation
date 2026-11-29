#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../CameraTuning/HALCameraRehearsal.h"
#include "../CameraTuning/HALCameraTuningSession.h"
#include "../HALPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	TSharedPtr<SWidget> FindTunerControl(const TSharedRef<SWidget>& Widget, FName Tag)
	{
		if (Widget->GetTag() == Tag) { return Widget; }
		auto* Children = Widget->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I)
		{
			if (auto Found = FindTunerControl(Children->GetChildAt(I), Tag)) { return Found; }
		}
		return nullptr;
	}
	TArray<FColor> SampleScene(const TSharedPtr<SWidget>& Image)
	{
		TArray<FColor> Sample, Pixels;
		FIntVector Size;
		if (Image && FSlateApplication::Get().TakeScreenshot(Image.ToSharedRef(), Pixels, Size))
		{
			for (int32 Y = 0; Y < Size.Y; Y += 8)
			{
				for (int32 X = 0; X < Size.X; X += 8) { Sample.Add(Pixels[Y * Size.X + X]); }
			}
		}
		return Sample;
	}
	class FTestCameraWindow : public IAutomationLatentCommand
	{
	public:
		explicit FTestCameraWindow(FAutomationTestBase* InTest) : Test(InTest) {}
		bool Update() override
		{
			const double Now = FPlatformTime::Seconds();
			if (Now < Next) { return false; }
			if (Now > Deadline) { Test->AddError(TEXT("Game window or scenario control timed out")); Close(); return true; }
			auto* Viewport = GEngine->GameViewport.Get();
			auto* World = Viewport ? Viewport->GetWorld() : nullptr;
			auto* PC = World ? Cast<AHALPlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto Window = Viewport ? Viewport->GetWindow() : nullptr;
			if (!PC || !Window || !PC->IsLocalController()) { return false; }
			if (Step == 0)
			{
				Controller = PC;
				bOriginalCursor = PC->bShowMouseCursor;
				Profile = FHALCameraTuningSession::ProfileFor(PC);
				if (!Test->TestNotNull(TEXT("Vehicle profile in actual game"), Profile.Get())) { return true; }
				BaseFOV = Profile->BaseCamera.FieldOfView;
				PC->ConsoleCommand(TEXT("HALCameraTuner"));
				Test->TestTrue(TEXT("Local console opens overlay"), PC->IsCameraTunerOpen());
				++Step; Next = Now + 1; return false;
			}
			if (Step == 16)
			{
				Test->TestFalse(TEXT("F7 closes overlay and returns focus"), PC->IsCameraTunerOpen());
				Test->TestEqual(TEXT("Closing restores cursor policy"), bool(PC->bShowMouseCursor), bOriginalCursor);
				SendShortcut(false);
				++Step; Next = Now + .35; return false;
			}
			if (Step == 17)
			{
				Test->TestTrue(TEXT("F7 reopens from the active game or selection screen"), PC->IsCameraTunerOpen());
				Close();
				return true;
			}
			auto Lookup = [&](const TCHAR* Tag){ return FindTunerControl(Window.ToSharedRef(), FName(Tag)); };
			auto Button = [&](const TCHAR* Tag){ return StaticCastSharedPtr<SButton>(Lookup(Tag)); };
			auto Combo = StaticCastSharedPtr<SComboButton>(Lookup(TEXT("CameraTuner.Presets")));
			if (!Combo) { return false; }
			if (Step <= 10)
			{
				const int32 Index = (Step - 1) / 2;
				if (Step % 2 == 1) { Combo->SetIsOpen(true); }
				else
				{
					auto Option = Button(FHALCameraRehearsal::Name(EHALCameraPreset(Index)));
					if (!Option) { return false; }
					Option->SimulateClick();
					Shot(FString::Printf(TEXT("Preset%d"), Index+1));
				}
			}
			else
			{
				auto Spin = StaticCastSharedPtr<SSpinBox<double>>(Lookup(TEXT("水平视野 (°)")));
				auto Time = StaticCastSharedPtr<STextBlock>(Lookup(TEXT("CameraTuner.Time")));
				auto Compare = Button(TEXT("CameraTuner.Compare"));
				auto Play = Button(TEXT("CameraTuner.Play"));
				if (!Spin || !Time || !Compare || !Play || !Button(TEXT("写回 DA")) || !Button(TEXT("放弃试调"))) { return false; }
				switch (Step)
				{
				case 11:
					FrozenTime = Time->GetText().ToString();
					for (int32 Press = 0; Press < 12; ++Press)
					{
						Spin->OnKeyDown(Spin->GetCachedGeometry(), FKeyEvent(EKeys::Right, FModifierKeysState(), 0, false, 0, 0));
					}
					Shot(TEXT("B_Trial")); break;
				case 12:
					Test->TestTrue(TEXT("Editing real spinbox arms manual write"), Button(TEXT("写回 DA"))->IsEnabled());
					if (FApp::CanEverRender()) { TrialPixels = SampleScene(Lookup(TEXT("CameraTuner.Scene"))); }
					Compare->SimulateClick(); Shot(TEXT("A_Current")); break;
				case 13:
					Test->TestEqual(TEXT("A/B retains frozen time"), Time->GetText().ToString(), FrozenTime);
					Test->TestEqual(TEXT("A shows source FOV in numeric control"), Spin->GetValue(), double(BaseFOV));
					Test->TestEqual(TEXT("No implicit asset edit"), Profile->BaseCamera.FieldOfView, BaseFOV);
					if (FApp::CanEverRender())
					{
						auto Current = SampleScene(Lookup(TEXT("CameraTuner.Scene")));
						int32 Changed = 0, Lit = 0;
						for (int32 I = 0; I < FMath::Min(Current.Num(),TrialPixels.Num()); ++I)
						{
							const auto A = Current[I], B = TrialPixels[I];
							if (A.R > 50 || A.G > 50 || A.B > 50) { ++Lit; }
							if (FMath::Abs(int(A.R)-B.R) + FMath::Abs(int(A.G)-B.G) + FMath::Abs(int(A.B)-B.B) > 55) { ++Changed; }
						}
						Test->TestTrue(TEXT("Rendered scene contains visible geometry"), Lit > Current.Num() / 100);
						Test->TestTrue(TEXT("Editing FOV changes visible pixels at the same frozen time"), Changed > Current.Num() / 150);
					}
					Compare->SimulateClick(); Play->SimulateClick(); break;
				case 14:
					Play->SimulateClick();
					Test->TestEqual(TEXT("B restores edited FOV in numeric control"), Spin->GetValue(), double(BaseFOV+12));
					Test->TestNotEqual(TEXT("Loop advances actual panel timeline"), Time->GetText().ToString(), FrozenTime);
					Shot(TEXT("B_Played"));
					Button(TEXT("放弃试调"))->SimulateClick();
					break;
				case 15:
					Test->TestFalse(TEXT("Discard disarms save"), Button(TEXT("写回 DA"))->IsEnabled());
					SendShortcut(true);
					Test->TestTrue(TEXT("Holding the shortcut does not dismiss the panel"), PC->IsCameraTunerOpen());
					SendShortcut(false);
					break;
				}
			}
			++Step; Next = Now + .35; return false;
		}
	private:
		static void SendShortcut(bool bRepeat)
		{
			auto& Slate = FSlateApplication::Get();
			const FKeyEvent Event(EKeys::F7, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), bRepeat, 0, 0);
			Slate.ProcessKeyDownEvent(Event);
			if (!bRepeat) { Slate.ProcessKeyUpEvent(Event); }
		}
		void Close()
		{
			if (Controller.IsValid() && Controller->IsCameraTunerOpen()) { Controller->HALCameraTuner(); }
		}
		void Shot(const FString& Name)
		{
			if (!FParse::Param(FCommandLine::Get(), TEXT("CameraTunerScreenshots"))) { return; }
			const auto Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("CameraTuner/Preview"));
			IFileManager::Get().MakeDirectory(*Dir, true);
			FScreenshotRequest::RequestScreenshot(Dir / (Name + TEXT(".png")), true, false);
		}
		FAutomationTestBase* Test;
		TWeakObjectPtr<AHALPlayerController> Controller;
		TWeakObjectPtr<UHALCameraConfig> Profile;
		const double Deadline = FPlatformTime::Seconds() + 90;
		double Next = 0;
		int32 Step = 0;
		float BaseFOV = 0;
		bool bOriginalCursor = false;
		FString FrozenTime;
		TArray<FColor> TrialPixels;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALCameraTunerWindow, "HAL.Game.CameraTuner.Window",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALCameraTunerWindow::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FTestCameraWindow>(this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALCameraTunerEditorTab, "HAL.EditorUI.CameraTuner.Panel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALCameraTunerEditorTab::RunTest(const FString&)
{
	auto Tab = FGlobalTabmanager::Get()->TryInvokeTab(FName(TEXT("HALCameraTuner")));
	if (!TestTrue(TEXT("Registered editor tool opens"), Tab.IsValid())) { return false; }
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FDelayedFunctionLatentCommand>([this, Tab]{
		auto Pixels = SampleScene(FindTunerControl(Tab->GetContent(), TEXT("CameraTuner.Scene")));
		const int32 Visible = Pixels.FilterByPredicate([](FColor C){ return C.R > 65 || C.G > 65 || C.B > 65; }).Num();
		TestTrue(TEXT("Editor tab renders the arena at the match camera angle"), Visible > Pixels.Num() / 50);
		Tab->RequestCloseTab();
	}, 1.f));
	return true;
}
#endif
