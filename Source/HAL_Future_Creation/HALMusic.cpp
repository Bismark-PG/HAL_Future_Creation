#include "HALMusic.h"

#include "HALFeverStageLighting.h"
#include "HALMatchAudio.h"
#include "HALMatchFeverDefinition.h"
#include "HALMatchFinishWidget.h"
#include "HALRoomComponent.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWave.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALMusic, Log, All);

// Quantize the authority's trigger, never the local arrival time of its replication.
double UHALMusicDefinition::FeverDownbeat(double Start, double Trigger, double Scheduled) const
{
	const double Period = BarSeconds();
	// Timed Fever is checked every 100 ms. Allow one poll plus frame jitter so a slightly
	// late poll on a downbeat cannot push the music back by an entire bar. Early final-two
	// triggers and manual previews outside this window still use the actual trigger time.
	constexpr double PollGraceSeconds = .15;
	if (Scheduled >= Start && Trigger >= Scheduled && Trigger - Scheduled <= PollGraceSeconds)
	{
		Trigger = Scheduled;
	}
	// Tiny differences after subtracting the replicated deadline must not cost a whole bar.
	return Start + FMath::CeilToDouble(FMath::Max(0., Trigger - Start - .001) / Period) * Period;
}

namespace HALMusic
{
	double LoopPosition(double Position, double Duration)
	{
		return Duration > 0. ? FMath::Fmod(FMath::Max(Position,0.),Duration) : 0.;
	}

	void Retire(TObjectPtr<UAudioComponent>& Slot, const UObject* Listener, float Fade)
	{
		UAudioComponent* Voice = Slot.Get();
		Slot = nullptr;
		if (!IsValid(Voice)) { return; }
		Voice->OnAudioFinishedNative.RemoveAll(Listener);
		if (Fade > 0.f) { Voice->FadeOut(Fade,0.f); }
		else { Voice->Stop(); }
	}
}

void UHALMusicPlayer::Deinitialize()
{
	if (BoundRoom.IsValid()) { BoundRoom->OnRoomChanged.RemoveDynamic(this,&ThisClass::Refresh); }
	BoundRoom.Reset();
	ChangeSection(ESection::Silent,0.f);
	Score = nullptr;
	Super::Deinitialize();
}

bool UHALMusicPlayer::LoadScore()
{
	if (!GetWorld() || GetWorld()->IsNetMode(NM_DedicatedServer) || !GetWorld()->bAllowAudioPlayback || !GEngine || !GEngine->UseSound()) { return false; }
	if (!Score) { Score = GetDefault<UHALMatchAudioSettings>()->Music.LoadSynchronous(); }
	return Score && Score->MasterVolume > 0.f;
}

void UHALMusicPlayer::FollowRoom(UHALRoomComponent* Room)
{
	if (BoundRoom.Get() == Room || !Room || Room->GetNetMode()==NM_DedicatedServer) { return; }
	if (BoundRoom.IsValid()) { LeaveRoom(BoundRoom.Get()); }
	BoundRoom = Room;
	Room->OnRoomChanged.AddUniqueDynamic(this,&ThisClass::Refresh);
	Refresh();
}

void UHALMusicPlayer::LeaveRoom(UHALRoomComponent* Room)
{
	if (BoundRoom.Get() != Room) { return; }
	Room->OnRoomChanged.RemoveDynamic(this,&ThisClass::Refresh);
	BoundRoom.Reset();
	if (Section != ESection::Title) { ChangeSection(ESection::Silent,0.f); }
}

void UHALMusicPlayer::ChangeSection(ESection Next, float Fade)
{
	GetGameInstance()->GetTimerManager().ClearTimer(CueTimer);
	HALMusic::Retire(Accent,this,Fade);
	HALMusic::Retire(Standby,this,0.f);
	HALMusic::Retire(Bed,this,Fade);
	Section = Next;
}

double UHALMusicPlayer::ServerTime() const
{
	const auto* State = GetWorld()->GetGameState();
	return State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
}

