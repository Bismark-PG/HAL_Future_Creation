#include "HALArcadeEntryWidget.h"
#include "HALLANRoomBrowserWidget.h"
#include "HALArcadeStyle.h"
#include "HALFrontEndConfig.h"
#include "HALNetworkGameInstance.h"
#include "HALMenuFeedback.h"
#include "Components/Button.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"

FHALEntryView UHALArcadeEntryWidget::GetEntryView() const
{
	FHALEntryView View;
	if (const auto* GI=GetGameInstance<UHALNetworkGameInstance>())
	{ View.bConnecting=GI->IsConnecting(); View.Message=HALMenuFeedback::Connection(GI->GetConnectionMessage()); View.LastHostAddress=GI->GetLastHostAddress(); }
	return View;
}
void UHALArcadeEntryWidget::PublishEntryView()
{
	const auto View=GetEntryView();
	const bool bViewChanged=!bHasPublishedView || !FHALEntryView::StaticStruct()->CompareScriptStruct(&View,&PublishedView,0);
	if (bViewChanged)
	{
		// The designer also writes View.Message to the idle label. Preserve a visible
		// Japanese notice across unrelated updates without extending its deadline.
		const FText ActiveNotice = StatusLabel && RoomStatusUntil > 0. ? StatusLabel->GetText() : FText::GetEmpty();
		PublishedView=View; bHasPublishedView=true; ReceiveEntryView(View);
		UpdateMainMenu();
		if (View.bConnecting) { HideRoomStatus(); }
		else if (!ActiveNotice.IsEmpty()) { StatusLabel->SetText(ActiveNotice); }
	}

	// Repeated failures may have identical views.
	auto* GI = GetGameInstance<UHALNetworkGameInstance>();
	if (!StatusLabel || !GI || RoomBrowser || View.bConnecting || GI->IsTravelLoadingVisible()) { return; }
	const EHALRoomNotice Notice = GI->TakeRoomNotice();
	if (Notice != EHALRoomNotice::None)
	{
		StatusLabel->SetText(HALMenuFeedback::RoomStatus(Notice));
		StatusLabel->SetRenderOpacity(1.f);
		StatusLabel->SetVisibility(ESlateVisibility::HitTestInvisible);
		// The first world delta may include map load time. Measure screen time independently.
		RoomStatusUntil = FPlatformTime::Seconds() + RoomStatusSeconds;
	}
	else if (RoomStatusUntil > 0. && FPlatformTime::Seconds() >= RoomStatusUntil) { HideRoomStatus(); }
}

void UHALArcadeEntryWidget::SetupRoomStatus()
{
	StatusLabel = Cast<UTextBlock>(GetWidgetFromName(TEXT("RoomStatusText")));
	if (!StatusLabel) { return; }
	HideRoomStatus();
	// Reuse the menu's Japanese typeface and keep the message clear of the buttons.
	FSlateFontInfo Font = Rows.IsEmpty() ? StatusLabel->GetFont() : Rows[0].Text->GetFont();
	Font.Size = 24;
	Font.OutlineSettings.OutlineSize = 3;
	Font.OutlineSettings.OutlineColor = HALArcade::Ink();
	StatusLabel->SetFont(Font);
	StatusLabel->SetColorAndOpacity(FLinearColor::White);
	if (auto* CanvasSlot = Cast<UCanvasPanelSlot>(StatusLabel->Slot))
	{
		CanvasSlot->SetAnchors(FAnchors(.26f, .095f));
		CanvasSlot->SetAlignment(FVector2D(.5f, .5f));
		CanvasSlot->SetOffsets(FMargin(0.f));
		CanvasSlot->SetAutoSize(true);
	}
}

