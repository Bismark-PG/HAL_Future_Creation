// Copyright Epic Games, Inc. All Rights Reserved.

#include "HALPlayerController.h"
#include "HALDrivingControls.h"
#include "HALDrivingMenuWidget.h"
#include "HALVehicleTestPlayerController.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "HALSpecialBall.h"
#include "HALBlackHoleBall.h"
#include "HALMeteorBall.h"
#include "HALTimedBombBall.h"
#include "HALHomingBall.h"
#include "HALImpactAttributeSet.h"
#include "HALImpactReceiverComponent.h"
#include "HALImpactImmunityEffects.h"

#include "ArcadeVehicleMovementComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "HALMatchGameMode.h"
#include "HALPracticeRoomGameMode.h"
#include "HALMatchGameState.h"
#include "HALMatchAudio.h"
#include "HALSlipperyTrail.h"
#include "HALNetworkGameInstance.h"
#include "HALDebugHUDWidget.h"
#include "HALMatchHUDWidget.h"
#include "HALIncomingBallWidget.h"
#include "HALCameraDebugWidget.h"
#include "HALRoomComponent.h"
#include "HALPlayerState.h"
#include "HALDynamicCameraComponent.h"
#include "HALDebugSettings.h"
#include "BasicBallActor.h"
#include "HALBallPresentationComponent.h"
#include "TestVehiclePawn.h"
#include "EngineUtils.h"
#include "HALAbilitySystemComponent.h"
#include "HALCombatAttributeSet.h"
#include "HALGameplayTags.h"
#include "VehicleHealthComponent.h"
#include "Components/InputComponent.h"
#include "InputCoreTypes.h"

AHALPlayerController::AHALPlayerController()
{
	bAutoManageActiveCameraTarget = true;
}
bool AHALPlayerController::GetAudioListenerAttenuationOverridePosition(FVector& OutLocation) const
{
	if (const auto* Car=Cast<ATestVehiclePawn>(GetPawn()); Car && GetViewTarget()==Car)
	{
		OutLocation=Car->GetActorLocation();
		return true;
	}
	return Super::GetAudioListenerAttenuationOverridePosition(OutLocation);
}

void AHALPlayerController::ClientPrivateMatchSound_Implementation(APawn* Recipient, EHALMatchSound Sound, float Volume)
{
	if (GetPawn()==Recipient) { HALSound::Private(Recipient,Sound,Volume); }
}

void AHALPlayerController::ClientBallFlightChange_Implementation(ABasicBallActor* Ball, const FHALBallFlightSample& Sample)
{
	if (IsValid(Ball) && GetNetMode() == NM_Client) { Ball->GetBallPresentation()->ReceiveFlight(Sample); }
}

void AHALPlayerController::ClientBallCaptureStart_Implementation(ABasicBallActor* Ball, AActor* Holder, uint32 Sequence, const FHALBallCaptureStart& Start)
{
	if (IsValid(Ball) && GetNetMode() == NM_Client) { Ball->ReceiveConfirmedCapture(Holder, Sequence, Start); }
}

void AHALPlayerController::ClientBallCaptureMotion_Implementation(ABasicBallActor* Ball, const FHALBallRelativePose& FirstPose, const FHALBallCaptureStart& Start)
{
	if (!IsValid(Ball) || GetNetMode() != NM_Client) { return; }
	Ball->GetBallPresentation()->ReceiveRelativePose(FirstPose);
	// The one-shot sample can arrive while the reliable grip notice is waiting for retransmission.
	Ball->ReceiveConfirmedCapture(FirstPose.Holder, FirstPose.StateSequence, Start);
}

void AHALPlayerController::ClientSlipperyTrailPoints_Implementation(AHALSlipperyTrail* Trail, int32 FirstIndex, const TArray<FHALSlipperyTrailPoint>& Points)
{
	if (IsValid(Trail) && IsNetMode(NM_Client)) { Trail->ReceiveTrailPoints(FirstIndex, Points); }
}

void AHALPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	InputComponent->BindKey(EKeys::F6,IE_Pressed,this,&ThisClass::HALDriveTuner);
	InputComponent->BindKey(EKeys::F5,IE_Pressed,this,&ThisClass::HALDriveCompare);
#endif
#if WITH_EDITOR
	InputComponent->BindKey(EKeys::F7,IE_Pressed,this,&ThisClass::HALCameraTuner);
