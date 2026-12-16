#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "HALWidgetExtensionTestAccess.h"
#include "../HALPracticeRoomGameMode.h"
#include "../HALRoomComponent.h"
#include "../HALRoomConfig.h"
#include "../HALMatchGameState.h"
#include "../HALMatchHUDWidget.h"
#include "../HALMatchFinishWidget.h"
#include "../HALChampionStudio.h"
#include "../BasicBallActor.h"
#include "../CombatResolver.h"
#include "../HALFeverHUDOverlay.h"
#include "../HALMatchFeverDefinition.h"
#include "../HALFeverStageLighting.h"
#include "../HALArenaEffectGenerator.h"
#include "../HALEnergyPulse.h"
#include "../HALSpecialBallPad.h"
#include "../SpringPunchGimmick.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
#include "../HALGameFlowPermissions.h"
#include "../TestVehiclePawn.h"
#include "../ArcadeVehicleMovementComponent.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/Button.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Camera/CameraActor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "HighResScreenshot.h"
#include "UObject/UnrealType.h"
#include "Widgets/SWidget.h"

struct FHALFeverNetworkTestAccess
{
	static bool ArenaUsesFever(UWorld* World, const UHALMatchFeverDefinition& Fever)
	{
		if (World->GetMapName().EndsWith(TEXT("MVPB_Match")))
		{
			TActorIterator<AHALFeverStageLighting> Rig(World);
			const auto* Room = World->GetGameState<AHALMatchGameState>()->GetRoom();
			if (!Rig || Rig->FeverStartedAt != Room->GetData().Match.FeverStartedAt || Rig->FeverStartedAt < 0.
				|| Rig->Lights.Num() != 18 || Rig->Materials.Num() != 11 || !World->GetTimerManager().TimerExists(Rig->AccentTimer)) { return false; }
		}
		int32 Punches = 0;
		for (TActorIterator<ASpringPunchGimmick> It(World); It; ++It)
		{
			const auto& Punch = **It;
			const float NewCooldown = FMath::Max(.01f, Punch.CooldownDuration * Fever.GimmickWaitMultiplier);
			if (!Punch.Cycle.bValid || !FMath::IsNearlyEqual(Punch.Cycle.CooldownSeconds, NewCooldown)) { return false; }
			++Punches;
		}
		int32 PulseEmitters = 0;
		for (TActorIterator<AHALEnergyPulse> It(World); It; ++It)
		{
			const auto& Cycle = It->Cycle;
			if (Cycle.FirstChargeAt < 0. || !FMath::IsNearlyEqual(Cycle.Period, Cycle.PeriodFor(Fever.GimmickWaitMultiplier))) { return false; }
			++PulseEmitters;
		}
		if (!Punches && !PulseEmitters) { return false; }
		if (World->GetNetMode() == NM_Client) { return true; }
		int32 Pillars = 0;
		for (TActorIterator<AHALArenaEffectGenerator> It(World); It; ++It)
		{
			if (It->WaitMultiplier != Fever.GimmickWaitMultiplier) { return false; }
			++Pillars;
		}
		const auto* Supply = World->GetGameState<AHALMatchGameState>()->FindComponentByClass<UHALSpecialBallSupply>();
		if (!Pillars || !Supply || !Supply->Settings || Supply->Pads.IsEmpty() || Supply->IntervalMultiplier != Fever.SpecialBallIntervalMultiplier) { return false; }
		UE_LOG(LogTemp, Display, TEXT("Fever arena Punches=%d PulseEmitters=%d Pillars=%d Pads=%d ExpectedBallInterval=%.2f Warning=%.2f"),
			Punches, PulseEmitters, Pillars, Supply->Pads.Num(), Supply->Settings->DropInterval * Supply->IntervalMultiplier, Supply->WarningDuration);
		return true;
	}
	static bool Visible(const UHALMatchHUDWidget* HUD, bool bBanner)
	{
		const auto& Widget = bBanner ? HUD->FeverBanner : HUD->FeverBadge;
		return Widget && Widget->GetVisibility().IsVisible();
	}
	static bool ArtVisible(const UHALMatchHUDWidget& HUD)
	{
		return HUD.FeverArt && HUD.FeverArt->GetVisibility().IsVisible();
	}
	static void ReachDeadline(AHALPracticeRoomGameMode* Mode)
	{
		Mode->ActiveMatch.EndServerTime = Mode->GetGameState<AHALMatchGameState>()->GetServerWorldTimeSeconds();
		Mode->PollMatchRules();
	}
};

