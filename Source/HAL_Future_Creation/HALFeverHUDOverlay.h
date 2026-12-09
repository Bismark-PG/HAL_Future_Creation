#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

class AHALFeverStageLighting;
class SBorder;
class STextBlock;
class UBorder;
class UHALMatchHUDWidget;
class UTextBlock;
class UWidget;

/** A single, non-interactive paint layer aligned to the actual clock, health lines and energy track. */
class SHALFeverHUDOverlay : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SHALFeverHUDOverlay) {}
	SLATE_END_ARGS()
	void Construct(const FArguments&, UHALMatchHUDWidget* HUD, TSharedPtr<SBorder> NativePlate, TSharedPtr<STextBlock> NativeDigits);
	void SetFever(double RoundStart, bool bDriving);
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
		int32 Layer, const FWidgetStyle&, bool bParentEnabled) const override;

private:
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<AHALFeverStageLighting> Stage;
	TWeakObjectPtr<UBorder> ClockPlate;
	TWeakObjectPtr<UTextBlock> ClockDigits;
	TWeakPtr<SBorder> FallbackPlate;
	TWeakPtr<STextBlock> FallbackDigits;
	TArray<TWeakObjectPtr<UWidget>> HealthTracks;
	TWeakObjectPtr<UWidget> EnergyTrack;
	FLinearColor NormalPlateTint = FLinearColor::White;
	FSlateColor NormalDigitTint = FLinearColor::Black;
	double StartedAt = -1.;
	bool bShowEnergy = false;
};
