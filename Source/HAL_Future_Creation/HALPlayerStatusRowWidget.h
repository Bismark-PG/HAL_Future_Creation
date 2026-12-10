#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "HALRoundMatchTypes.h"
#include "HALPlayerStatusRowWidget.generated.h"

class FActiveTimerHandle;
class UFont;

/**
 * One top-bar player row. The Designer layout owns HP, icon and background; this class only paints
 * the local elimination cover above them. It reads the replicated round state and never changes it.
 */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API UHALPlayerStatusRowWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	/** Called from the row's SetPlayerData. Looks up this player's life in the owning HUD's room view. */
	UFUNCTION(BlueprintCallable, Category="Match|HUD|Elimination") void SetStatusPlayer(int32 PlayerNumber);
	/** Rule entry shared by SetStatusPlayer and tests. A player seen alive this round animates; a late view shows the cover at once. */
	void ApplyRoundLife(int64 Round, int32 PlayerNumber, EHALRoundLife Life, double Now);
	bool HasEliminationCover() const { return bCovered; }
	/** Seconds since the cover started; negative before it starts, large for a cover shown without animation. */
	float GetCoverAge(double Now) const { return bCovered ? float(Now - CoverStartedAt) : -1.f; }
	bool IsCoverAnimating(double Now) const { return bCovered && GetCoverAge(Now) < GetCoverDuration(); }
	float GetCoverDuration() const;

	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination") FText EliminatedText = NSLOCTEXT("HALMatchHUD", "Eliminated", "ELIMINATED");
	/** Leave empty to use the engine bold font. The opening countdown uses BarlowCondensed-Bold. */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination") TObjectPtr<UFont> BannerFont;
	/** Defaults to the opening countdown pink (#FF0A8C). */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination") FLinearColor BlockColor = FLinearColor::FromSRGBColor(FColor(255, 10, 140));
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination") FLinearColor EdgeColor = FLinearColor::White;
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination") FLinearColor TextColor = FLinearColor::White;
	/** Time for the block to sweep from the lower-left to the upper-right corner. */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination", meta=(Units="s", ClampMin="0.1", ClampMax="1.5")) float WipeSeconds = .45f;
	/** Horizontal lead of the sweep front per unit of row height; larger values lean the front further. */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination", meta=(ClampMin="0", ClampMax="2")) float FrontLean = .75f;
	/** Width of the bright stripe on the sweep front, in row-local Slate units. */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination", meta=(ClampMin="0", ClampMax="40")) float EdgeWidth = 10.f;
	/** Fraction of WipeSeconds after which the text starts to pop in. */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination", meta=(ClampMin="0", ClampMax="1")) float TextDelayFraction = .55f;
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination", meta=(Units="s", ClampMin="0", ClampMax="0.6")) float TextPopSeconds = .18f;
	/** Starting scale of the text pop; it settles to 1. */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination", meta=(ClampMin="1", ClampMax="2")) float TextPopScale = 1.25f;
	/** Text line height as a fraction of the row height; it shrinks further to fit 80% of the row width. */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination", meta=(ClampMin="0.2", ClampMax="1")) float TextHeightFraction = .62f;
	/** Dark wash over the whole row once the sweep has passed. */
	UPROPERTY(EditDefaultsOnly, Category="Match|HUD|Elimination", meta=(ClampMin="0", ClampMax="1")) float DimOpacity = .45f;
	/** Designer-only preview of the final cover. */
	UPROPERTY(EditAnywhere, Category="Match|HUD|Elimination") bool bPreviewEliminated = false;

protected:
	virtual void NativePreConstruct() override;
	virtual void NativeDestruct() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Cull, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;

private:
	friend struct FHALPlayerStatusRowTestAccess;
	static double Now();
	void ResetCover();
	void StartRepaint();
	void StopRepaint();
	int64 TrackedRound = INDEX_NONE;
	int32 TrackedNumber = 0;
	double CoverStartedAt = 0.;
	bool bSeenAlive = false, bCovered = false;
	TSharedPtr<FActiveTimerHandle> RepaintTimer;
};
