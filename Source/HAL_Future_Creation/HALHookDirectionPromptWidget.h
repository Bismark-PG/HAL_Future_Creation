#pragma once

#include "Blueprint/UserWidget.h"
#include "HALHookDirectionPromptWidget.generated.h"

/** Owner-only steering hint shown below the caster during a hook capture. */
UCLASS(NotBlueprintable)
class HAL_FUTURE_CREATION_API UHALHookDirectionPromptWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	bool ShowAcceptedSide(int8 Side, double LocalTime);
protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Cull,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;
private:
	int8 AcceptedSide=0;
	double ConfirmedAt=0;
};
