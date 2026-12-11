// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "GameplayEffectTypes.h"
#include "HALRoomTypes.h"
#include "HALBallPresentationTypes.h"
#include "DrivingTuning/HALDriveTuningValues.h"
#include "HALPlayerController.generated.h"

enum class EHALMatchSound : uint8;
class ABasicBallActor;
class AHALSlipperyTrail;
struct FHALSlipperyTrailPoint;
class UHALDebugHUDWidget;
class UHALAbilitySystemComponent;
class UHALCameraDebugWidget;
class UHALRoomComponent;
class UHALMatchHUDWidget;
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FHALRoomRequestCompleted, EHALRoomResult, Result);

UENUM()
enum class EHALDebugBallType : uint8 { Normal, Explosive, BlackHole, Meteor, TimedBomb, Homing };

/** Local input, camera and match UI entry point for a single player. */
UCLASS()
class HAL_FUTURE_CREATION_API AHALPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AHALPlayerController();
	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual bool InputKey(const FInputKeyEventArgs& Params) override;
	virtual bool GetAudioListenerAttenuationOverridePosition(FVector& OutLocation) const override;
	virtual void PreClientTravel(const FString& URL,ETravelType Type,bool bSeamless) override;
	virtual void PostSeamlessTravel() override;
	virtual void TickActor(float DeltaSeconds,ELevelTick TickType,FActorTickFunction& ThisTickFunction) override;
	UFUNCTION(Exec) void HALReturnToRoom();
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void ClientReturnToMainMenuWithTextReason_Implementation(const FText& ReturnReason) override;
	UFUNCTION(Client, Unreliable) void ClientPrivateMatchSound(APawn* Recipient, EHALMatchSound Sound, float Volume);
	UFUNCTION(Client, Unreliable) void ClientSlipperyTrailPoints(AHALSlipperyTrail* Trail, int32 FirstIndex, const TArray<FHALSlipperyTrailPoint>& Points);
	/** A discrete turn is sent to each relevant connection immediately; the ball's replicated sample repairs loss. */
	UFUNCTION(Client, Unreliable) void ClientBallFlightChange(ABasicBallActor* Ball, const FHALBallFlightSample& Sample);
	UFUNCTION(Client, Reliable) void ClientBallCaptureStart(ABasicBallActor* Ball, AActor* Holder, uint32 Sequence, const FHALBallCaptureStart& Start);
	UFUNCTION(Client, Unreliable) void ClientBallCaptureMotion(ABasicBallActor* Ball, const FHALBallRelativePose& FirstPose, const FHALBallCaptureStart& Start);
	UFUNCTION(Client, Reliable) void ClientRoomSelectionView(FVector Location, FRotator Rotation);

	/** Request the transition from WaitingForPlayers to Playing. The server checks host ownership. */
	UFUNCTION(BlueprintCallable, Category = "Match")
	void RequestStartMatch();
	/** GF-1 contract only; GF-3 implements spawning/UI. No target PlayerState is supplied by clients. */
	UFUNCTION(BlueprintCallable, Category="Room") void SelectRoomVehicle(FName VehicleId);
	UFUNCTION(BlueprintCallable, Category="Room") void ConfirmRoomVehicle();
	UFUNCTION(BlueprintCallable, Category="Room") void CancelRoomConfirmation();
	UFUNCTION(BlueprintCallable, Category="Room") void LeaveRoom();
	bool IsRoomRequestPending() const;
	bool WantsRoomMenu() const;
	void ToggleRoomMenu();
	bool IsLocalDrivingMenuOpen() const { return LocalDrivingMenu != nullptr; }
	UFUNCTION(BlueprintPure, Category="Match|Spectator") bool IsRoundSpectating() const;
	bool IsWatchingElimination() const;
	bool CanControlSpectatorCamera() const;
	bool HandleSpectatorKey(FKey Key, bool bRepeat);
	bool HandleSpectatorStick(float Value);
	void BeginEliminationView(const struct FHALVehicleRecallCue& Cue);
	void FrameFinalContact(const struct FHALVehicleRecallCue& Cue);
	UFUNCTION(BlueprintPure, Category="Match|Spectator") int32 GetSpectatedPlayerNumber() const { return SpectatedNumber; }
	UFUNCTION(BlueprintCallable, Category="Match|Spectator") void CycleSpectatedPlayer(int32 Direction);
	UFUNCTION(BlueprintPure, Category="Room") EHALRoomResult GetLastRoomResult() const { return LastRoomResult; }
	UPROPERTY(BlueprintAssignable, Category="Room") FHALRoomRequestCompleted OnRoomRequestCompleted;
	UFUNCTION(Exec) void HALRoomStatus();

	/** Console entry point for early PIE/LAN tests; uses the same checked request path. */
	UFUNCTION(Exec)
	void HALStartMatch();

	/** Print the local controller, Pawn and replicated phase for PIE/LAN ownership checks. */
	UFUNCTION(Exec)
	void HALMatchStatus();

	/** Local network-physics diagnostic snapshot for four-machine testing. */
	UFUNCTION(Exec)
	void HALNetMetrics();
	UFUNCTION(Exec) void HALCameraReset();
	UFUNCTION(Exec) void HALCameraStatus();
	/** Local camera rehearsal in PIE and uncooked editor game windows. */
	UFUNCTION(Exec) void HALCameraTuner();
	UFUNCTION(Exec) void HALDriveTuner();
	UFUNCTION(Exec) void HALDriveCompare();
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	bool IsDriveTunerEditing() const { return bDriveTunerEditing; }
	void SelectDrivingTrial(bool bTrial);
	void QueueDrivingTrial(bool bImmediate);
	void SaveDrivingTrial();
	const FString& GetDrivingTunerMessage() const { return DriveTunerMessage; }
