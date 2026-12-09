#include "HALInputHintsWidget.h"
#include "HALDrivingControls.h"

#include "Components/PanelWidget.h"
#include "Engine/LocalPlayer.h"

void UHALInputHintsWidget::NativePreConstruct()
{
	Super::NativePreConstruct();
	if (IsDesignTime())
	{
		CurrentDevice=PreviewInputDevice;
		bCurrentScreenDriving=bPreviewScreenDriving;
	}
	RefreshPanelVisibility();
}

void UHALInputHintsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	auto* Player=GetOwningLocalPlayer();
	BindInputSource(Player?Player->GetSubsystem<UHALInputHintSubsystem>():nullptr,
		Player?Player->GetSubsystem<UHALDrivingControls>():nullptr);
}

void UHALInputHintsWidget::NativeDestruct()
{
	UnbindInputSource();
	Super::NativeDestruct();
}

void UHALInputHintsWidget::BindInputSource(UHALInputHintSubsystem* Source, UHALDrivingControls* DrivingControls)
{
	UnbindInputSource(); BoundInputSource=Source; BoundDrivingControls=DrivingControls;
	if (Source) { DeviceChangedHandle=Source->OnInputDeviceChanged.AddUObject(this,&ThisClass::ApplyInputDevice); }
	if (DrivingControls) { DrivingModeChangedHandle=DrivingControls->OnModeChanged.AddUObject(this,&ThisClass::ApplyDrivingMode); }
	bCurrentScreenDriving=DrivingControls?DrivingControls->UsesScreenDriving():false;
	ApplyInputDevice(Source?Source->GetCurrentInputDevice():EHALInputHintDevice::KeyboardMouse);
}

void UHALInputHintsWidget::UnbindInputSource()
{
	if (auto* Source=BoundInputSource.Get()) { Source->OnInputDeviceChanged.Remove(DeviceChangedHandle); }
	if (auto* DrivingControls=BoundDrivingControls.Get()) { DrivingControls->OnModeChanged.Remove(DrivingModeChangedHandle); }
	DeviceChangedHandle.Reset(); DrivingModeChangedHandle.Reset(); BoundInputSource.Reset(); BoundDrivingControls.Reset();
}

void UHALInputHintsWidget::ApplyInputDevice(EHALInputHintDevice Device)
{
	CurrentDevice=Device;
	RefreshPanelVisibility();
}

void UHALInputHintsWidget::ApplyDrivingMode(bool bScreenDriving)
{
	bCurrentScreenDriving=bScreenDriving;
	RefreshPanelVisibility();
}

void UHALInputHintsWidget::RefreshPanelVisibility()
{
	const bool bGamepad=CurrentDevice==EHALInputHintDevice::Gamepad;
	const bool bUseScreenPanel=bGamepad && bCurrentScreenDriving && XboxScreenPanel;
	if (KeyboardPanel) { KeyboardPanel->SetVisibility(!bGamepad?ESlateVisibility::HitTestInvisible:ESlateVisibility::Collapsed); }
	if (XboxPanel) { XboxPanel->SetVisibility(bGamepad && !bUseScreenPanel?ESlateVisibility::HitTestInvisible:ESlateVisibility::Collapsed); }
	if (XboxScreenPanel) { XboxScreenPanel->SetVisibility(bUseScreenPanel?ESlateVisibility::HitTestInvisible:ESlateVisibility::Collapsed); }
}
