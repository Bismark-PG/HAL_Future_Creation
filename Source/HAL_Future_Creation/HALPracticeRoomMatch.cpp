#include "HALPracticeRoomGameMode.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "HALRoomConfig.h"
#include "HALMatchFeverDefinition.h"
#include "HALPlayerState.h"
#include "HALPlayerController.h"
#include "HALAbilitySystemComponent.h"
#include "HALHealthAttributeSet.h"
#include "TestVehiclePawn.h"
#include "ArcadeVehicleMovementComponent.h"
#include "HALDamageFeedbackComponent.h"
#include "HALPlayerIdentitySettings.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "HAL/IConsoleManager.h"

#if !UE_BUILD_SHIPPING
#include "HALFeverStageLighting.h"
#include "EngineUtils.h"

void AHALPracticeRoomGameMode::SetFeverDebugOverride(TOptional<bool> Enabled)
{
	if (!ActiveMatch.bActive || ActiveMatch.bComplete || !ActiveMatch.FeverDefinition) { return; }
	FeverDebugOverride = Enabled;
	PollMatchRules();
}

namespace
{
	FAutoConsoleCommandWithWorldAndArgs MatchFeverDebug(TEXT("hal.Fever"), TEXT("hal.Fever [status|on|off|auto]. Host controls the active round, or previews stage lighting in a directly opened arena."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const auto* State = World ? World->GetGameState<AHALMatchGameState>() : nullptr;
			if (!State) { return; }
			const FString Command = Args.IsEmpty() ? TEXT("status") : Args[0].ToLower();
			if (Command != TEXT("status") && Command != TEXT("on") && Command != TEXT("off") && Command != TEXT("auto"))
			{
				UE_LOG(LogTemp, Display, TEXT("hal.Fever [status|on|off|auto]"));
				return;
			}
			if (Command != TEXT("status") && !World->GetAuthGameMode())
			{
				UE_LOG(LogTemp, Display, TEXT("hal.Fever controls require the host or a standalone game."));
				return;
			}
			if (!State->GetRoom()->IsEnabled())
			{
				TActorIterator<AHALFeverStageLighting> Rig(World);
				if (Rig)
				{
					if (Command != TEXT("status")) { Rig->SetPreviewActive(Command == TEXT("on")); }
					UE_LOG(LogTemp, Display, TEXT("Fever lighting preview Active=%d StartedAt=%.3f (direct arena, no round rules)."),
						Rig->GetPreviewStartedAt() >= 0., Rig->GetPreviewStartedAt());
					return;
				}
			}
			if (Command != TEXT("status"))
			{
				auto* Mode = World->GetAuthGameMode<AHALPracticeRoomGameMode>();
				if (!Mode || !State->GetRoom()->GetData().Match.bActive || State->GetRoom()->GetData().Match.bComplete)
				{
					UE_LOG(LogTemp, Display, TEXT("hal.Fever requires a running round or an arena with a stage lighting preview."));
					return;
				}
				if (Command == TEXT("on")) { Mode->SetFeverDebugOverride(true); }
				else if (Command == TEXT("off")) { Mode->SetFeverDebugOverride(false); }
				else { Mode->SetFeverDebugOverride({}); }
			}
			const auto& Data = State->GetRoom()->GetData().Match;
			const auto* Active = State->GetRoom()->GetActiveFever();
			UE_LOG(LogTemp, Display, TEXT("Fever Round=%lld Active=%d Remaining=%.1fs StartedAt=%.3f GimmickWait=%.3f BallInterval=%.3f NaturalEnergy=%.3f"),
				Data.RoundId, Active != nullptr, FMath::Max(0., Data.EndServerTime - State->GetServerWorldTimeSeconds()), Data.FeverStartedAt,
				Active ? Active->GimmickWaitMultiplier : 1.f, Active ? Active->SpecialBallIntervalMultiplier : 1.f, Active ? Active->NaturalEnergyRateMultiplier : 1.f);
		}));
}
#endif