UAudioComponent* UHALMusicPlayer::Play(const FHALMusicTrack& Track, double Offset, float FadeIn, bool bLoop, bool bMuted)
{
	USoundWave* Wave = Track.Sound;
	if (!Wave || Wave->Duration <= 0.f || Track.Volume <= 0.f) { return nullptr; }
	Offset = bLoop ? HALMusic::LoopPosition(Offset,Wave->Duration) : FMath::Max(0.,Offset);
	if (Offset >= Wave->Duration) { return nullptr; }
	const float Volume = FMath::Clamp(Score->MasterVolume,0.f,1.f)*FMath::Clamp(Track.Volume,0.f,2.f);
	auto* Voice = UGameplayStatics::CreateSound2D(GetWorld(),Wave,bMuted ? 0.f : Volume,1.f,0.f,nullptr,Section==ESection::Title,true);
	if (!Voice) { return nullptr; }
	// Native looping is gapless. A newly imported one-shot still repeats if placed in a loop slot.
	if (bLoop && !Wave->bLooping) { Voice->OnAudioFinishedNative.AddUObject(this,&ThisClass::LoopFinished); }
	if (FadeIn > 0.f) { Voice->FadeIn(FadeIn,1.f,float(Offset)); }
	else { Voice->Play(float(Offset)); }
	if (!bLoop && Wave->bLooping) { Voice->StopDelayed(float(Wave->Duration-Offset)); }
	UE_LOG(LogHALMusic,Log,TEXT("%s %s Offset=%.3f Gain=%.3f At=%.3f Loop=%d"),bMuted ? TEXT("Standby") : TEXT("Play"),
		*Wave->GetName(),Offset,bMuted ? 0.f : Volume,ServerTime(),bLoop);
	return Voice;
}

void UHALMusicPlayer::StartLoop(const FHALMusicTrack& Track, double Position, float FadeIn)
{
	HALMusic::Retire(Bed,this,0.f);
	Bed = Play(Track,Position,FadeIn,true);
}

void UHALMusicPlayer::LoopFinished(UAudioComponent* Component)
{
	if (Component != Bed || !Score) { return; }
	Bed = nullptr;
	switch (Section)
	{
	case ESection::Title: StartLoop(Score->Title,0.); break;
	case ESection::Match: StartLoop(Score->Match,0.); break;
	case ESection::Fever: StartLoop(Score->Fever,0.); break;
	case ESection::Results: StartLoop(Score->Results,0.); break;
	default: break;
	}
}

void UHALMusicPlayer::ShowTitle()
{
	if ((Section == ESection::Title && IsValid(Bed) && Bed->IsPlaying()) || !LoadScore()) { return; }
	ChangeSection(ESection::Title,.16f);
	StartLoop(Score->Title,0.,.16f);
}

void UHALMusicPlayer::Refresh()
{
	if (!BoundRoom.IsValid() || BoundRoom->GetWorld()!=GetWorld()) { return; }
	const FHALRoomData& Data = BoundRoom->GetData();
	if (!Data.bPracticeRoom || !LoadScore()) { return; }
	const FHALRoundMatchData& Round = Data.Match;
	switch (Data.Phase)
	{
	case EHALRoomPhase::Open:
		ShowTitle();
		break;
	case EHALRoomPhase::Countdown:
	case EHALRoomPhase::Returning:
		if (Section != ESection::Silent) { ChangeSection(ESection::Silent,.32f); }
		break;
	case EHALRoomPhase::Playing:
		// The Host publishes Playing before the match clock, and freezes the result before Results.
		if (!Round.bActive || Round.bComplete) { break; }
		if (!Round.IsFeverActive() && Section == ESection::Match && GetGameInstance()->GetTimerManager().IsTimerActive(CueTimer))
		{
			// A host preview can cancel Fever during its pickup.
			GetGameInstance()->GetTimerManager().ClearTimer(CueTimer);
			HALMusic::Retire(Accent,this,.04f);
			if (IsValid(Bed)) { Bed->AdjustVolume(.04f,1.f); }
		}
		if (Section != ESection::Match && (Section != ESection::Fever || !Round.IsFeverActive()))
		{
			ChangeSection(ESection::Match,.1f);
			RaceStart = Round.EndServerTime - Round.Rules.DurationSeconds;
			const double Position = ServerTime()-RaceStart;
			StartLoop(Score->Match,Position);
			// Run the two equal-length stems from the same mixer block. Seeking a streamed
			// file at the drop can cost several audio buffers, particularly on a cold cache.
			const USoundWave* Variation = Score->Fever.Sound;
			if (Score->bMatchFeverPosition && Round.FeverDefinition && Score->Match.Sound && Variation
				&& Variation->bLooping && Variation->VirtualizationMode == EVirtualizationMode::PlayWhenSilent
				&& FMath::IsNearlyEqual(Score->Match.Sound->Duration,Variation->Duration,.001f))
			{
				Standby = Play(Score->Fever,Position,0.f,true,true);
			}
		}
		if (Round.IsFeverActive() && Section == ESection::Match && Score->Fever.Sound && Score->Fever.Volume > 0.f
			&& !GetGameInstance()->GetTimerManager().IsTimerActive(CueTimer))
		{
			DropTime = Score->FeverDownbeat(RaceStart,Round.FeverStartedAt,
				Round.EndServerTime - Round.FeverDefinition->RemainingSeconds);
			for (TActorIterator<AHALFeverStageLighting> Rig(GetWorld()); Rig; ++Rig)
			{
				Rig->SynchronizeScore(DropTime,Score->BarSeconds());
			}
			BeginFever();
		}
		break;
	case EHALRoomPhase::Results:
		if (Section != ESection::Results)
		{
			ChangeSection(ESection::Results,.28f);
			RevealResults();
		}
		break;
	default: break;
	}
}

