#include "HALPracticeRoomWidget.h"
#include "HALDrivingControls.h"
#include "HALDrivingModeSelectWidget.h"
#include "HALMenuButtonWidget.h"
#include "Animation/WidgetAnimation.h"
#include "Animation/WidgetAnimationState.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "MovieScene.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneTimeHelpers.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "UObject/UnrealType.h"
#include "HALCameraMath.h"
#include "HALArcadeStyle.h"
#include "HALPlayerController.h"
#include "HALPlayerState.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "HALVehicleCatalog.h"
#include "HALNetworkGameInstance.h"
#include "HALFrontEndConfig.h"
#include "HALAbilitySystemComponent.h"
#include "ArcadeVehicleMovementComponent.h"
#include "TestVehiclePawn.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"
#include "Misc/PackageName.h"
#include "TimerManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"

namespace
{
	const UHALRoomComponent* PresentationRoom(const UUserWidget* W)
	{ const auto* S=W->GetWorld()?W->GetWorld()->GetGameState<AHALMatchGameState>():nullptr; return S?S->GetRoom():nullptr; }
	bool AwaitingStart(const UUserWidget* W)
	{ const auto* R=PresentationRoom(W); return R && (R->GetData().Phase==EHALRoomPhase::Loading || R->GetData().Phase==EHALRoomPhase::Countdown); }
}
FText UHALPracticeRoomWidget::DescriptionText() const
{
	if (const auto* R=PresentationRoom(this); R && R->GetData().Phase==EHALRoomPhase::Results) { return MatchResultText(); }
	if (AwaitingStart(this)) { return FText::FromString(TEXT("The arena opens when every driver is ready. Get ready for the countdown.")); }
	const auto* PS=GetOwningPlayerState<AHALPlayerState>();
	const auto* E=PS && LoadedCatalog ? LoadedCatalog->Vehicles.FindByPredicate([PS](const FHALVehicleCatalogEntry& V){ return V.VehicleId==PS->GetRoomData().VehicleId; }):nullptr;
	return E && !E->Description.IsEmpty()?E->Description:FText::FromString(TEXT("Choose your ride. Confirm to practice and join the next match."));
}
void UHALPracticeRoomWidget::RefreshPresentation()
{
	const auto* R=PresentationRoom(this); if (!R) { return; }
	const auto Path=R->GetData().Catalog.ToSoftObjectPath();
	if (Path!=CatalogPath)
	{
		if (CatalogLoad) { CatalogLoad->CancelHandle(); }
		CatalogPath=Path;
		// The host already loaded the catalog during room validation. Use it on the first view.
		LoadedCatalog=R->GetData().Catalog.Get();
		if (!LoadedCatalog && !Path.IsNull() && FPackageName::DoesPackageExist(Path.GetLongPackageName()))
		{
			CatalogLoad=UAssetManager::GetStreamableManager().RequestAsyncLoad(Path,FStreamableDelegate::CreateWeakLambda(this,[this,Path]
			{
				if (CatalogPath!=Path) { return; }
				LoadedCatalog=Cast<UHALVehicleCatalog>(Path.ResolveObject());
				RefreshFromRoomState();
			}));
		}
	}
	const auto* PS=GetOwningPlayerState<AHALPlayerState>();
	const auto* Entry=PS && LoadedCatalog?LoadedCatalog->Vehicles.FindByPredicate([PS](const FHALVehicleCatalogEntry& E){ return E.VehicleId==PS->GetRoomData().VehicleId; }):nullptr;
	FSoftObjectPath Wanted;
	if (Entry)
	{
		Wanted=Entry->PreviewImage.ToSoftObjectPath();
		if (Wanted.IsNull() || !FPackageName::DoesPackageExist(Wanted.GetLongPackageName())) { Wanted=Entry->Icon.ToSoftObjectPath(); }
		if (!Wanted.IsNull() && !FPackageName::DoesPackageExist(Wanted.GetLongPackageName())) { Wanted.Reset(); }
	}
	if (Wanted==ImagePath) { return; }
	if (ImageLoad) { ImageLoad->CancelHandle(); }
	ImagePath=Wanted; LoadedPreview=nullptr; PreviewBrush.SetResourceObject(nullptr);
	if (!Wanted.IsNull())
	{ ImageLoad=UAssetManager::GetStreamableManager().RequestAsyncLoad(Wanted,FStreamableDelegate::CreateWeakLambda(this,[this,Wanted]
		{ if (ImagePath==Wanted) { LoadedPreview=Cast<UTexture2D>(Wanted.ResolveObject()); PreviewBrush.SetResourceObject(LoadedPreview); if (LoadedPreview) { PreviewBrush.ImageSize=FVector2D(LoadedPreview->GetSizeX(),LoadedPreview->GetSizeY()); } } })); }
}
bool UHALPracticeRoomWidget::HorizontalMenu(int32 Direction)
{ if (const auto* PC=GetOwningPlayer<AHALPlayerController>(); PC && PC->IsRoundSpectating()) { CycleSpectator(Direction); } else { CycleVehicle(Direction); } return true; }
void UHALPracticeRoomWidget::BackMenu()
{
	if (auto* PC=GetOwningPlayer<AHALPlayerController>()) { PC->ToggleRoomMenu(); }
}
void UHALPracticeRoomWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	// Place the option beside Resume before the designer tree constructs its Slate slots.
	AddDrivingOptionToMenu();
}
void UHALPracticeRoomWidget::NativeConstruct()
{
	Super::NativeConstruct(); RegisterDesignerScreens(); AddDrivingOptionToMenu(); RefreshPresentation(); RefreshInput();
	GetWorld()->GetTimerManager().SetTimer(InputRefreshTimer,this,&ThisClass::RefreshInput,.1f,true);
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().AddWeakLambda(this,[this](bool Active)
		{
			// Switching windows suspends local controls. Menu ownership still comes from the room and the player.
			if (HALCamera::IsLoggingEnabled()) { UE_LOG(LogTemp,Log,TEXT("RoomWindowFocus Active=%d"),Active); }
			bInputModeKnown=false;
			RefreshFromRoomState();
		});
	}
}
FText UHALPracticeRoomWidget::DrivingOptionLabel() const
{
	auto* Driving = UHALDrivingControls::For(GetOwningPlayer());
	return Driving ? Driving->OptionLabel() : FText::GetEmpty();
}
bool UHALPracticeRoomWidget::CanChangeDrivingOption() const
{
	const auto* Driving = UHALDrivingControls::For(GetOwningPlayer());
	return Driving && Driving->CanChangeMode();
}
void UHALPracticeRoomWidget::RefreshDrivingOption()
{
	if (DrivingOptionWidget)
	{
		DrivingOptionWidget->SetIsEnabled(CanChangeDrivingOption());
		const FText Label = DrivingOptionLabel();
		if (!DrivingOptionWidget->GetActionName().EqualTo(Label)) { DrivingOptionWidget->SetActionName(Label); }
	}
	if (DrivingOptionButton) { DrivingOptionButton->SetIsEnabled(CanChangeDrivingOption()); }
	if (DrivingOptionText)
	{
		const FText Label = DrivingOptionLabel();
		if (!DrivingOptionText->GetText().EqualTo(Label)) { DrivingOptionText->SetText(Label); }
	}
}
void UHALPracticeRoomWidget::ToggleDrivingOption()
{
	if (auto* Driving = UHALDrivingControls::For(GetOwningPlayer())) { Driving->Toggle(); }
	RefreshDrivingOption();
}
void UHALPracticeRoomWidget::RefreshPracticeMenuPresentation(const FHALRoomView& View)
{
	if (!DrivingOptionMenu || !DrivingOptionWidget) { return; }
	// Run after the existing Blueprint view so its host-only visibility cannot reopen Start during a match.
	if (auto* Start = Cast<UHALMenuButtonWidget>(DrivingOptionMenu->GetWidgetFromName(TEXT("BTN_StartMatch"))))
	{
		const bool bShowStart = View.bRoomAvailable && View.Phase == EHALRoomPhase::Open && View.bHost;
		Start->SetIsEnabled(bShowStart && View.bCanStart);
		Start->SetVisibility(bShowStart ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	const bool bInMatch = View.Phase == EHALRoomPhase::Playing;
	if (auto* Resume = Cast<UHALMenuButtonWidget>(DrivingOptionMenu->GetWidgetFromName(TEXT("BTN_Resume"))))
	{
		const FText Label = bInMatch ? NSLOCTEXT("HALPracticeMenu", "ResumeMatch", "試合に戻る")
			: NSLOCTEXT("HALPracticeMenu", "ResumePractice", "練習に戻る");
		if (!Resume->GetActionName().EqualTo(Label)) { Resume->SetActionName(Label); }
	}
	if (auto* RoomType = Cast<UTextBlock>(DrivingOptionMenu->GetWidgetFromName(TEXT("TXT_RoomType"))))
	{
		const FText Label = bInMatch ? NSLOCTEXT("HALPracticeMenu", "InMatch", "IN MATCH")
			: NSLOCTEXT("HALPracticeMenu", "PracticeRoom", "PRACTICE ROOM");
		if (!RoomType->GetText().EqualTo(Label)) { RoomType->SetText(Label); }
	}
}
namespace
{
	void ApplyPracticeMenuOpacity(UUserWidget& Menu, const UWidgetAnimation& Animation, bool bAtEnd)
	{
		const UMovieScene* Scene = Animation.GetMovieScene();
		if (!Scene) { return; }
		const auto Range = Scene->GetPlaybackRange();
		if (Range.IsEmpty() || Range.GetLowerBound().IsOpen() || Range.GetUpperBound().IsOpen()) { return; }

		// The content fade starts later than the plate slide. Seed its first value before playback,
		// and show the authored final opacity when the opening is skipped, stopped or finished.
		const FFrameNumber Frame = bAtEnd ? UE::MovieScene::DiscreteExclusiveUpper(Range) - 1
			: UE::MovieScene::DiscreteInclusiveLower(Range);
		for (const FWidgetAnimationBinding& Binding : Animation.GetBindings())
		{
			const FMovieSceneBinding* SceneBinding = Scene->FindBinding(Binding.AnimationGuid);
			UWidget* Widget = Menu.GetWidgetFromName(Binding.WidgetName);
			if (!SceneBinding || !Widget) { continue; }

			for (const UMovieSceneTrack* Track : SceneBinding->GetTracks())
			{
				const auto* FloatTrack = Cast<UMovieSceneFloatTrack>(Track);
				if (!FloatTrack || FloatTrack->GetPropertyName() != TEXT("RenderOpacity")) { continue; }

				const auto* Section = Cast<UMovieSceneFloatSection>(MovieSceneHelpers::FindNearestSectionAtTime(FloatTrack->GetAllSections(), Frame));
				float Opacity;
				if (Section && Section->GetChannel().Evaluate(Frame, Opacity)) { Widget->SetRenderOpacity(Opacity); }
			}
		}
	}
}

void UHALPracticeRoomWidget::UpdatePracticeMenuOpenAnimation(const FHALRoomView& View)
{
	if (!DrivingOptionMenu || !PracticeMenuOpenAnimation) { return; }
	const bool bOpen = View.bRoomAvailable && View.Phase == EHALRoomPhase::Open
		&& View.bMenuVisible && DrivingOptionMenu->IsVisible();
	if (bOpen == bPracticeMenuWasOpen) { return; }
	if (!bOpen)
	{
		StopPracticeMenuOpenAnimation();
		return;
	}

	bPracticeMenuWasOpen = true;
	UUserWidget* Menu = DrivingOptionMenu;
	UWidgetAnimation* Animation = PracticeMenuOpenAnimation;
	ApplyPracticeMenuOpacity(*Menu, *Animation, /*bAtEnd=*/false);
	const auto Playback = Menu->PlayAnimation(Animation, 0.f, 1, EUMGSequencePlayMode::Forward, 1.f, true);
	if (auto* State = Playback.GetAnimationState())
	{
		State->GetOnWidgetAnimationFinished().AddWeakLambda(Menu, [Menu](FWidgetAnimationState& Finished)
		{
			ApplyPracticeMenuOpacity(*Menu, *Finished.GetAnimation(), /*bAtEnd=*/true);
		});
		Menu->FlushAnimations();
	}
	else { ApplyPracticeMenuOpacity(*Menu, *Animation, /*bAtEnd=*/true); }
}

void UHALPracticeRoomWidget::StopPracticeMenuOpenAnimation()
{
	bPracticeMenuWasOpen = false;
	if (DrivingOptionMenu && PracticeMenuOpenAnimation && DrivingOptionMenu->IsAnimationPlaying(PracticeMenuOpenAnimation))
	{
		DrivingOptionMenu->StopAnimation(PracticeMenuOpenAnimation);
		DrivingOptionMenu->FlushAnimations();
	}
}

void UHALPracticeRoomWidget::AddDrivingOptionToMenu()
{
	if (!UsesDesignerLayout()) { return; }
	// The authored practice and match menu share the same button stack.
	auto* Menu = Cast<UUserWidget>(GetWidgetFromName(TEXT("PracticeMenuWidget")));
	if (!Menu) { Menu = LocalMenuScreen; }
	ClearDrivingOptionBindings();
	if (!Menu) { return; }
	if (auto* Option = Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_PadSettings"))))
	{
		DrivingOptionMenu = Menu;
		DrivingOptionWidget = Option;
		if (const auto* AnimationProperty = FindFProperty<FObjectPropertyBase>(Menu->GetClass(), TEXT("ANIM_PracticeMenu_Open")))
		{
			PracticeMenuOpenAnimation = Cast<UWidgetAnimation>(AnimationProperty->GetObjectPropertyValue_InContainer(Menu));
			if (PracticeMenuOpenAnimation) { ApplyPracticeMenuOpacity(*Menu, *PracticeMenuOpenAnimation, /*bAtEnd=*/true); }
		}
		if (const auto* Resume = Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_Resume"))))
		{ DrivingMenuResumeButton = Cast<UButton>(Resume->GetFocusTarget()); }
		Option->OnClicked.AddUniqueDynamic(this,&ThisClass::ToggleDrivingOption);
		// Retained legacy controls must not participate in layout, input or navigation.
		for (const FName Name : {FName(TEXT("StartMatchButton")), FName(TEXT("ResumeButton")),
			FName(TEXT("ChangeVehicleButton")), FName(TEXT("LeaveButton")), FName(TEXT("DrivingModeButton")),
			FName(TEXT("練習に戻るテキスト"))})
		{
			if (auto* Legacy = Menu->GetWidgetFromName(Name))
			{ Legacy->SetIsEnabled(false); Legacy->SetVisibility(ESlateVisibility::Collapsed); }
		}
		RefreshDrivingOption();
		RefreshPracticeMenuPresentation(GetRoomView());
		return;
	}
	auto* Resume = Menu ? Cast<UButton>(Menu->GetWidgetFromName(TEXT("ResumeButton"))) : nullptr;
	if (!Resume && Menu) { Resume = Cast<UButton>(Menu->GetWidgetFromName(TEXT("Btn_Resume"))); }
	if (!Resume) { return; }
	auto* Stack = Cast<UVerticalBox>(Menu->GetWidgetFromName(TEXT("MenuContents")));
	if (!Stack) { Stack = Cast<UVerticalBox>(Resume->GetParent()); }
	if (!Stack) { return; }
	if (auto* Hint = Cast<UTextBlock>(Menu->GetWidgetFromName(TEXT("練習に戻るテキスト"))))
	{
		// Both practice and the live round resume in place.
		if (auto* Label = Cast<UTextBlock>(Resume->GetContent()))
		{ Label->SetText(NSLOCTEXT("HALDrivingControls","ResumeGame","ゲームに戻る")); }
		Hint->SetText(NSLOCTEXT("HALDrivingControls","ResumeHint","Esc / Bボタン：ゲームに戻る"));
	}
	auto* Button = Cast<UButton>(Menu->GetWidgetFromName(TEXT("DrivingModeButton")));
	if (!Button)
	{
		Button = Menu->WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("DrivingModeButton"));
		Button->SetStyle(Resume->GetStyle());
		DrivingOptionText = Menu->WidgetTree->ConstructWidget<UTextBlock>();
		if (const auto* Label = Cast<UTextBlock>(Resume->GetContent()))
		{
			DrivingOptionText->SetFont(Label->GetFont());
			DrivingOptionText->SetColorAndOpacity(Label->GetColorAndOpacity());
		}
		Button->AddChild(DrivingOptionText);
		const int32 ResumeIndex = Stack->GetChildIndex(Resume);
		auto* OptionSlot = ResumeIndex == INDEX_NONE ? Stack->AddChildToVerticalBox(Button)
			: CastChecked<UVerticalBoxSlot>(Stack->InsertChildAt(ResumeIndex+1,Button,Resume->Slot));
		FMargin Spacing = OptionSlot->GetPadding();
		Spacing.Top = FMath::Min(Spacing.Top, 12.f);
		OptionSlot->SetPadding(Spacing);
	}
	else { DrivingOptionText = Cast<UTextBlock>(Button->GetContent()); }
	DrivingOptionMenu = Menu;
	DrivingMenuResumeButton = Resume;
	DrivingOptionButton = Button;
	Button->OnClicked.AddUniqueDynamic(this,&ThisClass::ToggleDrivingOption);
	RefreshDrivingOption();
}
void UHALPracticeRoomWidget::ClearDrivingOptionBindings()
{
	StopPracticeMenuOpenAnimation();
	PracticeMenuOpenAnimation = nullptr;
	if (DrivingOptionWidget) { DrivingOptionWidget->OnClicked.RemoveDynamic(this,&ThisClass::ToggleDrivingOption); }
	if (DrivingOptionButton) { DrivingOptionButton->OnClicked.RemoveDynamic(this,&ThisClass::ToggleDrivingOption); }
	DrivingOptionWidget = nullptr; DrivingOptionButton = nullptr; DrivingOptionText = nullptr;
	DrivingOptionMenu = nullptr; DrivingMenuResumeButton = nullptr;
}
void UHALPracticeRoomWidget::NativeDestruct()
{
	DismissDrivingModeDialog();
	ClearDrivingOptionBindings();
	ClearRoomScreens();
	if (GetWorld()) { GetWorld()->GetTimerManager().ClearTimer(InputRefreshTimer); }
	if (FSlateApplication::IsInitialized()) { FSlateApplication::Get().OnApplicationActivationStateChanged().RemoveAll(this); }
	if (CatalogLoad) { CatalogLoad->CancelHandle(); } if (ImageLoad) { ImageLoad->CancelHandle(); }
	CatalogLoad.Reset(); ImageLoad.Reset(); LoadedCatalog=nullptr; LoadedPreview=nullptr;
	// A retained Room must reload the same resources when reconstructed after travel.
	CatalogPath.Reset(); ImagePath.Reset();
	bInputModeKnown=false;
	bHasPublishedView=false; PublishedView={};
	PreviewBrush.SetResourceObject(nullptr); ResetMenuControls(); Super::NativeDestruct();
}
void UHALPracticeRoomWidget::RefreshFromRoomState()
{
	if (IsInViewport() && GetCachedWidget().IsValid() && GetWorld() && !GetWorld()->bIsTearingDown) { RefreshInput(); }
}
bool UHALPracticeRoomWidget::ShouldUseMenuInput()
{
	auto* PC=GetOwningPlayer<AHALPlayerController>(); auto* Vehicle=PC?Cast<ATestVehiclePawn>(PC->GetPawn()):nullptr;
	// Evaluate initialization even during Loading/menu; the server's Loading barrier is unchanged.
	const bool Initialized=Vehicle && Vehicle->IsLocalInputInitialized();
	return MenuVisible() || (!Initialized && !(PC && PC->IsRoundSpectating()));
}
FReply UHALPracticeRoomWidget::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (DrivingModeDialog) { return FReply::Unhandled(); }
	if (auto* PC=GetOwningPlayer<AHALPlayerController>(); PC && PC->HandleSpectatorKey(Event.GetKey(), Event.IsRepeat()))
	{ return FReply::Handled(); }
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (Event.GetKey()==EKeys::F6 && !Event.IsRepeat())
	{
		if (auto* PC=GetOwningPlayer<AHALPlayerController>(); PC && PC->GetPawn()) { PC->HALDriveTuner(); return FReply::Handled(); }
	}
#endif
#if WITH_EDITOR
	if (Event.GetKey()==EKeys::F7 && !Event.IsRepeat())
	{
		if (auto* PC=GetOwningPlayer<AHALPlayerController>()) { PC->HALCameraTuner(); return FReply::Handled(); }
	}
#endif
	return Super::NativeOnPreviewKeyDown(Geometry,Event);
}
FReply UHALPracticeRoomWidget::NativeOnAnalogValueChanged(const FGeometry& Geometry, const FAnalogInputEvent& Event)
{
	auto* PC = GetOwningPlayer<AHALPlayerController>();
	if (Event.GetKey() == EKeys::Gamepad_LeftX && PC && PC->HandleSpectatorStick(Event.GetAnalogValue())) { return FReply::Handled(); }
	return Super::NativeOnAnalogValueChanged(Geometry, Event);
}
FReply UHALPracticeRoomWidget::NativeOnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event)
{
	auto* PC = GetOwningPlayer<AHALPlayerController>();
	const float Delta = Event.GetWheelDelta();
	if (Delta != 0.f && PC && PC->HandleSpectatorKey(Delta > 0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown, false)) { return FReply::Handled(); }
	return Super::NativeOnMouseWheel(Geometry, Event);
}
void UHALPracticeRoomWidget::RefreshInput()
{
	if (bRefreshingView) { return; }
	TGuardValue<bool> RefreshGuard(bRefreshingView,true);
	RefreshPresentation();
	auto* PC=GetOwningPlayer<AHALPlayerController>(); if (!PC || !PC->GetLocalPlayer()) { return; }
	if (DrivingModeDialog)
	{
		if (IsDrivingModeSelectionCurrent())
		{
			PublishRoomView();
			if (FSlateApplication::Get().IsActive() && !DrivingModeDialog->HasUserFocus(PC))
			{
				DrivingModeDialog->SetUserFocus(PC);
			}
			return;
		}
		DismissDrivingModeDialog();
	}
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (PC->IsDriveTunerEditing()) { bInputModeKnown=false; PublishRoomView(); return; }
#endif
#if WITH_EDITOR
	if (PC->IsCameraTunerOpen()) { bInputModeKnown=false; PublishRoomView(); return; }
#endif
	auto* Vehicle=Cast<ATestVehiclePawn>(PC->GetPawn());
	const auto* M=Vehicle?Vehicle->FindComponentByClass<UArcadeVehicleMovementComponent>():nullptr;
	const bool bAppActive=!FSlateApplication::IsInitialized() || FSlateApplication::Get().IsActive();
	const bool Menu=ShouldUseMenuInput();
	const auto Physics=M?M->GetMovementEffectStatus():FHALMovementStatus{};
	const uint8 Diagnostic=uint8(Menu)|(uint8(Physics.bReady)<<1)|(uint8(Physics.bRecovery)<<2)|(uint8(Physics.bReplay)<<3);
	if (HALCamera::IsLoggingEnabled() && Diagnostic!=LastInputDiagnostic)
	{ UE_LOG(LogTemp,Log,TEXT("CameraUIInput %s Frame=%llu Menu=%d PhysicsReady=%d Recovery=%d Replay=%d"),*GetNameSafe(Vehicle),GFrameCounter,Menu,Physics.bReady,Physics.bRecovery,Physics.bReplay); }
	LastInputDiagnostic=Diagnostic;
	if (bInputModeKnown && bUsingMenu==Menu && InputAvatar.Get()==Vehicle)
	{ PublishRoomView(); if (bAppActive && Menu && !IsMenuControlFocused() && !(Presentation.Screen==EHALRoomScreen::Selection && GetRoomView().bRequestPending)) { FocusMenu(); } return; }
	const bool bSpectator = PC->IsRoundSpectating();
	bInputModeKnown=true; bUsingMenu=Menu; InputAvatar=Vehicle; PC->bShowMouseCursor=Menu || bSpectator;
	if (Vehicle) { Vehicle->SetMenuInputActive(Menu || !bAppActive); }
	PublishRoomView();
	if (!bAppActive) { return; }
	// Enhanced Input's mapping rebuild handles held keys. Do not flush physical key state before that rebuild.
	if (Menu)
	{ FInputModeUIOnly Mode; Mode.SetWidgetToFocus(TakeWidget()); PC->SetInputMode(Mode); FocusMenu(); }
	else if (bSpectator)
	{
		// Keep the authored previous/next buttons clickable and let unhandled keys reach the unpossessed controller.
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false).SetWidgetToFocus(TakeWidget());
		PC->SetInputMode(Mode);
	}
	else { PC->SetInputMode(FInputModeGameOnly()); }
}
TSharedRef<SWidget> UHALPracticeRoomWidget::RebuildWidget()
{
	SetIsFocusable(true); ResetMenuControls();
	if (UsesDesignerLayout()) { return Super::RebuildWidget(); }
	const auto* GI=GetGameInstance<UHALNetworkGameInstance>(); const auto* Config=GI?GI->GetFrontEndConfig():GetDefault<UHALFrontEndConfig>();
	auto Actions=SNew(SVerticalBox);
	auto AddAction=[this,Actions](const TCHAR* Label,FSimpleDelegate Action,TAttribute<bool> Enabled,TAttribute<EVisibility> ControlVisibility=TAttribute<EVisibility>(EVisibility::Visible))
	{
		auto B=HALArcade::Button(Label,Action); B->SetEnabled(TAttribute<bool>::CreateLambda([this,Enabled]{ return MenuVisible() && Enabled.Get(); })); B->SetVisibility(ControlVisibility); RegisterMenuControl(B,Action);
		Actions->AddSlot().AutoHeight().Padding(0,4)[B];
	};
	auto Previous=FSimpleDelegate::CreateWeakLambda(this,[this]{ CycleVehicle(-1); });
	auto Next=FSimpleDelegate::CreateWeakLambda(this,[this]{ CycleVehicle(1); });
	auto PrevButton=HALArcade::Button(TEXT("< PREVIOUS"),Previous); PrevButton->SetEnabled(TAttribute<bool>::CreateLambda([this]{ return MenuVisible() && CanSelect(); })); RegisterMenuControl(PrevButton,Previous);
	auto NextButton=HALArcade::Button(TEXT("NEXT >"),Next); NextButton->SetEnabled(TAttribute<bool>::CreateLambda([this]{ return MenuVisible() && CanSelect(); })); RegisterMenuControl(NextButton,Next);
	Actions->AddSlot().AutoHeight().Padding(0,4)[SNew(SHorizontalBox)+SHorizontalBox::Slot().FillWidth(1).Padding(0,0,4,0)[PrevButton]+SHorizontalBox::Slot().FillWidth(1)[NextButton]];
	AddAction(TEXT("CONFIRM & PRACTICE"),FSimpleDelegate::CreateUObject(this,&ThisClass::ConfirmSelection),TAttribute<bool>::CreateLambda([this]{ return CanConfirm(); }));
	AddAction(TEXT("CHANGE VEHICLE"),FSimpleDelegate::CreateUObject(this,&ThisClass::CancelSelection),TAttribute<bool>::CreateLambda([this]{ return CanCancel(); }));
	AddAction(TEXT("HOST: START MATCH"),FSimpleDelegate::CreateUObject(this,&ThisClass::StartRoomMatch),TAttribute<bool>::CreateLambda([this]{ return CanStart(); }));
	AddAction(TEXT("RESUME"),FSimpleDelegate::CreateUObject(this,&ThisClass::ResumeDriving),TAttribute<bool>::CreateLambda([this]{ return CanResume(); }));
	const auto ToggleDrive = FSimpleDelegate::CreateUObject(this,&ThisClass::ToggleDrivingOption);
	auto DriveButton = SNew(SButton).Text_UObject(this,&ThisClass::DrivingOptionLabel)
		.IsEnabled_UObject(this,&ThisClass::CanChangeDrivingOption)
		.OnClicked_Lambda([ToggleDrive]{ ToggleDrive.ExecuteIfBound(); return FReply::Handled(); });
	RegisterMenuControl(DriveButton,ToggleDrive);
	Actions->AddSlot().AutoHeight().Padding(0,4)[DriveButton];
	AddAction(TEXT("RETURN TO ROOM"),FSimpleDelegate::CreateUObject(this,&ThisClass::ReturnToRoom),TAttribute<bool>::CreateLambda([this]{ return CanReturnToRoom(); }),TAttribute<EVisibility>::CreateLambda([this]
	{ return CanReturnToRoom()?EVisibility::Visible:EVisibility::Collapsed; }));
	AddAction(TEXT("LEAVE ROOM"),FSimpleDelegate::CreateUObject(this,&ThisClass::LeaveCurrentRoom),true);
	auto SpectatorControls=SNew(SHorizontalBox);
	for (const int32 Direction:{-1,1})
	{
		auto Action=FSimpleDelegate::CreateWeakLambda(this,[this,Direction]{ CycleSpectator(Direction); });
		auto Button=HALArcade::Button(Direction<0?TEXT("< PREVIOUS DRIVER"):TEXT("NEXT DRIVER >"),Action);
		Button->SetEnabled(TAttribute<bool>::CreateLambda([this]{ return !MenuVisible() && GetRoomView().bCanCycleSpectator; }));
		RegisterMenuControl(Button,Action); SpectatorControls->AddSlot().AutoWidth().Padding(8)[Button];
	}
	auto Seats=SNew(SHorizontalBox);
	for (int32 I=0;I<4;++I)
	{
		Seats->AddSlot().FillWidth(1).Padding(5,0)[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(HALArcade::Panel()).Padding(12)
		[SNew(STextBlock).Text_Lambda([this,I]{ return SeatText(I); }).ColorAndOpacity_Lambda([this,I]{ return SeatColor(I); }).Font(FCoreStyle::GetDefaultFontStyle("Bold",14)).AutoWrapText(true)]];
	}
	return SNew(SOverlay)
		+SOverlay::Slot()[SNew(SBox).Visibility_Lambda([this]{ return MenuVisible()?EVisibility::Visible:EVisibility::Collapsed; })
		[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.012f,.022f,.045f,.94f))
		[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SBox).WidthOverride(1280).HeightOverride(720)
		[SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(38,20,38,14)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",28)).ColorAndOpacity(Config->Accent).Text_Lambda([this]
		{ const auto* R=PresentationRoom(this); return FText::FromString(!R?TEXT("CONNECTING"):R->GetData().Phase==EHALRoomPhase::Results?TEXT("MATCH RESULTS"):AwaitingStart(this)?TEXT("GET READY"):R->GetData().Phase==EHALRoomPhase::Playing?TEXT("ARENA MENU"):TEXT("DRIVER SELECTION")); })]
		+SHorizontalBox::Slot().AutoWidth()[HALArcade::Text(TEXT("YOUR COLOUR. YOUR NUMBER. YOUR RIDE."),12,HALArcade::Muted())]]
		+SVerticalBox::Slot().AutoHeight().Padding(32,0)[SNew(SBox).HeightOverride(96)[Seats]]
		+SVerticalBox::Slot().FillHeight(1).Padding(38,18)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(.61f).Padding(0,0,24,0)
		[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(HALArcade::Panel()).Padding(24)
		[SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text_UObject(this,&ThisClass::VehicleText).Font(FCoreStyle::GetDefaultFontStyle("Bold",27))]
		+SVerticalBox::Slot().FillHeight(1).Padding(0,14)[SNew(SOverlay)
		+SOverlay::Slot()[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SImage).Image(&PreviewBrush).Visibility_Lambda([this]{ return LoadedPreview && !AwaitingStart(this) && GetRoomView().Phase!=EHALRoomPhase::Results?EVisibility::HitTestInvisible:EVisibility::Collapsed; })]]
		+SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SVerticalBox).Visibility_Lambda([this]{ return GetRoomView().Phase==EHALRoomPhase::Results || (LoadedPreview && !AwaitingStart(this))?EVisibility::Collapsed:EVisibility::HitTestInvisible; })
		+SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",32)).ColorAndOpacity(Config->Accent).Text_Lambda([this]{ return GetRoomView().Phase==EHALRoomPhase::Results?FText::GetEmpty():AwaitingStart(this)?StatusText():FText::FromString(TEXT("[  VEHICLE  ]")); })]
		+SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,10)[HALArcade::Text(TEXT("READY TO MAKE AN IMPACT"),13,HALArcade::Muted())]]]
		+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text_UObject(this,&ThisClass::DescriptionText).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",17)).ColorAndOpacity(HALArcade::Muted())]]]
		+SHorizontalBox::Slot().FillWidth(.39f)[Actions]]
		+SVerticalBox::Slot().AutoHeight().Padding(38,0,38,10)[SNew(STextBlock).Text_UObject(this,&ThisClass::StatusText).AutoWrapText(true).ColorAndOpacity(Config->Accent).Font(FCoreStyle::GetDefaultFontStyle("Bold",17))]
		+SVerticalBox::Slot().AutoHeight().Padding(38,0,38,18)[HALArcade::Text(TEXT("D-PAD / ARROWS : NAVIGATE    LEFT / RIGHT : VEHICLE    A / ENTER : SELECT    B / ESC / START : RESUME"),12,HALArcade::Muted())]]]]]]
		+SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(12)
		[SNew(SBorder).Visibility_Lambda([this]{ return !MenuVisible() && GetRoomView().Phase==EHALRoomPhase::Open?EVisibility::HitTestInvisible:EVisibility::Collapsed; }).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(HALArcade::Panel()).Padding(FMargin(20,8))
		[SNew(STextBlock).Text_Lambda([this]
		{ return DrivingText(); }).ColorAndOpacity_Lambda([this]{ const auto* PS=GetOwningPlayerState<AHALPlayerState>(); return PS?PS->GetRoomData().Color:FLinearColor::White; }).Font(FCoreStyle::GetDefaultFontStyle("Bold",15))]]
		+SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(12)
		[SNew(SBox).Visibility_Lambda([this]{ return !MenuVisible() && GetRoomView().bCanCycleSpectator?EVisibility::Visible:EVisibility::Collapsed; })[SpectatorControls]];
}
