#include "HALDrivingMenuWidget.h"
#include "HALArcadeStyle.h"
#include "HALDrivingControls.h"
#include "HALPlayerController.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

bool UHALDrivingMenuWidget::CanSwitchMode() const
{
	const auto* Preference = UHALDrivingControls::For(GetOwningPlayer());
	return Preference && Preference->CanChangeMode();
}

TSharedPtr<SWidget> UHALDrivingMenuWidget::InitialFocus() const
{
	return CanSwitchMode() ? ModeButton.Pin() : ResumeButton.Pin();
}

FText UHALDrivingMenuWidget::ModeLabel() const
{
	auto* Preference = UHALDrivingControls::For(GetOwningPlayer());
	return Preference ? Preference->OptionLabel() : FText::GetEmpty();
}

void UHALDrivingMenuWidget::SwitchMode()
{
	if (auto* Preference = UHALDrivingControls::For(GetOwningPlayer())) { Preference->Toggle(); }
}

void UHALDrivingMenuWidget::BackMenu()
{
	if (auto* PC = GetOwningPlayer<AHALPlayerController>(); PC && PC->IsLocalDrivingMenuOpen())
	{
		PC->ToggleRoomMenu();
	}
}

TSharedRef<SWidget> UHALDrivingMenuWidget::RebuildWidget()
{
	SetIsFocusable(true);
	ResetMenuControls();
	const auto Switch = FSimpleDelegate::CreateUObject(this, &ThisClass::SwitchMode);
	const auto Back = FSimpleDelegate::CreateUObject(this, &ThisClass::BackMenu);
	auto Mode = SNew(SButton).Tag(TEXT("HALDrivingMenu.Mode")).HAlign(HAlign_Center)
		.ContentPadding(FMargin(18,10))
		.IsEnabled_UObject(this, &ThisClass::CanSwitchMode)
		.OnClicked_Lambda([Switch] { Switch.ExecuteIfBound(); return FReply::Handled(); })
		[SNew(STextBlock).Text_UObject(this, &ThisClass::ModeLabel).Font(FCoreStyle::GetDefaultFontStyle("Bold",17))];
	auto Resume = HALArcade::Button(TEXT("ゲームに戻る"), Back);
	ModeButton = Mode;
	ResumeButton = Resume;
	RegisterMenuControl(Mode, Switch);
	RegisterMenuControl(Resume, Back);
	return SNew(SBorder).HAlign(HAlign_Center).VAlign(VAlign_Center)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0,0,0,.44f))
		[
			SNew(SBox).WidthOverride(360)
			[
				SNew(SBorder).Padding(18).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(HALArcade::Panel())
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,10)[HALArcade::Text(TEXT("操作設定"))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)[Mode]
					+ SVerticalBox::Slot().AutoHeight()[Resume]
				]
			]
		];
}
