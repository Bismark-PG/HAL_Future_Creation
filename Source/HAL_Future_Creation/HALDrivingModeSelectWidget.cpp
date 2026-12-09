#include "HALDrivingModeSelectWidget.h"

#include "HALDrivingControls.h"
#include "Animation/WidgetAnimation.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"

namespace
{
	bool IsAccept(const FKey& Key) { return Key == EKeys::Gamepad_FaceButton_Bottom || Key == EKeys::Enter || Key == EKeys::SpaceBar; }
	bool IsBack(const FKey& Key) { return Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Escape; }
}

void UHALDrivingModeSelectWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetIsFocusable(true);
	WheelCard->OnClicked.AddUniqueDynamic(this, &ThisClass::PickWheel);
	ScreenCard->OnClicked.AddUniqueDynamic(this, &ThisClass::PickScreen);
	AcceptButton->OnClicked.AddUniqueDynamic(this, &ThisClass::Accept);
	BackButton->OnClicked.AddUniqueDynamic(this, &ThisClass::Back);
}

void UHALDrivingModeSelectWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(ESlateVisibility::Visible);
	auto* Controls = UHALDrivingControls::For(GetOwningPlayer());
	Preview(Controls && Controls->UsesScreenDriving());
	if (auto* Hints = ULocalPlayer::GetSubsystem<UHALInputHintSubsystem>(GetOwningLocalPlayer()))
	{
		UpdateKeyHints(Hints->GetCurrentInputDevice());
		Hints->OnInputDeviceChanged.AddUObject(this, &ThisClass::UpdateKeyHints);
	}
	PlayAnimation(DrivingDemo, 0.f, 0);
}

void UHALDrivingModeSelectWidget::NativeDestruct()
{
	if (auto* Hints = ULocalPlayer::GetSubsystem<UHALInputHintSubsystem>(GetOwningLocalPlayer()))
	{
		Hints->OnInputDeviceChanged.RemoveAll(this);
	}
	PressedAction = FKey();
	Super::NativeDestruct();
}

void UHALDrivingModeSelectWidget::Preview(bool bScreen)
{
	bPreviewScreen = bScreen;
	WheelFrame->SetBrushColor(bScreen ? IdleBorder : SelectedBorder);
	ScreenFrame->SetBrushColor(bScreen ? SelectedBorder : IdleBorder);
	WheelMark->SetVisibility(bScreen ? ESlateVisibility::Hidden : ESlateVisibility::HitTestInvisible);
	ScreenMark->SetVisibility(bScreen ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
}

void UHALDrivingModeSelectWidget::PickWheel() { Preview(false); }
void UHALDrivingModeSelectWidget::PickScreen() { Preview(true); }
void UHALDrivingModeSelectWidget::Accept() { OnDecision.ExecuteIfBound(bPreviewScreen); }
void UHALDrivingModeSelectWidget::Back() { OnDecision.ExecuteIfBound(TOptional<bool>()); }

void UHALDrivingModeSelectWidget::UpdateKeyHints(EHALInputHintDevice Device)
{
	const bool bPad = Device == EHALInputHintDevice::Gamepad;
	AcceptKey->SetText(FText::FromString(bPad ? TEXT("A") : TEXT("Enter")));
	BackKey->SetText(FText::FromString(bPad ? TEXT("B") : TEXT("Esc")));
}

FReply UHALDrivingModeSelectWidget::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	if (IsAccept(Key) || IsBack(Key))
	{
		// An opening press (or its repeats) cannot also accept this dialog on release.
		if (!Event.IsRepeat()) { PressedAction = Key; }
		return FReply::Handled();
	}
	if (Key == EKeys::Left || Key == EKeys::Gamepad_DPad_Left) { PickWheel(); return FReply::Handled(); }
	if (Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Right) { PickScreen(); return FReply::Handled(); }
	return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

FReply UHALDrivingModeSelectWidget::NativeOnKeyUp(const FGeometry& Geometry, const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	if (!IsAccept(Key) && !IsBack(Key)) { return Super::NativeOnKeyUp(Geometry, Event); }
	if (PressedAction == Key)
	{
		PressedAction = FKey();
		if (IsAccept(Key)) { Accept(); } else { Back(); }
	}
	return FReply::Handled();
}

FReply UHALDrivingModeSelectWidget::NativeOnAnalogValueChanged(const FGeometry& Geometry, const FAnalogInputEvent& Event)
{
	if (Event.GetKey() == EKeys::Gamepad_LeftX)
	{
		if (FMath::Abs(Event.GetAnalogValue()) > .55f) { Preview(Event.GetAnalogValue() > 0.f); }
		return FReply::Handled();
	}
	return Super::NativeOnAnalogValueChanged(Geometry, Event);
}

FNavigationReply UHALDrivingModeSelectWidget::NativeOnNavigation(const FGeometry&, const FNavigationEvent& Event, const FNavigationReply&)
{
	if (Event.GetNavigationType() == EUINavigation::Left) { PickWheel(); }
	if (Event.GetNavigationType() == EUINavigation::Right) { PickScreen(); }
	return FNavigationReply::Stop();
}

FReply UHALDrivingModeSelectWidget::NativeOnMouseButtonDown(const FGeometry&, const FPointerEvent&)
{
	return FReply::Handled().SetUserFocus(TakeWidget(), EFocusCause::Mouse);
}

void UHALDrivingModeSelectWidget::NativeOnFocusLost(const FFocusEvent& Event)
{
	PressedAction = FKey();
	Super::NativeOnFocusLost(Event);
}