namespace
{
	class FMatchLoopProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test; bool Four=false,Known=false,Host=false,Configured=false,Contract=false,Final=false,Departed=false;
		bool FollowingFour=false,Retargeted=false; uint32 ActionRound=0,ObservedResult=0,FreshRound=0;
		bool ReturnRequested=false;
		bool bCheckFever=false;
		bool bCheckFinish=false;
		uint32 FinishBanner=0, FinishBoard=0, FinishTurn=0, FinalContactSeen=0, ImpactShotRound=0;
		FQuat BoardCarRotation=FQuat::Identity;
		double BoardCaptureAge=0.;
		TWeakObjectPtr<UButton> BroadcastReturn;
		uint32 BannerRound=0, BadgeRound=0;
		double SeenFeverStart=-1.;
		double ReturnAt=-1;
		TWeakObjectPtr<UHALPracticeRoomWidget> ResultScreen;
		double Deadline=FPlatformTime::Seconds()+220,Next=0,DoneAt=-1,FinishAt=-1,FollowAt=-1;
		FString SentName;
		double LastNameAttempt=-1;
		double NextResultDiagnostic=0;
		const bool bCheckRecall=FParse::Param(FCommandLine::Get(),TEXT("HALRecallProbe"));
		uint32 SawRecall=0, SawVictimCamera=0;
		void SetProbeName(AHALPlayerController* PC,const FString& Value)
		{ const double Now=FPlatformTime::Seconds(); if (SentName!=Value || Now-LastNameAttempt>.5) { SentName=Value; LastNameAttempt=Now; PC->SetName(Value); } }
		void Shot(const FString& Name)
		{
			if (FParse::Param(FCommandLine::Get(),TEXT("GF7Screenshot")))
			{ FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("GameFlow/GF7_20261105")/Name,true,true); }
		}
	public:
		FMatchLoopProbe(FAutomationTestBase* T,bool F,bool CheckFever=false,bool CheckFinish=false):Test(T),Four(F),bCheckFever(CheckFever),bCheckFinish(CheckFinish) {}
		void CheckBroadcast(UWorld* W, AHALPlayerController* PC, const FHALRoomData& D)
		{
			if (!D.Match.bComplete || D.Phase!=EHALRoomPhase::Results) { return; }
			const double Age=W->GetGameState()->GetServerWorldTimeSeconds()-D.Match.FinishedAt;
			for (TActorIterator<AHALVehicleRecall> It(W); It; ++It)
			{ if (It->IsFinalImpact()) { FinalContactSeen=D.RoundId; } }
			const auto Capture=[&](const TCHAR* Stage)
			{
				if (!GUsingNullRHI && FParse::Param(FCommandLine::Get(),TEXT("HALFinishShots")))
				{
					const auto File=FString::Printf(TEXT("MatchFinish/R%u_%s.png"),D.RoundId,Stage);
					FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/File),true,false);
				}
			};
			if (FinalContactSeen==D.RoundId && ImpactShotRound!=D.RoundId && Age>=.08 && Age<.30)
			{ ImpactShotRound=D.RoundId; Capture(TEXT("Impact")); }
			TArray<UUserWidget*> Widgets;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W,Widgets,UHALMatchFinishWidget::StaticClass(),false);
			for (auto* Widget:Widgets)
			{
				auto* Finish=CastChecked<UHALMatchFinishWidget>(Widget);
				if (Finish->GetOwningPlayer()!=PC || !Finish->IsVisible() || Finish->GetScreenView().RoundId!=D.RoundId) { continue; }
				if (Age>.86 && Age<1.31 && FinishBanner!=D.RoundId) { FinishBanner=D.RoundId; Capture(TEXT("Banner")); }
				if (Age>2.25 && FinishBoard!=D.RoundId)
				{
					const int32 Models=D.Match.RankedPlayers.FilterByPredicate([](const auto& P){return P.bWinner;}).Num();
					if (!GUsingNullRHI)
					{
						TActorIterator<AHALChampionStudio> Rig(W);
						if (!Rig || !Rig->GetTarget() || !Finish->IsChampionModelVisible())
						{
							if (Age>8.)
							{
								Test->AddError(FString::Printf(TEXT("Champion portrait unavailable: studio=%d meshesReady=%d visible=%d"),bool(Rig),Rig && Rig->AreCarsReady(),Finish->IsChampionModelVisible()));
								FinishBoard=D.RoundId; BoardCaptureAge=Age; Capture(TEXT("MissingPortrait"));
							}
							continue;
						}
						const auto& ModelsInShot=Rig->FindComponentByClass<USceneCaptureComponent2D>()->ShowOnlyComponents;
						Test->TestEqual(TEXT("Each tied champion has a model in the shared local shot"),ModelsInShot.Num(),Models);
						if (!ModelsInShot.IsEmpty() && ModelsInShot[0].IsValid()) { BoardCarRotation=ModelsInShot[0]->GetComponentQuat(); }
						TArray<FColor> Pixels;
						Rig->GetTarget()->GameThread_GetRenderTargetResource()->ReadPixels(Pixels);
						const bool HasForeground=Pixels.ContainsByPredicate([](FColor C){ return C.A<32 && FMath::Max3(C.R,C.G,C.B)>36; });
						Test->TestTrue(TEXT("Rendered portrait has lit foreground on transparent backdrop"),HasForeground && !Pixels.IsEmpty() && Pixels[0].A>240);
						Test->TestTrue(TEXT("Studio and image belong only to this peer"),Rig->GetOwner()==PC && !Rig->GetIsReplicated() && !Rig->GetActorEnableCollision());
					}
					BroadcastReturn=Cast<UButton>(Finish->GetDefaultFocusTarget_Implementation());
					Test->TestEqual(TEXT("Only host has a return control"),BroadcastReturn.IsValid(),Host);
					Test->TestTrue(TEXT("HUD and finish share the authoritative clock"),FMath::Abs(Finish->Elapsed()-Age)<.12);
					FinishBoard=D.RoundId; BoardCaptureAge=Age; Capture(TEXT("Standings"));
				}
				if (Age-BoardCaptureAge>1.4 && FinishBoard==D.RoundId && FinishTurn!=D.RoundId)
				{
					if (!GUsingNullRHI)
					{
						TActorIterator<AHALChampionStudio> Rig(W);
						const auto* CaptureCamera=Rig?Rig->FindComponentByClass<USceneCaptureComponent2D>():nullptr;
						const auto* Model=CaptureCamera && !CaptureCamera->ShowOnlyComponents.IsEmpty()?CaptureCamera->ShowOnlyComponents[0].Get():nullptr;
						Test->TestTrue(TEXT("Visible champion turns between frames"),Model && Model->GetComponentQuat().AngularDistance(BoardCarRotation)>.04);
					}
					FinishTurn=D.RoundId; Capture(TEXT("Turn"));
				}
			}
		}
		void CheckFeverHUD(UWorld* World, AHALPlayerController* PC, const FHALRoomData& Room)
		{
			if (!Room.Match.IsFeverActive() || BadgeRound==Room.RoundId) { return; }
			TArray<UUserWidget*> Widgets;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World,Widgets,UHALMatchHUDWidget::StaticClass(),false);
			for (UUserWidget* Widget : Widgets)
			{
				auto* HUD = CastChecked<UHALMatchHUDWidget>(Widget);
				if (HUD->GetOwningPlayer()!=PC || !HUD->IsVisible()) { continue; }
				const auto View = HUD->GetMatchView();
				if (!View.Match.IsFeverActive() || View.Match.FeverStartedAt != Room.Match.FeverStartedAt) { continue; }
				const bool ShowingBanner = FHALFeverNetworkTestAccess::Visible(HUD, true);
				if (ShowingBanner && BannerRound==Room.RoundId) { return; }
				if (!ShowingBanner && !FHALFeverNetworkTestAccess::Visible(HUD, false)) { continue; }
				Test->TestTrue(TEXT("Local Fever art follows both the entrance and persistent HUD state"), FHALFeverNetworkTestAccess::ArtVisible(*HUD));
				if (Four && Host && !PC->IsRoundSpectating()) { continue; }
				if (!ShowingBanner && !FHALFeverNetworkTestAccess::ArenaUsesFever(World,*View.Match.FeverDefinition)) { continue; }
				if (!ShowingBanner && !PC->IsRoundSpectating())
				{
					auto* Car = Cast<ATestVehiclePawn>(PC->GetPawn());
					if (!Car || !FMath::IsNearlyEqual(HUD->GetLocalUltimateEnergy().FullRechargeSeconds,
						Car->GetVehicleAbilityConfig().FullRechargeSeconds / View.Match.FeverDefinition->NaturalEnergyRateMultiplier)) { continue; }
				}
				if (ShowingBanner) { BannerRound=Room.RoundId; SeenFeverStart=Room.Match.FeverStartedAt; }
				else
				{
					Test->TestEqual(TEXT("Entrance shown before persistent badge"), BannerRound, Room.RoundId);
					Test->TestEqual(TEXT("One authoritative Fever timestamp throughout presentation"), SeenFeverStart, Room.Match.FeverStartedAt);
					const double RemainingAtStart = Room.Match.EndServerTime - Room.Match.FeverStartedAt;
					Test->TestTrue(TEXT("Correct trigger for initial player count"), Four
						? RemainingAtStart > View.Match.FeverDefinition->RemainingSeconds
						: FMath::IsNearlyEqual(RemainingAtStart,double(View.Match.FeverDefinition->RemainingSeconds),.4));
					BadgeRound=Room.RoundId;
				}
				const auto Kind = ShowingBanner ? TEXT("Banner") : TEXT("Badge");
				UE_LOG(LogTemp,Display,TEXT("Fever HUD %s Round=%u Seat=%d Spectator=%d Started=%.3f"),Kind,Room.RoundId,View.LocalNumber,PC->IsRoundSpectating(),Room.Match.FeverStartedAt);
				if (FParse::Param(FCommandLine::Get(),TEXT("HALFeverShots")))
				{
					const FString File = FString::Printf(TEXT("MatchFever/Fever_%dP_Seat%d_R%u_%s.png"),Four?4:2,View.LocalNumber,Room.RoundId,Kind);
					FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/File),true,false);
				}
				return;
			}
		}
		virtual bool Update() override
		{
			const double Now=FPlatformTime::Seconds();
			if (FinishAt>0) { return Now>=FinishAt; }
			if (Now>Deadline) { Test->AddError(FString::Printf(TEXT("GF7 timeout Four=%d Host=%d Action=%u Result=%u Departed=%d"),Four,Host,ActionRound,ObservedResult,Departed)); return true; }
			UWorld* W=nullptr; for (const auto& C:GEngine->GetWorldContexts()) { if (C.World() && C.World()->IsGameWorld()) { W=C.World(); break; } }
			if (!W) { return false; }
			if ((Final || Departed) && FHALWidgetExtensionTestAccess::IsEntryWorld(W))
			{ UE_LOG(LogTemp,Display,TEXT("GF7 probe complete Four=%d Host=%d Results=%u Forfeit=%d"),Four,Host,ObservedResult,Departed); FinishAt=Now+1; return false; }
			auto* S=W->GetGameState<AHALMatchGameState>(); auto* R=S?S->GetRoom():nullptr;
			if (!R || !R->GetData().bPracticeRoom) { return false; }
			AHALPlayerController* PC=nullptr; for (auto It=W->GetPlayerControllerIterator();It;++It)
			{ if (auto* C=Cast<AHALPlayerController>(It->Get()); C && C->IsLocalController()) { PC=C; break; } }
			auto* PS=PC?PC->GetPlayerState<AHALPlayerState>():nullptr;
			if (!PS || !PC->GetLocalPlayer() || (W->GetNetMode()==NM_Client && !PC->GetNetConnection()) || !PS->GetRoomData().PlayerKey.IsValid()) { return false; }
			if (!Known) { Host=W->GetNetMode()==NM_ListenServer; Known=true; }
			if (!Contract && FParse::Param(FCommandLine::Get(),TEXT("HALContractUI")))
			{ FHALWidgetExtensionTestAccess::Configure(W->GetGameInstance<UHALNetworkGameInstance>(),true); W->GetGameInstance<UHALNetworkGameInstance>()->ShowPracticeRoom(PC); Contract=true; }
			const auto D=R->GetData(); const auto Identity=PS->GetRoomData();
			if (bCheckFinish) { CheckBroadcast(W,PC,D); }
			if (bCheckRecall && (D.Phase==EHALRoomPhase::Playing || D.Phase==EHALRoomPhase::Results))
			{
				if (TActorIterator<AHALVehicleRecall> It(W); It && SawRecall!=D.RoundId)
				{
					Test->TestFalse(TEXT("Retired car is presentation-only on this peer"),It->GetActorEnableCollision() || It->GetIsReplicated());
					SawRecall=D.RoundId;
				}
				if (PC->IsWatchingElimination() && !PC->GetPawn() && Cast<ACameraActor>(PC->GetViewTarget())) { SawVictimCamera=D.RoundId; }
			}
			if (Host && !Configured)
			{
				// Only the spawned GameMode instance receives a transient copy; no BP/CDO/DA is changed.
				auto* Mode=W->GetAuthGameMode<AHALPracticeRoomGameMode>(); if (!Mode || !R->GetServerConfig()) { return false; }
				auto* C=DuplicateObject<UHALRoomConfig>(R->GetServerConfig(),Mode); C->SetFlags(RF_Transient); C->ClearFlags(RF_Public|RF_Standalone);
				C->MatchRules.DurationSeconds=Four?12:6; C->MatchRules.ResultsSeconds=3;
				if (bCheckFever)
				{
					if (!Test->TestNotNull(TEXT("Saved room profile references Fever"), C->MatchFever.Get())) { return true; }
					C->MatchRules.DurationSeconds=C->MatchFever->RemainingSeconds+(Four?30.f:6.f);
				}
				FindFProperty<FObjectProperty>(Mode->GetClass(),TEXT("RoomConfig"))->SetObjectPropertyValue_InContainer(Mode,C); Configured=true;
			}
			const auto OthersNamed=[&](const FString& Name)
			{ for (const auto& M:D.Members) { if (!M || (M!=PS && M->GetPlayerName()!=Name)) { return false; } } return true; };
			if (Final)
			{
				if (!Host) { SetProbeName(PC,TEXT("GF7_DONE")); }
				else if (D.Members.Num()==(Four?3:2) && OthersNamed(TEXT("GF7_DONE")))
				{ if (DoneAt<0) { DoneAt=Now+.5; } if (Now>=DoneAt) { PC->LeaveRoom(); } }
				return false;
			}
			if (D.Phase==EHALRoomPhase::Open)
			{
				if (D.RoundId)
				{
					Test->TestEqual(TEXT("Result observed before seamless return"),ObservedResult,D.RoundId);
					Test->TestTrue(TEXT("Copied value result retained in practice"),D.Match.bComplete && !D.Match.bActive && D.Match.RoundId==D.RoundId);
					if (D.RoundId==(Four?1:3)) { if (Host) { Test->TestTrue(TEXT("Host returned through the widget action"),ReturnRequested); } Final=true; return false; }
				}
				if (Now<Next || PC->IsRoomRequestPending()) { return false; } Next=Now+.15;
				if (Identity.Phase==EHALRoomPlayerPhase::Selecting)
				{
					static const FName ShowCars[]={TEXT("Car_05"),TEXT("Car_09"),TEXT("Car_08"),TEXT("Car_04")};
					const FName DesiredVehicle = bCheckFinish ? ShowCars[FMath::Clamp(Identity.Number-1,0,3)] : FName(Host ? TEXT("Car_03") : TEXT("Car_05"));
					if (Identity.VehicleId != DesiredVehicle) { PC->SelectRoomVehicle(DesiredVehicle); }
					else { PC->ConfirmRoomVehicle(); }
				}
				else if (Identity.Phase==EHALRoomPlayerPhase::Ready && PC->GetPawn() && PS->AreVehicleAbilitiesReady(Cast<ATestVehiclePawn>(PC->GetPawn())))
				{
					static const TCHAR* Names[]={TEXT("RIN"),TEXT("MOMO"),TEXT("NOVA"),TEXT("KAI")};
					const auto Ready=FString::Printf(TEXT("GF7_READY_%u"),D.RoundId);
					if (bCheckFinish) { SetProbeName(PC,Names[FMath::Clamp(Identity.Number-1,0,3)]); }
					else if (!Host) { SetProbeName(PC,Ready); }
					const bool AllReady=bCheckFinish?!D.Members.ContainsByPredicate([&](const auto& M)
					{ return !M || M->GetPlayerName()!=Names[FMath::Clamp(M->GetRoomData().Number-1,0,3)]; }):OthersNamed(Ready);
					if (Host && D.Members.Num()==(Four?4:2) && AllReady && R->CheckStart(PC)==EHALRoomResult::Accepted) { PC->RequestStartMatch(); }
				}
				return false;
			}
			if (D.Phase==EHALRoomPhase::Playing)
			{
				if (!D.Match.bActive || D.Match.bComplete) { return false; }
				if (FreshRound!=D.RoundId)
				{
					auto* A=PS->GetHALAbilitySystemComponent(); const auto* H=A->GetSet<UHALHealthAttributeSet>();
					if (!PC->GetPawn() || !H || !FMath::IsNearlyEqual(H->GetCurrentHP(),H->GetMaxHP()) || Identity.RoundLife!=EHALRoundLife::Alive) { return false; }
					Test->TestTrue(TEXT("Fresh full HP and source skills after each round"),PS->AreVehicleAbilitiesReady(Cast<ATestVehiclePawn>(PC->GetPawn())));
					Test->TestTrue(TEXT("Server deadline and current round identity"),D.Match.EndServerTime>0 && D.Match.RoundId==D.RoundId);
					FreshRound=D.RoundId;
				}
				if (bCheckFever) { CheckFeverHUD(W,PC,D); }
				const bool WaitForFever = bCheckFever && !Four && D.RoundId!=3;
				const bool SawBadge = BadgeRound==D.RoundId;
				const auto Playing=FString::Printf(TEXT("GF7_%s_%u"),bCheckFever && SawBadge ? TEXT("FEVER") : TEXT("PLAY"),D.RoundId);
				if (!Host && !Departed) { SetProbeName(PC,Playing); }
				if (Host && ActionRound!=D.RoundId && (!WaitForFever || SawBadge) && OthersNamed(Playing))
				{
					ActionRound=D.RoundId;
					for (const auto& Member:D.Members)
					{
						const int32 N=Member->GetRoomData().Number;
						const float HP=Four?(N==1?0:N==4?20:80):D.RoundId==1?(Member==PS?0:100):D.RoundId==2?50:0;
						if (bCheckFinish && HP==0 && Member->GetPawn())
						{
							TActorIterator<ABasicBallActor> Ball(W);
							FVehicleHitContext Hit; Hit.SourceActor=Ball?*Ball:nullptr; Hit.TargetActor=Member->GetPawn();
							Hit.TargetPhysicsBody=Cast<UPrimitiveComponent>(Hit.TargetActor->GetRootComponent());
							Hit.ImpactNormal=FVector::ForwardVector;
							Hit.ImpactPoint=Hit.TargetActor->GetActorLocation()+FVector(75,0,20);
							Test->TestTrue(TEXT("Server resolves the lethal ball contact"),FCombatResolver::ResolveVehicleHit(Hit,300.f,1.f).bResolved);
						}
						else
						{
							auto* ASC=Member->GetHALAbilitySystemComponent();
							// A spawn can overlap the live healing field. Cap the timed-tie fixture at its intended HP.
							if (bCheckFinish && (Four || D.RoundId==2) && HP>0.f) { ASC->SetNumericAttributeBase(UHALHealthAttributeSet::GetMaxHPAttribute(),HP); }
							ASC->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),HP);
						}
						if ((bCheckRecall || bCheckFinish) && HP==0 && Member->GetPawn())
						{
							FVehicleImpactAction Launch; Launch.EventSequence=100+N;
							Launch.DeltaVelocity=FVector(380,90,0); Launch.bMinimumUpwardSpeed=true; Launch.MinimumUpwardSpeed=470;
							Launch.bSetPlanarAngularVelocity=true; Launch.PlanarAngularVelocity=FVector(2.4,-1.6,0);
							auto* Move=Member->GetPawn()->FindComponentByClass<UArcadeVehicleMovementComponent>();
							Test->TestTrue(TEXT("Real killing launch accepted before the retirement batch"),Move && Move->QueueImpact(Launch));
						}
					}
				}
				if (Four && Host && PC->IsRoundSpectating())
				{
					if (!FollowingFour && PC->GetSpectatedPlayerNumber())
					{
						for (int32 I=0;I<4 && PC->GetSpectatedPlayerNumber()!=4;++I) { PC->CycleSpectatedPlayer(1); }
						if (PC->GetSpectatedPlayerNumber()==4)
						{ FollowingFour=true; FollowAt=Now+.4; if (PC->WantsRoomMenu()) { PC->ToggleRoomMenu(); } Shot(TEXT("GF7_NativeSpectator.png")); }
					}
					if (FollowingFour && Now>=FollowAt) { SetProbeName(PC,TEXT("GF7_FOLLOW4")); }
					const auto* Quitter=D.Match.Players.FindByPredicate([](const auto& P){return P.Number==4;});
					if (Quitter && Quitter->Life==EHALRoundLife::Forfeited && PC->GetSpectatedPlayerNumber()!=4 && PC->GetSpectatedPlayerNumber()>0)
					{
						Test->TestEqual(TEXT("Forfeit keeps remaining three connected"),D.Members.Num(),3);
						Test->TestTrue(TEXT("Spectator uses its own camera, not another Pawn"),Cast<ACameraActor>(PC->GetViewTarget())!=nullptr && !PC->GetPawn());
						Retargeted=true;
					}
				}
				if (Four && !Host && Identity.Number==4 && D.Host && D.Host->GetPlayerName()==TEXT("GF7_FOLLOW4"))
				{ Test->TestEqual(TEXT("Client departure occurs while match still playing"),D.Phase,EHALRoomPhase::Playing); Departed=true; PC->LeaveRoom(); }
				if (bCheckFever && Host && SawBadge && ActionRound==D.RoundId && (Four ? Retargeted : D.RoundId==2) && OthersNamed(Playing))
				{ FHALFeverNetworkTestAccess::ReachDeadline(W->GetAuthGameMode<AHALPracticeRoomGameMode>()); }
				return false;
			}
			if (D.Phase==EHALRoomPhase::Results && ObservedResult!=D.RoundId && Now>=NextResultDiagnostic)
			{
				NextResultDiagnostic=Now+1.;
				TArray<UUserWidget*> Visible,All; UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W,Visible,UHALPracticeRoomWidget::StaticClass(),true);
				UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W,All,UHALPracticeRoomWidget::StaticClass(),false);
				auto* Screen=Visible.IsEmpty()?nullptr:Cast<UHALPracticeRoomWidget>(Visible[0]);
				auto* Custom=Cast<UHALContractRoomWidget>(Screen); const auto* Mine=D.Match.Find(Identity.PlayerKey);
				const auto View=Screen?Screen->GetRoomView():FHALRoomView();
				UE_LOG(LogTemp,Display,TEXT("GF7 ResultsWait Host=%d Round=%u Mine=%d Life=%d Pawn=%s Camera=%s Visible=%d All=%d Screen=%s Owner=%s PC=%s Show=%d Complete=%d ContractSeen=%d ContractRound=%lld"),Host,D.RoundId,Mine!=nullptr,Mine?int32(Mine->Life):-1,*GetNameSafe(PC->GetPawn()),*GetNameSafe(PC->GetViewTarget()),Visible.Num(),All.Num(),*GetNameSafe(Screen),*GetNameSafe(Screen?Screen->GetOwningPlayer():nullptr),*GetNameSafe(PC),View.bShowResults,View.Match.bComplete,Custom?Custom->LastWasResults:false,Custom?Custom->LastMatch.RoundId:0);
			}
			if (D.Phase==EHALRoomPhase::Results && Host && ObservedResult==D.RoundId && ReturnAt>0 && Now>=ReturnAt)
			{
				ReturnAt=-1;
				if (auto* Screen=ResultScreen.Get())
				{ Test->TestTrue(TEXT("Results remain after the former automatic deadline"),S->GetServerWorldTimeSeconds()>=D.Match.ReturnServerTime);
					Test->TestTrue(TEXT("Finished match permits host return without test opt-in"),Screen->GetRoomView().bCanReturnToRoom);
					if (bCheckFinish && BroadcastReturn.IsValid()) { BroadcastReturn->OnClicked.Broadcast(); }
					else if (auto* Custom=Cast<UHALContractRoomWidget>(Screen)) { Custom->ReturnButton->OnClicked.Broadcast(); }
					else { Screen->ReturnToRoom(); }
					ReturnRequested=true; }
				return false;
			}
			if (D.Phase==EHALRoomPhase::Results && ObservedResult!=D.RoundId)
			{
				if (bCheckFinish && FinishTurn!=D.RoundId) { return false; }
				if (bCheckFinish)
				{
					Test->TestEqual(TEXT("The finish ribbon appeared before the board"),FinishBanner,D.RoundId);
					Test->TestEqual(TEXT("Only lethal terminal rounds slow the actual impact"),FinalContactSeen==D.RoundId,!Four && D.RoundId!=2);
				}
				const auto* Mine=D.Match.Find(Identity.PlayerKey); if (!Mine) { return false; }
				if (Mine->Life!=EHALRoundLife::Alive && (PC->GetPawn() || !Cast<ACameraActor>(PC->GetViewTarget()))) { return false; }
				TArray<UUserWidget*> Screens; UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W,Screens,UHALPracticeRoomWidget::StaticClass(),true);
				auto* Screen=Screens.IsEmpty()?nullptr:Cast<UHALPracticeRoomWidget>(Screens[0]); if (!Screen) { return false; }
				const auto View=Screen->GetRoomView(); if (!View.bShowResults || !View.Match.bComplete) { return false; }
				if (bCheckFever)
				{
					Test->TestFalse(TEXT("Fever retires at results"), D.Match.IsFeverActive());
					Test->TestEqual(TEXT("Expected per-round Fever latch"), D.Match.FeverStartedAt>=0., Four || D.RoundId!=3);
					if (D.Match.FeverStartedAt>=0.) { Test->TestEqual(TEXT("Local HUD, arena and owner rate reached Fever together"), BadgeRound, D.RoundId); }
				}
				if (Contract)
				{ auto* Custom=Cast<UHALContractRoomWidget>(Screen); if (!Custom || !Custom->LastWasResults || Custom->LastMatch.RoundId!=D.RoundId) { return false; }
					Test->TestTrue(TEXT("Designer event receives structured result without native layout"),Screen->UsesDesignerLayout() && Custom->LastMatch.bComplete); }
				const auto Expected=Four?EHALMatchEndReason::TimeExpired:D.RoundId==1?EHALMatchEndReason::LastSurvivor:D.RoundId==2?EHALMatchEndReason::TimeExpired:EHALMatchEndReason::SharedVictory;
				Test->TestEqual(TEXT("Expected authoritative end reason"),D.Match.Reason,Expected);
				if (bCheckRecall && (Four || D.RoundId!=2))
				{
					Test->TestEqual(TEXT("Peer saw the recall before results"),SawRecall,D.RoundId);
					if (Mine->Life==EHALRoundLife::Eliminated)
					{ Test->TestEqual(TEXT("Victim camera held after gameplay retirement"),SawVictimCamera,D.RoundId); }
				}
				int32 Winners=0; for (const auto& P:D.Match.Players) { if (P.bWinner) { ++Winners; } }
				Test->TestEqual(TEXT("Correct winner count including shared final deaths"),Winners,Four?2:D.RoundId==1?1:2);
				Test->TestEqual(TEXT("Full ranked snapshot replicates with the result"),D.Match.RankedPlayers.Num(),D.Match.Players.Num());
				int32 RankedWinners=0,PreviousRank=0;
				for (const auto& P:D.Match.RankedPlayers)
				{
					const auto* Original=D.Match.Find(P.PlayerKey);
					Test->TestTrue(TEXT("Ranked identity matches immutable participant data"),Original && Original->Number==P.Number && Original->FinalRank==P.FinalRank && Original->bWinner==P.bWinner && Original->HP==P.HP && Original->EliminationBatch==P.EliminationBatch);
					Test->TestTrue(TEXT("Received ranks are complete and ordered"),P.FinalRank>0 && P.FinalRank>=PreviousRank);
					PreviousRank=P.FinalRank; RankedWinners+=P.bWinner;
				}
				Test->TestEqual(TEXT("Ranked snapshot carries every shared winner"),RankedWinners,Winners);
				Test->TestFalse(TEXT("Results prohibit damage"),HALGameFlow::Permissions(W,PC->GetPawn()).bDamage);
				Test->TestFalse(TEXT("Results cannot cycle spectator"),View.bCanCycleSpectator);
				if (!Host) { Test->TestFalse(TEXT("Client cannot finish host's results screen early"),View.bCanReturnToRoom); }
				if (Four && Host) { Test->TestTrue(TEXT("Follow target quit automatically retargeted"),Retargeted); }
				if (Host) { ResultScreen=Screen; ReturnAt=Now+D.Match.Rules.ResultsSeconds+1.5; }
				ObservedResult=D.RoundId; Shot(FString::Printf(TEXT("GF7_Results_%s_%u.png"),Host?TEXT("Host"):TEXT("Client"),D.RoundId));
				UE_LOG(LogTemp,Display,TEXT("GF7 result verified Four=%d Host=%d Round=%u Reason=%d Winners=%d Designer=%d"),Four,Host,D.RoundId,int32(D.Match.Reason),Winners,Contract);
			}
			return false;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALThreeRoundMatchNetworkTest,"HAL.NetworkSmoke.GameFlow.GF7.ThreeRoundMatch",EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALThreeRoundMatchNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FMatchLoopProbe>(this,false)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFourPlayerMatchNetworkTest,"HAL.NetworkSmoke.GameFlow.GF7.FourPlayerForfeitSpectator",EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALFourPlayerMatchNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FMatchLoopProbe>(this,true)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFinishDuelNetworkTest,"HAL.NetworkSmoke.MatchFinish.Duel",EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALFinishDuelNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FMatchLoopProbe>(this,false,false,true)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFinishFourNetworkTest,"HAL.NetworkSmoke.MatchFinish.Spectator",EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALFinishFourNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FMatchLoopProbe>(this,true,false,true)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFeverDuelNetworkTest,"HAL.NetworkSmoke.MatchFever.Duel",EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALFeverDuelNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FMatchLoopProbe>(this,false,true)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFeverFinalistsNetworkTest,"HAL.NetworkSmoke.MatchFever.FinalistsAndSpectator",EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALFeverFinalistsNetworkTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FMatchLoopProbe>(this,true,true)); return true; }
#endif