#endif
	BindLocalMenuKeys();
}
void AHALPlayerController::BindLocalMenuKeys()
{
	InputComponent->BindKey(EKeys::Tab,IE_Pressed,this,&ThisClass::HandleRoomMenuTab);
	InputComponent->BindKey(EKeys::Escape,IE_Pressed,this,&ThisClass::ToggleRoomMenu);
	InputComponent->BindKey(EKeys::Gamepad_Special_Right,IE_Pressed,this,&ThisClass::ToggleRoomMenu);
	InputComponent->BindKey(EKeys::Gamepad_DPad_Up,IE_Pressed,this,&ThisClass::TogglePracticeDrivingMode).bConsumeInput=false;
}
void AHALPlayerController::TogglePracticeDrivingMode()
{
	const auto* State = GetWorld()->GetGameState<AHALMatchGameState>();
	auto* Car = GetPawn<ATestVehiclePawn>();
	if (!IsLocalController() || !State || !State->GetRoom()->GetData().bPracticeRoom
		|| State->GetRoom()->GetData().Phase != EHALRoomPhase::Open || WantsRoomMenu()
		|| !Car || !Car->IsLocalInputInitialized()) { return; }
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (IsDriveTunerEditing()) { return; }
#endif
#if WITH_EDITOR
	if (IsCameraTunerOpen()) { return; }
#endif
	if (auto* Driving = UHALDrivingControls::For(this)) { Driving->Toggle(); }
}
void AHALPlayerController::HandleRoomMenuTab()
{
	if (!IsInputKeyDown(EKeys::LeftAlt) && !IsInputKeyDown(EKeys::RightAlt)) { ToggleRoomMenu(); }
}
bool AHALPlayerController::WantsRoomMenu() const
{
	if (IsRoundSpectating()) { return bRoomMenuOpen; }
	const auto* PS = GetPlayerState<AHALPlayerState>();
	return !PS || PS->GetRoomData().Phase != EHALRoomPlayerPhase::Ready || !PS->GetRoomData().ReadyAvatar || bRoomMenuOpen;
}
void AHALPlayerController::ToggleRoomMenu()
{
	if (!IsLocalController() || !GetLocalPlayer()) { return; }
	if (LocalDrivingMenu) { CloseLocalDrivingMenu(true); return; }
	const auto* S = GetWorld() ? GetWorld()->GetGameState<AHALMatchGameState>() : nullptr;
	if (!S) { return; }
	if (!S->GetRoom()->GetData().bPracticeRoom)
	{
		OpenLocalDrivingMenu();
		return;
	}
	const auto* PS = GetPlayerState<AHALPlayerState>();
	if (PS && PS->GetRoomData().Phase == EHALRoomPlayerPhase::Ready)
	{
		const auto Phase=S->GetRoom()->GetData().Phase;
		if (Phase==EHALRoomPhase::Open || Phase==EHALRoomPhase::Playing)
		{
			bRoomMenuOpen = !bRoomMenuOpen;
			RefreshRoomUI();
		}
	}
}

void AHALPlayerController::OpenLocalDrivingMenu()
{
	auto* Menu = CreateWidget<UHALDrivingMenuWidget>(this, UHALDrivingMenuWidget::StaticClass());
	if (!Menu || !Menu->AddToPlayerScreen(300)) { return; }
	LocalDrivingMenu = Menu;
	if (auto* TestPC = Cast<AHALVehicleTestPlayerController>(this)) { TestPC->FinishCameraNavigation(); }
	bCursorBeforeDrivingMenu = bShowMouseCursor;
	if (const auto User = GetLocalPlayer()->GetSlateUser()) { FocusBeforeDrivingMenu = User->GetFocusedWidget(); }
	if (auto* Vehicle = GetPawn<ATestVehiclePawn>()) { Vehicle->SetMenuInputActive(true); }
	bShowMouseCursor = true;
	FInputModeUIOnly Mode;
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock).SetWidgetToFocus(Menu->InitialFocus());
	SetInputMode(Mode);
	Menu->FocusMenu();
}

void AHALPlayerController::CloseLocalDrivingMenu(bool bRestoreInput)
{
	if (!LocalDrivingMenu) { return; }
	LocalDrivingMenu->RemoveFromParent();
	LocalDrivingMenu = nullptr;
	if (bRestoreInput && GetLocalPlayer())
	{
		bShowMouseCursor = bCursorBeforeDrivingMenu;
		if (bShowMouseCursor)
		{
			FInputModeGameAndUI Mode;
			Mode.SetHideCursorDuringCapture(false).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock)
				.SetWidgetToFocus(FocusBeforeDrivingMenu.Pin());
			SetInputMode(Mode);
		}
		else { SetInputMode(FInputModeGameOnly()); }
		FlushPressedKeys();
		if (auto* Vehicle = GetPawn<ATestVehiclePawn>()) { Vehicle->SetMenuInputActive(false); }
	}
	FocusBeforeDrivingMenu.Reset();
}

void AHALPlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (IsLocalController())
	{
		GetWorldTimerManager().SetTimer(RoundReadyTimer,this,&ThisClass::PollRoundReadiness,.1f,true);
		if (auto* State = GetWorld()->GetGameState<AHALMatchGameState>())
		{ State->GetRoom()->OnRoomChanged.AddDynamic(this,&ThisClass::RefreshRoomUI); }
		if (UHALNetworkGameInstance* Network = GetGameInstance<UHALNetworkGameInstance>())
		{
			Network->ShowMatchLobby(this);
		}
		RefreshRoomUI();
		CreateLocalDebugWidgets();
		EnsureMatchHUD();
		// Local-only doodle overlay; the ball's presentation ensures it too, whichever of the two arrives first.
		UHALIncomingBallHUDSubsystem::EnsureForWorld(GetWorld());
	}
}
void AHALPlayerController::CreateLocalDebugWidgets()
{
#if !UE_BUILD_SHIPPING
	if (GetLocalPlayer() && !DebugHUD && !GetWorld()->bIsTearingDown)
	{
		DebugHUD = CreateWidget<UHALDebugHUDWidget>(this, UHALDebugHUDWidget::StaticClass());
		if (DebugHUD)
		{
			DebugHUD->SetPositionInViewport(FVector2D(12.0f, 12.0f));
			DebugHUD->AddToPlayerScreen(100);
		}
		CameraDebugHUD = CreateWidget<UHALCameraDebugWidget>(this,UHALCameraDebugWidget::StaticClass());
		if (CameraDebugHUD)
		{
			CameraDebugHUD->SetAnchorsInViewport(FAnchors(0,0,1,1));
			CameraDebugHUD->SetVisibility(ESlateVisibility::HitTestInvisible);
			CameraDebugHUD->AddToPlayerScreen(105);
		}
	}
#endif
}

void AHALPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	CloseLocalDrivingMenu(false);
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	EndDriveTuning(false);
#endif
#if WITH_EDITOR
	CloseCameraTuner(false);
#endif
	RemoveMatchHUD();
	ClearRoundSpectator();
	GetWorldTimerManager().ClearTimer(RoundReadyTimer);
	if (auto* State = GetWorld() ? GetWorld()->GetGameState<AHALMatchGameState>() : nullptr)
	{ State->GetRoom()->OnRoomChanged.RemoveDynamic(this,&ThisClass::RefreshRoomUI); }
	if (CameraDebugHUD) { CameraDebugHUD->RemoveFromParent(); CameraDebugHUD = nullptr; }
#if !UE_BUILD_SHIPPING
	for (const auto& Entry : DebugImpactImmuneTargets)
	{
		if (auto* ASC = Entry.Key.Get())
		{
			ASC->RemoveActiveGameplayEffect(Entry.Value);
		}
	}
	DebugImpactImmuneTargets.Empty();
#endif
	if (DebugHUD)
	{
		DebugHUD->RemoveFromParent();
		DebugHUD = nullptr;
	}
	Super::EndPlay(EndPlayReason);
}

void AHALPlayerController::HALCameraReset()
{
	if (IsLocalController() && GetPawn())
	{ if (auto* Camera = GetPawn()->FindComponentByClass<UHALDynamicCameraComponent>()) { Camera->ResetCamera(); } }
}
void AHALPlayerController::HALCameraStatus()
{
	if (!IsLocalController() || !GetPawn()) { return; }
	if (const auto* Camera = GetPawn()->FindComponentByClass<UHALDynamicCameraComponent>())
	{
		const auto& F = Camera->GetDebugFrame();
		UE_LOG(LogTemp,Display,TEXT("HAL Camera: Pawn=%s Valid=%d Dynamic=%d FOV=%.2f Distance=%.2f GoalDistance=%.2f OwnScreen=%.4f/%.4f Manual=%.4f/%.4f PrimaryCandidates=%d Hard=%d"),
			*GetNameSafe(GetPawn()),F.bValid,F.bDynamic,F.View.FOV,F.Distance,F.DesiredDistance,F.OwnScreen.X,F.OwnScreen.Y,
			F.ManualOffset.X,F.ManualOffset.Y,F.MainBallCandidates,F.bHardLimited);
	}
}

void AHALPlayerController::RequestStartMatch()
{
	if (const auto* State = GetWorld() ? GetWorld()->GetGameState<AHALMatchGameState>() : nullptr; State && State->GetRoom()->IsEnabled())
	{ SubmitRoomAction(EHALRoomAction::Start); return; }
	if (!IsLocalController())
	{
		return;
	}

	if (HasAuthority())
	{
		if (AHALMatchGameMode* MatchMode = GetWorld()->GetAuthGameMode<AHALMatchGameMode>())
		{
			MatchMode->TryStartMatch(this);
		}
	}
	else
	{
		ServerRequestStartMatch();
	}
}