void UHALArcadeEntryWidget::HideRoomStatus()
{
	RoomStatusUntil = 0.;
	if (StatusLabel)
	{
		StatusLabel->SetVisibility(ESlateVisibility::Collapsed);
		StatusLabel->SetRenderOpacity(0.f);
	}
}
void UHALArcadeEntryWidget::OpenConnections()
{
	PublishEntryView(); FocusMenu();
}
bool UHALArcadeEntryWidget::HostRoom()
{ auto* GI=GetGameInstance<UHALNetworkGameInstance>(); const bool Result=GI && GI->HostMatch(); PublishEntryView(); return Result; }
bool UHALArcadeEntryWidget::JoinRoom(const FString& HostIPv4)
{ auto* GI=GetGameInstance<UHALNetworkGameInstance>(); const bool Result=GI && GI->JoinMatch(HostIPv4); PublishEntryView(); return Result; }
void UHALArcadeEntryWidget::CancelConnection()
{ if (auto* GI=GetGameInstance<UHALNetworkGameInstance>()) { GI->CancelConnection(); } }
bool UHALArcadeEntryWidget::SearchLocalRooms()
{
	if (!MountRoomBrowser()) { return false; }
	RoomBrowser->Search();
	return true;
}
void UHALArcadeEntryWidget::OpenManualAddress()
{
	if (MountRoomBrowser()) { RoomBrowser->Manual(); }
}
void UHALArcadeEntryWidget::RestoreRoomBrowser(const FHALLANJoinAttempt& Attempt)
{
	if (MountRoomBrowser()) { RoomBrowser->Restore(Attempt); }
}
bool UHALArcadeEntryWidget::MountRoomBrowser()
{
	auto* GI = GetGameInstance<UHALNetworkGameInstance>();
	if (RoomBrowser || !GI || GI->IsConnecting() || !GetOwningPlayer()) { return false; }
	RoomBrowser = CreateWidget<UHALLANRoomBrowserWidget>(GetOwningPlayer(), UHALLANRoomBrowserWidget::StaticClass());
	if (!RoomBrowser) { return false; }
	GI->TakeRoomNotice();
	HideRoomStatus();
	UpdateMainMenu();
	RoomBrowser->Open(*this);
	return true;
}
void UHALArcadeEntryWidget::CloseRoomBrowser(bool bFocusManual)
{
	if (!RoomBrowser) { return; }
	RoomBrowser->RemoveFromParent();
	RoomBrowser = nullptr;
	SelectedIndex = bFocusManual ? 2 : 1;
	PublishEntryView();
	UpdateMainMenu();
	if (const auto* GI = GetGameInstance<UHALNetworkGameInstance>(); GI && !GI->IsConnecting())
	{
		FocusMenu();
	}
}
void UHALArcadeEntryWidget::BackMenu()
{
	if (RoomBrowser) { RoomBrowser->Back(); return; }
	if (auto* GI=GetGameInstance<UHALNetworkGameInstance>(); GI && GI->IsConnecting()) { GI->CancelConnection(); return; }
	// The main menu is the root. Back only dismisses a browser or connection.
}
void UHALArcadeEntryWidget::RefreshEntry()
{
	const auto* GI=GetGameInstance<UHALNetworkGameInstance>(); if (!GI) { return; }
	if (RoomBrowser) { RoomBrowser->Poll(); return; }
	const bool Busy=GI->IsConnecting();
	PublishEntryView();
	if (bInactive || FSlateApplication::Get().GetActiveModalWindow()) { return; }
	if (bLastBusy!=Busy || !IsMenuControlFocused()) { bLastBusy=Busy; FocusMenu(); }
}
void UHALArcadeEntryWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetupMainMenu();
	PublishEntryView();
	// The first normal refresh, after construction, can now consume any pending notice.
	SetupRoomStatus();
	GetWorld()->GetTimerManager().SetTimer(RefreshTimer,this,&ThisClass::RefreshEntry,.1f,true);
}
void UHALArcadeEntryWidget::NativeDestruct()
{
	HideRoomStatus();
	StatusLabel = nullptr;
	if (FSlateApplication::IsInitialized()) { FSlateApplication::Get().OnApplicationActivationStateChanged().RemoveAll(this); }
	for (FRow& Row : Rows)
	{
		Row.Button->OnPressed.RemoveAll(this);
		Row.Button->OnReleased.RemoveAll(this);
		Row.Button->OnClicked.RemoveAll(this);
		if (Row.Button->OnReceivedFocus.IsBoundToObject(this)) { Row.Button->OnReceivedFocus.Unbind(); }
		SetRowState(Row, EMainState::Normal, true);
	}
	Rows.Reset();
	bMenuEnabled = false;
	if (GetWorld()) { GetWorld()->GetTimerManager().ClearTimer(RefreshTimer); }
	if (RoomBrowser) { RoomBrowser->RemoveFromParent(); RoomBrowser=nullptr; }
	bHasPublishedView=false; PublishedView={}; ResetMenuControls(); Super::NativeDestruct();
}
void UHALArcadeEntryWidget::SetupMainMenu()
{
	SelectedIndex = 0;
	bInactive = false;
	if (!UsesDesignerLayout() || !MenuButtonColumn) { return; }

	auto AddRow = [this](FName ButtonName, FName IconName, FName TextName)
	{
		FRow& Row = Rows.AddDefaulted_GetRef();
		Row.Button = Cast<UButton>(GetWidgetFromName(ButtonName));
		Row.Icon = Cast<UImage>(GetWidgetFromName(IconName));
		Row.Text = Cast<UTextBlock>(GetWidgetFromName(TextName));
		return Row.Button && Row.Icon && Row.Text;
	};
	if (!AddRow(TEXT("MainHostButton"), TEXT("HostIcon"), TEXT("HostText"))
		|| !AddRow(TEXT("MainSearchButton"), TEXT("SearchIcon"), TEXT("SearchText"))
		|| !AddRow(TEXT("MainDirectJoinButton"), TEXT("DirectJoinIcon"), TEXT("DirectJoinText"))
		|| !AddRow(TEXT("MainQuitButton"), TEXT("QuitIcon"), TEXT("QuitText")))
	{
		Rows.Reset();
		UE_LOG(LogTemp, Error, TEXT("%s: incomplete main menu controls"), *GetName());
		return;
	}

	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		FRow& Row = Rows[Index];
		Row.NormalText = Row.Text->GetColorAndOpacity();
		Row.NormalIcon = Row.Icon->GetColorAndOpacity();
		UButton* Button = Row.Button;
		auto Style = Button->GetStyle();
		Style.PressedPadding = Style.NormalPadding;
		Button->SetStyle(Style);
		Button->SetColorAndOpacity(FLinearColor::White);
		Button->SetRenderTransformPivot(FVector2D(.5, .5));
		Button->SetClickMethod(EButtonClickMethod::DownAndUp);
		Button->SetPressMethod(EButtonPressMethod::DownAndUp);
		Button->SetNavigationRuleExplicit(EUINavigation::Up, Rows[(Index + Rows.Num() - 1) % Rows.Num()].Button);
		Button->SetNavigationRuleExplicit(EUINavigation::Down, Rows[(Index + 1) % Rows.Num()].Button);
		Button->OnReceivedFocus.BindUObject(this, &ThisClass::SelectRow, Index);
		Button->OnPressed.AddUniqueDynamic(this, &ThisClass::MainPressed);
		Button->OnReleased.AddUniqueDynamic(this, &ThisClass::MainReleased);
		SetRowState(Row, EMainState::Normal, true);
	}
	Rows[0].Button->OnClicked.AddUniqueDynamic(this, &ThisClass::ClickMainHost);
	Rows[1].Button->OnClicked.AddUniqueDynamic(this, &ThisClass::ClickSearch);
	Rows[2].Button->OnClicked.AddUniqueDynamic(this, &ThisClass::ClickDirect);
	Rows[3].Button->OnClicked.AddUniqueDynamic(this, &ThisClass::ClickQuit);
	FSlateApplication::Get().OnApplicationActivationStateChanged().AddUObject(this, &ThisClass::ActivationChanged);
}