#endif
	virtual void SetPawn(APawn* InPawn) override;
#if WITH_EDITOR
	bool IsCameraTunerOpen() const { return CameraTunerPanel.IsValid(); }
#endif

	/** Print every vehicle's GAS Owner/Avatar and sole authoritative HP source. */
	UFUNCTION(Exec)
	void HALGASStatus();
	/** Development host console only. Uses the same authority grant as a pickup. */
	UFUNCTION(Exec) void HALGrantUltimateEnergy(int32 PlayerId, float Points);
	/** Development host console only. Changes test resistance without creating content assets. */
	UFUNCTION(Exec)
	void HALImpactDebug(int32 PlayerId, int32 Reduction, bool bImmune);
	/** Development host console only: HALStun PlayerId DurationSeconds. Uses shared Stun rules. */
	UFUNCTION(Exec)
	void HALStun(int32 PlayerId, float DurationSeconds);
	/** Development only: request one authored Free ball in front of this controller's current vehicle. */
	UFUNCTION(Exec)
	void HALSpawnBall();
	/** Development only. Request one explosive ball in front of the possessed vehicle. */
	UFUNCTION(Exec) void HALSpawnExplosiveBall();
	UFUNCTION(Exec) void HALSpawnBlackHoleBall();
	UFUNCTION(Exec) void HALSpawnMeteorBall();
	UFUNCTION(Exec) void HALSpawnTimedBombBall();
	UFUNCTION(Exec) void HALSpawnHomingBall();
	/** Request the current primary skill through the same local input/GAS path as an Input Action. */
	UFUNCTION(Exec)
	void HALUseSkill();
	/** Development only: server spawns one physical bomb and immediately starts its configured fuse. */
	UFUNCTION(Exec) void HALSpawnBomb();
	/** Development only: spawn the server-configured slippery area in front of this vehicle. */
	UFUNCTION(Exec) void HALSpawnSlipperyArea();
	/** Development only: server-configured expanding healing area in front of the owned vehicle. */
	UFUNCTION(Exec) void HALSpawnHealingArea();
	/** Development only: spawn the authority-configured energy area in front of the owned vehicle. */
	UFUNCTION(Exec) void HALSpawnEnergyArea();
	/** Development only: spawn the authority-configured expanding boost area. */
	UFUNCTION(Exec) void HALSpawnBoostArea();
	/** Development only: request the server-configured movement boost on this controller's own Avatar. */
	UFUNCTION(Exec)
	void HALMovementBoost();
	/** Development only: remove this Avatar's boost family, preserving other movement GEs/cooldowns. */
	UFUNCTION(Exec)
	void HALClearMovementBoost();

protected:
	void BindLocalMenuKeys();
	void UpdateRoundSpectator(float DeltaSeconds);
	void ClearRoundSpectator();
	/** Optional Designer subclass. None uses the native countdown-only HUD. */
	UPROPERTY(EditDefaultsOnly, Category="Match|UI") TSubclassOf<UHALMatchHUDWidget> MatchHUDClass;
private:
	UFUNCTION(Server, Reliable) void ServerDriveTuning(APawn* ExpectedPawn, FGuid Epoch, uint32 RequestId, const FHALDriveTuningValues& Values);
	UFUNCTION(Client, Reliable) void ClientDriveTuningResult(APawn* ExpectedPawn, uint32 RequestId, bool bAccepted);
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	void EndDriveTuning(bool bRestoreInput);
	void RestoreDrivingInput();
	void SendDrivingTrial();
	TSharedPtr<class FHALDriveTuningSession> DriveSession;
	TSharedPtr<class SWidget> DrivePanel;
	TWeakPtr<class SWidget> DrivePreviousFocus;
	TWeakObjectPtr<APawn> DriveTuningPawn;
	FTimerHandle DriveSendTimer;
	FString DriveTunerMessage;
	uint32 DriveRequestId = 0;
	bool bDriveTunerEditing = false, bDrivePreviousCursor = false, bDrivePreviousUIOnly = false;
#endif
#if WITH_EDITOR
	void CloseCameraTuner(bool bRestoreInput);
	TSharedPtr<class SWidget> CameraTunerPanel;
	TWeakPtr<class SWidget> FocusBeforeTuner;
	bool bCursorBeforeTuner = false;
	bool bUIOnlyBeforeTuner = false;
