#include "HALSkillIconWidget.h"

#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"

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