void UHALArcadeEntryWidget::UpdateMainMenu()
{
	if (Rows.IsEmpty()) { return; }
	bMenuEnabled = !RoomBrowser && !PublishedView.bConnecting && !bInactive;
	MenuButtonColumn->SetIsEnabled(bMenuEnabled);
	if (auto* Content = GetWidgetFromName(TEXT("MainMenuContent")))
	{
		Content->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	if (RoomBrowser) { SetMenuFocusTarget(nullptr); }
	else if (PublishedView.bConnecting) { SetMenuFocusTarget(GetWidgetFromName(TEXT("CancelButton"))); }
	else { SetMenuFocusTarget(Rows[SelectedIndex].Button); }
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		FRow& Row = Rows[Index];
		if (!bMenuEnabled) { SetRowState(Row, EMainState::Disabled, true); }
		else { SetRowState(Row, Index == SelectedIndex ? EMainState::Selected : EMainState::Normal); }
	}
}

bool UHALArcadeEntryWidget::CanUseMainMenu() const
{
	const auto* GI = GetGameInstance<UHALNetworkGameInstance>();
	return bMenuEnabled && !RoomBrowser && GI && !GI->IsConnecting() && IsVisible() && GetIsEnabled()
		&& MenuButtonColumn->IsVisible() && MenuButtonColumn->GetIsEnabled()
		&& !FSlateApplication::Get().GetActiveModalWindow();
}

