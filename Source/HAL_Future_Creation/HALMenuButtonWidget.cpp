#include "HALMenuButtonWidget.h"

#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"

void UHALMenuButtonWidget::SetActionName(const FText& InActionName)
{
	ActionName=InActionName;
	if (TXT_ActionName) { TXT_ActionName->SetText(ActionName); }
}

void UHALMenuButtonWidget::SetFunctionIcon(UTexture2D* InIcon)
{
	FunctionIcon=InIcon;
	ApplyContent();
}

UWidget* UHALMenuButtonWidget::GetFocusTarget() const { return BTN_ClickArea; }

void UHALMenuButtonWidget::ConfigureControls()
{
	// The child Button owns navigation/activation; a second focus stop on the wrapper is unnecessary.
	SetIsFocusable(false);
	if (BTN_ClickArea)
	{
		BTN_ClickArea->SetIsEnabled(GetIsEnabled());
		auto Style=BTN_ClickArea->GetStyle();
		Style.Normal.DrawAs=Style.Hovered.DrawAs=Style.Pressed.DrawAs=Style.Disabled.DrawAs=ESlateBrushDrawType::NoDrawType;
		BTN_ClickArea->SetStyle(Style);
	}
	if (HB_Content)
	{
		if (!bCapturedContentOpacity) { AuthoredContentOpacity=HB_Content->GetRenderOpacity(); bCapturedContentOpacity=true; }
		HB_Content->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
}

void UHALMenuButtonWidget::ApplyContent()
{
	if (TXT_ActionName) { TXT_ActionName->SetText(ActionName); }
	if (IMG_FunctionIcon)
	{
		IMG_FunctionIcon->SetBrushFromTexture(FunctionIcon,false);
		IMG_FunctionIcon->SetVisibility(FunctionIcon?ESlateVisibility::HitTestInvisible:ESlateVisibility::Hidden);
	}
}

void UHALMenuButtonWidget::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	ConfigureControls(); ApplyContent(); RefreshAppearance();
}

void UHALMenuButtonWidget::NativePreConstruct()
{
	Super::NativePreConstruct();
	ConfigureControls(); ApplyContent(); RefreshAppearance();
}

void UHALMenuButtonWidget::NativeConstruct()
{
	Super::NativeConstruct();
	ConfigureControls();
	if (BTN_ClickArea) { BTN_ClickArea->OnClicked.AddUniqueDynamic(this,&ThisClass::HandleClicked); }
	bHovered=false;
	auto* Player=GetOwningPlayer();
	bFocused=Player && (HasUserFocus(Player) || HasUserFocusedDescendants(Player));
	ApplyContent(); RefreshAppearance();
}

void UHALMenuButtonWidget::NativeDestruct()
{
	if (BTN_ClickArea) { BTN_ClickArea->OnClicked.RemoveDynamic(this,&ThisClass::HandleClicked); }
	bFocused=false; bHovered=false;
	RefreshAppearance();
	Super::NativeDestruct();
}

bool UHALMenuButtonWidget::IsInteractive() const
{
	const auto CurrentVisibility=GetVisibility();
	return GetIsEnabled() && BTN_ClickArea && BTN_ClickArea->GetIsEnabled()
		&& CurrentVisibility!=ESlateVisibility::Hidden && CurrentVisibility!=ESlateVisibility::Collapsed;
}

bool UHALMenuButtonWidget::IsOwningSlateUser(uint32 UserIndex) const
{
	const auto* Player=GetOwningLocalPlayer();
	const auto User=Player?Player->GetSlateUser():nullptr;
	return User?UserIndex==User->GetUserIndex():UserIndex==0;
}

