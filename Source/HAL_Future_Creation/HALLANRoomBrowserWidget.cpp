#include "HALLANRoomBrowserWidget.h"
#include "HALArcadeEntryWidget.h"
#include "HALArcadeStyle.h"
#include "HALNetworkGameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "HALLANRoomBrowser"

void UHALLANRoomBrowserWidget::Open(UHALArcadeEntryWidget& Owner)
{
	Entry = &Owner;
	AddToViewport(50);
}

void UHALLANRoomBrowserWidget::Search()
{
	Rooms.Reset();
	LastTarget = {};
	Message = FText::GetEmpty();
	Page = EPage::Searching;
	SearchRequest = MakeUnique<FHALLANRoomSearch>();
	if (!SearchRequest->Start())
	{
		SearchRequest.Reset();
		Page = EPage::Empty;
		Message = LOCTEXT("Unavailable", "ネットワークを確認して、もう一度検索してください。");
	}
	DrawPage();
}

void UHALLANRoomBrowserWidget::Poll()
{
	// A restored page can be constructed during LoadMap, before Slate has a focus path.
	if (Controls.IsValidIndex(PendingFocusIndex))
	{
		if (Controls.ContainsByPredicate([](const auto& Control){ return Control->HasAnyUserFocus() || Control->HasFocusedDescendants(); }))
		{
			PendingFocusIndex = INDEX_NONE;
		}
		else { FocusControl(PendingFocusIndex); }
	}
	if (!SearchRequest || !SearchRequest->Poll(Rooms)) { return; }
	SearchRequest.Reset();
	Page = Rooms.IsEmpty() ? EPage::Empty : EPage::Results;
	DrawPage();
}

void UHALLANRoomBrowserWidget::Restore(const FHALLANJoinAttempt& Attempt)
{
	Rooms = Attempt.Rooms;
	LastTarget = Attempt.Target;
	TypedAddress = LastTarget.Address;
	Page = EPage::Results;
	Message = FText::Format(LOCTEXT("JoinFailed", "{0}:{1}  ·  {2}"), FText::FromString(LastTarget.Address),
		FText::AsNumber(LastTarget.Port, &FNumberFormattingOptions::DefaultNoGrouping()), Entry->GetEntryView().Message);
	DrawPage();
}

void UHALLANRoomBrowserWidget::Choose(FGuid Id)
{
	const auto* Room = Rooms.FindByPredicate([&](const FHALLANRoom& Item){ return Item.Id == Id; });
	if (Room) { Join(*Room); }
}

void UHALLANRoomBrowserWidget::RetryTarget()
{
	Join(LastTarget);
}

void UHALLANRoomBrowserWidget::Join(const FHALLANRoom& Target)
{
	auto* GI = GetGameInstance<UHALNetworkGameInstance>();
	if (!GI || !Entry.IsValid()) { return; }
	if (GI->JoinFromRoomBrowser(Target, Rooms))
	{
		Entry->CloseRoomBrowser();
	}
	else
	{
		Message = Entry->GetEntryView().Message;
		DrawPage();
	}
}

void UHALLANRoomBrowserWidget::Manual()
{
	ManualReturnPage = Page;
	SearchRequest.Reset();
	Page = EPage::Manual;
	Message = FText::GetEmpty();
	if (TypedAddress.IsEmpty())
	{
		if (const auto* GI = GetGameInstance<UHALNetworkGameInstance>()) { TypedAddress = GI->GetLastHostAddress(); }
	}
	DrawPage();
}

void UHALLANRoomBrowserWidget::SubmitAddress()
{
	if (!Entry.IsValid() || !Address) { return; }
	TypedAddress = Address->GetText().ToString();
	FHALLANRoom Target;
	Target.Address = TypedAddress;
	Target.Port = UHALNetworkGameInstance::MatchPort;
	Join(Target);
}

