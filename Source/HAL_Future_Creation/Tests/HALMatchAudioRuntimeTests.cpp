#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Audio.h"
#include "Misc/FileHelper.h"
#include "Components/AudioComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Sound/SoundBase.h"
#include "UDynamicMesh.h"
#include "UnrealClient.h"
#include "../HALMatchAudio.h"
#include "../HALMatchGameState.h"
#include "../HALMatchFeverDefinition.h"
#include "../HALRoomComponent.h"
#include "../HALRoomConfig.h"
#include "../HALRoundTravelTypes.h"
#include "../HALStageSparkFountain.h"
#include "../HALSlipperyTrailAbility.h"
#include "../HALSmokeScreen.h"
#include "../HALSmokeScreenAbility.h"
#include "../TestVehiclePawn.h"

namespace
{
	class FMatchSoundCheck final : public IAutomationLatentCommand
	{
	public:
		explicit FMatchSoundCheck(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			if (FPlatformTime::Seconds()>Deadline) { Test.AddError(TEXT("Timed out waiting for the match sound fixture.")); return true; }
			UWorld* World=nullptr;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType==EWorldType::Game && Context.World() && Context.World()->GetMapName().EndsWith(TEXT("MVPB_Match")))
				{ World=Context.World(); break; }
			}
			auto* Game=World ? World->GetGameState<AHALMatchGameState>() : nullptr;
			auto* PC=World ? World->GetFirstPlayerController() : nullptr;
			auto* Car=PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			if (!Game || !Car) { return false; }

