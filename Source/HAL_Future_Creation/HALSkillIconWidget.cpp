#include "HALSkillIconWidget.h"

#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"

void UHALSkillIconWidget::ApplyChargeCount(const FHALRoomView& View)
{
	if (!OV_ChargeCount) { return; }

	static const FName ChargeVehicleId(TEXT("Car_07"));
	const auto& Energy = View.LocalUltimateEnergy;
	const auto Count = Energy.GetStoredUseCount();
	const bool bShowCount = View.SelectedVehicleId == ChargeVehicleId && View.bShowUltimateEnergy
		&& !View.bSpectating && Count.IsSet() && IMG_ChargePlate && TXT_ChargeCount;
	OV_ChargeCount->SetVisibility(bShowCount ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	if (!bShowCount) { return; }

	TXT_ChargeCount->SetText(FText::Format(NSLOCTEXT("HALSkillIcon", "ChargeCount", "×{0}"), Count.GetValue()));
	// The Designer already tints the brush. Replace that tint instead of multiplying a second colour into it.
	IMG_ChargePlate->SetBrushTintColor(FSlateColor(Energy.bCanActivate ? ReadyChargePlateTint : UnavailableChargePlateTint));
	TXT_ChargeCount->SetColorAndOpacity(FSlateColor(Energy.bCanActivate ? ReadyChargeTextTint : UnavailableChargeTextTint));
}

void UHALSkillIconWidget::NativePreConstruct()
{
	Super::NativePreConstruct();
	ApplyInputDevice(IsDesignTime()?PreviewInputDevice:CurrentDevice);
}

void UHALSkillIconWidget::NativeConstruct()
{
	Super::NativeConstruct();
	auto* Player=GetOwningLocalPlayer();
	BindInputSource(Player?Player->GetSubsystem<UHALInputHintSubsystem>():nullptr);
}

void UHALSkillIconWidget::NativeDestruct()
{
	UnbindInputSource();
	Super::NativeDestruct();
}

void UHALSkillIconWidget::BindInputSource(UHALInputHintSubsystem* Source)
{
	UnbindInputSource(); BoundInputSource=Source;
	if (Source) { DeviceChangedHandle=Source->OnInputDeviceChanged.AddUObject(this,&ThisClass::ApplyInputDevice); }
	ApplyInputDevice(Source?Source->GetCurrentInputDevice():EHALInputHintDevice::KeyboardMouse);
}

void UHALSkillIconWidget::UnbindInputSource()
{
	if (auto* Source=BoundInputSource.Get()) { Source->OnInputDeviceChanged.Remove(DeviceChangedHandle); }
	DeviceChangedHandle.Reset(); BoundInputSource.Reset();
}

void UHALSkillIconWidget::ApplyInputDevice(EHALInputHintDevice Device)
{
	CurrentDevice=Device;
	if (TXT_InputKey) { TXT_InputKey->SetText(Device==EHALInputHintDevice::Gamepad?GamepadInputText:KeyboardInputText); }
}
