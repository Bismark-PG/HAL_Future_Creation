// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "HALMenuFeedback.h"
#include "HALRoundTravelTypes.h"
#include "HALTravelLoadingWidget.h"
#include "Containers/Ticker.h"
#include <utility>
#include "HALNetworkGameInstance.generated.h"

class UHALNetworkMenuWidget;
class UHALMatchLobbyWidget;
class UUserWidget;
class UNetDriver;
class UHALFrontEndConfig;
class UHALArcadeEntryWidget;
class UHALPracticeRoomWidget;
struct FHALLANRoom;
struct FHALLANJoinAttempt;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FHALTravelPresentationEnded);

/** Measured presentation intervals for one MAP page, including loading-thread frames. */
struct FHALLoadingFrameTiming
{
	int32 Frames=0,Over33ms=0,Over50ms=0,Over100ms=0;
	int32 AnimationFrames=0,RepeatedFrames=0,MovieSections=0;
	bool bSceneRenderedBeforeExit=false;
	double Seconds=0.,FirstPresentMs=0.,P50ms=0.,P95ms=0.,P99ms=0.,MaxMs=0.;
	double MaxAnimationHoldMs=0.;
};

/** Local menu travel and connection feedback. Gameplay authority stays in the match GameMode. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALNetworkGameInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	virtual void Init() override;
	virtual void OnStart() override;
	virtual void Shutdown() override;
	virtual void LoadComplete(float LoadTime, const FString& MapName) override;

	UFUNCTION(BlueprintCallable, Category = "Network Menu")
	bool HostMatch();

	/** Accepts a numeric IPv4 address only; the configured port is appended internally. */
	UFUNCTION(BlueprintCallable, Category = "Network Menu")
	bool JoinMatch(const FString& HostIPv4);
	bool JoinRoomEndpoint(const FString& HostIPv4, uint16 Port);
	bool JoinFromRoomBrowser(const FHALLANRoom& Target, const TArray<FHALLANRoom>& Rooms);
	static constexpr uint16 MatchPort = 7777;

	UFUNCTION(BlueprintPure, Category = "Network Menu")
	FText GetConnectionMessage() const { return ConnectionMessage; }
	const UHALFrontEndConfig* GetFrontEndConfig() const;
	bool IsConnecting() const { return bConnecting; }
	const FString& GetLastHostAddress() const { return LastHostAddress; }
	void CancelConnection();
	void BeginTravelPresentation(bool bMatchTravel=false);

	UFUNCTION(BlueprintPure, Category = "Network Menu")
	bool IsTravelLoadingVisible() const { return TravelOverlay.IsValid(); }

	/** Fires after normal overlay removal, never on replacement or cancellation. */
	UPROPERTY(BlueprintAssignable, Category = "Network Menu")
	FHALTravelPresentationEnded OnTravelPresentationEnded;

	/** Development preview uses the same cached presentation and round barrier as real travel. Zero cancels. */
	void PreviewLoading(float Seconds);

	/** Called by the local match PlayerController once its map has begun play. */
	void ShowMatchLobby(APlayerController* LocalController);
	void ShowPracticeRoom(APlayerController* LocalController);
	/** True only after the visible Room/Pause has registered its own match screen. */
	bool RoomOwnsMatchHUD(const APlayerController* LocalController) const;
	void ReturnToEntry(const FText& Reason, EHALRoomNotice Notice = EHALRoomNotice::LoadFailed);
	/** Consume only after the return overlay has cleared. Normal refreshes must not replay a notice. */
	EHALRoomNotice TakeRoomNotice() { return std::exchange(PendingRoomNotice, EHALRoomNotice::None); }
	void BeginReturnToEntryPresentation();
	void BeginReturnToPracticePresentation();
	void ShowLocalPracticeTransition();
	void HideTravelWidgets(const FString& DestinationURL,bool bSeamless);
	/** Local presentation barrier. Inactive outside an actual practice-to-match travel. */
	bool UpdateMatchResources(APlayerController* LocalController);
	/** Server GameMode's one-shot map handoff; not a replicated rule store. */
	void StoreRoundTravel(const FHALRoundTravel& Value) { PendingRoundTravel=Value; }
	bool TakeRoundTravel(const FString& Map, FHALRoundTravel& Out);
	const TArray<FHALTravelRosterSlot>& GetTravelRosterSnapshot() const { return TravelRosterSnapshot; }