#endif
	void HandleRoomMenuTab();
	void TogglePracticeDrivingMode();
	void OpenLocalDrivingMenu();
	void CloseLocalDrivingMenu(bool bRestoreInput);
	UPROPERTY(Transient) TObjectPtr<class UHALDrivingMenuWidget> LocalDrivingMenu;
	TWeakPtr<SWidget> FocusBeforeDrivingMenu;
	bool bCursorBeforeDrivingMenu = false;
	void EnsureMatchHUD();
	void RemoveMatchHUD();
	UPROPERTY(Transient) TObjectPtr<UHALMatchHUDWidget> MatchHUD;
	UPROPERTY(Transient) TObjectPtr<class ACameraActor> RoundSpectatorCamera;
	FGuid SpectatedKey;
	int32 SpectatedNumber=0;
	float SpectatorMinimumDistance=3000.f;
	TOptional<float> SpectatorZoom;
	int8 SpectatorStickDirection=0;
	float GetSpectatorDistance(const FHALMatchRules& Rules) const;
	FVector LastSpectatorFocus=FVector::ZeroVector;
	bool bHasSpectatorFocus=false;
	bool EnsureRoundCamera(const FVector& Location, const FRotator& Rotation, float FOV);
	bool bHasDrivingView=false;
	FVector DrivingEye=FVector::ZeroVector;
	FRotator DrivingViewRotation=FRotator::ZeroRotator;
	float DrivingFOV=90.f;
	int64 RecallRound=INDEX_NONE;
	int64 FinishCameraRound=INDEX_NONE;
	double RecallStart=-1., RecallEnd=-1.;
	FVector RecallDrift=FVector::ZeroVector;
	FVector HandoffEye=FVector::ZeroVector;
	bool bBlendingFromRecall=false, bDistantHandoff=false;
	void PollRoundReadiness();
	void CreateLocalDebugWidgets();
	UFUNCTION(Server,Reliable) void ServerRoundLoaded(FGuid Flow,uint32 Round,FGuid Token,APawn* ExpectedAvatar);
	FTimerHandle RoundReadyTimer;
	TWeakObjectPtr<UHALRoomComponent> BoundRoom;
	FGuid ObservedLoadToken;
	double ReadyObservedAt=0, NextReadyRequest=0;
	void SubmitRoomAction(EHALRoomAction Action, FName VehicleId = NAME_None);
	UFUNCTION(Server, Reliable) void ServerRoomAction(EHALRoomAction Action, FName VehicleId, uint32 SelectionRevision);
	UFUNCTION(Client, Reliable) void ClientRoomResult(EHALRoomResult Result, uint32 Revision);
	UFUNCTION() void RefreshRoomUI();
	bool bRoomRequestAwaitingReply = false;
	uint32 RoomReplyRevision = 0;
	double RoomRequestTime = 0;
	bool bRoomMenuOpen = false;
	EHALRoomResult LastRoomResult = EHALRoomResult::Inactive;
	UFUNCTION(Server, Reliable) void ServerSpawnDebugBomb();
	UFUNCTION(Server, Reliable) void ServerSpawnDebugSlipperyArea();
	UFUNCTION(Server, Reliable) void ServerSpawnDebugHealingArea();
	UFUNCTION(Server, Reliable) void ServerSpawnDebugEnergyArea();
	UFUNCTION(Server, Reliable) void ServerSpawnDebugBoostArea();
	UFUNCTION(Client, Reliable) void ClientDebugBoostAreaResult(const FString& Message, bool bSuccess);
	UFUNCTION(Client, Reliable) void ClientDebugEnergyAreaResult(const FString& Message, bool bSuccess);
	UFUNCTION(Client, Reliable) void ClientDebugHealingAreaResult(const FString& Message, bool bSuccess);
	UFUNCTION(Client, Reliable) void ClientDebugSlipperyAreaResult(const FString& Message, bool bSuccess);
	UFUNCTION(Client, Reliable) void ClientDebugBombResult(const FString& Message, bool bSuccess);
	UPROPERTY(Transient)
	TObjectPtr<UHALDebugHUDWidget> DebugHUD;
	UPROPERTY(Transient) TObjectPtr<UHALCameraDebugWidget> CameraDebugHUD;
	TMap<TWeakObjectPtr<UHALAbilitySystemComponent>, FActiveGameplayEffectHandle> DebugImpactImmuneTargets;

	UFUNCTION(Server, Reliable)
	void ServerRequestStartMatch();
	UFUNCTION(Server, Reliable)
	void ServerSpawnDebugBall(EHALDebugBallType Type);
	void RequestDebugBall(EHALDebugBallType Type);
	UFUNCTION(Client, Reliable)
	void ClientDebugBallResult(const FString& Message, bool bSuccess);
	UFUNCTION(Server, Reliable)
	void ServerRequestMovementBoost(bool bRemove);
	UFUNCTION(Client, Reliable)
	void ClientMovementBoostResult(const FString& Message, bool bSuccess);
};