void UHALLANRoomBrowserWidget::Back()
{
	if (Page == EPage::Manual)
	{
		if (Address) { TypedAddress = Address->GetText().ToString(); }
		if (ManualReturnPage == EPage::Title)
		{
			if (Entry.IsValid()) { Entry->CloseRoomBrowser(true); }
			return;
		}
		if (ManualReturnPage == EPage::Searching) { Search(); return; }
		Message = FText::GetEmpty();
		Page = ManualReturnPage;
		DrawPage();
	}
	else if (Entry.IsValid()) { Entry->CloseRoomBrowser(); }
}

TSharedRef<SWidget> UHALLANRoomBrowserWidget::RebuildWidget()
{
	SetIsFocusable(true);
	return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor(.009f,.006f,.024f,.78f)).HAlign(HAlign_Center).VAlign(VAlign_Center)
		[SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
		 [SNew(SBox).WidthOverride(530)
		  [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.44f,.24f,.85f)).Padding(2)
		   [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.036f,.025f,.075f)).Padding(26)
		    [SNew(SBox).MaxDesiredHeight(570)
		     [SAssignNew(Scroll, SScrollBox) + SScrollBox::Slot()[SAssignNew(Content, SVerticalBox)]]]]]]];
}

void UHALLANRoomBrowserWidget::DrawPage()
{
	if (!Content) { return; }
	Content->ClearChildren();
	Controls.Reset();
	Address.Reset();
	FText Title;
	switch (Page)
	{
	case EPage::Title: return;
	case EPage::Searching: Title = LOCTEXT("Searching", "ルームを検索中…"); break;
	case EPage::Empty: Title = LOCTEXT("NoRooms", "参加できるルームがありません"); break;
	case EPage::Results: Title = LOCTEXT("Choose", "参加するルームを選択"); break;
	case EPage::Manual: Title = LOCTEXT("Address", "ホストの IPv4 アドレス"); break;
	}
	Content->AddSlot().AutoHeight().Padding(0,0,0,16)[HALArcade::Text(Title, 24)];
	if (!Message.IsEmpty())
	{
		Content->AddSlot().AutoHeight().Padding(0,0,0,10)
			[SNew(STextBlock).Text(Message).AutoWrapText(true).ColorAndOpacity(FLinearColor(.99f,.75f,.48f))];
	}
	int32 FocusIndex = 0;
	if (Page == EPage::Results)
	{
		if (LastTarget.Port && !LastTarget.Id.IsValid())
		{
			AddAction(LOCTEXT("RetryAddress", "同じ接続先に再試行"), FSimpleDelegate::CreateUObject(this, &ThisClass::RetryTarget));
		}
		for (const auto& Room : Rooms)
		{
			if (LastTarget.Id == Room.Id) { FocusIndex = Controls.Num(); }
			const FString Label = FString::Printf(TEXT("%s  ·  %s:%d     %d / %d"), *Room.HostName, *Room.Address, Room.Port, Room.Occupied, Room.Capacity);
			AddAction(FText::FromString(Label), FSimpleDelegate::CreateUObject(this, &ThisClass::Choose, Room.Id));
		}
	}
	if (Page == EPage::Results || Page == EPage::Empty)
	{
		AddAction(LOCTEXT("Retry", "再検索"), FSimpleDelegate::CreateUObject(this, &ThisClass::Search));
	}
	if (Page != EPage::Manual)
	{
		AddAction(LOCTEXT("Manual", "IP を手動入力"), FSimpleDelegate::CreateUObject(this, &ThisClass::Manual));
	}
	if (Page == EPage::Manual)
	{
		Content->AddSlot().AutoHeight().Padding(0,3)
			[SAssignNew(Address, SEditableTextBox).Text(FText::FromString(TypedAddress)).HintText(FText::FromString(TEXT("192.168.1.10")))
			 .Font(FCoreStyle::GetDefaultFontStyle("Regular", 20)).Padding(10).SelectAllTextWhenFocused(true)
			 .OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Why){ if (Why == ETextCommit::OnEnter) { SubmitAddress(); } })];
		Controls.Add(Address);
		AddAction(LOCTEXT("Join", "参加"), FSimpleDelegate::CreateUObject(this, &ThisClass::SubmitAddress));
	}
	AddAction(LOCTEXT("Back", "戻る"), FSimpleDelegate::CreateUObject(this, &ThisClass::Back));
	Scroll->ScrollToStart();
	PendingFocusIndex = FocusIndex;
	FocusControl(FocusIndex);
}