protected:
	/** None selects the existing native layout. A Widget Blueprint subclass owns the Designer layout. */
	UPROPERTY(EditDefaultsOnly, Category="Front End|Screens") TSubclassOf<UHALArcadeEntryWidget> EntryScreenClass;
	UPROPERTY(EditDefaultsOnly, Category="Front End|Screens") TSubclassOf<UHALPracticeRoomWidget> RoomScreenClass;
	/** Optional separate local menu while a confirmed driver opens the menu in practice or Playing. */
	UPROPERTY(EditDefaultsOnly, Category="Front End|Screens") TSubclassOf<UHALPracticeRoomWidget> PauseScreenClass;
	/** Optional loading presentation for practice-to-match travel; None keeps the legacy Slate overlay. */
	UPROPERTY(EditDefaultsOnly, Category="Front End|Screens") TSubclassOf<UUserWidget> MatchTravelLoadingClass;
	/** Optional loading screen shown when travelling from Title/Entry into a Room (Create/Join). None keeps the legacy Slate overlay. */
	UPROPERTY(EditDefaultsOnly, Category="Front End|Screens") TSubclassOf<UUserWidget> EntryToRoomLoadingClass;
	/** Optional loading screen shown when travelling from a Match/Room back to the Practice Room. None keeps the legacy Slate overlay. */
	UPROPERTY(EditDefaultsOnly, Category="Front End|Screens") TSubclassOf<UUserWidget> RoomToPracticeLoadingClass;
	/** Optional loading screen shown when returning from a Room/Match back to the Entry/Title map. None keeps no extra overlay before travel. */
	UPROPERTY(EditDefaultsOnly, Category="Front End|Screens") TSubclassOf<UUserWidget> RoomToEntryLoadingClass;
	/** Longest wait for preloaded match textures to reach full mip residency once everything else is ready.
	 *  When reached, Map Loading ends with a warning listing late textures; they keep streaming in. 0 waits indefinitely. */
	UPROPERTY(EditDefaultsOnly, Category="Front End|Match Preload", meta=(Units="s",ClampMin="0",ClampMax="60"))
	float MatchTextureWaitLimitSeconds=8.f;
	/** Serialized compatibility only. New screen-class settings always take precedence. */
	UPROPERTY(meta=(DeprecatedProperty,DeprecationMessage="Use Entry Screen Class; None selects the native fallback.")) bool bUseNativeArcadeEntry = true;
	UPROPERTY(EditDefaultsOnly, Category="Front End") TObjectPtr<UHALFrontEndConfig> FrontEndConfig;
	UPROPERTY(EditDefaultsOnly, Category = "Network Menu")
	FString EntryMapPath = TEXT("/Game/Maps/MVPB_NetEntry");

	UPROPERTY(EditDefaultsOnly, Category = "Network Menu")
	FString MatchMapPath = TEXT("/Game/Maps/MVPB_NetTest");

	UPROPERTY(meta=(DeprecatedProperty,DeprecationMessage="Use Entry Screen Class with HALArcadeEntryWidget as parent."))
	TSubclassOf<UHALNetworkMenuWidget> MenuWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "Network Menu|Widgets")
	TSubclassOf<UHALMatchLobbyWidget> MatchLobbyWidgetClass;