void UHALMusicPlayer::BeginFever()
{
	if (!BoundRoom.IsValid() || !BoundRoom->GetActiveFever()) { return; }
	const double Remaining = DropTime - ServerTime();
	const bool bPickup = Score->FeverIn.Sound && Score->FeverIn.Volume > 0.f;
	const double Lead = bPickup ? FMath::Clamp(double(Score->FeverLeadSeconds),0.,double(Score->FeverIn.Sound->Duration)) : 0.;
	FTimerManager& Timers = GetGameInstance()->GetTimerManager();
	const double Delay = Remaining - (bPickup ? Lead : .034);
	if (Delay > .001)
	{
		Timers.SetTimer(CueTimer,this,&ThisClass::BeginFever,float(Delay),false);
		return;
	}
	if (bPickup && Remaining > -.08)
	{
		Accent = Play(Score->FeverIn,Lead-Remaining,0.f,false);
	}
	if (Remaining <= .001) { DropFever(); return; }
	if (IsValid(Bed)) { Bed->AdjustVolume(float(Remaining),.01f); }
	Timers.SetTimer(CueTimer,this,&ThisClass::DropFever,float(Remaining),false);
}

void UHALMusicPlayer::DropFever()
{
	if (!BoundRoom.IsValid() || !BoundRoom->GetActiveFever()) { return; }
	Section = ESection::Fever;
	if (IsValid(Standby) && Standby->IsPlaying() && !Standby->IsVirtualized())
	{
		HALMusic::Retire(Bed,this,0.f);
		Bed = Standby;
		Standby = nullptr;
		const float Gain = FMath::Clamp(Score->MasterVolume,0.f,1.f)*FMath::Clamp(Score->Fever.Volume,0.f,2.f);
		Bed->SetVolumeMultiplier(Gain);
		UE_LOG(LogHALMusic,Log,TEXT("Unmute %s Offset=%.3f Gain=%.3f At=%.3f"),*Score->Fever.Sound->GetName(),ServerTime()-RaceStart,Gain,ServerTime());
		return;
	}
	HALMusic::Retire(Standby,this,0.f);
	const double Position = ServerTime() - (Score->bMatchFeverPosition ? RaceStart : DropTime);
	StartLoop(Score->Fever,Position,.004f);
}

void UHALMusicPlayer::RevealResults()
{
	if (!BoundRoom.IsValid() || Section != ESection::Results) { return; }
	const auto& Round = BoundRoom->GetData().Match;
	const double Age = ServerTime()-Round.FinishedAt-UHALMatchFinishWidget::ChampionAt;
	const double Intro = Score->Awards.Sound && Score->Awards.Volume > 0.f && Round.Reason!=EHALMatchEndReason::Aborted
		? Score->Awards.Sound->Duration : 0.;
	if (Age >= Intro-.001)
	{
		StartLoop(Score->Results,Age-Intro);
		return;
	}
	if (Age >= -.001 && !IsValid(Accent)) { Accent = Play(Score->Awards,Age,0.f,false); }
	const double Delay = Age < -.001 ? -Age : Intro-Age;
	GetGameInstance()->GetTimerManager().SetTimer(CueTimer,this,&ThisClass::RevealResults,float(Delay),false);
}
