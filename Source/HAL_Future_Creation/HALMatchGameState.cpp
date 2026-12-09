// Copyright Epic Games, Inc. All Rights Reserved.

#include "HALMatchGameState.h"
#include "HALMatchAudio.h"

#include "Net/UnrealNetwork.h"
#include "HALRoomComponent.h"
#include "HALMatchBallLifecycle.h"
#include "HALSpecialBallPad.h"
#include "HALPickupPad.h"
#include "HALStageSparkFountain.h"
#include "HALStandConfettiCannon.h"

AHALMatchGameState::AHALMatchGameState()
{
	Room = CreateDefaultSubobject<UHALRoomComponent>(TEXT("Room"));
	MatchBall = CreateDefaultSubobject<UHALMatchBallLifecycle>(TEXT("MatchBall"));
	SpecialBallSupply = CreateDefaultSubobject<UHALSpecialBallSupply>(TEXT("SpecialBallSupply"));
	PickupSupply = CreateDefaultSubobject<UHALPickupSupply>(TEXT("PickupSupply"));
}

void AHALMatchGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALMatchGameState, MatchPhase);
	DOREPLIFETIME(AHALMatchGameState, PlayingStartedAt);
}

double AHALMatchGameState::StartVehicleRecall(ATestVehiclePawn& Vehicle, const FGuid& Driver, int64 RoundId, const FHALFinalContact* FinalContact)
{
	if (!HasAuthority() || !LoadedRecallStyle) { return -1.; }
	FHALVehicleRecallCue Cue;
	Cue.StartTime = GetServerWorldTimeSeconds();
	Cue.Driver = Driver;
	Cue.Round = RoundId;
	if (!AHALVehicleRecall::Capture(Vehicle, *LoadedRecallStyle, Cue)) { return -1.; }
	if (FinalContact)
	{
		Cue.StartTime = FinalContact->Time;
		Cue.Body = FinalContact->Body;
		Cue.SlowSeconds = FMath::Clamp(LoadedRecallStyle->FinalHitSeconds, 0.f, .6f);
		Cue.PlaybackRate = FMath::Clamp(LoadedRecallStyle->FinalHitPlaybackRate, .1f, 1.f);
		Cue.Lead = FMath::Max(Cue.Lead, Cue.SlowSeconds * Cue.PlaybackRate);
		Cue.ContactPoint = FinalContact->Point;
		Cue.ContactNormal = FinalContact->Normal;
	}
	MulticastVehicleRecall(Cue);
	return Cue.EndTime();
}

void AHALMatchGameState::MulticastVehicleRecall_Implementation(const FHALVehicleRecallCue& Cue)
{
	if (GetNetMode() == NM_DedicatedServer || GetServerWorldTimeSeconds() >= Cue.EndTime()) { return; }
	if (!LoadedRecallStyle) { LoadedRecallStyle = RecallStyle.LoadSynchronous(); }
	if (LoadedRecallStyle) { AHALVehicleRecall::Play(*GetWorld(), Cue, *LoadedRecallStyle); }
}

void AHALMatchGameState::SetMatchPhase(const EHALMatchPhase NewPhase)
{
	if (!HasAuthority() || MatchPhase == NewPhase)
	{
		return;
	}

	MatchPhase = NewPhase;
	PlayingStartedAt = NewPhase == EHALMatchPhase::Playing ? GetServerWorldTimeSeconds() : -1.;
	MatchBall->RefreshBallPhase();
	SpecialBallSupply->SetPlaying(NewPhase == EHALMatchPhase::Playing);
	PickupSupply->SetPlaying(NewPhase == EHALMatchPhase::Playing);
	OnRep_MatchPhase();
	ForceNetUpdate();
}

void AHALMatchGameState::MulticastMatchSound_Implementation(EHALMatchSound Id, FVector_NetQuantize Point, float Volume, AActor* Source, const TSoftObjectPtr<UHALSoundProfile>& OverrideProfile)
{
	if (GetNetMode() == NM_DedicatedServer) { return; }
	const UHALSoundProfile* Profile = OverrideProfile.IsNull() ? nullptr : OverrideProfile.LoadSynchronous();
	if (Id == EHALMatchSound::CrowdReaction)
	{
		if (MatchPhase==EHALMatchPhase::Playing)
		{
			if (auto* Mixer=HALSound::Get(this)) { Mixer->Shot(this,Id,Point,Volume,true,Profile); }
		}
	}
	else { HALSound::At(Source ? Source : this,Id,Point,Volume,Profile); }
}

void AHALMatchGameState::OnRep_MatchPhase()
{
	const bool bPlaying = MatchPhase==EHALMatchPhase::Playing;
	if (bPlaying && !LoadedRecallStyle) { LoadedRecallStyle = RecallStyle.LoadSynchronous(); }
	HALSound::Loop(this,EHALMatchSound::CrowdLoop,bPlaying ? (Room && Room->GetActiveFever() ? 1.f : .66f) : 0.f,1.f,true);
	OnRep_PlayingStartedAt();
	OnMatchPhaseChanged.Broadcast(MatchPhase);
}

void AHALMatchGameState::MulticastEliminationFireworks_Implementation(double ServerStart)
{
	AHALStageSparkFountain::Celebrate(GetWorld(),ServerStart,AHALStageSparkFountain::ECue::Elimination);
}

void AHALMatchGameState::MulticastStandConfetti_Implementation(FVector_NetQuantize Point, FColor Color, double ServerTime)
{
	AHALStandConfettiCannon::PlayConfetti(GetWorld(), Point, FLinearColor::FromSRGBColor(Color), ServerTime);
}

void AHALMatchGameState::MulticastKnockoutSkyShow_Implementation(FColor Color, double ServerStart)
{
	const FLinearColor Shell = Color.A ? FLinearColor::FromSRGBColor(Color) : GetDefault<UHALStandShowSettings>()->Show.FireworkNeutralColor;
	AHALStandConfettiCannon::PlayKnockout(GetWorld(), Shell, ServerStart);
}

void AHALMatchGameState::OnRep_PlayingStartedAt()
{
	if (MatchPhase==EHALMatchPhase::Playing) { AHALStageSparkFountain::Celebrate(GetWorld(),PlayingStartedAt,AHALStageSparkFountain::ECue::Kickoff); }
}