void AHALPlayerController::SelectRoomVehicle(FName Id) { SubmitRoomAction(EHALRoomAction::SelectVehicle,Id); }
void AHALPlayerController::ConfirmRoomVehicle() { SubmitRoomAction(EHALRoomAction::ConfirmVehicle); }
void AHALPlayerController::CancelRoomConfirmation() { SubmitRoomAction(EHALRoomAction::CancelConfirmation); }
void AHALPlayerController::SubmitRoomAction(EHALRoomAction Action, FName Id)
{
	if (!IsLocalController() || IsRoomRequestPending()) { return; }
	const auto* PS = GetPlayerState<AHALPlayerState>();
	if (PS)
	{
		if (Action == EHALRoomAction::ConfirmVehicle) { bRoomMenuOpen = false; }
		bRoomRequestAwaitingReply = true; RoomRequestTime = FPlatformTime::Seconds();
		ServerRoomAction(Action,Id,PS->GetRoomData().SelectionRevision);
	}
}
void AHALPlayerController::ServerRoomAction_Implementation(EHALRoomAction Action, FName Id, uint32 Revision)
{
	auto* Mode = GetWorld()->GetAuthGameMode<AHALMatchGameMode>();
	const auto Result = Mode ? Mode->HandleRoomAction(this,Action,Id,Revision) : EHALRoomResult::Inactive;
	const auto* PS = GetPlayerState<AHALPlayerState>();
	ClientRoomResult(Result,PS ? PS->GetRoomData().SelectionRevision : 0);
}
void AHALPlayerController::ClientRoomResult_Implementation(EHALRoomResult Result, uint32 Revision)
{ bRoomRequestAwaitingReply = false; RoomReplyRevision = Revision; LastRoomResult = Result; OnRoomRequestCompleted.Broadcast(Result); }
bool AHALPlayerController::IsRoomRequestPending() const
{
	if (FPlatformTime::Seconds()-RoomRequestTime > 5) { return false; }
	const auto* PS = GetPlayerState<AHALPlayerState>();
	return bRoomRequestAwaitingReply || (PS && PS->GetRoomData().SelectionRevision < RoomReplyRevision);
}
void AHALPlayerController::RefreshRoomUI()
{
	const auto* S = GetWorld() ? GetWorld()->GetGameState<AHALMatchGameState>() : nullptr;
	if (IsLocalController() && !IsActorBeingDestroyed() && !GetWorld()->bIsTearingDown && S && S->GetRoom()->GetData().bPracticeRoom)
	{
		CloseLocalDrivingMenu(true);
		if (auto* GI = GetGameInstance<UHALNetworkGameInstance>()) { GI->ShowPracticeRoom(this); EnsureMatchHUD(); }
	}
}

void AHALPlayerController::EnsureMatchHUD()
{
	if (const auto* GI=GetGameInstance<UHALNetworkGameInstance>(); GI && GI->RoomOwnsMatchHUD(this))
	{ RemoveMatchHUD(); return; }
	if (MatchHUD || !IsLocalController() || !GetLocalPlayer() || !GetWorld() || GetWorld()->bIsTearingDown) { return; }
	UClass* WidgetClass=MatchHUDClass.Get();
	if (!WidgetClass || WidgetClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists)) { WidgetClass=UHALMatchHUDWidget::StaticClass(); }
	MatchHUD=CreateWidget<UHALMatchHUDWidget>(this,WidgetClass);
	if (MatchHUD)
	{
		MatchHUD->SetAnchorsInViewport(FAnchors(0,0,1,1));
		MatchHUD->SetVisibility(ESlateVisibility::HitTestInvisible);
		MatchHUD->AddToPlayerScreen(10);
	}
}
void AHALPlayerController::RemoveMatchHUD()
{
	if (MatchHUD) { MatchHUD->RemoveFromParent(); MatchHUD=nullptr; }
}
void AHALPlayerController::ClientRoomSelectionView_Implementation(FVector Location, FRotator Rotation)
{
	SetInitialLocationAndRotation(Location,Rotation); SetViewTarget(this);
}
void AHALPlayerController::ClientReturnToMainMenuWithTextReason_Implementation(const FText& Reason)
{
	if (auto* GI = GetGameInstance<UHALNetworkGameInstance>())
	{
		const bool bHostClosed = Reason.ToString() == HALMenuFeedback::HostClosedReason;
		GI->ReturnToEntry(Reason, bHostClosed ? EHALRoomNotice::HostClosed : EHALRoomNotice::Disconnected);
	}
	else { Super::ClientReturnToMainMenuWithTextReason_Implementation(Reason); }
}
void AHALPlayerController::LeaveRoom()
{
	if (!IsLocalController()) { return; }
	if (auto* Mode = GetWorld()->GetAuthGameMode<AHALPracticeRoomGameMode>()) { Mode->ReturnRoomToEntry(this); }
	else if (auto* GI = GetGameInstance<UHALNetworkGameInstance>()) { GI->ReturnToEntry(FText::FromString(TEXT("Left the room.")), EHALRoomNotice::None); }
}
void AHALPlayerController::HALRoomStatus()
{
	const auto* State = GetWorld() ? GetWorld()->GetGameState<AHALMatchGameState>() : nullptr;
	const auto* PS = GetPlayerState<AHALPlayerState>();
	if (!IsLocalController() || !State || !PS) { return; }
	const auto& R = State->GetRoom()->GetData(); const auto& P = PS->GetRoomData();
	UE_LOG(LogTemp,Display,TEXT("HAL Room: Phase=%d Profile=%d Players=%d Min=%d Max=%d Round=%u Seat=%d Number=%d Vehicle=%s PlayerPhase=%d Selection=%u LastResult=%d"),
		int32(R.Phase),int32(R.Rules.Profile),R.Members.Num(),R.Rules.MinimumPlayers(),R.Rules.MaximumPlayers(),R.RoundId,
		P.Seat,P.Number,*P.VehicleId.ToString(),int32(P.Phase),P.SelectionRevision,int32(LastRoomResult));
}