			const double Now=World->GetTimeSeconds();
			if (Step==0)
			{
				if (!Test.TestNotNull(TEXT("Live audio device"), World->GetAudioDeviceRaw())) { return true; }
				for (TActorIterator<AHALStageSparkFountain> It(World); It; ++It) { Points.Add(*It); }
				if (!Test.TestEqual(TEXT("Formal map has eight fixed stage points"),Points.Num(),8)) { return true; }
				int32 InfieldCount = 0;
				for (const auto& Point : Points)
				{
					if (!Point->bInfield) { continue; }
					++InfieldCount;
					if (InfieldPair == INDEX_NONE) { InfieldPair = Point->Pair; }
					Test.TestEqual(TEXT("All infield nozzles share one Fever beat"), Point->Pair, InfieldPair);
					const auto* Nozzle = Point->FindComponentByClass<UStaticMeshComponent>();
					Test.TestTrue(TEXT("Infield has a visible, non-blocking nozzle"),
						Nozzle && Nozzle->GetStaticMesh() && Nozzle->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
				}
				Test.TestEqual(TEXT("Formal map has four infield nozzles"), InfieldCount, 4);
				Test.TestTrue(TEXT("The shared infield Fever beat is valid"), InfieldPair == 0 || InfieldPair == 1);
				FHALRoundTravel Seed;
				Seed.Config=LoadObject<UHALRoomConfig>(nullptr,TEXT("/Game/Data/Gameflow/DA_Room_Development.DA_Room_Development"));
				Seed.RoundId=1;
				Seed.FlowId=FGuid::NewGuid();
				for (int32 Seat=0; Seat<2; ++Seat)
				{
					auto& Identity=Seed.Players.AddDefaulted_GetRef().Identity;
					Identity.Seat=Seat;
					Identity.PlayerKey=FGuid::NewGuid();
				}
				Seed.HostKey=Seed.Players[0].Identity.PlayerKey;
				if (!Test.TestTrue(TEXT("Valid two-seat round configuration"),Seed.IsValid())) { return true; }
				Game->GetRoom()->RestoreTravel(Seed);
				Game->GetRoom()->AdvanceRound(1,EHALRoomPhase::Countdown);
				Game->GetRoom()->AdvanceRound(1,EHALRoomPhase::Playing);
				Original=Car->GetActorTransform();
				IFileManager::Get().MakeDirectory(*Directory,true);
				RecordingSince=FDateTime::UtcNow();
				UAudioMixerBlueprintLibrary::StartRecordingOutput(World,12.f);
				Game->SetMatchPhase(EHALMatchPhase::Playing);
				Started=Now;
				++Step;
			}
			else if (Step==1 && Now-Started>=.58)
			{
				Test.TestEqual(TEXT("Opening volley has four visible jets"),ActiveJets(),4);
				Test.TestEqual(TEXT("Opening uses grandstand jets only"),ActiveJets(true),0);
				FScreenshotRequest::RequestScreenshot(Directory/TEXT("Opening.png"),false,false);
				++Step;
			}
			else if (Step==2 && Now-Started>=2.5)
			{
				Test.TestEqual(TEXT("Opening jets have finished"),ActiveJets(),0);
				auto* Seat=AHALStageSparkFountain::NearestInfield(World, Original.GetLocation());
				if (!Test.TestNotNull(TEXT("Knockout fixture"), Seat)) { return true; }
				auto Pos=Seat->GetActorLocation()+FVector(350.,480.,0.);
				Pos.Z=Original.GetLocation().Z;
				Car->SetActorLocation(Pos,false,nullptr,ETeleportType::TeleportPhysics);
				PC->SetViewTarget(Car);
				++Step;
			}
			else if (Step==3 && Now-Started>=4.2)
			{
				FHALRoundMatchData Match;
				Match.RoundId=1;
				Match.bActive=true;
				Match.EndServerTime=Now+80.;
				Match.FeverDefinition=LoadObject<UHALMatchFeverDefinition>(nullptr,TEXT("/Game/Data/Gameflow/DA_MatchFever.DA_MatchFever"));
				Match.FeverStartedAt=Game->GetServerWorldTimeSeconds();
				if (!Test.TestTrue(TEXT("Formal room accepted Fever"),Game->GetRoom()->SetMatchData(Match))) { return true; }
				FeverAt=Now;
				++Step;
			}
			else if (Step==4 && Now-FeverAt>=.30)
			{
				const int32 ExpectedInfield = InfieldPair == 0 ? 4 : 0;
				Test.TestEqual(TEXT("The early Fever beat plays exactly the selected infield group"), ActiveJets(true), ExpectedInfield);
				Test.TestEqual(TEXT("The first grandstand pair opens Fever"), ActiveJets(), ExpectedInfield + 2);
				++Step;
			}
			else if (Step==5 && Now-FeverAt>=.76)
			{
				Test.TestEqual(TEXT("Both grandstand pairs and all infield nozzles are visible"),ActiveJets(),8);
				FScreenshotRequest::RequestScreenshot(Directory/TEXT("Fever.png"),false,false);
				Game->GetRoom()->SetMatchData(Game->GetRoom()->GetData().Match);
				++Step;
			}
			else if (Step==6 && Now-FeverAt>=3.)
			{
				Test.TestEqual(TEXT("Repeated room notification did not replay the show"),ActiveJets(),0);
				Game->SetMatchPhase(EHALMatchPhase::Finished);
				++Step;
			}
			else if (Step==7 && Now-FeverAt>=3.45)
			{
				TInlineComponentArray<UAudioComponent*> Voices(Game);
				for (const auto* Voice : Voices)
				{
					Test.TestFalse(TEXT("Crowd loop ended with the match"),
						Voice->IsPlaying() && Voice->Sound && Voice->Sound->GetName()==TEXT("SW_CrowdLoop"));
				}
				const double ServerTime = Game->GetServerWorldTimeSeconds();
				Game->MulticastEliminationFireworks(ServerTime - 5.);
				for (const auto& Point : Points) { Test.TestFalse(TEXT("Stale knockout cue is ignored"), Point->IsActorTickEnabled()); }
				Game->MulticastEliminationFireworks(ServerTime);
				Game->MulticastEliminationFireworks(ServerTime);
				PreviewAt = Now;
				++Step;
			}
			else if (Step==8 && Now-PreviewAt>=.52)
			{
				Test.TestEqual(TEXT("A knockout fires all four infield nozzles"),ActiveJets(true),4);
				Test.TestEqual(TEXT("Grandstands stay idle on a knockout"),ActiveJets(),4);
				FScreenshotRequest::RequestScreenshot(Directory/TEXT("Knockout.png"),false,false);
				++Step;
			}
			else if (Step==9 && Now-PreviewAt>=1.65)
			{
				UAudioMixerBlueprintLibrary::StopRecordingOutput(World,EAudioRecordingExportType::WavFile,TEXT("StageMix"),Directory);
				++Step;
			}
			else if (Step==10 && Now-PreviewAt>=2.1)
			{
				const FString File=Directory/TEXT("StageMix.wav");
				if (IFileManager::Get().GetTimeStamp(*File)<RecordingSince) { return false; }
				TArray<uint8> Bytes;
				FWaveModInfo Wave;
				if (!FFileHelper::LoadFileToArray(Bytes,*File) || !Wave.ReadWaveInfo(Bytes.GetData(),Bytes.Num()) || !Wave.SampleDataSize) { return false; }
				if (!Test.TestTrue(TEXT("Recorded stereo PCM at 48 kHz"),*Wave.pChannels==2 && *Wave.pSamplesPerSec==48000 && *Wave.pBitsPerSample==16)) { return true; }
				const int16* Samples=reinterpret_cast<const int16*>(Wave.SampleDataStart);
				const int32 Count=Wave.SampleDataSize/sizeof(int16);
				double Energy=0.;
				int32 Clipped=0;
				for (int32 I=0; I<Count; ++I)
				{
					Energy+=FMath::Square(double(Samples[I])/32768.);
					if (FMath::Abs(int32(Samples[I]))>=32767) { ++Clipped; }
				}
				Test.TestTrue(TEXT("Master mix contains audible signal; use au.DisableAppVolume 1 for a background window"),FMath::Sqrt(Energy/Count)>.001);
				Test.TestEqual(TEXT("Master mix has headroom"),Clipped,0);
				PC->ConsoleCommand(TEXT("hal.Fireworks"),false);
				PC->ConsoleCommand(TEXT("hal.Fireworks here"),false);
				PreviewAt = Now;
				++Step;
			}
			else if (Step==11 && Now-PreviewAt>=.64)
			{
				int32 Live = 0;
				for (TActorIterator<AHALStageSparkFountain> It(World); It; ++It) { ++Live; }
				Test.TestEqual(TEXT("Repeated camera preview reuses one temporary fountain"),Live,9);
				Test.TestEqual(TEXT("Camera preview leaves fixed points idle"),ActiveJets(),0);
				FScreenshotRequest::RequestScreenshot(Directory/TEXT("Preview.png"),false,false);
				++Step;
			}
			else if (Step==12 && Now-PreviewAt>=2.5)
			{
				int32 Live = 0;
				for (TActorIterator<AHALStageSparkFountain> It(World); It; ++It) { ++Live; }
				Test.TestEqual(TEXT("Camera preview has cleaned up"),Live,8);
				PC->ConsoleCommand(TEXT("hal.Fireworks ko"),false);
				PreviewAt = Now;
				++Step;
			}
			else if (Step==13 && Now-PreviewAt>=.45)
			{
				Test.TestEqual(TEXT("Console knockout previews all four fixed infield nozzles"), ActiveJets(true), 4);
				Test.TestEqual(TEXT("Console knockout uses infield nozzles only"), ActiveJets(), 4);
				PC->ConsoleCommand(TEXT("hal.Fireworks fever"),false);
				PreviewAt = Now;
				++Step;
			}
			else if (Step==14 && Now-PreviewAt>=.76)
			{
				Test.TestEqual(TEXT("Console Fever previews all eight installed points"), ActiveJets(), 8);
				Test.TestTrue(TEXT("Preview preserves actual match phase"), Game->GetMatchPhase()==EHALMatchPhase::Finished);
				Car->SetActorTransform(Original,false,nullptr,ETeleportType::TeleportPhysics);
				CheckCastCleanup(*Car);
				return true;
			}
			return false;
		}
	private:
		void CheckCastCleanup(ATestVehiclePawn& Car)
		{
			FActorSpawnParameters Spawn;
			Spawn.Owner = &Car;
			const FVector Ground = Car.GetActorLocation() - FVector(0,0,45);
			auto CheckPair = [this,&Car](AActor* Older, AActor* Newer, const TCHAR* ExpectedWave)
			{
				if (!Older || !Newer)
				{
					Test.AddError(FString::Printf(TEXT("Failed to spawn both casts for %s"),ExpectedWave));
					if (Older) { Older->Destroy(); }
					if (Newer) { Newer->Destroy(); }
					return;
				}
				UAudioComponent* OldVoice = Older->FindComponentByClass<UAudioComponent>();
				UAudioComponent* NewVoice = Newer->FindComponentByClass<UAudioComponent>();
				Test.TestTrue(FString::Printf(TEXT("%s has a separate voice per cast"), ExpectedWave),
					OldVoice && NewVoice && OldVoice != NewVoice && NewVoice->Sound && NewVoice->Sound->GetName()==ExpectedWave);
				Older->Destroy();
				Test.TestTrue(FString::Printf(TEXT("%s continues on the vehicle after the older cast ends"), ExpectedWave),
					IsValid(NewVoice) && NewVoice->GetAttachParent()==Car.GetRootComponent() && NewVoice->IsPlaying()
					&& NewVoice->GetPlayState()!=EAudioComponentPlayState::FadingOut);
				Newer->Destroy();
			};
			if (const auto* Oil = LoadObject<UHALSlipperyTrailConfig>(nullptr,TEXT("/Game/Data/Abilities/DA_Ability_SlipperyTrail.DA_Ability_SlipperyTrail")))
			{
				auto MakeTrail = [&]()
				{
					auto* Trail = Car.GetWorld()->SpawnActor<AHALSlipperyTrail>(Spawn);
					if (Trail) { Test.TestTrue(TEXT("Oil cast starts"),Trail->Start(Oil->Shape,Oil->Emission,Oil->Handling,Ground,FVector::UpVector,Oil->Presentation)); }
					return Trail;
				};
				auto* Older = MakeTrail();
				CheckPair(Older,MakeTrail(),TEXT("SW_OilLayLoop"));
			}
			else { Test.AddError(TEXT("Missing official oil skill")); }
			if (const auto* Smoke = LoadObject<UHALSmokeScreenConfig>(nullptr,TEXT("/Game/Data/Abilities/DA_Ability_Car08_SmokeScreen.DA_Ability_Car08_SmokeScreen")))
			{
				auto MakeVent = [&]()
				{
					auto* Vent = Car.GetWorld()->SpawnActor<AHALSmokeScreen>(Spawn);
					if (Vent) { Test.TestTrue(TEXT("Smoke cast starts"),Vent->Start(*Smoke,Ground)); }
					return Vent;
				};
				auto* Older = MakeVent();
				CheckPair(Older,MakeVent(),TEXT("SW_SmokeVentLoop"));
			}
			else { Test.AddError(TEXT("Missing official smoke skill")); }
		}
		int32 ActiveJets(bool bInfieldOnly = false) const
		{
			int32 Count=0;
			for (const auto& Point : Points)
			{
				if (!Point.IsValid() || (bInfieldOnly && !Point->bInfield)) { continue; }
				auto* Jet=Point->FindComponentByClass<UDynamicMeshComponent>();
				if (Jet && Jet->GetDynamicMesh()->GetTriangleCount()>0) { ++Count; }
			}
			return Count;
		}
		FAutomationTestBase& Test;
		const FString Directory=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Diagnostics/InfieldFireworks/Playback"));
		TArray<TWeakObjectPtr<AHALStageSparkFountain>> Points;
		int32 InfieldPair = INDEX_NONE;
		FTransform Original;
		FDateTime RecordingSince;
		double Deadline=FPlatformTime::Seconds()+85., Started=0., FeverAt=0., PreviewAt=0.;
		int32 Step=0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMatchSoundStageTest,"HAL.RenderSmoke.MatchAudio.StageAndAudience",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALMatchSoundStageTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FMatchSoundCheck>(*this));
	return true;
}
#endif