void UHALArcadeEntryWidget::ActivationChanged(bool bActive)
{
	bInactive = !bActive;
	if (bInactive && FocusedRow() != INDEX_NONE && GetOwningPlayer())
	{
		// Leaving the pressed SButton releases it without activating it.
		SetUserFocus(GetOwningPlayer());
	}
	UpdateMainMenu();
}

int32 UHALArcadeEntryWidget::FocusedRow() const
{
	auto* PC = GetOwningPlayer();
	return PC ? Rows.IndexOfByPredicate([PC](const FRow& Row) { return Row.Button->HasUserFocus(PC); }) : INDEX_NONE;
}

void UHALArcadeEntryWidget::SelectRow(int32 Index)
{
	if (!bMenuEnabled || !Rows.IsValidIndex(Index)) { return; }
	if (SelectedIndex != Index)
	{
		SetRowState(Rows[SelectedIndex], EMainState::Normal);
		SelectedIndex = Index;
		SetMenuFocusTarget(Rows[Index].Button);
	}
	UButton* Button = Rows[Index].Button;
	SetRowState(Rows[Index], Button->IsPressed() ? EMainState::Pressed : EMainState::Selected);
}

FReply UHALArcadeEntryWidget::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	// A held accept key must not start a second press after navigation or focus loss.
	if (Event.IsRepeat() && CanUseMainMenu() && (Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom))
	{
		return FReply::Handled();
	}
	if (CanUseMainMenu() && (Key == EKeys::W || Key == EKeys::S) && !Event.IsControlDown() && !Event.IsAltDown())
	{
		const int32 Index = FocusedRow();
		if (Index != INDEX_NONE)
		{
			Rows[(Index + (Key == EKeys::W ? Rows.Num() - 1 : 1)) % Rows.Num()].Button->SetUserFocus(GetOwningPlayer());
			return FReply::Handled();
		}
	}
	return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

FReply UHALArcadeEntryWidget::NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	// Synthetic hover changes during a transform must not steal keyboard focus.
	if (CanUseMainMenu() && !Event.GetCursorDelta().IsNearlyZero() && !Event.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		for (int32 Index = 0; Index < Rows.Num(); ++Index)
		{
			if (Rows[Index].Button->IsHovered())
			{
				if (Index != FocusedRow()) { Rows[Index].Button->SetUserFocus(GetOwningPlayer()); }
				break;
			}
		}
	}
	return Super::NativeOnMouseMove(Geometry, Event);
}

void UHALArcadeEntryWidget::MainPressed()
{
	if (!CanUseMainMenu()) { return; }
	const int32 Index = Rows.IndexOfByPredicate([](const FRow& Row) { return Row.Button->IsPressed(); });
	if (Index == INDEX_NONE) { return; }
	if (Index != FocusedRow()) { Rows[Index].Button->SetUserFocus(GetOwningPlayer()); }
	SelectRow(Index);
}

void UHALArcadeEntryWidget::MainReleased()
{
	if (bMenuEnabled && Rows.IsValidIndex(SelectedIndex) && !Rows[SelectedIndex].Button->IsPressed())
	{
		SetRowState(Rows[SelectedIndex], EMainState::Selected);
	}
}

void UHALArcadeEntryWidget::ClickMainHost() { if (CanUseMainMenu()) { HostRoom(); } }
void UHALArcadeEntryWidget::ClickSearch() { if (CanUseMainMenu()) { SearchLocalRooms(); } }
void UHALArcadeEntryWidget::ClickDirect() { if (CanUseMainMenu()) { OpenManualAddress(); } }
void UHALArcadeEntryWidget::ClickQuit()
{
	if (CanUseMainMenu() || !UsesDesignerLayout())
	{
		UKismetSystemLibrary::QuitGame(this, GetOwningPlayer(), EQuitPreference::Quit, false);
	}
}