void AHALPlayerController::HALStartMatch()
{
	RequestStartMatch();
}

void AHALPlayerController::HALMatchStatus()
{
	const AHALMatchGameState* MatchState = GetWorld()->GetGameState<AHALMatchGameState>();
	const TCHAR* PhaseName = !MatchState ? TEXT("Unavailable")
		: MatchState->GetMatchPhase() == EHALMatchPhase::Playing ? TEXT("Playing") : MatchState->GetMatchPhase() == EHALMatchPhase::Finished ? TEXT("Finished") : TEXT("WaitingForPlayers");
	const FString Status = FString::Printf(
		TEXT("HAL Match: Local=%d Authority=%d Pawn=%s PlayerId=%d Phase=%s"),
		IsLocalController() ? 1 : 0,
		HasAuthority() ? 1 : 0,
		*GetNameSafe(GetPawn()),
		PlayerState ? PlayerState->GetPlayerId() : INDEX_NONE,
		PhaseName);
	UE_LOG(LogTemp, Display, TEXT("%s"), *Status);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Cyan, Status);
	}
}

void AHALPlayerController::HALNetMetrics()
{
	const ATestVehiclePawn* Vehicle = Cast<ATestVehiclePawn>(GetPawn());
	const UArcadeVehicleMovementComponent* Movement = Vehicle
		? Vehicle->FindComponentByClass<UArcadeVehicleMovementComponent>() : nullptr;
	const FString Status = FString::Printf(TEXT("HAL Net: Pawn=%s Local=%d PhysicsFrame=%d ResimRuns=%d"),
		*GetNameSafe(Vehicle), IsLocalController() ? 1 : 0,
		Movement ? Movement->GetLastPhysicsFrame() : INDEX_NONE,
		Movement ? Movement->GetResimulationRunCount() : 0);
	UE_LOG(LogTemp, Display, TEXT("%s"), *Status);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Cyan, Status);
	}
}

void AHALPlayerController::ServerRequestStartMatch_Implementation()
{
	if (AHALMatchGameMode* MatchMode = GetWorld()->GetAuthGameMode<AHALMatchGameMode>())
	{
		MatchMode->TryStartMatch(this);
	}
}

