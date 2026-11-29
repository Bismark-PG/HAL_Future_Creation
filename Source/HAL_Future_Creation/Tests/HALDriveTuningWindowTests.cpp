#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../ArcadeVehicleMovementComponent.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALVehicleTestPlayerController.h"
#include "../TestVehiclePawn.h"
#include "../VehicleDefinition.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Engine/NetDriver.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UnrealClient.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SWindow.h"

namespace
{
	TSharedPtr<SWidget> FindDriveControl(const TSharedRef<SWidget>& Parent, FName Tag)
	{
		if (Parent->GetTag() == Tag) { return Parent; }
		auto* Children = Parent->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I)
		{
			if (auto Found = FindDriveControl(Children->GetChildAt(I),Tag)) { return Found; }
		}
		return nullptr;
	}
	void DriveKey(const FKey& Key, bool bDown)
	{
		auto& Slate = FSlateApplication::Get();
		const FKeyEvent Event(Key,FModifierKeysState(),Slate.GetUserIndexForKeyboard(),false,0,0);
		if (bDown) { Slate.ProcessKeyDownEvent(Event); }
		else { Slate.ProcessKeyUpEvent(Event); }
	}
	void Shortcut(const FKey& Key) { DriveKey(Key,true); DriveKey(Key,false); }
	void CapturePanel(const TCHAR* Name)
	{
		if (!FParse::Param(FCommandLine::Get(),TEXT("DriveTunerScreenshots"))) { return; }
		const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("DrivingTuner/Preview"));
		IFileManager::Get().MakeDirectory(*Dir,true);
		FScreenshotRequest::RequestScreenshot(Dir/(FString(Name)+TEXT(".png")),true,false);
	}
	class FDriveTunerWindowProbe : public IAutomationLatentCommand
	{
	public:
		explicit FDriveTunerWindowProbe(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			const double Now = FPlatformTime::Seconds();
			if (EndAt) { return Now >= EndAt; }
			if (Now > Deadline)
			{
				Test.AddError(FString::Printf(TEXT("Driving panel stage %d timed out, observed %d remote A/B transitions"),Stage,RemoteTransitions));
				return true;
			}
			if (Now < Next) { return false; }
			auto* Viewport = GEngine->GameViewport.Get();
			auto* World = Viewport ? Viewport->GetWorld() : nullptr;
			auto* PC = World ? Cast<AHALPlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* Car = PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			auto* Movement = Car ? Car->FindComponentByClass<UArcadeVehicleMovementComponent>() : nullptr;
			if (!PC || !PC->IsLocalController() || !Movement || !Car->GetVehicleDefinition()) { return false; }
			if (bPaired)
			{
				auto* Match = World->GetGameState<AHALMatchGameState>();
				if (!Match || World->GetNetMode()==NM_Standalone) { return false; }
				if (World->GetNetMode()==NM_ListenServer)
				{
					for (auto It=World->GetPlayerControllerIterator(); It; ++It)
					{
						auto* Other = It->Get();
						if (Other && !Other->IsLocalController() && Other->GetPawn())
						{
							if (Match->GetMatchPhase()==EHALMatchPhase::WaitingForPlayers) { PC->HALStartMatch(); }
							if (Match->GetMatchPhase()==EHALMatchPhase::Playing)
							{
								auto* OtherMovement=Other->GetPawn()->FindComponentByClass<UArcadeVehicleMovementComponent>();
								if (OtherMovement && ObserveRemote(*Movement,*OtherMovement)) { return true; }
							}
							break;
						}
					}
					return false;
				}
				if (Match->GetMatchPhase()!=EHALMatchPhase::Playing) { return false; }
			}
			const auto Status = Movement->GetMovementEffectStatus();
			if (!Status.bReady || !Viewport->GetWindow()) { return false; }
			const auto Window = Viewport->GetWindow().ToSharedRef();
			const auto Find = [&](const TCHAR* Tag){ return FindDriveControl(Window,FName(Tag)); };
			const auto Button = [&](const TCHAR* Tag){ return StaticCastSharedPtr<SButton>(Find(Tag)); };
			if (Stage == 0)
			{
				if (!Test.TestTrue(TEXT("Real game pawn uses a configured vehicle definition"),Car->IsConfigurationValid())) { return true; }
				if (!FPackageName::DoesPackageExist(Car->GetVehicleDefinition()->GetPackage()->GetName(),&VehicleFile))
				{ Test.AddError(TEXT("Missing current model package")); return true; }
				InitialHash = FMD5Hash::HashFile(*VehicleFile);
				BaseAcceleration = Car->GetVehicleDefinition()->Movement.Drive.ForwardAcceleration;
				if (bPaired) { PC->ConsoleCommand(TEXT("HALDriveTuner")); }
				else { Shortcut(EKeys::F6); }
			}
			else if (Stage == 1)
			{
				if (!Test.TestTrue(TEXT("Open tuner on the possessed vehicle"),PC->IsDriveTunerEditing())) { return true; }
				auto Panel = Find(TEXT("Drive.Panel"));
				if (!Panel || !Button(TEXT("Drive.Advanced"))) { return false; }
				const float Ratio = Panel->GetCachedGeometry().GetAbsoluteSize().X/Window->GetCachedGeometry().GetAbsoluteSize().X;
				Test.TestTrue(TEXT("Panel takes less than half the game window"),Ratio>.25f && Ratio<.45f);
				for (int32 I=0; I<6; ++I)
				{
					auto Spin=StaticCastSharedPtr<SSpinBox<float>>(Find(*FString::Printf(TEXT("Drive.Knob.%d"),I)));
					if (!Test.TestTrue(TEXT("Basic control opens at vehicle baseline"),Spin && Spin->GetValue()==100)) { return true; }
				}
				CapturePanel(TEXT("Basic"));
			}
			else if (Stage == 2) { Button(TEXT("Drive.Advanced"))->SimulateClick(); }
			else if (Stage == 3)
			{
				int32 GroupIndex=0;
				for (const TCHAR* Tag : {TEXT("HighSpeed"),TEXT("Settle"),TEXT("Coast"),TEXT("Pivot"),TEXT("GripCap")})
				{
					auto Group=StaticCastSharedPtr<SExpandableArea>(Find(*(FString(TEXT("Drive.Group."))+Tag)));
					if (!Test.TestTrue(Tag,Group && Group->IsExpanded()==(GroupIndex++<3))) { return true; }
				}
				CapturePanel(TEXT("Advanced"));
			}
			else if (Stage == 4) { Button(TEXT("Drive.Basic"))->SimulateClick(); }
			else if (Stage == 5)
			{
				auto Spin=StaticCastSharedPtr<SSpinBox<float>>(Find(TEXT("Drive.Knob.0")));
				for (int32 I=0; I<25; ++I) { Spin->OnKeyDown(Spin->GetCachedGeometry(),FKeyEvent(EKeys::Right,FModifierKeysState(),0,false,0,0)); }
				Test.TestEqual(TEXT("Real slider changes trial to 125%"),Spin->GetValue(),125.f);
			}
			else if (Stage==6 || Stage==9)
			{
				if (!FMath::IsNearlyEqual(Status.Value.DriveTuning.Get(EHALDriveField::ForwardAcceleration,-1),BaseAcceleration*1.25f)) { return false; }
				Test.AddInfo(TEXT("Owning physics is running the requested B value"));
				if (Stage==6)
				{
					Test.TestTrue(TEXT("Only explicit save is armed"),Button(TEXT("Drive.Save"))->IsEnabled());
					Shortcut(EKeys::F6);
				}
				else { Shortcut(EKeys::F5); }
			}
			else if (Stage==7)
			{
				if (!Test.TestFalse(TEXT("F6 returns directly to driving"),PC->IsDriveTunerEditing())) { return true; }
				Test.TestTrue(TEXT("Compact driving HUD visible"),Find(TEXT("Drive.Compact"))->GetVisibility().IsVisible());
				CapturePanel(TEXT("Driving"));
				Shortcut(EKeys::F5);
				DriveKey(EKeys::W,true);
			}
			else if (Stage==8)
			{
				if (!Status.Value.DriveTuning.Values.IsEmpty()) { return false; }
				Test.TestTrue(TEXT("Throttle input reaches the owned car after F6"),Car->GetVehicleInputIntent().Throttle>0);
				DriveKey(EKeys::W,false);
				Shortcut(EKeys::F5);
			}
			else if (Stage==10)
			{
				if (!Status.Value.DriveTuning.Values.IsEmpty()) { return false; }
				Shortcut(EKeys::F6);
			}
			else if (Stage==11)
			{
				if (!Test.TestTrue(TEXT("Second F6 reopens editing"),PC->IsDriveTunerEditing())) { return true; }
				auto Spin=StaticCastSharedPtr<SSpinBox<float>>(Find(TEXT("Drive.Knob.0")));
				Test.TestTrue(TEXT("A is original value and read-only"),Spin->GetValue()==100.f && !Spin->IsEnabled());
				Button(TEXT("Drive.B"))->SimulateClick();
			}
			else if (Stage==12)
			{
				// Bound Slate attributes update during the next prepass after a button action.
				auto Spin=StaticCastSharedPtr<SSpinBox<float>>(Find(TEXT("Drive.Knob.0")));
				Test.TestEqual(TEXT("B survives folding and A/B comparisons"),Spin->GetValue(),125.f);
				if (bPaired) { Button(TEXT("Drive.A"))->SimulateClick(); }
				Shortcut(EKeys::F6);
				Test.TestTrue(TEXT("Trial leaves production DA byte-identical"),InitialHash==FMD5Hash::HashFile(*VehicleFile));
			}
			else if (!bPaired && Stage==13)
			{
				auto* TestPC=Cast<AHALVehicleTestPlayerController>(PC);
				if (!TestPC) { return true; }
				auto* Truck=LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_04.BP_VehiclePawn_Car_04_C"));
				if (!Test.TestNotNull(TEXT("Load truck for model change"),Truck)) { return true; }
				TestPC->ApplyTestVehicle(Truck);
			}
			else if (!bPaired && Stage==14)
			{
				if (!Test.TestEqual(TEXT("Newly possessed model"),Car->GetVehicleDefinition()->GetName(),FString(TEXT("DA_Vehicle_Car_04")))) { return true; }
				Test.TestTrue(TEXT("Previous vehicle trial did not transfer"),Status.Value.DriveTuning.Values.IsEmpty());
				Test.TestFalse(TEXT("Old compact HUD removed on change of pawn"),Find(TEXT("Drive.Compact")).IsValid());
				Shortcut(EKeys::F6);
			}
			else if (!bPaired && Stage==15)
			{
				auto Spin=StaticCastSharedPtr<SSpinBox<float>>(Find(TEXT("Drive.Knob.0")));
				if (!Test.TestTrue(TEXT("New vehicle starts at its own 100%"),Spin && Spin->GetValue()==100.f)) { return true; }
				Test.TestFalse(TEXT("New model has no pending write"),Button(TEXT("Drive.Save"))->IsEnabled());
				Shortcut(EKeys::F6);
			}
			else { return true; }
			++Stage;
			Next=Now+(Stage>=6 && Stage<=11 ? 1.25 : .4);
			return false;
		}
	private:
		bool ObserveRemote(UArcadeVehicleMovementComponent& Host,UArcadeVehicleMovementComponent& Client)
		{
			const auto Local=Host.GetMovementEffectStatus(), Remote=Client.GetMovementEffectStatus();
			if (!Local.bReady || !Remote.bReady) { return false; }
			if (!bLagEnabled)
			{
				FPacketSimulationSettings Settings;
				Settings.PktLag=80;
				Host.GetWorld()->GetNetDriver()->SetPacketSimulationSettings(Settings);
				bLagEnabled=true;
			}
			if (!Local.Value.DriveTuning.Values.IsEmpty()) { Test.AddError(TEXT("Remote trial leaked onto host")); return true; }
			const bool bExpectsTrial=(RemoteTransitions%2==0);
			const float Base=Client.GetAuthoredDriving().Get(EHALDriveField::ForwardAcceleration,-1);
			if ((bExpectsTrial && FMath::IsNearlyEqual(Remote.Value.DriveTuning.Get(EHALDriveField::ForwardAcceleration,-1),Base*1.25f))
				|| (!bExpectsTrial && Remote.Value.DriveTuning.Values.IsEmpty()))
			{
				++RemoteTransitions;
				Test.AddInfo(FString::Printf(TEXT("Authority observed remote %s transition %d and its own car kept authored settings"),bExpectsTrial?TEXT("B"):TEXT("A"),RemoteTransitions));
			}
			// Keep the listen server alive while the client checks its final widgets.
			if (RemoteTransitions==4) { if (!EndAt) { EndAt=FPlatformTime::Seconds()+5; } }
			return EndAt && FPlatformTime::Seconds()>=EndAt;
		}
		FAutomationTestBase& Test;
		const bool bPaired=FParse::Param(FCommandLine::Get(),TEXT("DriveTunerNetTest"));
		const double Deadline=FPlatformTime::Seconds()+100;
		double Next=0, EndAt=0;
		int32 Stage=0, RemoteTransitions=0;
		bool bLagEnabled=false;
		float BaseAcceleration=0;
		FString VehicleFile;
		FMD5Hash InitialHash;
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALDriveTuningWindow,"HAL.Game.DrivingTuner.Window",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALDriveTuningWindow::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FDriveTunerWindowProbe>(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALDriveTuningWriteButton,"HAL.Game.DrivingTuner.WriteButton",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALDriveTuningWriteButton::RunTest(const FString&)
{
	auto* Viewport=GEngine->GameViewport.Get();
	auto* PC=Viewport && Viewport->GetWorld() ? Cast<AHALVehicleTestPlayerController>(Viewport->GetWorld()->GetFirstPlayerController()) : nullptr;
	auto* Initial=PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
	if (!TestNotNull(TEXT("Run on the single-vehicle test map"),Initial)) { return false; }
	TSubclassOf<ATestVehiclePawn> InitialClass=Initial->GetClass();
	auto* Truck=LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_04.BP_VehiclePawn_Car_04_C"));
	if (!TestNotNull(TEXT("Car04 Blueprint"),Truck)) { return false; }
	PC->ApplyTestVehicle(Truck);
	auto* Car=Cast<ATestVehiclePawn>(PC->GetPawn());
	if (!Car || !Car->GetVehicleDefinition() || !Viewport->GetWindow()) { AddError(TEXT("Missing test vehicle or viewport")); return false; }
	const auto* Authored=Car->GetVehicleDefinition();
	FString Source;
	if (!TestTrue(TEXT("Locate physical production file"),FPackageName::DoesPackageExist(Authored->GetPackage()->GetName(),&Source))) { return false; }
	const FString Name=Authored->GetName();
	const FString Root=TEXT("/DriveButton")+FGuid::NewGuid().ToString(EGuidFormats::Digits)+TEXT("/");
	const FString Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("DrivingTuner/ButtonTests")/Root.Mid(1));
	const FString File=Dir/(Name+TEXT(".uasset"));
	auto& Files=IFileManager::Get();
	Files.MakeDirectory(*Dir,true);
	if (!TestEqual(TEXT("Copy current model to Saved"),Files.Copy(*File,*Source),uint32(COPY_OK))) { return false; }
	FPackageName::RegisterMountPoint(Root,Dir);
	ON_SCOPE_EXIT {
		if (PC->IsDriveTunerEditing()) { PC->HALDriveTuner(); }
		PC->ApplyTestVehicle(InitialClass);
		if (auto* Package=FindPackage(nullptr,*(Root+Name))) { ResetLoaders(Package); }
		FPackageName::UnRegisterMountPoint(Root,Dir);
		Files.Delete(*File); Files.DeleteDirectory(*Dir);
	};
	auto* Fixture=LoadObject<UVehicleDefinition>(nullptr,*(Root+Name+TEXT(".")+Name));
	auto* Slot=FindFProperty<FObjectPropertyBase>(ATestVehiclePawn::StaticClass(),TEXT("Definition"));
	if (!Fixture || !Slot || Fixture==Authored || Fixture->GetPackage()->GetName()!=Root+Name)
	{ AddError(TEXT("Could not isolate DA for the write button")); return false; }
	// Only this disposable pawn is pointed at the file in Saved. Its movement baseline is identical.
	Slot->SetObjectPropertyValue_InContainer(Car,Fixture);
	if (Car->GetVehicleDefinition()!=Fixture) { AddError(TEXT("Fixture was not selected")); return false; }
	const auto Before=FMD5Hash::HashFile(*Source);
	PC->HALDriveTuner();
	auto Window=Viewport->GetWindow().ToSharedRef();
	auto Spin=StaticCastSharedPtr<SSpinBox<float>>(FindDriveControl(Window,TEXT("Drive.Knob.0")));
	auto Save=StaticCastSharedPtr<SButton>(FindDriveControl(Window,TEXT("Drive.Save")));
	if (!PC->IsDriveTunerEditing() || !Spin || !Save) { AddError(TEXT("Missing in-game write controls")); return false; }
	const FKeyEvent Right(EKeys::Right,FModifierKeysState(),0,false,0,0);
	Spin->OnKeyDown(Spin->GetCachedGeometry(),Right);
	Window->SlatePrepass();
	if (!TestTrue(TEXT("Actual write control enabled"),Save->IsEnabled())) { return false; }
	Save->SimulateClick();
	TestTrue(TEXT("Actual click reports saved model"),PC->GetDrivingTunerMessage().StartsWith(TEXT("已写回")));
	TestEqual(TEXT("One percent edit committed to the current car"),Fixture->Movement.Drive.ForwardAcceleration,
		Authored->Movement.Drive.ForwardAcceleration*1.01f);
	TestTrue(TEXT("Only the private fixture changed on disk"),FMD5Hash::HashFile(*File)!=Before && FMD5Hash::HashFile(*Source)==Before);
	return true;
}
#endif
