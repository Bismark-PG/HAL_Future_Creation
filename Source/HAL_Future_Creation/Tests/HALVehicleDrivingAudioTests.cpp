#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"
#include "../HALVehicleDrivingAudio.h"
#include "../HALVehiclePresentationConfig.h"
#include "../VehicleDefinition.h"
#include "HALVehicleAbilityTestSupport.h"
#include "HALVehiclePresentationTestSupport.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALDriveAudioStateTest, "HAL.FutureCreation.DriveAudio.Transitions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALDriveAudioStateTest::RunTest(const FString& Parameters)
{
	FHALDriveAudioState State;
	auto Sample = [&State](float Speed, bool bGas = true, bool bBrake = false, bool bSupported = true,
		float Down = 0.f, float Reverse = 0.f, float Slip = 0.f, bool bHandbrake = false)
	{
		return State.Advance(1.f / 60.f, Speed, Reverse, Slip, Down, bSupported, bGas, bBrake, bHandbrake);
	};
	Sample(0.f, false, false, false, 480.f);
	const auto Idle = Sample(0.f, false);
	TestEqual(TEXT("Spawn settling leaves ignition clear"), Idle.Landing, 0.f);
	TestTrue(TEXT("Only idle at rest"), Idle.Idle > 0 && !Idle.Mid && !Idle.High && !Idle.Roll && !Idle.Skid);
	TestTrue(TEXT("Tire chirp on launch"), Sample(.06f).Skid > 0);
	for (int32 I = 0; I < 35; ++I) { Sample(.15f); }
	TestTrue(TEXT("Middle band at partial speed"), Sample(.15f).Mid > 0);
	TestTrue(TEXT("First upshift"), Sample(.53f).bShift);
	Sample(.51f);
	TestFalse(TEXT("No chatter at first threshold"), Sample(.54f).bShift);
	TestTrue(TEXT("Second upshift"), Sample(.82f).bShift);
	Sample(.78f);
	TestFalse(TEXT("No chatter at second threshold"), Sample(.82f).bShift);
	for (int32 I = 0; I < 35; ++I) { Sample(1.f); }
	const auto Full = Sample(1.f);
	TestTrue(TEXT("High RPM and rolling tires"), Full.High > .9f && !Full.Mid && !Full.Idle && Full.Roll == 1.f);
	TestTrue(TEXT("Release at speed"), Sample(.90f, false).bLift);
	TestFalse(TEXT("Release once"), Sample(.88f, false).bLift);
	const auto Brake = Sample(.48f, false, true);
	TestTrue(TEXT("Fast deceleration drops a gear and squeals"), State.Gear == 1 && Brake.Skid > 0);
	TestTrue(TEXT("Brakes unload"), Sample(.02f, false, true).bBrakeRelease);
	TestFalse(TEXT("No repeated unloading"), Sample(0.f, false).bBrakeRelease);
	const auto Back = Sample(.28f, true, false, true, 0.f, .75f);
	TestTrue(TEXT("Reverse whine, no upshift"), Back.Reverse == .75f && !Back.bShift && State.Gear == 0);
	for (int32 I = 0; I < 30; ++I) { Sample(.3f, true, false, true, 0.f, .95f); }
	TestFalse(TEXT("Stopping in reverse does not trigger a forward lift"), Sample(0.f, false).bLift);
	TestTrue(TEXT("Side slip"), Sample(.4f, false, false, true, 0.f, 0.f, 500.f).Skid > 0);
	TestTrue(TEXT("Handbrake"), Sample(.4f, false, false, true, 0.f, 0.f, 0.f, true).Skid > 0);
	const auto Air = Sample(.6f, true, false, false, 680.f, 0.f, 500.f, true);
	TestTrue(TEXT("No rubber or shift in air"), !Air.Roll && !Air.Skid && !Air.Landing && !Air.bShift);
	Sample(.5f, true, false, false, 80.f);
	TestTrue(TEXT("Touchdown uses peak descent"), FMath::IsNearlyEqual(Sample(.5f).Landing, .8f));
	TestEqual(TEXT("One touchdown per flight"), Sample(.5f).Landing, 0.f);
	Sample(.4f, false, false, false, 95.f);
	TestEqual(TEXT("No touchdown from suspension chatter"), Sample(.4f).Landing, 0.f);
	State = {};
	TestFalse(TEXT("Joining at speed does not invent a shift"), Sample(.94f).bShift);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALDriveAudioProfilesTest, "HAL.FutureCreation.DriveAudio.VehicleProfiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALDriveAudioProfilesTest::RunTest(const FString& Parameters)
{
	using Sound = EHALMatchSound;
	const Sound Loops[] = { Sound::EngineIdleLoop, Sound::EngineLoop, Sound::EngineHighLoop, Sound::TireRollLoop,
		Sound::SkidLoop, Sound::ReverseLoop };
	const Sound Shots[] = { Sound::Ignition, Sound::GearShift, Sound::ThrottleLift, Sound::BrakeRelease,
		Sound::BodyImpact, Sound::Landing };
	UHALSoundProfile* Groups[2] = {};
	for (int32 Car = 1; Car <= 12; ++Car)
	{
		const FString Path = FString::Printf(TEXT("/Game/Data/MVP_B/DA_Vehicle_Car_%02d.DA_Vehicle_Car_%02d"), Car, Car);
		const auto* Vehicle = LoadObject<UVehicleDefinition>(nullptr, *Path);
		auto* Config = Vehicle ? Vehicle->Presentation.Get() : nullptr;
		if (!TestNotNull(*Path, Config)) { continue; }
		auto* Profile = Config->DrivingAudio.Get();
		if (!TestNotNull(*Path, Profile)) { continue; }
		const bool bLight = Car == 1 || Car == 5 || Car == 6 || Car == 7 || Car == 11 || Car == 12;
		auto*& Group = Groups[bLight ? 0 : 1];
		if (!Group) { Group = Profile; }
		TestTrue(*Path, Group == Profile);
		TestEqual(*Path, Profile->GetName(), FString(bLight ? TEXT("DA_Driving_Light") : TEXT("DA_Driving_Heavy")));
		auto Check = [this, Profile, &Path](Sound Event, bool bLoop)
		{
			const auto* Slot = Profile->Audio.Find(Event);
			const auto* Wave = Slot ? Cast<USoundWave>(Slot->Sound.Get()) : nullptr;
			const FString Label = Path + TEXT(" ") + UEnum::GetValueAsString(Event);
			if (TestNotNull(*Label, Wave)) { TestEqual(*Label, bool(Wave->bLooping), bLoop); }
		};
		for (auto Event : Loops) { Check(Event, true); }
		for (auto Event : Shots) { Check(Event, false); }
	}
	TestTrue(TEXT("Distinct size groups"), Groups[0] && Groups[1] && Groups[0] != Groups[1]);
	auto* Individual = NewObject<UHALVehiclePresentationConfig>();
	Individual->DrivingAudio = Groups[0];
	Individual->Audio.Add(Sound::BodyImpact, FHALMatchSoundSlot{});
	TestTrue(TEXT("Individual mute wins"), Individual->DrivingProfile(Sound::BodyImpact) == Individual);
	TestTrue(TEXT("Unmodified event inherits group"), Individual->DrivingProfile(Sound::Landing) == Groups[0]);
	return true;
}

#if WITH_EDITOR
namespace
{
	// Standalone -game only. Sample the real Pawn, wheel traces, input and local mixer on both size fixtures.
	class FHALDrivingAudioRun final : public IAutomationLatentCommand
	{
	public:
		explicit FHALDrivingAudioRun(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			if (FPlatformTime::Seconds() > Deadline) { Test.AddError(TEXT("No grounded standalone driving fixture")); return true; }
			for (const auto& Context : GEngine->GetWorldContexts())
			{
				UWorld* W = Context.World();
				if (!W || Context.WorldType != EWorldType::Game || W->GetNetMode() != NM_Standalone || !W->GetFirstPlayerController()) { continue; }
				auto* Car = Cast<ATestVehiclePawn>(W->GetFirstPlayerController()->GetPawn());
				if (!Car || !Car->GetVehicleDefinition() || W->GetTimeSeconds() < NextStep) { continue; }
				if (!Step && !Car->FindComponentByClass<UArcadeVehicleMovementComponent>()->GetStabilityObservation().bDrivingAllowed) { continue; }
				auto* Body = FHALPresentationTestAccess::Body(Car);
				using Event = EHALMatchSound;
				auto Drive = [&](float Speed, float Gas, float Brake)
				{
					FVehicleInputCmd Command;
					Command.Throttle = Gas;
					Command.Brake = Brake;
					Car->ApplyVehicleInputCommand(Command);
					Body->SetPhysicsLinearVelocity(Car->GetActorForwardVector() * (Speed * Car->GetVehicleDefinition()->Movement.Drive.MaxForwardSpeed));
				};
				auto Check = [&](Event Id)
				{
					Test.TestTrue(*FString::Printf(TEXT("Step %d %s, gas %.2f brake %.2f speed %.0f"), Step,
						*UEnum::GetValueAsString(Id), Car->GetCurrentInputCommand().Throttle, Car->GetCurrentInputCommand().Brake,
						Body->GetPhysicsLinearVelocity().Size2D()), FHALVehicleAbilityTestAccess::TakeShot(Car, Id));
				};
				NextStep = W->GetTimeSeconds() + .30;
				switch (Step++)
				{
				case 0: Drive(.15f, 1, 0); break;
				case 1: Drive(.57f, 1, 0); break;
				case 2: Check(Event::GearShift); Drive(.88f, 1, 0); break;
				case 3: Check(Event::GearShift); Drive(.75f, 0, 0); break;
				case 4: Check(Event::ThrottleLift); Drive(.55f, 0, 1); break;
				case 5: Drive(.02f, 0, 1); break;
				case 6: Check(Event::BrakeRelease); Drive(-.22f, 0, 1); break;
				case 7: Drive(0, 0, 0); Body->SetPhysicsLinearVelocity(FVector(0,0,650)); NextStep += 1.45; break;
				case 8:
				{
					Check(Event::Landing);
					auto* Barrier = W->SpawnActor<AActor>();
					Wall = Barrier;
					auto* Box = NewObject<UBoxComponent>(Barrier);
					Barrier->SetRootComponent(Box);
					Box->SetBoxExtent(FVector(35, 850, 250));
					Box->SetCollisionProfileName(TEXT("BlockAll"));
					Barrier->SetActorLocationAndRotation(Car->GetActorLocation() + Car->GetActorForwardVector() * 725.,
						FRotator(0, Car->GetActorRotation().Yaw + 30., 0));
					Box->RegisterComponent();
					Drive(.85f, 0, 0);
					NextStep += .55;
					break;
				}
				case 9:
					if (Wall.IsValid()) { Wall->Destroy(); }
					Check(Event::BodyImpact);
					return true;
				}
				break;
			}
			return false;
		}
	private:
		FAutomationTestBase& Test;
		TWeakObjectPtr<AActor> Wall;
		double Deadline = FPlatformTime::Seconds() + 35, NextStep = 0;
		int32 Step = 0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALDriveAudioGameTest, "HAL.RenderSmoke.MatchAudio.Driving",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALDriveAudioGameTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("HALDrivingAudioFixture")))
	{
		AddWarning(TEXT("Use -HALDrivingAudioFixture in a standalone driving map."));
		return true;
	}
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALDrivingAudioRun>(*this));
	return true;
}
#endif
#endif
