#pragma once

#include "Blueprint/UserWidget.h"
#include "Containers/Ticker.h"
#include "HALMapLoadingTextWidget.generated.h"

class UImage;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTextBlock;
class UWidgetAnimation;

/** Local loading presentation. The Designer owns the font, clipping and final layout. */
UCLASS(Blueprintable, meta=(DisableNativeTick))
class HAL_FUTURE_CREATION_API UHALMapLoadingTextWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	/** Idempotent: repeated Loading views never restart the same reveal. */
	void SetMapLoadingActive(bool bActive);
	float GetRevealProgress() const { return RevealProgress; }
	/** Protected loading presentation: repeat until a normal exit has been requested. */
	void BeginLoadingLoop();
	/** Draw the complete word once offscreen, then reset to the unchanged entrance. Not a completed round. */
	bool WarmupPresentation(TFunctionRef<void()> Draw);
	/** Sample the existing animation offscreen at startup, without crediting displayed loading rounds. */
	bool CachePlaybackFrames(TFunctionRef<void(int32,float)> DrawFrame, float FramesPerSecond=60.f);
	float GetLoadingBodySeconds() const;
	float GetLoadingLoopSeconds() const;
	double GetLoadingLoopPhase() const;
	bool IsLoadingFinishRequested() const { return bFinishRequested; }
	bool RequestLoadingFinish();
	void SetLoadingPlaybackSuspended(bool bSuspended, double PresentedSeconds=0.);
	/** Credit native-rendered time without waking MovieScene while its game-thread animation is hidden. */
	void AdvanceExternalLoadingPlayback(double PresentedSeconds);
	bool HasLoadingFinished() const { return !bRequestedActive || bLoadingFinished; }
	FSimpleMulticastDelegate OnLoadingFinished;

protected:
	/** Fixed mask order: M has four strokes, A three, P two. */
	static constexpr float ACompletionFraction=7.f/9.f;
	/** UI material with Progress and TextColor parameters; its textures contain this MAP's original outline. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading") TObjectPtr<UMaterialInterface> RevealMaterial;
	/** Duration of all nine MAP strokes, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s", ClampMin="0.1", ClampMax="20"))
	float MapDrawSeconds=1.8f;
	/** Derived readout for local previews; LOADING starts when A is complete. */
	UPROPERTY(Transient, VisibleAnywhere, Category="Map Loading")
	float LoadingStartFraction=ACompletionFraction;
	/** Horizontal ease-out duration, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s", ClampMin="0.1", ClampMax="5"))
	float LoadingSlideSeconds=.45f;
	/** Time to hold the complete MAP LOADING before fading, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s", ClampMin="0", ClampMax="20"))
	float CompletedHoldSeconds=0.f;
	/** Duration of the whole text fading to fully transparent, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s", ClampMin="0.1", ClampMax="5"))
	float FadeOutSeconds=.5f;
	/** Blank interval between repeated rounds. A ready screen can leave during this interval. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s",ClampMin="0",ClampMax="5"))
	float LoopGapSeconds=.6f;

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void OnAnimationFinished_Implementation(const UWidgetAnimation* Animation) override;

private:
	friend struct FHALMapLoadingTextTestAccess;
	bool PreparePresentation();
	void BuildPlayback(double SlideDistance);
	void RestorePresentation();
	/** MovieScene resolves this setter for the animated RevealProgress property. No Widget Tick is needed. */
	UFUNCTION() void SetRevealProgress(float InProgress);
	void HandleVisibility(ESlateVisibility Visibility);
	void StartLoadingRound();
	void ScheduleLoadingBoundary(float Delay);
	void HandleLoadingBoundary();
	void ResumeLoadingRound();

	UPROPERTY(Transient, Interp) float RevealProgress=0.f;
	UPROPERTY(Transient) TObjectPtr<UImage> MapImage;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> MapReference;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LoadingText;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> RevealInstance;
	UPROPERTY(Transient) TObjectPtr<UWidgetAnimation> PlaybackAnimation;
	FWidgetTransform LoadingFinalTransform;
	FWidgetTransform MapFinalTransform, MapStartTransform;
	FSlateBrush OriginalMapBrush;
	float OriginalMapOpacity=0.f;
	float OriginalRenderOpacity=1.f;
	bool bPrepared=false;
	bool bRequestedActive=false;
	bool bResetting=false;
	bool bLoadingLoop=false, bFinishRequested=false, bAtLoadingBoundary=false, bLoadingFinished=false, bPlaybackSuspended=false;
	float SuspendedAnimationTime=0.f;
	double LoadingBoundaryDeadline=0., SuspendedLoopPhase=0.;
	FTSTicker::FDelegateHandle LoadingBoundaryTicker, LoadingResumeTicker;
	UPROPERTY(Transient, VisibleAnywhere, Category="Map Loading") int32 CompletedLoadingCycles=0;
};
