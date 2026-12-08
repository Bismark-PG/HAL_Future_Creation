#pragma once

#include "CoreMinimal.h"
#include "Extensions/UserWidgetExtension.h"
#include "HALSkillReadyPulseExtension.generated.h"

class UImage;
class UMaterialInstanceDynamic;
class UWorld;
struct FPaintContext;

/** Procedural glints outside the shared cut-corner plate. Lengths are local Image/UMG units before DPI scaling. */
USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALSkillReadySpikesSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes")
	bool bEnabled = true;

	/** Alternating groups require an even count; odd inputs round up to the next even count. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="8", ClampMax="64", Delta="2"))
	int32 Count = 16;

	/** Shortest randomly selected reach at the bright peak. Clamped to MaxLength. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="0", ClampMax="64"))
	float MinLength = 8.f;

	/** Maximum outward reach at the bright peak. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="0", ClampMax="64"))
	float MaxLength = 20.f;

	/** Minimum peak reach as a fraction of its random full length. Adjacent peaks use opposite pulse phases. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="0", ClampMax="1"))
	float RetractedScale = 0.25f;

	/** Additional outward path offset in pixels of the 512px reference artwork; 3 matches the expanded outline. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="0", ClampMax="32"))
	float ContourOutsetPixels = 3.f;

	/** Controls the rounded peak's width; neighbouring peaks are joined by continuous curves. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="1", ClampMax="32"))
	float BaseWidth = 9.f;

	/** Bezier handle fraction at each valley. Higher values hold the low curve wider. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="0.1", ClampMax="0.9"))
	float ValleyRoundness = 0.65f;

	/** Clockwise lap duration = PeriodSeconds * PulsesPerLap. Movement remains constant through pulse peaks/troughs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="1", ClampMax="16"))
	float PulsesPerLap = 4.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="0", ClampMax="1"))
	float MaxOpacity = 0.9f;

	/** Higher values concentrate each group's extension and glint around its own bright peak. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(ClampMin="1", ClampMax="8"))
	float PulseExponent = 3.f;

	/** Five clockwise UV corners, starting at top-left. Defaults follow the common 512px outline's stroke centre. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Spikes", meta=(AdvancedDisplay))
	TArray<FVector2D> ContourUV = {
		FVector2D(116.0 / 512.0, 77.0 / 512.0), FVector2D(436.0 / 512.0, 77.0 / 512.0),
		FVector2D(480.0 / 512.0, 130.0 / 512.0), FVector2D(412.0 / 512.0, 433.0 / 512.0),
		FVector2D(24.0 / 512.0, 433.0 / 512.0)
	};
};

/** Local presentation settings; readiness and the actual energy amount still come from the room view. */
USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALSkillReadyPulseSettings
{
	GENERATED_BODY()

	/** One complete bright/dim cycle, in real seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Pulse", meta=(Units="s", ClampMin="0.1", ClampMax="10"))
	float PeriodSeconds = 0.8f;

	/** Cosmetic sampling interval. Independent of the recharge display timer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Pulse", meta=(Units="s", ClampMin="0.01", ClampMax="0.1"))
	float UpdateIntervalSeconds = 0.033f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Pulse", meta=(ClampMin="0", ClampMax="1"))
	float OutlineMinOpacity = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Pulse", meta=(ClampMin="0", ClampMax="1"))
	float OutlineMaxOpacity = 1.f;

	/** Maximum FlashAmount on the existing energy-fill material; does not change FillPercent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Pulse", meta=(ClampMin="0", ClampMax="1"))
	float EnergyFlashStrength = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ready Pulse")
	FHALSkillReadySpikesSettings Spikes;
};

/** One shared, cosmetic clock for an existing outline Image and energy-fill material. No reparenting or Tick. */
UCLASS(BlueprintType)
class HAL_FUTURE_CREATION_API UHALSkillReadyPulseExtension : public UUserWidgetExtension
{
	GENERATED_BODY()
public:
	/** Call after the Designer children exist. False means a target or its FlashAmount parameter is missing. */
	UFUNCTION(BlueprintCallable, BlueprintCosmetic, Category="Skill|Ready Pulse", meta=(DisplayName="Configure Skill Ready Pulse"))
	bool ConfigureReadyPulse(UImage* InReadyOutline, UImage* InEnergyFill, const FHALSkillReadyPulseSettings& InSettings);

	/** Submit bEnergyVisible && View.bCanActivate. Repeated true values preserve the current phase and timer. */
	UFUNCTION(BlueprintCallable, BlueprintCosmetic, Category="Skill|Ready Pulse", meta=(DisplayName="Set Skill Ready Pulse"))
	void SetReady(bool bReady);

	/** Force an immediate stop for reset/return-to-room; Destruct also invokes this automatically. */
	UFUNCTION(BlueprintCallable, BlueprintCosmetic, Category="Skill|Ready Pulse", meta=(DisplayName="Reset Skill Ready Pulse"))
	void ResetReadyPulse();

	UFUNCTION(BlueprintPure, Category="Skill|Ready Pulse")
	bool IsReadyPulseActive() const { return bRunning; }

	/** Bind the SkillIcon UserWidget whose OnPaint calls DrawReadySpikes. Null unbinds only the optional spikes. */
	UFUNCTION(BlueprintCallable, BlueprintCosmetic, Category="Skill|Ready Pulse", meta=(DisplayName="Set Skill Ready Spikes Paint Widget"))
	void SetReadySpikesPaintWidget(UUserWidget* InPaintWidget);

	/** Call once from the bound SkillIcon's OnPaint. Uses the outline's paint geometry and tint, with a transparent centre. */
	UFUNCTION(BlueprintCallable, BlueprintPure=false, BlueprintCosmetic, Category="Skill|Ready Pulse", meta=(DisplayName="Draw Skill Ready Spikes"))
	void DrawReadySpikes(UPARAM(ref) FPaintContext& Context) const;

	virtual void Destruct() override;
	virtual void BeginDestroy() override;
private:
	friend struct FHALSkillReadyPulseTestAccess;
	bool HasValidTargets() const;
	void TryStartPulse();
	void UpdatePulse();
	void ApplyPulseAt(double RealTimeSeconds);
	void StopPulse();
	void ClearPulseTimer();
	void InvalidateSpikesPaint() const;
	bool CanDrawReadySpikes() const;
	float GetSpikeEnvelope(int32 SpikeIndex) const;
	void RebuildSpikePattern();
	FVector2D SampleSpikeProfile(int32 SpikeIndex, bool bFalling, double T, double HalfSpacing) const;
	/** Inner/outer pairs with smoothly joined group opacity, including a duplicate closing pair. */
	void BuildSpikeStrip(FVector2D ImageSize, TArray<FVector2D>& OutPoints, TArray<float>& OutOpacities) const;

	TWeakObjectPtr<UImage> ReadyOutline;
	TWeakObjectPtr<UImage> EnergyFill;
	TWeakObjectPtr<UMaterialInstanceDynamic> EnergyMaterial;
	TWeakObjectPtr<UWorld> TimerWorld;
	TWeakObjectPtr<UUserWidget> SpikesPaintWidget;
	FTimerHandle PulseTimer;
	FHALSkillReadyPulseSettings Settings;
	double StartRealTimeSeconds = 0;
	float CurrentPulse = 0.f;
	double SpikesTravelPhase = 0;
	TArray<float> SpikeHeightFractions;
	bool bRequestedReady = false;
	bool bRunning = false;
};