private:
	friend struct FHALWidgetExtensionTestAccess;
	UClass* ResolveEntryScreen() const;
	UClass* ResolveRoomScreen(APlayerController* LocalController) const;
	bool IsMatchTravel(const FString& SourceMap,const FString& DestinationURL,bool bSeamless) const;
	void OnNetworkFailure(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString);
	void OnTravelFailure(UWorld* World, ETravelFailure::Type FailureType, const FString& ErrorString);
	void ShowEntryMenu();
	void ReplaceVisibleWidget(UUserWidget* NewWidget);
	void SetConnectionMessage(const FString& Message);
	void OpenEntryAfterDisconnect();
	void BeginTravelPresentationWithClass(TSubclassOf<UUserWidget> LoadingClass, bool bFallbackToLegacy);
	/** Startup only: pin the configured MAP page and prepare its loading-thread frames before gameplay. */
	bool WarmupTravelLoadingPresentation();
	bool EnsureLoadingPresentationReady();
	void PrepareLoadingBeforeMap(const FWorldContext& Context,const FString& Map);
	bool FinishContinuousLoadingPresentation();
	bool EnsureMatchSceneRendered();
	double GetContinuousLoadingPhase() const;
	/** Normal handoff: false while the current MAP round is still fading. Forced cleanup remains immediate. */
	bool RequestFinishTravelPresentation();
	void TravelLoadingFinished();
	void PauseTravelLoadingPlayback();
	void ResumeTravelLoadingPlayback();
	void EndTravelPresentation(bool bNotifyCompletion=false);
	void CaptureTravelRoster();
	/** Builds immutable Slate content on the game thread before MoviePlayer's loading thread starts. */
	void PrepareTravelLoadingMovie();
	void StartSeamlessLoadingMovie(UWorld* World);
	void BeginContinuousLoadingFrame();
	void RegisterTravelLoadingMovie();
	void UnregisterTravelLoadingMovie();
	void FinishConnection();
	void BeginMatchResources(const FString& DestinationURL);
	void ResetMatchResources();
	void AddMatchResourcePath(const FSoftObjectPath& Path);
	void CollectMatchResources(const TArray<UObject*>& Roots);
	void ProcessMatchResourceQueue(double BudgetSeconds);
	void FailMatchResources(const FString& Reason);
	/** Diagnostics only: true when a still-waiting preload should report its blocking stage (hal.MatchPreloadDiag). */
	bool ShouldLogMatchPreloadWait();
	double MatchResourceStartTime=0, MatchResourceNextDiagTime=0, MatchTextureWaitStart=0;
	bool bMatchResourcesActive=false, bMatchResourcesReady=false, bMatchWorldCollected=false, bMatchRosterCollected=false;
	FString MatchResourceMap, MatchResourceError;
	FSoftObjectPath MatchCatalogPath;
	TArray<FName> MatchVehicleIds;
	TArray<FSoftObjectPath> MatchResourcePaths, MatchPendingPaths, MatchLoadingPaths;
	TSharedPtr<struct FStreamableHandle> MatchResourceLoad;
	TSet<TWeakObjectPtr<UObject>> MatchResourceVisited;
	UPROPERTY(Transient) TArray<TObjectPtr<UObject>> MatchResourceAssets;
	UPROPERTY(Transient) TArray<TObjectPtr<UObject>> MatchResourceQueue;
	UPROPERTY(Transient) TArray<TObjectPtr<class UTexture2D>> MatchResidentTextures;
	bool bPracticeRoomActive = false, bReturningToEntry = false, bReturnToEntryLoadingPending = false;
	bool bConnecting=false;
	EHALRoomNotice PendingRoomNotice = EHALRoomNotice::None;
	TSharedPtr<FHALLANJoinAttempt> BrowserJoinAttempt;
	FString LastHostAddress=TEXT("127.0.0.1");
	FString PracticeMapPath;
	FTSTicker::FDelegateHandle ConnectionTicker;
	TSharedPtr<SWidget> TravelOverlay;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> TravelLoadingWidget;
	UPROPERTY(Transient) TArray<FHALTravelRosterSlot> TravelRosterSnapshot;
	TSharedPtr<struct FHALTravelLoadingSlate> TravelMovieSlate;
	TSharedPtr<struct FHALTravelLoadingSlate> ContinuousLoadingSlate;
	TSharedPtr<struct FHALLoadingWorkBudget> LoadingWorkBudget;
	TSharedPtr<struct FHALLoadingFrameCapture,ESPMode::ThreadSafe> LoadingFrameCapture;
	FHALLoadingFrameTiming LastLoadingFrameTiming;
	FDelegateHandle LoadingFrameCaptureHandle;
	FDelegateHandle LoadingBeginFrameHandle;
	FDelegateHandle MatchSceneDrawHandle;
	TSharedPtr<struct FHALMatchSceneDraw,ESPMode::ThreadSafe> MatchSceneDraw;
	FTSTicker::FDelegateHandle LoadingFinishTicker;
	double ContinuousLoadingSyncTime=0.;
	double LoadingPreviewFinishAt=0.;
	bool bLoadingPresentationReady=false,bLoadingPresentationFailed=false,bPreviousWorldRenderingDisabled=false;
	/** Transient foreground snapshot only during a blocking section; never a saved texture asset. */
	UPROPERTY(Transient) TObjectPtr<class UTextureRenderTarget2D> TravelLoadingForeground;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> PreparedLoadingWidget;
	UPROPERTY(Transient) TObjectPtr<class UTextureRenderTarget2D> LoadingTextAtlasTexture;
	TSharedPtr<SWidget> PreparedLoadingSlate;
	TSharedPtr<struct FHALLoadingTextAtlas> LoadingTextAtlas;
	FTSTicker::FDelegateHandle LoadingStartupTicker;
	bool bRegisteredTravelMovie=false;
	bool bTravelFinishRequested=false;
	UPROPERTY(Transient) FHALRoundTravel PendingRoundTravel;

	UPROPERTY(Transient)
	TObjectPtr<UUserWidget> VisibleWidget;

	UPROPERTY(Transient)
	FText ConnectionMessage;
};
