#include "HALPracticeControlsWidget.h"
#include "HALDrivingControls.h"
#include "HALVehicleCatalog.h"
#include "TestVehiclePawn.h"
#include "VehicleRecoveryComponent.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "InputAction.h"

namespace
{
	FString KeyLabel(FKey Key)
	{
		static const TMap<FKey,FString> Labels = {
			{EKeys::Gamepad_LeftX,TEXT("L スティック")}, {EKeys::Gamepad_FaceButton_Bottom,TEXT("A")},
			{EKeys::Gamepad_FaceButton_Right,TEXT("B")}, {EKeys::Gamepad_FaceButton_Left,TEXT("X")},
			{EKeys::Gamepad_FaceButton_Top,TEXT("Y")}, {EKeys::Gamepad_RightShoulder,TEXT("RB")},
			{EKeys::Gamepad_LeftShoulder,TEXT("LB")}, {EKeys::Gamepad_LeftTrigger,TEXT("LT")},
			{EKeys::Gamepad_RightTrigger,TEXT("RT")}, {EKeys::Gamepad_Special_Left,TEXT("View")},
			{EKeys::Gamepad_Special_Right,TEXT("Menu")}, {EKeys::SpaceBar,TEXT("Space")},
			{EKeys::LeftMouseButton,TEXT("左クリック")}, {EKeys::RightMouseButton,TEXT("右クリック")}
		};
		if (const FString* Label = Labels.Find(Key)) { return *Label; }
		return Key.GetDisplayName(false).ToString();
	}
}

void UHALPracticeControlsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetIsFocusable(false);
	if (auto* Player = GetOwningLocalPlayer())
	{
		Inputs = Player->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
		HintSource = Player->GetSubsystem<UHALInputHintSubsystem>();
		if (Inputs.IsValid()) { Inputs->ControlMappingsRebuiltDelegate.AddUniqueDynamic(this, &ThisClass::RefreshBindings); }
		if (HintSource.IsValid()) { DeviceHandle = HintSource->OnInputDeviceChanged.AddUObject(this, &ThisClass::DeviceChanged); }
	}
	RefreshBindings();
}

void UHALPracticeControlsWidget::NativeDestruct()
{
	if (Inputs.IsValid()) { Inputs->ControlMappingsRebuiltDelegate.RemoveDynamic(this, &ThisClass::RefreshBindings); }
	if (HintSource.IsValid()) { HintSource->OnInputDeviceChanged.Remove(DeviceHandle); }
	Inputs.Reset(); HintSource.Reset(); Driver.Reset(); Catalog.Reset(); VehicleId = NAME_None;
	Super::NativeDestruct();
}

void UHALPracticeControlsWidget::DeviceChanged(EHALInputHintDevice) { RefreshBindings(); }

void UHALPracticeControlsWidget::ApplyPracticeView(const FHALRoomView& View)
{
	auto* Car = GetOwningPlayerPawn<ATestVehiclePawn>();
	const bool bDriving = Car && View.bRoomAvailable && View.Phase == EHALRoomPhase::Open
		&& View.LocalPhase == EHALRoomPlayerPhase::Ready && !View.bMenuVisible;
	SetVisibility(bDriving ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	if (!bDriving) { Driver.Reset(); return; }
	auto* Controls = UHALDrivingControls::For(GetOwningPlayer());
	const bool bScreen = Controls && Controls->UsesScreenDriving();
	if (Driver.Get() == Car && Catalog.Get() == View.LoadedCatalog && VehicleId == View.SelectedVehicleId && bScreenDriving == bScreen) { return; }
	Driver = Car; Catalog = View.LoadedCatalog; VehicleId = View.SelectedVehicleId; bScreenDriving = bScreen;
	RefreshBindings();
}

void UHALPracticeControlsWidget::RefreshBindings()
{
	const auto* Car = Driver.Get();
	if (!Car || !Inputs.IsValid()) { return; }
	const bool bPad = HintSource.IsValid() && HintSource->GetCurrentInputDevice() == EHALInputHintDevice::Gamepad;
	const auto Keys = [this,bPad](const UInputAction* Action)
	{
		TArray<FString> Names;
		if (Action)
		{
			for (const auto& Key : Inputs->QueryKeysMappedToAction(Action))
			{
				if (Key.IsValid() && Key.IsGamepadKey() == bPad) { Names.AddUnique(KeyLabel(Key)); }
			}
		}
		Names.Sort();
		return Names.IsEmpty() ? FString(TEXT("—")) : FString::Join(Names,TEXT(" · "));
	};
	const bool bScreen = bPad && bScreenDriving;
	SteeringLabel->SetText(bScreen ? NSLOCTEXT("HALPractice","ScreenSteer","画面方向へ走行") : NSLOCTEXT("HALPractice","Steer","ハンドル"));
	SteeringKeys->SetText(FText::FromString(bScreen ? KeyLabel(EKeys::Gamepad_LeftX) : Keys(Car->GetSteeringAction())));
	PedalKeys->SetText(FText::FromString(Keys(Car->GetThrottleAction()) + TEXT(" / ") + Keys(Car->GetBrakeAction())));
	DriftKeys->SetText(FText::FromString(Keys(Car->GetHandbrakeAction())));
	LaunchKeys->SetText(FText::FromString(Keys(Car->GetLaunchAction())));
	SkillKeys->SetText(FText::FromString(Keys(Car->GetPrimarySkillAction())));
	const auto* Entry = Catalog.IsValid() ? Catalog->Vehicles.FindByPredicate([this](const auto& V) { return V.VehicleId == VehicleId; }) : nullptr;
	SkillLabel->SetText(Entry && !Entry->PrimarySkillName.IsEmpty() ? Entry->PrimarySkillName : NSLOCTEXT("HALPractice","PrimarySkill","車両スキル"));
	const FText Hint = Entry ? Entry->PrimarySkillInputHint : FText::GetEmpty();
	SkillHint->SetText(Hint);
	SkillHint->SetVisibility(Hint.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	const auto* Recovery = Car->FindComponentByClass<UVehicleRecoveryComponent>();
	const FText RecoveryKey = FText::FromString(Keys(Car->GetSelfRightAction()));
	RecoveryKeys->SetText(Recovery ? FText::Format(NSLOCTEXT("HALPractice","RecoveryTaps","{0} × {1}"), RecoveryKey, FText::AsNumber(Recovery->GetRequiredPresses())) : RecoveryKey);
	RoomMenuKey->SetText(FText::FromString(bPad ? KeyLabel(EKeys::Gamepad_Special_Right) : TEXT("Esc")));
}