void AHALPlayerController::HALGASStatus()
{
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		const UVehicleHealthComponent* Health = It->FindComponentByClass<UVehicleHealthComponent>();
		if (!Health) { continue; }
		const UHALAbilitySystemComponent* ASC = Health->GetBoundAbilitySystem();
		const UHALCombatAttributeSet* Combat = ASC ? ASC->GetSet<UHALCombatAttributeSet>() : nullptr;
		const APawn* VehiclePawn = Cast<APawn>(*It);
		const APlayerState* State = VehiclePawn ? VehiclePawn->GetPlayerState() : nullptr;
		FString Status = FString::Printf(
			TEXT("HAL GAS: Vehicle=%s PlayerId=%d Owner=%s Avatar=%s Authority=%d Ready=%d HP=%.1f MaxHP=%.1f Mode=%s"),
			*GetNameSafe(*It), State ? State->GetPlayerId() : INDEX_NONE, *GetNameSafe(ASC ? ASC->GetOwnerActor() : nullptr),
			*GetNameSafe(ASC ? ASC->GetAvatarActor() : nullptr), It->HasAuthority() ? 1 : 0,
			Health->IsHealthReady() ? 1 : 0, Health->GetCurrentHP(), Health->GetMaxHP(),
			!ASC ? TEXT("Unavailable") : ASC->ReplicationMode == EGameplayEffectReplicationMode::Mixed
				? TEXT("Mixed") : ASC->ReplicationMode == EGameplayEffectReplicationMode::Minimal ? TEXT("Minimal") : TEXT("Full"));
		Status += FString::Printf(TEXT(" CombatReady=%d CombatVersion=%d Attack=%.2f OutDelta=%.2f Taken=%.2f DamageImmune=%d"),
			ASC && ASC->IsCombatInitialized() ? 1 : 0, ASC ? int32(ASC->GetCombatConfigVersion()) : -1,
			Combat ? Combat->GetAttackPower() : 0.0f, Combat ? Combat->GetOutputMultiplierDelta() : 0.0f,
			Combat ? Combat->GetDamageTakenMultiplier() : 0.0f,
			ASC && ASC->HasMatchingGameplayTag(HALGameplayTags::State_Combat_DamageImmune) ? 1 : 0);
		const UHALImpactAttributeSet* Impact = ASC ? ASC->GetSet<UHALImpactAttributeSet>() : nullptr;
		const UHALImpactReceiverComponent* Receiver = It->FindComponentByClass<UHALImpactReceiverComponent>();
		const FHALImpactSummary Last = Receiver ? Receiver->GetLastImpact() : FHALImpactSummary();
		Status += FString::Printf(TEXT(" ImpactReady=%d ImpactVersion=%d Reduction=%.0f ImpactImmune=%d LastTier=%d->%d Drop=%d ImpactFrame=%d"),
			ASC && ASC->IsImpactInitialized(), Receiver ? int32(Receiver->GetConfiguration().Version) : -1,
			Impact ? Impact->GetTierReduction() : 0, ASC && ASC->HasMatchingGameplayTag(HALGameplayTags::State_Combat_ImpactImmune),
			int32(Last.SourceTier), int32(Last.EffectiveTier), Last.bBallDropped, Last.ServerPhysicsFrame);
		const auto Energy = ASC ? ASC->GetUltimateEnergyView() : FHALUltimateEnergyView();
		if (Energy.Cost > 0)
		{
			Status += FString::Printf(TEXT(" UltimateEnergy=%.2f UltimateCost=%.0f UltimateReady=%d FullRechargeSeconds=%.2f"),
				Energy.Energy, Energy.Cost, Energy.bCanActivate, Energy.FullRechargeSeconds);
		}
		else { Status += TEXT(" UltimateOwnerData=unavailable"); }
		Status += FString::Printf(TEXT(" PrimarySkillGranted=%d ImmunityRemaining=%.2f BoostRemaining=%.2f Stunned=%d StunRemaining=%.2f"),
			ASC && ASC->HasAbilityForInput(HALGameplayTags::Input_Ability_Primary),
			ASC ? ASC->GetEffectTimeRemaining(HALGameplayTags::State_Combat_ImpactImmune) : 0,
			ASC ? ASC->GetEffectTimeRemaining(HALGameplayTags::State_Movement_Boost) : 0,
			ASC && ASC->IsStunned(), ASC ? ASC->GetEffectTimeRemaining(HALGameplayTags::State_Stun) : 0);
		if (const auto* Movement = It->FindComponentByClass<UArcadeVehicleMovementComponent>())
		{
			const auto Parameters = Movement->GetMovementEffectStatus();
			Status += FString::Printf(TEXT(" MovementReady=%d AccelScale=%.4f SpeedScale=%.4f GripScale=%.4f MovementRevision=%u MovementFrame=%d Recovery=%d AreaFade=%d Rewinds=%d"),
				Parameters.bReady, Parameters.Value.AccelerationScale, Parameters.Value.SpeedScale, Parameters.Value.GripScale, Parameters.Value.Revision,
				Parameters.ServerFrame, Parameters.bRecovery, Parameters.bAreaRecovering, Parameters.RewindRequests);
		}
		UE_LOG(LogTemp, Display, TEXT("%s"), *Status);
		if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 8.0f, FColor::Green, Status); }
	}
}

