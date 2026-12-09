#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "HALInputHintSubsystem.h"
#include "HALInputHintsWidget.generated.h"

class UPanelWidget;
class UHALDrivingControls;

/** Passive local hints with an optional screen-driving gamepad layout. The Designer owns text and glyphs. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API UHALInputHintsWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintPure, Category="UI|Input Hints") EHALInputHintDevice GetCurrentInputDevice() const { return CurrentDevice; }
protected:
	/** Both named panels are required in Designer subclasses. Only their visibility is changed. */
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UPanelWidget> KeyboardPanel;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UPanelWidget> XboxPanel;
	/** Optional screen-direction gamepad layout. Older widgets fall back to XboxPanel. */
	UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UPanelWidget> XboxScreenPanel;
	/** Designer preview only. Runtime immediately uses the owning local player's latest input. */
	UPROPERTY(EditAnywhere, Category="Input Hints|Preview") EHALInputHintDevice PreviewInputDevice=EHALInputHintDevice::KeyboardMouse;
	UPROPERTY(EditAnywhere, Category="Input Hints|Preview", meta=(EditCondition="PreviewInputDevice == EHALInputHintDevice::Gamepad"))
	bool bPreviewScreenDriving=false;
	virtual void NativePreConstruct() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
private:
	friend struct FHALInputHintsTestAccess;
	void BindInputSource(UHALInputHintSubsystem* Source, UHALDrivingControls* DrivingControls=nullptr);
	void UnbindInputSource();
	void ApplyInputDevice(EHALInputHintDevice Device);
	void ApplyDrivingMode(bool bScreenDriving);
	void RefreshPanelVisibility();
	TWeakObjectPtr<UHALInputHintSubsystem> BoundInputSource;
	TWeakObjectPtr<UHALDrivingControls> BoundDrivingControls;
	FDelegateHandle DeviceChangedHandle;
	FDelegateHandle DrivingModeChangedHandle;
	EHALInputHintDevice CurrentDevice=EHALInputHintDevice::KeyboardMouse;
	bool bCurrentScreenDriving=false;
};
