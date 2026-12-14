#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"
#include "../HALMatchAudio.h"
#include "../HALMusic.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMusicClockTest, "HAL.FutureCreation.Music.BarTiming",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALMusicClockTest::RunTest(const FString&)
{
	auto* Score = NewObject<UHALMusicDefinition>();
	const double Start = 113.125;
	TestEqual(TEXT("On beat stays on beat"),Score->FeverDownbeat(Start,Start+6.),Start+6.);
	TestEqual(TEXT("Sub-millisecond clock jitter stays on beat"),Score->FeverDownbeat(Start,Start+6.0001),Start+6.);
	TestEqual(TEXT("Scheduled beat survives a late match poll"),Score->FeverDownbeat(Start,Start+6.107,Start+6.),Start+6.);
	TestEqual(TEXT("Early finalists use their own bar"),Score->FeverDownbeat(Start,Start+2.15,Start+6.),Start+4.);
	TestEqual(TEXT("Manual late preview uses a fresh bar"),Score->FeverDownbeat(Start,Start+6.5,Start+6.),Start+8.);
	TestEqual(TEXT("Off beat reaches next bar"),Score->FeverDownbeat(Start,Start+25.4),Start+26.);
	TestEqual(TEXT("Later loop keeps absolute time"),Score->FeverDownbeat(Start,Start+255.8),Start+256.);
	TestEqual(TEXT("Never before kickoff"),Score->FeverDownbeat(Start,Start-.2),Start);
	Score->TempoBPM = 96.f;
	TestEqual(TEXT("Replacement tempo drives both bar and transition"),Score->FeverDownbeat(Start,Start+3.),Start+5.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMusicLibraryTest, "HAL.FutureCreation.Music.ConfiguredScore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALMusicLibraryTest::RunTest(const FString&)
{
	const auto* Score = GetDefault<UHALMatchAudioSettings>()->Music.LoadSynchronous();
	if (!TestNotNull(TEXT("Game settings load the shared score"),Score)) { return false; }
	auto Check = [this](const TCHAR* Slot, const FHALMusicTrack& Track, bool bLoop)
	{
		if (!TestNotNull(Slot,Track.Sound.Get())) { return; }
		TestTrue(Slot,Track.Sound->Duration > 0.f && FMath::IsWithinInclusive(Track.Volume,0.f,2.f));
		TestEqual(Slot,bool(Track.Sound->bLooping),bLoop);
	};
	Check(TEXT("Title / selection"),Score->Title,true);
	Check(TEXT("Match"),Score->Match,true);
	Check(TEXT("Fever"),Score->Fever,true);
	Check(TEXT("Standings"),Score->Results,true);
	if (Score->Awards.Sound) { Check(TEXT("Champion reveal"),Score->Awards,false); }
	if (Score->FeverIn.Sound)
	{
		Check(TEXT("Fever entry"),Score->FeverIn,false);
		TestTrue(TEXT("Impact lies inside the cue"),Score->FeverLeadSeconds < Score->FeverIn.Sound->Duration);
	}
	if (Score->bMatchFeverPosition && Score->Match.Sound && Score->Fever.Sound)
	{
		TestTrue(TEXT("Position-matched tracks share a loop length"),
			FMath::IsNearlyEqual(Score->Match.Sound->Duration,Score->Fever.Sound->Duration,.001f));
		const double Bars = Score->Match.Sound->Duration / Score->BarSeconds();
		TestTrue(TEXT("The match loop contains complete bars"),FMath::Abs(Bars-FMath::RoundToDouble(Bars))<.001);
	}
	return true;
}
#endif