void AHALPlayerController::HALGrantUltimateEnergy(int32 PlayerId, float Points)
{
#if !UE_BUILD_SHIPPING
	if (!HasAuthority() || !IsLocalController()) { return; }
	for (TActorIterator<AHALPlayerState> It(GetWorld()); It; ++It)
	{
		if (It->GetPlayerId() != PlayerId) { continue; }
		auto* ASC = It->GetHALAbilitySystemComponent();
		const float Added = ASC->GrantUltimateEnergy(Points);
		UE_LOG(LogTemp, Display, TEXT("HALGrantUltimateEnergy PlayerId=%d Accepted=%.2f Energy=%.2f"),
			PlayerId, Added, ASC->GetUltimateEnergyView().Energy);
		return;
	}
	UE_LOG(LogTemp, Warning, TEXT("HALGrantUltimateEnergy could not find PlayerId=%d"), PlayerId);
#endif
}

void AHALPlayerController::HALImpactDebug(int32 PlayerId, int32 Reduction, bool bImmune)
{
#if !UE_BUILD_SHIPPING
	if (!HasAuthority() || !IsLocalController() || Reduction < 0 || Reduction > 3)
	{
		UE_LOG(LogTemp, Warning, TEXT("HALImpactDebug: use the host console; args: PlayerId Reduction(0..3) Immune(0/1)."));
		return;
	}
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		const APlayerState* State = It->GetPlayerState();
		const UVehicleHealthComponent* Health = It->FindComponentByClass<UVehicleHealthComponent>();
		UHALAbilitySystemComponent* ASC = Health ? Health->GetBoundAbilitySystem() : nullptr;
		if (!State || State->GetPlayerId() != PlayerId || !ASC || !ASC->IsImpactInitialized()) { continue; }
		ASC->SetNumericAttributeBase(UHALImpactAttributeSet::GetTierReductionAttribute(), Reduction);
		const FActiveGameplayEffectHandle* Existing = DebugImpactImmuneTargets.Find(ASC);
		const bool bAdded = Existing && ASC->GetActiveGameplayEffect(*Existing);
		if (bImmune && !bAdded)
		{
			FGameplayEffectContextHandle Context = ASC->MakeEffectContext();
			Context.AddSourceObject(this);
			const auto Effect = ASC->ApplyGameplayEffectToSelf(GetDefault<UHALDebugImpactImmunityEffect>(), 1, Context);
			if (Effect.IsValid()) { DebugImpactImmuneTargets.Add(ASC, Effect); }
		}
		else if (!bImmune && Existing)
		{
			ASC->RemoveActiveGameplayEffect(*Existing);
			DebugImpactImmuneTargets.Remove(ASC);
		}
		ASC->GetOwner()->ForceNetUpdate();
		HALGASStatus();
		return;
	}
	UE_LOG(LogTemp, Warning, TEXT("HALImpactDebug: no ready Pawn with PlayerId=%d."), PlayerId);
#endif
}

void AHALPlayerController::HALSpawnBall()
{
	RequestDebugBall(EHALDebugBallType::Normal);
}

void AHALPlayerController::HALSpawnExplosiveBall()
{
	RequestDebugBall(EHALDebugBallType::Explosive);
}

void AHALPlayerController::HALSpawnBlackHoleBall()
{
	RequestDebugBall(EHALDebugBallType::BlackHole);
}

void AHALPlayerController::HALSpawnMeteorBall()
{
	RequestDebugBall(EHALDebugBallType::Meteor);
}

void AHALPlayerController::HALSpawnTimedBombBall()
{
	RequestDebugBall(EHALDebugBallType::TimedBomb);
}

void AHALPlayerController::HALSpawnHomingBall()
{
	RequestDebugBall(EHALDebugBallType::Homing);
}

void AHALPlayerController::RequestDebugBall(EHALDebugBallType Type)
{
#if !UE_BUILD_SHIPPING
	if (!IsLocalController()) { return; }
	if (HasAuthority()) { ServerSpawnDebugBall_Implementation(Type); }
	else { ServerSpawnDebugBall(Type); }
#endif
}

void AHALPlayerController::HALUseSkill()
{
	if (!IsLocalController()) { return; }
	ATestVehiclePawn* Vehicle = Cast<ATestVehiclePawn>(GetPawn());
	const bool bRequested = Vehicle && Vehicle->RequestPrimarySkill();
	const FString Message = FString::Printf(TEXT("HALUseSkill: Requested=%d Authority=%d Pawn=%s (check GAS status for authority result)."),
		bRequested, HasAuthority(), *GetNameSafe(Vehicle));
	UE_LOG(LogTemp, Display, TEXT("%s"), *Message);
	if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 4.0f, bRequested ? FColor::Cyan : FColor::Yellow, Message); }
}

void AHALPlayerController::HALSpawnBomb()
{
#if !UE_BUILD_SHIPPING
	if (IsLocalController()) { ServerSpawnDebugBomb(); }
#endif
}

