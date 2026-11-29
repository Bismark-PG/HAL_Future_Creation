#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../DrivingTuning/HALDriveTuningSession.h"
#include "../VehicleDefinition.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALDriveTuningControls, "HAL.FutureCreation.DrivingTuner.ControlsAndWriteback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALDriveTuningControls::RunTest(const FString&)
{
	using K = EHALDriveKnob;
	const FString Name = TEXT("DA_Vehicle_Car_04");
	FString Source;
	if (!TestTrue(TEXT("Shipped truck definition"), FPackageName::DoesPackageExist(TEXT("/Game/Data/MVP_B/") + Name, &Source))) { return false; }
	const FString Root = TEXT("/DriveTest") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/");
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DrivingTuner/Tests") / Root.Mid(1));
	const FString File = Dir / (Name + TEXT(".uasset")), Reload = Dir / TEXT("Reload") / (Name + TEXT(".uasset"));
	auto& Files = IFileManager::Get();
	Files.MakeDirectory(*(Dir / TEXT("Reload")), true);
	if (!TestEqual(TEXT("Copy real vehicle into isolated mount"), Files.Copy(*File,*Source), uint32(COPY_OK))) { return false; }
	FPackageName::RegisterMountPoint(Root,Dir);
	ON_SCOPE_EXIT {
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FDelayedFunctionLatentCommand>([Root,Dir,Name,File,Reload] {
			for (const FString& PackageName : {Root + Name,Root + TEXT("Reload/") + Name})
			{
				if (auto* Package = FindPackage(nullptr,*PackageName)) { ResetLoaders(Package); }
			}
			FPackageName::UnRegisterMountPoint(Root,Dir);
			auto& Manager = IFileManager::Get();
			Manager.Delete(*File); Manager.Delete(*Reload);
			Manager.DeleteDirectory(*(Dir / TEXT("Reload"))); Manager.DeleteDirectory(*Dir);
		},.5f));
	};
	auto* Car = LoadObject<UVehicleDefinition>(nullptr,*(Root + Name + TEXT(".") + Name));
	if (!TestNotNull(TEXT("Open isolated truck"),Car)) { return false; }
	const auto Before = Car->Movement;
	const auto Disk = FMD5Hash::HashFile(*File);
	FHALDriveTuningSession Session(*Car), Stale(*Car);
	for (int32 I = 0; I < int32(K::Count); ++I)
	{
		const auto Knob = K(I);
		const auto& Spec = Session.Spec(Knob);
		TestEqual(Spec.Label,Session.Read(Knob),Session.IsBasic(Knob) ? 100.f : Session.Active().Get(Spec.Field,-1.f)*Spec.DisplayScale);
	}
	Session.Edit(K::Acceleration,125);
	Session.Edit(K::Drift,125);
	TestEqual(TEXT("Stronger drift reduces handbrake grip"),Session.Active().Get(EHALDriveField::HandbrakeGripRate,-1),Before.Grip.HandbrakeGripRate/1.25f);
	Session.Edit(K::DriftDamping,2);
	Session.Edit(K::Drift,100);
	TestEqual(TEXT("Advanced damping remains relative to authored drift"),Session.Read(K::DriftDamping),2.5f);
	Session.Edit(K::Drift,125);
	TestEqual(TEXT("Repeated adjustment has no cumulative drift"),Session.Read(K::DriftDamping),2.f);
	Session.Edit(K::Coast,.85f);
	Session.SelectTrial(false);
	TestEqual(TEXT("A uses actual source"),Session.Active().Get(EHALDriveField::ForwardAcceleration,-1),Before.Drive.ForwardAcceleration);
	TestFalse(TEXT("A is read only"),Session.Edit(K::Acceleration,150));
	Session.SelectTrial(true);
	TestEqual(TEXT("B retains edits"),Session.Read(K::Acceleration),125.f);
	TestTrue(TEXT("Editing and comparison leave package untouched"),!Car->GetPackage()->IsDirty() && FMD5Hash::HashFile(*File)==Disk);
	FString Message;
	Stale.Edit(K::Brake,120);
	Car->GetPackage()->SetDirtyFlag(true);
	TestFalse(TEXT("Protect unsaved source work"),Session.Save(Message));
	Car->GetPackage()->SetDirtyFlag(false);
	if (!TestTrue(TEXT("Explicit write succeeds"),Session.Save(Message))) { AddError(Message); return false; }
	TestFalse(TEXT("Successful save rebases the trial"),Session.HasEdits());
	TestFalse(TEXT("Second session cannot overwrite first writer"),Stale.Save(Message));
	TestTrue(TEXT("Rejected write keeps trial"),Stale.HasEdits());
	if (!TestEqual(TEXT("Copy for independent reopen"),Files.Copy(*Reload,*File),uint32(COPY_OK))) { return false; }
	const auto* SavedCar = LoadObject<UVehicleDefinition>(nullptr,*(Root + TEXT("Reload/") + Name + TEXT(".") + Name));
	if (!TestNotNull(TEXT("Load saved bytes independently"),SavedCar)) { return false; }
	TestEqual(TEXT("Saved acceleration"),SavedCar->Movement.Drive.ForwardAcceleration,Before.Drive.ForwardAcceleration*1.25f);
	TestEqual(TEXT("Saved coast"),SavedCar->Movement.Drive.CoastingDragRate,.85f);
	TestEqual(TEXT("Unexposed reverse tuning retained"),SavedCar->Movement.Drive.ReverseAcceleration,Before.Drive.ReverseAcceleration);
	TestTrue(TEXT("Original project vehicle asset untouched"),FMD5Hash::HashFile(*Source)==Disk);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALDriveTuningWire, "HAL.FutureCreation.DrivingTuner.SnapshotPayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALDriveTuningWire::RunTest(const FString&)
{
	FHALDriveTuningValues Empty;
	auto Trial = FHALDriveTuningValues::From(FArcadeVehicleConfig{});
	bool bOK = false;
	FBitWriter BaseBits(1,false);
	TestTrue(TEXT("Ordinary frames have one presence bit"),Empty.NetSerialize(BaseBits,nullptr,bOK) && bOK && BaseBits.GetNumBits()==1);
	FBitWriter TrialBits(1 + Trial.Count*32,false);
	TestTrue(TEXT("Active sample serializes"),Trial.NetSerialize(TrialBits,nullptr,bOK) && bOK);
	FBitReader Reader(TrialBits.GetData(),TrialBits.GetNumBits());
	FHALDriveTuningValues Loaded;
	TestTrue(TEXT("All tuning fields survive network serialization"),Loaded.NetSerialize(Reader,nullptr,bOK) && bOK && Loaded==Trial);
	FBitReader BaseReader(BaseBits.GetData(),BaseBits.GetNumBits());
	TestTrue(TEXT("A clears reused B storage"),Loaded.NetSerialize(BaseReader,nullptr,bOK) && bOK && Loaded.Values.IsEmpty());
	Trial.Values.Pop();
	TestFalse(TEXT("Incomplete samples are invalid"),Trial.IsValid());
	return true;
}
#endif