void UHALMenuButtonWidget::RefreshAppearance()
{
	const bool bPreview=IsDesignTime();
	const bool bDisabled=!GetIsEnabled() || (BTN_ClickArea && !BTN_ClickArea->GetIsEnabled())
		|| (bPreview && PreviewState==EHALMenuButtonPreviewState::Disabled);
	bSelected=!bDisabled && (bPreview?PreviewState==EHALMenuButtonPreviewState::Selected:IsInteractive() && (bFocused || bHovered));
	auto Show=[](UWidget* Widget,bool bShow)
	{ if (Widget) { Widget->SetVisibility(bShow?ESlateVisibility::HitTestInvisible:ESlateVisibility::Hidden); } };
	// Hidden retains each plate's authored desired size, so selection never changes the row's layout.
	Show(IMG_NormalPlate,!bSelected);
	Show(IMG_SelectedPlate,bSelected); Show(IMG_SelectedAccent,bSelected); Show(IMG_SelectionMarker,bSelected);
	const FLinearColor ContentColor=bSelected?SelectedContentColor:NormalContentColor;
	if (TXT_ActionName) { TXT_ActionName->SetColorAndOpacity(FSlateColor(ContentColor)); }
	if (IMG_FunctionIcon) { IMG_FunctionIcon->SetColorAndOpacity(ContentColor); }
	if (HB_Content) { HB_Content->SetRenderOpacity(AuthoredContentOpacity*(bDisabled?FMath::Clamp(DisabledContentOpacity,0.f,1.f):1.f)); }
}

void UHALMenuButtonWidget::SetIsEnabled(bool bInIsEnabled)
{
	Super::SetIsEnabled(bInIsEnabled);
	if (BTN_ClickArea) { BTN_ClickArea->SetIsEnabled(bInIsEnabled); }
	if (!bInIsEnabled) { bFocused=false; bHovered=false; }
	RefreshAppearance();
}

void UHALMenuButtonWidget::SetVisibility(ESlateVisibility InVisibility)
{
	Super::SetVisibility(InVisibility);
	if (InVisibility==ESlateVisibility::Hidden || InVisibility==ESlateVisibility::Collapsed)
	{ bFocused=false; bHovered=false; }
	RefreshAppearance();
}

void UHALMenuButtonWidget::NativeOnAddedToFocusPath(const FFocusEvent& Event)
{
	Super::NativeOnAddedToFocusPath(Event);
	if (IsOwningSlateUser(Event.GetUser())) { bFocused=true; RefreshAppearance(); }
}

void UHALMenuButtonWidget::NativeOnRemovedFromFocusPath(const FFocusEvent& Event)
{
	Super::NativeOnRemovedFromFocusPath(Event);
	if (IsOwningSlateUser(Event.GetUser()))
	{
		// The pointer may still sit over this row after stick/keyboard navigation. It must move to reselect it.
		bFocused=false; bHovered=false; RefreshAppearance();
	}
}

void UHALMenuButtonWidget::HoverForUser(uint32 UserIndex)
{
	if (!IsOwningSlateUser(UserIndex) || !IsInteractive()) { return; }
	bHovered=true;
	if (auto* Player=GetOwningPlayer()) { BTN_ClickArea->SetUserFocus(Player); }
	RefreshAppearance();
}

void UHALMenuButtonWidget::NativeOnMouseEnter(const FGeometry& Geometry,const FPointerEvent& Event)
{
	Super::NativeOnMouseEnter(Geometry,Event);
	HoverForUser(Event.GetUserIndex());
}

void UHALMenuButtonWidget::NativeOnMouseLeave(const FPointerEvent& Event)
{
	Super::NativeOnMouseLeave(Event);
	if (IsOwningSlateUser(Event.GetUserIndex())) { bHovered=false; RefreshAppearance(); }
}

FReply UHALMenuButtonWidget::NativeOnMouseMove(const FGeometry& Geometry,const FPointerEvent& Event)
{
	if (!Event.GetCursorDelta().IsNearlyZero()) { HoverForUser(Event.GetUserIndex()); }
	return Super::NativeOnMouseMove(Geometry,Event);
}

void UHALMenuButtonWidget::HandleClicked()
{
	if (IsInteractive()) { OnNativeClicked.Broadcast(); OnClicked.Broadcast(); }
}