void AHALPlayerController::ServerSpawnDebugBall_Implementation(EHALDebugBallType Type)
{
#if !UE_BUILD_SHIPPING
	ATestVehiclePawn* Vehicle = Cast<ATestVehiclePawn>(GetPawn());
	FString Message;
	ABasicBallActor* Ball = nullptr;
	const UHALDebugSettings* Settings = GetDefault<UHALDebugSettings>();
	if (!HasAuthority() || !IsValid(Vehicle) || Vehicle->GetController() != this || !Vehicle->IsConfigurationValid())
	{
		Message = TEXT("HALSpawnBall: no valid possessed vehicle. Enter the test map first.");
	}
	else if (!FMath::IsFinite(Settings->BallForwardDistance) || Settings->BallForwardDistance <= 0
		|| !FMath::IsFinite(Settings->BallHeightOffset) || Settings->BallHeightOffset < 0)
	{
		Message = TEXT("HALSpawnBall: invalid distances in Project Settings > HAL Debug.");
	}
	else
	{
		UClass* BallClass = nullptr;
		switch (Type)
		{
		case EHALDebugBallType::Normal: BallClass = Settings->DefaultBallClass.LoadSynchronous(); break;
		case EHALDebugBallType::Explosive: BallClass = AHALExplosiveBall::StaticClass(); break;
		case EHALDebugBallType::BlackHole: BallClass = AHALBlackHoleBall::StaticClass(); break;
		case EHALDebugBallType::Meteor: BallClass = AHALMeteorBall::StaticClass(); break;
		case EHALDebugBallType::TimedBomb: BallClass = AHALTimedBombBall::StaticClass(); break;
		case EHALDebugBallType::Homing: BallClass = AHALHomingBall::StaticClass(); break;
		default: return;
		}
		const FVector Forward = Vehicle->GetActorForwardVector().GetSafeNormal2D();
		if (!BallClass || !BallClass->IsChildOf(ABasicBallActor::StaticClass()) || BallClass->HasAnyClassFlags(CLASS_Abstract))
		{
			Message = TEXT("HALSpawnBall: configure Default Ball Class in Project Settings > HAL Debug.");
		}
		else if (Forward.IsNearlyZero())
		{
			Message = TEXT("HALSpawnBall: the vehicle has no horizontal forward direction.");
		}
		else
		{
			const FVector Location = Vehicle->GetActorLocation() + Forward * Settings->BallForwardDistance
				+ FVector::UpVector * Settings->BallHeightOffset;
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
			Ball = GetWorld()->SpawnActor<ABasicBallActor>(BallClass, Location, FRotator::ZeroRotator, Params);
			if (Ball && !Ball->IsConfigurationValid())
			{
				Ball->Destroy();
				Ball = nullptr;
				Message = TEXT("HALSpawnBall: authored ball configuration is invalid; no fallback was spawned.");
			}
			else if (!Ball)
			{
				Message = TEXT("HALSpawnBall: spawn position blocked. Move away from the wall or other ball and retry.");
			}
			else
			{
				Message = FString::Printf(TEXT("HALSpawnBall: PlayerId=%d Spawned=%s Class=%s Location=%s"),
					PlayerState ? PlayerState->GetPlayerId() : INDEX_NONE, *Ball->GetName(), *BallClass->GetName(),
					*Ball->GetActorLocation().ToCompactString());
			}
		}
	}
	if (Type == EHALDebugBallType::Explosive) { Message.ReplaceInline(TEXT("HALSpawnBall"), TEXT("HALSpawnExplosiveBall")); }
	else if (Type == EHALDebugBallType::BlackHole) { Message.ReplaceInline(TEXT("HALSpawnBall"), TEXT("HALSpawnBlackHoleBall")); }
	else if (Type == EHALDebugBallType::Meteor) { Message.ReplaceInline(TEXT("HALSpawnBall"), TEXT("HALSpawnMeteorBall")); }
	else if (Type == EHALDebugBallType::TimedBomb) { Message.ReplaceInline(TEXT("HALSpawnBall"), TEXT("HALSpawnTimedBombBall")); }
	else if (Type == EHALDebugBallType::Homing) { Message.ReplaceInline(TEXT("HALSpawnBall"), TEXT("HALSpawnHomingBall")); }
	UE_LOG(LogTemp, Display, TEXT("%s"), *Message);
	ClientDebugBallResult(Message, Ball != nullptr);
#endif
}

void AHALPlayerController::ClientDebugBallResult_Implementation(const FString& Message, bool bSuccess)
{
#if !UE_BUILD_SHIPPING
	if (!HasAuthority()) { UE_LOG(LogTemp, Display, TEXT("%s"), *Message); }
	if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 5.0f, bSuccess ? FColor::Green : FColor::Yellow, Message); }
#endif
}