void UHALLANRoomBrowserWidget::AddAction(const FText& Label, FSimpleDelegate Action)
{
	TSharedPtr<SButton> Button;
	Content->AddSlot().AutoHeight().Padding(0,3)
		[SAssignNew(Button, SButton).HAlign(HAlign_Left).ContentPadding(FMargin(16,8))
		 .OnClicked_Lambda([Action]{ Action.ExecuteIfBound(); return FReply::Handled(); })[HALArcade::Text(Label, 18)]];
	Button->SetBorderBackgroundColor(TAttribute<FSlateColor>::CreateLambda([Weak = Button.ToWeakPtr()]()
	{
		const auto B = Weak.Pin();
		return FSlateColor(B && (B->HasAnyUserFocus() || B->IsHovered()) ? FLinearColor(.66f,.37f,.98f) : FLinearColor(.16f,.12f,.27f));
	}));
	Controls.Add(Button);
}

void UHALLANRoomBrowserWidget::FocusControl(int32 Index)
{
	const auto* Player = GetOwningLocalPlayer();
	const auto User = Player ? Player->GetSlateUser() : nullptr;
	if (!User || !Controls.IsValidIndex(Index)) { return; }
	FSlateApplication::Get().SetUserFocus(User->GetUserIndex(), Controls[Index], EFocusCause::Navigation);
	Scroll->ScrollDescendantIntoView(Controls[Index], false);
}

void UHALLANRoomBrowserWidget::MoveFocus(int32 Direction)
{
	if (Controls.IsEmpty()) { return; }
	const int32 Index = Controls.IndexOfByPredicate([](const auto& W){ return W->HasAnyUserFocus() || W->HasFocusedDescendants(); });
	FocusControl(Index == INDEX_NONE ? 0 : (Index + Direction + Controls.Num()) % Controls.Num());
}

FReply UHALLANRoomBrowserWidget::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right)
	{
		if (!Event.IsRepeat()) { Back(); }
		return FReply::Handled();
	}
	if ((Key == EKeys::Tab && !Event.IsAltDown()) || Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_DPad_Down)
	{
		MoveFocus(Key == EKeys::Up || Key == EKeys::Gamepad_DPad_Up || (Key == EKeys::Tab && Event.IsShiftDown()) ? -1 : 1);
		return FReply::Handled();
	}
	return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

FNavigationReply UHALLANRoomBrowserWidget::NativeOnNavigation(const FGeometry& G, const FNavigationEvent& E, const FNavigationReply& Default)
{
	const auto Direction = E.GetNavigationType();
	if (Direction == EUINavigation::Next || Direction == EUINavigation::Down) { MoveFocus(1); }
	if (Direction == EUINavigation::Previous || Direction == EUINavigation::Up) { MoveFocus(-1); }
	return FNavigationReply::Stop();
}

void UHALLANRoomBrowserWidget::NativeDestruct()
{
	SearchRequest.Reset();
	Entry.Reset();
	Super::NativeDestruct();
}

void UHALLANRoomBrowserWidget::ReleaseSlateResources(bool bReleaseChildren)
{
	Controls.Reset();
	Address.Reset();
	Content.Reset();
	Scroll.Reset();
	Super::ReleaseSlateResources(bReleaseChildren);
}

#undef LOCTEXT_NAMESPACE
