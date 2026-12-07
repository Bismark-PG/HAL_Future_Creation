#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../CameraTuning/HALCameraRehearsal.h"
#include "../CameraTuning/HALCameraTuningSession.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/Linker.h"
#include "UObject/SavePackage.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALCameraPresetReplays, "HAL.FutureCreation.Camera.Tuner.Rehearsal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALCameraPresetReplays::RunTest(const FString&)
{
	auto* Source = FHALCameraTuningSession::ProfileFor(nullptr);
	if (!TestNotNull(TEXT("Authored camera asset"), Source)) { return false; }
	FString Error;
	if (!TestTrue(TEXT("Production profile ready"), Source->Validate(Error))) { return false; }
	FHALCameraTuningSession Session(Source);
	const FVector2D Size(960, 540);
	FHALCameraRehearsal Replay;
	for (int32 I = 0; I < int32(EHALCameraPreset::Count); ++I)
	{
		const auto Preset = EHALCameraPreset(I);
		Replay.Seek(*Source, Preset, 250, Size);
		const auto KeyFrame = Replay.View();
		TestTrue(TEXT("Keyframe has valid camera and local car in view"), KeyFrame.bValid &&
			KeyFrame.OwnScreen.X > 0 && KeyFrame.OwnScreen.X < 1 && KeyFrame.OwnScreen.Y > 0 && KeyFrame.OwnScreen.Y < 1);
		Replay.Seek(*Source, Preset, FHALCameraRehearsal::LastFrame, Size);
		Replay.Seek(*Source, Preset, 0, Size);
		for (int32 K = 1; K <= 250; ++K) { Replay.Seek(*Source, Preset, K, Size); }
		TestTrue(TEXT("Loop, frame-by-frame and scrub restore the same solver history"), Replay.View().View.Location.Equals(KeyFrame.View.Location, .0001)
			&& Replay.View().ManualOffset.Equals(KeyFrame.ManualOffset, .000001));
	}
	const auto Crowded = FHALCameraRehearsal::Stage(EHALCameraPreset::Converge, 3);
	TestEqual(TEXT("Four staged cars"), Crowded.VehicleCount, 4);
	TestTrue(TEXT("Converge, then disperse"), Crowded.Vehicles[0].Size2D() < 400 &&
		FHALCameraRehearsal::Stage(EHALCameraPreset::Converge, 7).Vehicles[0].Size2D() > 2800);
	TestTrue(TEXT("Main ball flies across the vehicles"), FHALCameraRehearsal::Stage(EHALCameraPreset::BallLaunch, 6).Ball.Y > 4000);
	TestTrue(TEXT("Punch rises and lands"), FHALCameraRehearsal::Stage(EHALCameraPreset::Punch, 3).Vehicles[0].Z >
		FHALCameraRehearsal::Stage(EHALCameraPreset::Punch, 4).Vehicles[0].Z + 1000);
	TestTrue(TEXT("High-speed arc approaches actual boundary"), FHALCameraRehearsal::Stage(EHALCameraPreset::EdgeTurn, 3).Vehicles[0].Size2D() >
		FHALCameraRehearsal::Radius - 500);
	Replay.Seek(*Source, EHALCameraPreset::LookReturn, 230, Size);
	const auto Offset = Replay.View().ManualOffset.Size();
	Replay.Seek(*Source, EHALCameraPreset::LookReturn, 470, Size);
	TestTrue(TEXT("Scripted stick and release exercise observation and return"), Offset > .01 && Replay.View().ManualOffset.Size() < Offset);

	const float SavedFOV = Source->BaseCamera.FieldOfView;
	Session.Trial().BaseCamera.FieldOfView = SavedFOV + 4;
	Replay.Seek(Session.Trial(), EHALCameraPreset::BallLaunch, 260, Size, true);
	const auto ScratchView = Replay.View();
	Replay.Seek(Session.Source(), EHALCameraPreset::BallLaunch, 260, Size);
	TestEqual(TEXT("DA at exact comparison frame"), Replay.View().View.FOV, SavedFOV);
	Replay.Seek(Session.Trial(), EHALCameraPreset::BallLaunch, 260, Size);
	TestEqual(TEXT("Trial at exact comparison frame"), Replay.View().View.FOV, SavedFOV + 4);
	TestTrue(TEXT("A/B restores draft composition"), Replay.View().View.Location.Equals(ScratchView.View.Location));
	Session.Trial().FocusResponseSeconds = 1.6f;
	Replay.Seek(Session.Trial(), EHALCameraPreset::BallLaunch, 260, Size, true);
	TestTrue(TEXT("Changing response while frozen recomputes past motion"), !Replay.View().AutoFocus.Equals(ScratchView.AutoFocus, .01));
	Session.Discard();
	const auto* LeadField = FHALCameraTuningSession::Fields().FindByPredicate([](const FHALCameraField& Field) {
		return FCString::Strcmp(Field.Label, TEXT("前视时间 (s)")) == 0;
	});
	if (!TestNotNull(TEXT("Driving look-ahead can be edited in F7"), LeadField)) { return false; }
	Session.Trial().DriveLookAhead = {};
	LeadField->Write(Session.Trial(), 0);
	Replay.Seek(Session.Trial(), EHALCameraPreset::EdgeTurn, 250, Size, true);
	const auto OldTurn = Replay.View();
	LeadField->Write(Session.Trial(), .25);
	Replay.Seek(Session.Trial(), EHALCameraPreset::EdgeTurn, 250, Size, true);
	const FVector TurnAdvance = Replay.View().Focus - OldTurn.Focus;
	TestTrue(TEXT("Edge-turn preview gains room along its changing travel direction"),
		FVector::DotProduct(TurnAdvance, Replay.Scene().OwnVelocity.GetSafeNormal2D()) > 50.);
	TestEqual(TEXT("The comparison uses the same zoom"), Replay.View().Distance, OldTurn.Distance);
	Session.Discard();
	TestFalse(TEXT("Discard clears draft"), Session.HasEdits());
	TestEqual(TEXT("Production asset never edited"), Source->BaseCamera.FieldOfView, SavedFOV);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALCameraObstacleVisibility, "HAL.FutureCreation.Camera.Tuner.ObstacleVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALCameraObstacleVisibility::RunTest(const FString&)
{
	auto* Profile = FHALCameraTuningSession::ProfileFor(nullptr);
	if (!TestNotNull(TEXT("Authored camera asset"), Profile)) { return false; }
	FHALCameraTuningSession Session(Profile);
	Session.Trial().DriveLookAhead.PredictionSeconds = 0;
	const FVector2D Size(1280,720);
	const auto Rig = HALCamera::View(*Profile, {}, Profile->BaseCamera.TargetArmLength, 16.f/9);
	const FVector Velocity = Rig.Rotation.Quaternion().GetRightVector().GetSafeNormal2D() * 2000.;
	const FVector Obstacle = Velocity * 5.;
	int32 Entered[2] = {INDEX_NONE, INDEX_NONE};
	FHALCameraState States[2];
	for (int32 I = 0; I <= 300; ++I)
	{
		const FVector Own = Velocity * (I / 60.);
		for (int32 CameraIndex = 0; CameraIndex < 2; ++CameraIndex)
		{
			const auto& Config = CameraIndex == 0 ? Session.Trial() : Session.Source();
			const auto Frame = HALCamera::Advance(Config, Own, {}, Size, 1.f/60, {}, {}, true, true, States[CameraIndex], Velocity);
			FVector2D Screen;
			if (Entered[CameraIndex] == INDEX_NONE && HALCamera::Project(Frame.View, Obstacle, Screen)
				&& Screen.GetMin() >= 0 && Screen.GetMax() <= 1)
			{ Entered[CameraIndex] = I; }
		}
	}
	if (!TestTrue(TEXT("Both views eventually show the obstacle"), Entered[0] >= 0 && Entered[1] >= 0)) { return false; }
	AddInfo(FString::Printf(TEXT("72 km/h obstacle first visible: disabled %.3f s, authored %.3f s, gain %.3f s."),
		Entered[0]/60., Entered[1]/60., (Entered[0]-Entered[1])/60.));
	TestTrue(TEXT("Authored look-ahead preserves or improves obstacle visibility"), Entered[1] <= Entered[0]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALCameraTunerWriteback, "HAL.FutureCreation.Camera.Tuner.ManualWriteback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALCameraTunerWriteback::RunTest(const FString&)
{
	// A unique mount under Saved allows a real save and fresh disk load without touching team assets.
	const FString Root = TEXT("/CameraTuner") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/");
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("CameraTuner/Tests") / Root.Mid(1));
	auto& Files = IFileManager::Get();
	Files.MakeDirectory(*(Dir / TEXT("Reload")), true);
	FPackageName::RegisterMountPoint(Root, Dir);
	const FString File = Dir / TEXT("DA_Test.uasset"), Reload = Dir / TEXT("Reload/DA_Test.uasset");
	ON_SCOPE_EXIT {
		// Editor validators run after the save notification. Keep the fixture mounted through their tick.
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FDelayedFunctionLatentCommand>([Root,Dir,File,Reload] {
			for (const auto& Name : {Root + TEXT("DA_Test"), Root + TEXT("Reload/DA_Test")})
			{
				if (UPackage* Package = FindPackage(nullptr,*Name)) { ResetLoaders(Package); }
			}
			FPackageName::UnRegisterMountPoint(Root, Dir);
			auto& Manager = IFileManager::Get();
			Manager.Delete(*File); Manager.Delete(*Reload);
			Manager.DeleteDirectory(*(Dir / TEXT("Reload"))); Manager.DeleteDirectory(*Dir);
		}, .5f));
	};
	auto* Pkg = CreatePackage(*(Root + TEXT("DA_Test")));
	auto* Asset = NewObject<UHALCameraConfig>(Pkg, TEXT("DA_Test"), RF_Public | RF_Standalone);
	Asset->bReadyForUse = true;
	Asset->BaseCamera.FieldOfView = 73;
	Asset->BaseCamera.ProbeSize = 19; // unrelated author setting
	FSavePackageArgs Args; Args.TopLevelFlags = RF_Public | RF_Standalone;
	if (!TestTrue(TEXT("Save baseline fixture"), UPackage::SavePackage(Pkg, Asset, *File, Args))) { return false; }
	const FMD5Hash Before = FMD5Hash::HashFile(*File);
	FHALCameraTuningSession Session(Asset);
	FString Message;
	Session.Trial().BaseCamera.FieldOfView = 57;
	TestTrue(TEXT("Trial leaves source package unchanged"), FMD5Hash::HashFile(*File) == Before && Asset->BaseCamera.FieldOfView == 73);
	Session.Trial().MinimumDistance = 19000;
	TestFalse(TEXT("Invalid draft cannot be saved"), Session.Save(Message));
	Session.Discard();
	TestTrue(TEXT("Discard makes no disk write"), FMD5Hash::HashFile(*File) == Before);
	Session.Trial().BaseCamera.FieldOfView = 58;
	Session.Trial().DriveLookAhead.MaxScreenPercent = 8.f;
	Pkg->SetDirtyFlag(true);
	TestFalse(TEXT("Protect pre-existing unsaved source edits"), Session.Save(Message));
	Pkg->SetDirtyFlag(false);
	FHALCameraTuningSession OtherWindow(Asset);
	OtherWindow.Trial().BaseCamera.FieldOfView = 55;
#if PLATFORM_WINDOWS
	{
		// Recreate the reported race after the access probe: the package writer itself must fail normally.
		HANDLE Reader = INVALID_HANDLE_VALUE;
		const FDelegateHandle OnChange = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
			[&](UObject* Object, FPropertyChangedEvent&)
			{
				if (Object == Asset && Reader == INVALID_HANDLE_VALUE)
				{
					Reader = ::CreateFileW(*File, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
						nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
				}
			});
		ON_SCOPE_EXIT {
			FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(OnChange);
			if (Reader != INVALID_HANDLE_VALUE) { ::CloseHandle(Reader); }
		};
		AddExpectedMessage(TEXT("MoveFile was unable to move '.*DA_Test\\.uasset'"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
		AddExpectedMessage(TEXT("Error moving file '.*DA_Test\\.uasset'"), ELogVerbosity::Error);
		AddExpectedMessage(TEXT("Failed to move '.*DA_Test\\.uasset' to temp directory"), ELogVerbosity::Warning);
		AddExpectedMessage(TEXT("Error saving '.*DA_Test\\.uasset'"), ELogVerbosity::Warning);
		TestFalse(TEXT("A late file lock returns an error without terminating Unreal"), Session.Save(Message));
		TestTrue(TEXT("The package was locked during the actual save"), Reader != INVALID_HANDLE_VALUE);
		TestTrue(TEXT("Late failure retains the draft and restores the clean source"),
			Session.Trial().BaseCamera.FieldOfView == 58 && Asset->BaseCamera.FieldOfView == 73 && !Pkg->IsDirty()
			&& FMD5Hash::HashFile(*File) == Before);
	}
#endif
	if (!TestTrue(TEXT("Manual write commits valid draft"), Session.Save(Message))) { AddError(Message); return false; }
	TestFalse(TEXT("Successful write becomes new comparison baseline"), Session.HasEdits());
	TestFalse(TEXT("Older draft cannot overwrite another window's save"), OtherWindow.Save(Message));
	TestTrue(TEXT("Rejected draft remains available for comparison"), OtherWindow.HasEdits());
	if (!TestEqual(TEXT("Copy bytes for an independent package reload"), Files.Copy(*Reload, *File), uint32(COPY_OK))) { return false; }
	const auto* FromDisk = LoadObject<UHALCameraConfig>(nullptr, *(Root + TEXT("Reload/DA_Test.DA_Test")));
	if (!TestNotNull(TEXT("Reopen saved asset from disk"), FromDisk)) { return false; }
	TestEqual(TEXT("Persisted FOV"), FromDisk->BaseCamera.FieldOfView, 58.f);
	TestEqual(TEXT("Persisted driving look-ahead"), FromDisk->DriveLookAhead.MaxScreenPercent, 8.f);
	TestEqual(TEXT("Unrelated profile setting preserved"), FromDisk->BaseCamera.ProbeSize, 19.f);
	return true;
}
#endif