void AHALPracticeRoomGameMode::BeginMatchRules()
{
	auto* S=GetGameState<AHALMatchGameState>(); auto* R=S?S->GetRoom():nullptr;
	if (!HasAuthority() || !bRoundWorld || !RoomConfig || !R || R->GetData().Phase!=EHALRoomPhase::Playing || ActiveMatch.bActive) { return; }
	StopMatchRules(); ActiveMatch.bActive=true; ActiveMatch.RoundId=R->GetData().RoundId;
	ActiveMatch.Rules=RoomConfig->MatchRules; ActiveMatch.EndServerTime=S->GetServerWorldTimeSeconds()+ActiveMatch.Rules.DurationSeconds;
	ActiveMatch.FeverDefinition=RoomConfig->MatchFever;
	MatchFlow=R->GetData().FlowId;
	for (const auto& Entry:R->GetData().LockedRoster)
	{
		auto* PS=Entry.Player.Get(); auto* Pawn=PS?Cast<ATestVehiclePawn>(PS->GetPawn()):nullptr;
		auto* ASC=PS?PS->GetHALAbilitySystemComponent():nullptr;
		const auto* H=ASC?ASC->GetSet<UHALHealthAttributeSet>():nullptr;
		if (!PS || !Pawn || !H) { continue; }
		auto Identity=PS->GetRoomData(); Identity.RoundLife=EHALRoundLife::Alive; PS->SetRoomData(Identity);
		auto& P=ActiveMatch.Players.AddDefaulted_GetRef(); P.PlayerKey=Identity.PlayerKey; P.Number=Identity.Number;
		P.PlayerName=PS->GetPlayerName(); P.Color=Identity.Color; P.VehicleId=Identity.VehicleId;
		P.Life=EHALRoundLife::Alive; P.HP=H->GetCurrentHP(); P.MaxHP=H->GetMaxHP();
		auto& Watch=MatchWatches.AddDefaulted_GetRef(); Watch.Key=P.PlayerKey; Watch.Player=PS; Watch.Pawn=Pawn; Watch.ASC=ASC;
		const auto Key=P.PlayerKey;
		Watch.HP=ASC->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetCurrentHPAttribute())
			.AddWeakLambda(this,[this,Key](const FOnAttributeChangeData&){ MatchHealthChanged(Key); });
		Watch.MaxHP=ASC->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetMaxHPAttribute())
			.AddWeakLambda(this,[this,Key](const FOnAttributeChangeData&){ MatchHealthChanged(Key); });
	}
	ActiveMatch.Players.Sort([](const auto& A,const auto& B){ return A.Number<B.Number; });
	if (ActiveMatch.Players.IsEmpty() || ActiveMatch.Players.Num()!=R->GetData().LockedRoster.Num())
	{ StopMatchRules(); StartRoundTravel(true,TEXT("Could not prepare every driver. Please confirm again.")); return; }
	ActiveMatch.bSinglePlayerTest=R->GetData().Rules.Profile==EHALRoomProfile::Development && ActiveMatch.Players.Num()==1;
	R->SetMatchData(ActiveMatch);
	GetWorldTimerManager().SetTimer(MatchPollTimer,this,&ThisClass::PollMatchRules,.1f,true);
	UE_LOG(LogTemp,Display,TEXT("GF7 match started Round=%lld Players=%d Deadline=%.3f"),ActiveMatch.RoundId,ActiveMatch.Players.Num(),ActiveMatch.EndServerTime);
}
void AHALPracticeRoomGameMode::MatchHealthChanged(FGuid Key)
{
	if (bEvaluatingMatch || !ActiveMatch.bActive || ActiveMatch.bComplete) { return; }
	auto* S=GetGameState<AHALMatchGameState>();
	if (!S || S->GetRoom()->GetData().FlowId!=MatchFlow || S->GetRoom()->GetData().RoundId!=ActiveMatch.RoundId) { return; }
	// Accepted damage before the cutoff updates the snapshot. Late modifiers cannot change the timed result.
	if (S->GetServerWorldTimeSeconds()<ActiveMatch.EndServerTime)
	{
		auto* P=ActiveMatch.Players.FindByPredicate([Key](const auto& E){ return E.PlayerKey==Key; });
		const auto* W=MatchWatches.FindByPredicate([Key](const auto& E){ return E.Key==Key; });
		const auto* ASC=W?W->ASC.Get():nullptr; const auto* H=ASC?ASC->GetSet<UHALHealthAttributeSet>():nullptr;
		// Latch lethal HP while waiting for the batch: a later heal cannot revive this round's driver.
		if (P && P->Life==EHALRoundLife::Alive && P->HP>0 && H && FMath::IsFinite(H->GetCurrentHP()) && FMath::IsFinite(H->GetMaxHP()))
		{
			P->HP=FMath::Clamp(H->GetCurrentHP(),0.f,H->GetMaxHP()); P->MaxHP=H->GetMaxHP();
			if (P->HP <= 0.f && W->Pawn.IsValid())
			{
				if (auto* Movement = W->Pawn->FindComponentByClass<UArcadeVehicleMovementComponent>())
				{ Movement->ArmEliminationPresentation(); }
			}
		}
	}
	ScheduleMatchEvaluation();
}
void AHALPracticeRoomGameMode::ScheduleMatchEvaluation()
{
	if (!bEvaluatingMatch && !MatchEvaluateTimer.IsValid() && ActiveMatch.bActive && !ActiveMatch.bComplete)
	{ MatchEvaluateTimer=GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,[this]{ MatchEvaluateTimer.Invalidate(); PollMatchRules(); })); }
}
void AHALPracticeRoomGameMode::PollMatchRules()
{
	if (!HasAuthority() || bEvaluatingMatch || bTravelDeparting || bReturningToEntry || !ActiveMatch.bActive) { return; }
	auto* S=GetGameState<AHALMatchGameState>(); auto* R=S?S->GetRoom():nullptr;
	if (!R || R->GetData().RoundId!=ActiveMatch.RoundId || R->GetData().FlowId!=MatchFlow) { StopMatchRules(); return; }
	const double Now=S->GetServerWorldTimeSeconds();
	// Keep Results until the host uses the existing Return button/request path.
	if (ActiveMatch.bComplete) { return; }
	if (R->GetData().Phase!=EHALRoomPhase::Playing) { return; }
	TGuardValue<bool> Guard(bEvaluatingMatch,true);
	TArray<TWeakObjectPtr<ATestVehiclePawn>> Retiring;
	bool bPlayEliminationFireworks = false;
	// First credited knockout of the batch colours the grandstand shells; zero alpha keeps the neutral colour.
	FColor KnockoutColor(0,0,0,0);
	int32 DeathBatch=0;
	for (auto& P:ActiveMatch.Players)
	{
		if (P.Life!=EHALRoundLife::Alive) { continue; }
		const auto* W=MatchWatches.FindByPredicate([&P](const auto& V){ return V.Key==P.PlayerKey; });
		auto* PS=W?W->Player.Get():nullptr; auto* Pawn=W?W->Pawn.Get():nullptr;
		if (P.HP>0 && PS && Pawn && PS->GetPawn()==Pawn && Pawn->IsConfigurationValid()) { continue; }
		if (!DeathBatch) { DeathBatch=++ActiveMatch.LastEliminationBatch; }
		P.EliminationBatch=DeathBatch;
		P.Life=EHALRoundLife::Eliminated;
		if (Pawn && P.HP <= 0.f)
		{
			const auto* Feedback = Pawn->FindComponentByClass<UHALDamageFeedbackComponent>();
			const int32 Credited = Feedback ? Feedback->GetLastInstigatorPlayerId() : INDEX_NONE;
			FLinearColor Credit;
			if (!KnockoutColor.A && Credited != INDEX_NONE && (!PS || PS->GetPlayerId() != Credited)
				&& UHALPlayerIdentitySettings::ResolvePlayerColor(GetWorld(), nullptr, Credited, Credit))
			{ KnockoutColor = Credit.ToFColor(true); KnockoutColor.A = 255; }
		}
		if (PS)
		{ auto I=PS->GetRoomData(); I.RoundLife=P.Life; I.ReadyAvatar=nullptr; PS->SetRoomData(I); }
		bPlayEliminationFireworks |= P.HP <= 0.f;
		if (Pawn) { Retiring.Add(Pawn); }
		UE_LOG(LogTemp,Display,TEXT("GF7 eliminated Round=%lld P%d HP=%.3f Batch=%d"),ActiveMatch.RoundId,P.Number,P.HP,P.EliminationBatch);
	}
	const auto Reason=HALRoundMatch::Decide(ActiveMatch,Now>=ActiveMatch.EndServerTime);
	if (Reason!=EHALMatchEndReason::None) { ActiveMatch.FinishedAt=Now; ActiveMatch.ReturnServerTime=Now+ActiveMatch.Rules.ResultsSeconds; }
	else if (FeverDebugOverride.IsSet() && !FeverDebugOverride.GetValue()) { ActiveMatch.FeverStartedAt = -1.; }
	else if (ActiveMatch.TryStartFever(Now, FeverDebugOverride.Get(false)))
	{
		bPlayEliminationFireworks = false;
		UE_LOG(LogTemp, Display, TEXT("Match Fever started Round=%lld ServerTime=%.3f Remaining=%.2f"), ActiveMatch.RoundId, Now, ActiveMatch.EndServerTime-Now);
	}
	// The complete batch decides whether a real impact gets a terminal slow-motion cue.
	const bool bFinalHit = Reason == EHALMatchEndReason::LastSurvivor || Reason == EHALMatchEndReason::SharedVictory || Reason == EHALMatchEndReason::SoloTest;
	for (auto& P : ActiveMatch.Players)
	{
		if (!DeathBatch || P.EliminationBatch != DeathBatch || P.Life != EHALRoundLife::Eliminated || P.HP > 0.f) { continue; }
		const auto* Watch = MatchWatches.FindByPredicate([&P](const auto& W){ return W.Key == P.PlayerKey; });
		if (auto* Pawn = Watch ? Watch->Pawn.Get() : nullptr)
		{
			auto* Feedback = Pawn->FindComponentByClass<UHALDamageFeedbackComponent>();
			const auto Contact = Feedback ? Feedback->TakeLethalContact() : TOptional<FHALFinalContact>{};
			P.RecallEndsAt = S->StartVehicleRecall(*Pawn, P.PlayerKey, ActiveMatch.RoundId, bFinalHit && Contact ? &Contact.GetValue() : nullptr);
			if (auto* Ranked = ActiveMatch.RankedPlayers.FindByPredicate([&P](const auto& Row){ return Row.PlayerKey == P.PlayerKey; }))
			{ Ranked->RecallEndsAt = P.RecallEndsAt; }
		}
	}
	// A single publication covers the entire damage batch, including simultaneous last-player deaths.
	if (!FHALRoundMatchData::StaticStruct()->CompareScriptStruct(&ActiveMatch,&R->GetData().Match,0)) { R->SetMatchData(ActiveMatch); }
	if (bPlayEliminationFireworks) { S->MulticastEliminationFireworks(Now); S->MulticastKnockoutSkyShow(KnockoutColor, Now); }
	if (Reason!=EHALMatchEndReason::None)
	{
		R->AdvanceRound(uint32(ActiveMatch.RoundId),EHALRoomPhase::Results); S->SetMatchPhase(EHALMatchPhase::Finished);
		FString Winners; for (const auto& P:ActiveMatch.Players) { if (P.bWinner) { Winners+=FString::Printf(TEXT("P%d "),P.Number); } }
		for (const auto& P:ActiveMatch.RankedPlayers)
		{ UE_LOG(LogTemp,Display,TEXT("GF7 rank Round=%lld Rank=%d P%d HP=%.3f Life=%d Winner=%d Batch=%d"),ActiveMatch.RoundId,P.FinalRank,P.Number,P.HP,int32(P.Life),P.bWinner,P.EliminationBatch); }
		UE_LOG(LogTemp,Display,TEXT("GF7 results Round=%lld Reason=%d Winners=%s Return=%.3f"),ActiveMatch.RoundId,int32(Reason),*Winners,ActiveMatch.ReturnServerTime);
	}
	// Do not destroy actors inside the GAS modifier/collision callback which was still using them.
	for (const auto& Weak:Retiring)
	{
		if (auto* Pawn=Weak.Get())
		{ auto* PC=Pawn->GetController(); Pawn->RetireForVehicleTransition(); if (PC && PC->GetPawn()==Pawn) { PC->UnPossess(); } Pawn->Destroy(); }
	}
}
void AHALPracticeRoomGameMode::ForfeitMatchPlayer(AHALPlayerState* PS)
{
	if (!PS || !ActiveMatch.bActive || ActiveMatch.bComplete) { return; }
	if (GetGameState<AHALMatchGameState>()->GetServerWorldTimeSeconds()>=ActiveMatch.EndServerTime) { PollMatchRules(); }
	if (ActiveMatch.bComplete) { return; }
	auto* P=ActiveMatch.Players.FindByPredicate([PS](const auto& E){ return E.PlayerKey==PS->GetRoomData().PlayerKey; });
	if (P && P->Life==EHALRoundLife::Alive)
	{ P->Life=EHALRoundLife::Forfeited; P->EliminationBatch=++ActiveMatch.LastEliminationBatch;
		auto I=PS->GetRoomData(); I.RoundLife=P->Life; PS->SetRoomData(I);
		UE_LOG(LogTemp,Display,TEXT("GF7 forfeited Round=%lld P%d"),ActiveMatch.RoundId,P->Number); ScheduleMatchEvaluation(); }
}
void AHALPracticeRoomGameMode::StopMatchRules()
{
	GetWorldTimerManager().ClearTimer(MatchPollTimer); GetWorldTimerManager().ClearTimer(MatchEvaluateTimer);
	for (const auto& W:MatchWatches)
	{
		if (auto* A=W.ASC.Get())
		{ A->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetCurrentHPAttribute()).Remove(W.HP);
			A->GetGameplayAttributeValueChangeDelegate(UHALHealthAttributeSet::GetMaxHPAttribute()).Remove(W.MaxHP); }
	}
	MatchWatches.Reset(); ActiveMatch={}; MatchFlow.Invalidate(); FeverDebugOverride.Reset();
}
void AHALPracticeRoomGameMode::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(LANBeaconTimer);
	LANBeacon.Reset();
	StopMatchRules();
	Super::EndPlay(Reason);
}
