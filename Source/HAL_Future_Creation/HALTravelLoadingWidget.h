// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "HALTravelLoadingWidget.generated.h"

class UMaterialInstanceDynamic;
class UProgressBar;
class UTextBlock;
class UTexture2D;

/** Snapshot of one player seat captured right before leaving a room or match. */
USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALTravelRosterSlot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Loading|Roster")
	int32 SeatIndex = 0;

	UPROPERTY(BlueprintReadOnly, Category="Loading|Roster")
	int32 PlayerNumber = 1;

	UPROPERTY(BlueprintReadOnly, Category="Loading|Roster")
	bool bOccupied = false;

	UPROPERTY(BlueprintReadOnly, Category="Loading|Roster")
	bool bIsHost = false;

	UPROPERTY(BlueprintReadOnly, Category="Loading|Roster")
	FName VehicleId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category="Loading|Roster")
	FText VehicleName;

	UPROPERTY(BlueprintReadOnly, Category="Loading|Roster")
	TObjectPtr<UTexture2D> VehicleIcon = nullptr;

	UPROPERTY(BlueprintReadOnly, Category="Loading|Roster")
	FLinearColor SlotColor = FLinearColor::White;
};

/** Staggered progress fill profiles that mimic real asset/connection pauses. */
UENUM(BlueprintType)
enum class EHALTravelProgressStyle : uint8
{
	/** Quick burst, stalls around 65~75%, then surges to 100%. */
	FastStallSurge,
	/** Climbs in two steps with short hitch pauses before snapping to 100%. */
	DoubleHitchBurst,
	/** Creeps slowly at first, then accelerates rapidly to completion. */
	SlowCrawlRocket
};

/** Reusable front-end loading screen with randomized extra hold, realistic progress pauses, and roster snapshots. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API UHALTravelLoadingWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Extra hold added on top of real map travel so loading bars and tips stay readable. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Loading|Timing", meta=(ClampMin="0.0", ClampMax="5.0", Units="s"))
	float ExtraHoldMinSeconds = 0.4f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Loading|Timing", meta=(ClampMin="0.0", ClampMax="5.0", Units="s"))
	float ExtraHoldMaxSeconds = 2.0f;

	/** Short dwell at 100% before removing the loading screen. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Loading|Timing", meta=(ClampMin="0.0", ClampMax="1.0", Units="s"))
	float CompletionFlashSeconds = 0.16f;

	/** Pick a random progress pacing curve on every transition. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Loading|Timing")
	bool bRandomizeProgressStyle = true;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Loading|Timing", meta=(EditCondition="!bRandomizeProgressStyle"))
	EHALTravelProgressStyle FixedProgressStyle = EHALTravelProgressStyle::FastStallSurge;

	/** Optional tip pool displayed in TXT_TipContext, or TipText in older layouts. Supports Shift+Enter and \n line breaks. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Loading|Tips", meta=(MultiLine="true"))
	TArray<FText> RandomTips;

	/** Optionally force PercentText color so theme tint stays locked on compile/runtime (#A189D3FF default). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Loading|Style")
	bool bOverridePercentTextColor = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Loading|Style", meta=(EditCondition="bOverridePercentTextColor"))
	FLinearColor PercentTextColor = FLinearColor(FColor(0xA1, 0x89, 0xD3, 0xFF));

	UPROPERTY(BlueprintReadOnly, meta=(BindWidgetOptional), Category="Loading|Widgets")
	TObjectPtr<UProgressBar> LoadingProgressBar;

	UPROPERTY(BlueprintReadOnly, meta=(BindWidgetOptional), Category="Loading|Widgets")
	TObjectPtr<UTextBlock> PercentText;

	UPROPERTY(BlueprintReadOnly, meta=(BindWidgetOptional), Category="Loading|Widgets")
	TObjectPtr<UTextBlock> TipText;

	UFUNCTION(BlueprintImplementableEvent, Category="Loading")
	void OnLoadingProgressUpdated(float Progress01, int32 Percent);

	UFUNCTION(BlueprintImplementableEvent, Category="Loading")
	void OnTravelPresentationStarted();

	UFUNCTION(BlueprintPure, Category="Loading")
	float GetDisplayedProgress() const { return DisplayedProgress; }

	UFUNCTION(BlueprintPure, Category="Loading")
	int32 GetDisplayedPercent() const;

	UFUNCTION(BlueprintPure, Category="Loading")
	TArray<FHALTravelRosterSlot> GetTravelRoster() const;

	void StartPresentation();
	void BeginFinishHold(TFunction<void()> InOnHoldFinished);
	void CancelPresentation();

protected:
	virtual void NativePreConstruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	void RefreshPlayerRoster();
	void ResolveMaterialProgressWidgets();
	void ApplyTextStyle();
	float EvaluateStaggeredCurve(float Alpha) const;
	void ApplyProgressVisual(float NewProgress);

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MaterialProgress;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> MaterialProgressText;

	bool bPresenting = false;
	bool bHoldActive = false;
	bool bCompletedHold = false;
	float WaitElapsed = 0.f;
	float HoldElapsed = 0.f;
	float ChosenExtraHoldSeconds = 0.f;
	float HoldStartProgress = 0.05f;
	float DisplayedProgress = 0.05f;
	int32 LastBroadcastPercent = -1;
	EHALTravelProgressStyle ActiveStyle = EHALTravelProgressStyle::FastStallSurge;
	TFunction<void()> OnHoldFinished;
};
