#pragma once

#include "HALMenuWidgetBase.h"
#include "HALDrivingMenuWidget.generated.h"

/** Local controls menu for a play world that does not have a room screen. */
UCLASS()
class UHALDrivingMenuWidget : public UHALMenuWidgetBase
{
	GENERATED_BODY()
public:
	TSharedPtr<SWidget> InitialFocus() const;
protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void BackMenu() override;
private:
	TWeakPtr<SWidget> ModeButton;
	TWeakPtr<SWidget> ResumeButton;
	bool CanSwitchMode() const;
	FText ModeLabel() const;
	void SwitchMode();
};
