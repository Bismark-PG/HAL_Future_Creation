#pragma once

#include "Blueprint/UserWidget.h"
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

protected:
	/** UI material with Progress and TextColor parameters; its textures contain this MAP's original outline. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading") TObjectPtr<UMaterialInterface> RevealMaterial;
	/** Duration of all nine MAP strokes, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s", ClampMin="0.1", ClampMax="20"))
	float MapDrawSeconds=1.8f;
	/** LOADING starts this fraction of the way through MAP. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(ClampMin="0", ClampMax="1"))
	float LoadingStartFraction=.85f;
	/** Horizontal ease-out duration, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s", ClampMin="0.1", ClampMax="5"))
	float LoadingSlideSeconds=.45f;
	/** Time to hold the complete MAP LOADING before fading, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s", ClampMin="0", ClampMax="20"))
	float CompletedHoldSeconds=0.f;
	/** Duration of the whole text fading to fully transparent, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Map Loading", meta=(Units="s", ClampMin="0.1", ClampMax="5"))
	float FadeOutSeconds=.5f;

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

	UPROPERTY(Transient, Interp) float RevealProgress=0.f;
	UPROPERTY(Transient) TObjectPtr<UImage> MapImage;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> MapReference;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LoadingText;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> RevealInstance;
	UPROPERTY(Transient) TObjectPtr<UWidgetAnimation> PlaybackAnimation;
	FWidgetTransform LoadingFinalTransform;
	FSlateBrush OriginalMapBrush;
	float OriginalMapOpacity=0.f;
	float OriginalRenderOpacity=1.f;
	bool bPrepared=false;
	bool bRequestedActive=false;
	bool bResetting=false;
};
