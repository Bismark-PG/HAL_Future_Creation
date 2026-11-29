#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../CameraTuning/HALCameraRehearsal.h"
#include "../CameraTuning/HALCameraTuningSession.h"
#include "../CameraTuning/SHALCameraTuner.h"
#include "../HALPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UnrealClient.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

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
		FIntVector Size = FIntVector::ZeroValue;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALCameraTunerWriteButton, "HAL.Game.CameraTuner.WriteButton",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALCameraTunerWriteButton::RunTest(const FString&)
{
	auto* Viewport = GEngine->GameViewport.Get();
	if (!TestNotNull(TEXT("Actual game viewport"), Viewport)) { return false; }
	// A second local game can preload the same fixture to exercise Windows package sharing.
	FGuid Id = FGuid::NewGuid();
	FString SharedId;
	const bool bShared = FParse::Value(FCommandLine::Get(), TEXT("CameraTunerTestId="), SharedId);
	if (bShared && !FGuid::ParseExact(SharedId, EGuidFormats::Digits, Id)) { AddError(TEXT("Invalid fixture ID")); return false; }
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("CameraTuner/ButtonTests") / Id.ToString(EGuidFormats::Digits)) + TEXT("/");
	const FString Root = TEXT("/TunerButton") + Id.ToString(EGuidFormats::Digits) + TEXT("/");
	const FString Name = TEXT("DA_Camera_Default");
	const FString File = Dir + Name + TEXT(".uasset");
	const FString Reopened = Dir + TEXT("Reload/") + Name + TEXT(".uasset");
	auto& Files = IFileManager::Get();
	FString Source;
	const auto* DefaultCamera = FHALCameraTuningSession::ProfileFor(nullptr);
	if (!DefaultCamera || !FPackageName::DoesPackageExist(DefaultCamera->GetPackage()->GetName(), &Source))
	{
		AddError(TEXT("Missing source fixture")); return false;
	}
	Files.MakeDirectory(*(Dir + TEXT("Reload")), true);
	if (!bShared && !TestEqual(TEXT("Create isolated camera asset"), Files.Copy(*File, *Source), uint32(COPY_OK))) { return false; }
	FPackageName::RegisterMountPoint(Root, Dir);
	ON_SCOPE_EXIT
	{
		for (const auto& PkgName : {Root + Name, Root + TEXT("Reload/") + Name})
		{
			if (auto* Pkg = FindPackage(nullptr, *PkgName)) { ResetLoaders(Pkg); }
		}
		FPackageName::UnRegisterMountPoint(Root, Dir);
		if (!bShared)
		{
			Files.Delete(*File); Files.Delete(*Reopened);
			Files.DeleteDirectory(*(Dir + TEXT("Reload"))); Files.DeleteDirectory(*Dir);
		}
	};
	auto* Camera = LoadObject<UHALCameraConfig>(nullptr, *(Root + Name + TEXT(".") + Name));
	if (!TestNotNull(TEXT("Loaded disk-backed camera fixture"), Camera)) { return false; }
	const auto Before = FMD5Hash::HashFile(*File);
	const float OldFOV = Camera->BaseCamera.FieldOfView;
	const float OldDistance = Camera->BaseCamera.TargetArmLength;
	auto Panel = HALCameraTuning::MakePanel(Camera, nullptr, FVector2D(960, 540));
	Viewport->AddViewportWidgetContent(Panel);
	ON_SCOPE_EXIT { Viewport->RemoveViewportWidgetContent(Panel); };
	auto Spin = StaticCastSharedPtr<SSpinBox<double>>(FindTunerControl(Panel, TEXT("水平视野 (°)")));
	auto Save = StaticCastSharedPtr<SButton>(FindTunerControl(Panel, TEXT("写回 DA")));
	auto Status = StaticCastSharedPtr<STextBlock>(FindTunerControl(Panel, TEXT("CameraTuner.Status")));
	if (!Spin || !Save || !Status) { AddError(TEXT("Missing camera write controls")); return false; }
	Spin->OnKeyDown(Spin->GetCachedGeometry(), FKeyEvent(EKeys::Right, FModifierKeysState(), 0, false, 0, 0));
	if (!TestTrue(TEXT("Spinbox edit enables the write button"), Save->IsEnabled())) { return false; }
#if PLATFORM_WINDOWS
	{
		// Deliberately deny delete sharing even when the other local game uses cooperative file handles.
		HANDLE Reader = ::CreateFileW(*File, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (!TestTrue(TEXT("Established non-cooperating reader"), Reader != INVALID_HANDLE_VALUE)) { return false; }
		ON_SCOPE_EXIT { ::CloseHandle(Reader); };
		Save->SimulateClick();
		TestTrue(TEXT("Locked DA shows a retry message"), Status->GetText().ToString().Contains(TEXT("文件占用")));
		TestTrue(TEXT("Retry keeps the button and exact draft"), Save->IsEnabled() && Spin->GetValue() == OldFOV + 1);
		TestTrue(TEXT("Rejected write preserves source bytes, value and clean state"),
			FMD5Hash::HashFile(*File) == Before && Camera->BaseCamera.FieldOfView == OldFOV && !Camera->GetPackage()->IsDirty());
	}
#endif
	Save->SimulateClick();
	if (!TestTrue(TEXT("Click commits after releasing the reader"), Status->GetText().ToString().StartsWith(TEXT("已写回"))
		&& Camera->BaseCamera.FieldOfView == OldFOV + 1 && FMD5Hash::HashFile(*File) != Before))
	{
		AddError(Status->GetText().ToString()); return false;
	}
	if (!TestEqual(TEXT("Copy committed package for independent load"), Files.Copy(*Reopened, *File), uint32(COPY_OK))) { return false; }
	const auto* Disk = LoadObject<UHALCameraConfig>(nullptr, *(Root + TEXT("Reload/") + Name + TEXT(".") + Name));
	if (!TestNotNull(TEXT("Reopen written package"), Disk)) { return false; }
	TestEqual(TEXT("Persisted exact trial value"), Disk->BaseCamera.FieldOfView, OldFOV + 1);
	TestEqual(TEXT("Other parameters survive UI write"), Disk->BaseCamera.TargetArmLength, OldDistance);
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