void UHALArcadeEntryWidget::SetRowState(FRow& Row, EMainState State, bool bImmediate)
{
	if (!bImmediate && Row.State == State) { return; }
	const bool bPressed = State == EMainState::Pressed;
	const bool bSelected = State == EMainState::Selected;
	const bool bHighlight = bPressed || bSelected;
	Row.Duration = bImmediate ? 0.f : bPressed ? PressSeconds : !bSelected ? DeselectSeconds
		: Row.State == EMainState::Pressed ? ReleaseSeconds : SelectSeconds;
	Row.State = State;
	Row.Elapsed = 0.f;
	Row.Target.Scale = bHighlight ? SelectedScale : 1.f;
	Row.Target.Translation = FVector2D(bHighlight ? SelectedOffsetX : 0.f, bPressed ? PressedOffsetY : 0.f);
	Row.Target.Background = bPressed ? PressedBackground : bSelected ? SelectedBackground : NormalBackground;
	Row.Target.Text = bPressed ? PressedTextColor : bSelected ? SelectedTextColor : Row.NormalText.GetSpecifiedColor();
	Row.Target.Icon = bPressed ? PressedIconColor : bSelected ? SelectedIconColor : Row.NormalIcon;
	Row.From = bImmediate ? Row.Target : Row.Current;
	if (Row.Duration <= 0.f) { AnimateRow(Row, 0.f); }
}

void UHALArcadeEntryWidget::AnimateRow(FRow& Row, float DeltaTime)
{
	Row.Elapsed += DeltaTime;
	const bool bDone = Row.Elapsed >= Row.Duration;
	const float Alpha = bDone ? 1.f : FMath::InterpEaseOut(0.f, 1.f, Row.Elapsed / Row.Duration, EaseExponent);
	FVisual& Value = Row.Current;
	Value.Scale = FMath::Lerp(Row.From.Scale, Row.Target.Scale, Alpha);
	Value.Translation = FMath::Lerp(Row.From.Translation, Row.Target.Translation, Alpha);
	Value.Background = FMath::Lerp(Row.From.Background, Row.Target.Background, Alpha);
	Value.Icon = FMath::Lerp(Row.From.Icon, Row.Target.Icon, Alpha);
	Value.Text = FMath::Lerp(Row.From.Text, Row.Target.Text, Alpha);
	auto Transform = Row.Button->GetRenderTransform();
	Transform.Scale = FVector2D(Value.Scale);
	Transform.Translation = Value.Translation;
	Row.Button->SetRenderTransform(Transform);
	Row.Button->SetBackgroundColor(Value.Background);
	Row.Icon->SetColorAndOpacity(Value.Icon);
	const bool bRestore = bDone && (Row.State == EMainState::Normal || Row.State == EMainState::Disabled);
	Row.Text->SetColorAndOpacity(bRestore ? Row.NormalText : FSlateColor(Value.Text));
}

void UHALArcadeEntryWidget::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
	Super::NativeTick(Geometry, DeltaTime);
	if (!bMenuEnabled) { return; }
	for (FRow& Row : Rows)
	{
		if (Row.Elapsed < Row.Duration) { AnimateRow(Row, DeltaTime); }
	}
}

TSharedRef<SWidget> UHALArcadeEntryWidget::RebuildWidget()
{
	SetIsFocusable(true); ResetMenuControls();
	if (UsesDesignerLayout()) { return Super::RebuildWidget(); }
	const auto* GI=GetGameInstance<UHALNetworkGameInstance>();
	const auto* Config=GI?GI->GetFrontEndConfig():GetDefault<UHALFrontEndConfig>();
	BackgroundBrush.SetResourceObject(Config->Background); LogoBrush.SetResourceObject(Config->Logo);
	const auto Busy=[this]{ const auto* N=GetGameInstance<UHALNetworkGameInstance>(); return N && N->IsConnecting(); };
	const auto IdleVisibility=[Busy]{ return !Busy()?EVisibility::Visible:EVisibility::Collapsed; };
	auto HostAction=FSimpleDelegate::CreateWeakLambda(this,[this]{ HostRoom(); });
	auto Host=HALArcade::Button(TEXT("CREATE ROOM"),HostAction); Host->SetVisibility(TAttribute<EVisibility>::CreateLambda(IdleVisibility)); RegisterMenuControl(Host,HostAction);
	auto JoinAction=FSimpleDelegate::CreateWeakLambda(this,[this]{ SearchLocalRooms(); });
	auto JoinButton=HALArcade::Button(TEXT("JOIN ROOM"),JoinAction); JoinButton->SetVisibility(TAttribute<EVisibility>::CreateLambda(IdleVisibility)); RegisterMenuControl(JoinButton,JoinAction);
	auto ManualAction=FSimpleDelegate::CreateUObject(this,&ThisClass::OpenManualAddress);
	auto Manual=HALArcade::Button(TEXT("JOIN VIA IPv4"),ManualAction); Manual->SetVisibility(TAttribute<EVisibility>::CreateLambda(IdleVisibility)); RegisterMenuControl(Manual,ManualAction);
	auto QuitAction=FSimpleDelegate::CreateUObject(this,&ThisClass::ClickQuit);
	auto Quit=HALArcade::Button(TEXT("QUIT"),QuitAction); Quit->SetVisibility(TAttribute<EVisibility>::CreateLambda(IdleVisibility)); RegisterMenuControl(Quit,QuitAction);
	auto CancelAction=FSimpleDelegate::CreateUObject(this,&ThisClass::CancelConnection);
	auto Cancel=HALArcade::Button(TEXT("CANCEL CONNECTION"),CancelAction);
	Cancel->SetVisibility(TAttribute<EVisibility>::CreateLambda([Busy]{ return Busy()?EVisibility::Visible:EVisibility::Collapsed; })); RegisterMenuControl(Cancel,CancelAction);
	return SNew(SOverlay)
		+SOverlay::Slot()[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(HALArcade::Ink())]
		+SOverlay::Slot()[SNew(SImage).Image(&BackgroundBrush).ColorAndOpacity(FLinearColor(1,1,1,.18f)).Visibility(Config->Background?EVisibility::HitTestInvisible:EVisibility::Collapsed)]
		+SOverlay::Slot()[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SBox).WidthOverride(1280).HeightOverride(720)
		[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(.56f).Padding(64,74)
		[SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight()[HALArcade::Text(TEXT("INTERPLANETARY SPORTS BROADCAST"),14,Config->Accent)]
		+SVerticalBox::Slot().AutoHeight().Padding(0,36)[SNew(SBox).HeightOverride(90).Visibility(Config->Logo?EVisibility::HitTestInvisible:EVisibility::Collapsed)[SNew(SImage).Image(&LogoBrush)]]
		+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(Config->Title).Font(FCoreStyle::GetDefaultFontStyle("Bold",44)).AutoWrapText(true)]
		+SVerticalBox::Slot().AutoHeight().Padding(0,24)[SNew(STextBlock).Text(Config->Subtitle).Font(FCoreStyle::GetDefaultFontStyle("Regular",17)).ColorAndOpacity(HALArcade::Muted()).AutoWrapText(true)]
		+SVerticalBox::Slot().FillHeight(1)
		+SVerticalBox::Slot().AutoHeight()[HALArcade::Text(TEXT("4 DRIVERS. ONE ARENA."),21,Config->Accent)]
		+SVerticalBox::Slot().AutoHeight().Padding(0,12)[HALArcade::Text(TEXT("Take the ball. Make an impact."),17,HALArcade::Muted())]]
		+SHorizontalBox::Slot().FillWidth(.44f).Padding(20,100,64,72)
		[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(HALArcade::Panel()).Padding(30)
		[SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,24)[HALArcade::Text(TEXT("ENTER THE ARENA"),25)]
		+SVerticalBox::Slot().AutoHeight().Padding(0,8)[Host]
		+SVerticalBox::Slot().AutoHeight().Padding(0,8)[JoinButton]
		+SVerticalBox::Slot().AutoHeight().Padding(0,8)[Manual]
		+SVerticalBox::Slot().AutoHeight().Padding(0,8)[Quit]
		+SVerticalBox::Slot().AutoHeight().Padding(0,8)[Cancel]
		+SVerticalBox::Slot().AutoHeight().Padding(0,20)[SNew(STextBlock).Text_Lambda([this]{ const auto* N=GetGameInstance<UHALNetworkGameInstance>(); return HALMenuFeedback::Connection(N?N->GetConnectionMessage():FText()); }).AutoWrapText(true).ColorAndOpacity(HALArcade::Muted()).Font(FCoreStyle::GetDefaultFontStyle("Regular",16))]
		+SVerticalBox::Slot().FillHeight(1)
		+SVerticalBox::Slot().AutoHeight()[HALArcade::Text(TEXT("D-PAD / ARROWS : MOVE\nA / ENTER : SELECT   B / ESC : BACK"),12,HALArcade::Muted())]]]]]];
}
