#include "HALPracticeRoomWidget.h"
#include "HALDrivingControls.h"
#include "HALDrivingModeSelectWidget.h"
#include "HALGameFlowWidgets.h"
#include "HALMatchFinishWidget.h"
#include "HALMatchHUDWidget.h"
#include "Blueprint/WidgetTree.h"
#include "HALPlayerController.h"
#include "HALPlayerState.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "HALVehicleCatalog.h"
#include "HALVehicleSkillDetailsWidget.h"
#include "HALPracticeRoomGameMode.h"
#include "HALNetworkGameInstance.h"
#include "HALAbilitySystemComponent.h"
#include "HALHealthAttributeSet.h"
#include "HALGameFlowPermissions.h"
#include "TestVehiclePawn.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Components/PanelWidget.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TextBlock.h"
#include "Components/WidgetSwitcher.h"
#include "ContentStreaming.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "UObject/UnrealType.h"

namespace
{
	const UHALRoomComponent* ScreenRoom(const UUserWidget* W)
	{ const auto* S=W->GetWorld()?W->GetWorld()->GetGameState<AHALMatchGameState>():nullptr; return S?S->GetRoom():nullptr; }

	const FHALVehicleCatalogEntry* FindSelectedCatalogEntry(const FHALRoomView& View)
	{
		if (!View.LoadedCatalog || UHALPracticeRoomWidget::ResolvePresentation(View).Screen != EHALRoomScreen::Selection) { return nullptr; }
		return View.LoadedCatalog->Vehicles.FindByPredicate(
			[&View](const FHALVehicleCatalogEntry& Vehicle){ return Vehicle.VehicleId == View.SelectedVehicleId; });
	}
}
bool UHALPracticeRoomWidget::CanCancel() const
{
	const auto* PC=GetOwningPlayer<AHALPlayerController>(); const auto* PS=GetOwningPlayerState<AHALPlayerState>(); const auto* R=ScreenRoom(this);
	return PC && PS && R && !PC->IsRoomRequestPending() && R->GetData().Phase==EHALRoomPhase::Open
		&& PS->GetRoomData().Phase!=EHALRoomPlayerPhase::Selecting;
}
bool UHALPracticeRoomWidget::CanResume() const
{
	const auto* PS=GetOwningPlayerState<AHALPlayerState>(); const auto* R=ScreenRoom(this);
	return PS && R && (R->GetData().Phase==EHALRoomPhase::Open || R->GetData().Phase==EHALRoomPhase::Playing)
		&& PS->GetRoomData().Phase==EHALRoomPlayerPhase::Ready;
}
bool UHALPracticeRoomWidget::CanReturnToRoom() const
{
	const auto* R=ScreenRoom(this); const auto* PC=GetOwningPlayer<AHALPlayerController>();
	const auto* Mode=GetWorld()?GetWorld()->GetAuthGameMode<AHALPracticeRoomGameMode>():nullptr;
	return R && PC && PC->IsLocalController() && !PC->IsRoomRequestPending() && Mode && Mode->CanRequestRoundReturn()
		&& R->GetData().Host==GetOwningPlayerState<AHALPlayerState>();
}
void UHALPracticeRoomWidget::SelectVehicleById(FName Id)
{ if (CanSelect()) { GetOwningPlayer<AHALPlayerController>()->SelectRoomVehicle(Id); } }
void UHALPracticeRoomWidget::ConfirmSelection()
{
	if (DrivingModeDialog || !CanConfirm()) { return; }
	auto* PC = GetOwningPlayer<AHALPlayerController>();
	if (!DrivingModeSelectClass)
	{
		// Native and older room layouts can use the original single-step confirmation.
		PC->ConfirmRoomVehicle();
		return;
	}
	auto* Dialog = CreateWidget<UHALDrivingModeSelectWidget>(PC, DrivingModeSelectClass);
	if (!ensure(Dialog)) { return; }
	DrivingModeDialog = Dialog;
	DialogSelectionRevision = GetOwningPlayerState<AHALPlayerState>()->GetRoomData().SelectionRevision;
	Dialog->OnDecision.BindUObject(this, &ThisClass::FinishDrivingModeSelection);
	if (auto* Canvas = Cast<UCanvasPanel>(GetRootWidget()))
	{
		auto* DialogSlot = Canvas->AddChildToCanvas(Dialog);
		DialogSlot->SetAnchors(FAnchors(0,0,1,1));
		DialogSlot->SetOffsets(FMargin(0));
		DialogSlot->SetZOrder(MAX_int32);
	}
	else if (!Dialog->AddToPlayerScreen(100))
	{
		DismissDrivingModeDialog();
		return;
	}
	Dialog->SetUserFocus(PC);
}

bool UHALPracticeRoomWidget::IsDrivingModeSelectionCurrent() const
{
	const auto* PS = GetOwningPlayerState<AHALPlayerState>();
	return PS && CanConfirm() && PS->GetRoomData().SelectionRevision == DialogSelectionRevision;
}

void UHALPracticeRoomWidget::DismissDrivingModeDialog()
{
	if (DrivingModeDialog)
	{
		auto* Dialog = DrivingModeDialog.Get();
		DrivingModeDialog = nullptr;
		Dialog->RemoveFromParent();
	}
}

void UHALPracticeRoomWidget::FinishDrivingModeSelection(TOptional<bool> Choice)
{
	if (!DrivingModeDialog) { return; }
	const bool bCanSubmit = IsDrivingModeSelectionCurrent();
	DismissDrivingModeDialog();
	if (!bCanSubmit) { return; }
	auto* PC = GetOwningPlayer<AHALPlayerController>();
	if (Choice.IsSet())
	{
		auto* DrivingControls = UHALDrivingControls::For(PC);
		if (DrivingControls && DrivingControls->CanChangeMode())
		{
			DrivingControls->SetScreenDriving(Choice.GetValue());
			PC->ConfirmRoomVehicle();
			return;
		}
	}
	if (ActiveRoomScreen)
	{
		SetMenuFocusTarget(IHALRoomScreenInterface::Execute_GetDefaultFocusTarget(ActiveRoomScreen));
	}
	FocusMenu();
}
void UHALPracticeRoomWidget::CancelSelection()
{ if (CanCancel()) { GetOwningPlayer<AHALPlayerController>()->CancelRoomConfirmation(); } }
void UHALPracticeRoomWidget::StartRoomMatch()
{ if (CanStart()) { GetOwningPlayer<AHALPlayerController>()->RequestStartMatch(); } }
void UHALPracticeRoomWidget::ResumeDriving()
{ if (auto* PC=GetOwningPlayer<AHALPlayerController>(); CanResume() && PC && PC->WantsRoomMenu()) { PC->ToggleRoomMenu(); } }
void UHALPracticeRoomWidget::LeaveCurrentRoom()
{ if (auto* PC=GetOwningPlayer<AHALPlayerController>()) { PC->LeaveRoom(); } }
void UHALPracticeRoomWidget::ReturnToRoom()
{ if (CanReturnToRoom()) { GetOwningPlayer<AHALPlayerController>()->HALReturnToRoom(); } }
void UHALPracticeRoomWidget::CycleSpectator(int32 Direction)
{ if (auto* PC=GetOwningPlayer<AHALPlayerController>()) { PC->CycleSpectatedPlayer(Direction); PublishRoomView(); } }
FHALRoomView UHALPracticeRoomWidget::GetRoomView() const
{
	FHALRoomView View; const auto* R=ScreenRoom(this); const auto* PC=GetOwningPlayer<AHALPlayerController>();
	const auto* PS=GetOwningPlayerState<AHALPlayerState>();
	View.bRoomAvailable=R && R->IsEnabled() && PS; View.bCatalogLoaded=LoadedCatalog!=nullptr;
	View.bMenuVisible=bInputModeKnown?bUsingMenu:MenuVisible();
	View.bRequestPending=PC && PC->IsRoomRequestPending();
	View.bCanSelect=CanSelect(); View.bCanConfirm=CanConfirm(); View.bCanCancel=CanCancel(); View.bCanStart=CanStart();
	View.bCanResume=CanResume(); View.bCanReturnToRoom=CanReturnToRoom();
	View.bSpectating=PC && PC->IsRoundSpectating(); View.SpectatedNumber=PC?PC->GetSpectatedPlayerNumber():0;
	if (View.bSpectating) { View.bMenuVisible=MenuVisible(); }
	View.bCanLeave=PC && GetWorld() && !GetWorld()->bIsTearingDown && !PC->IsActorBeingDestroyed();
	View.SelectedVehicleName=VehicleText(); View.Description=DescriptionText(); View.LoadedPreview=LoadedPreview; View.Status=StatusText();
	if (PS)
	{ const auto& P=PS->GetRoomData(); View.SelectedVehicleId=P.VehicleId; View.LocalPhase=P.Phase; View.LocalNumber=P.Number; View.LocalColor=P.Color; }
	if (R)
	{
		const auto& D=R->GetData(); View.Phase=D.Phase; View.RoundId=D.RoundId; View.MinimumPlayers=D.Rules.MinimumPlayers();
		View.Match=D.Match; View.bShowResults=D.Phase==EHALRoomPhase::Results;
		View.bCanCycleSpectator=View.bSpectating && PC->CanControlSpectatorCamera();
		const double Now=GetWorld()->GetGameState<AHALMatchGameState>()->GetServerWorldTimeSeconds();
		const bool bPracticing = D.Phase == EHALRoomPhase::Open && View.LocalPhase == EHALRoomPlayerPhase::Ready && !View.bMenuVisible;
		if (bPracticing || D.Phase==EHALRoomPhase::Playing)
		{
			View.ServerWorldTimeSeconds=Now;
			const auto* Pawn=PC?Cast<ATestVehiclePawn>(PC->GetPawn()):nullptr;
			const auto* ASC=Pawn?Cast<UHALAbilitySystemComponent>(Pawn->GetAbilitySystemComponent()):nullptr;
			if (ASC && ASC->GetAvatarActor()==Pawn)
			{
				View.LocalUltimateEnergy=ASC->GetUltimateEnergyView();
				View.bShowUltimateEnergy=View.LocalUltimateEnergy.Cost>0 && HALGameFlow::Permissions(GetWorld(),Pawn).bAbilities;
				if (bPracticing && ASC->IsHealthInitialized())
				{
					if (const auto* Health=ASC->GetSet<UHALHealthAttributeSet>())
					{
						auto& Driver=View.PracticeDriver;
						Driver.PlayerKey=PS->GetRoomData().PlayerKey;
						Driver.Number=View.LocalNumber;
						Driver.PlayerName=PS->GetPlayerName();
						Driver.Color=View.LocalColor;
						Driver.VehicleId=View.SelectedVehicleId;
						Driver.MaxHP=Health->GetMaxHP();
						Driver.HP=Health->GetCurrentHP();
					}
				}
			}
		}
		if (D.Match.bActive) { View.MatchRemaining=D.Match.bComplete?0:float(FMath::Max(0.0,D.Match.EndServerTime-Now)); }
		if (View.bShowResults) { View.ResultsRemaining=float(FMath::Max(0.0,D.Match.ReturnServerTime-Now)); }
		View.ResultSummary=MatchResultText();
		View.ExpectedPlayers=D.ExpectedPlayers; View.bHost=PS && D.Host==PS;
		if (D.Phase==EHALRoomPhase::Countdown)
		{ View.CountdownRemaining=FMath::Max(0.0,D.CountdownEndServerTime-GetWorld()->GetGameState<AHALMatchGameState>()->GetServerWorldTimeSeconds()); }
		for (int32 I=0;I<4;++I)
		{
			FHALRoomSeatView Seat; Seat.Seat=I; Seat.Number=I+1;
			for (const auto& Member:D.Members)
			{
				if (!Member || Member->GetRoomData().Seat!=I) { continue; }
				const auto& P=Member->GetRoomData(); Seat.bOccupied=true; Seat.bLocal=Member==PS; Seat.bHost=Member==D.Host;
				Seat.Color=P.Color; Seat.Number=P.Number; Seat.PlayerName=Member->GetPlayerName(); Seat.VehicleId=P.VehicleId;
				Seat.Phase=P.Phase; Seat.bClientLoaded=P.bClientLoaded; if (P.bClientLoaded) { ++View.LoadedPlayers; } break;
			}
			View.Seats.Add(Seat);
		}
	}
	View.LoadedCatalog=LoadedCatalog;
	if (PC && PC->IsWatchingElimination())
	{
		View.bSpectating=false; View.bCanCycleSpectator=false; View.bCanReturnToRoom=false; View.bMenuVisible=false;
		if (View.Phase==EHALRoomPhase::Results && !(MatchFlowScreen && MatchFlowScreen->FinishScreenClass))
		{ View.Phase=EHALRoomPhase::Playing; View.bShowResults=false; }
	}
	if (LoadedCatalog)
	{
		for (const auto& E:LoadedCatalog->Vehicles)
		{ FHALVehicleDisplayView V; V.VehicleId=E.VehicleId; V.DisplayName=E.DisplayName.IsEmpty()?FText::FromName(E.VehicleId):E.DisplayName;
			V.Description=E.Description; V.Icon=E.Icon; V.PreviewImage=E.PreviewImage; View.Vehicles.Add(V); }
	}
	return View;
}
void UHALPracticeRoomWidget::PublishRoomView()
{
	const auto View=GetRoomView();
	if (!bHasPublishedView || !FHALRoomView::StaticStruct()->CompareScriptStruct(&View,&PublishedView,0))
	{ PublishedView=View; bHasPublishedView=true; DeliverRoomView(View); }
	else if (View.LocalPhase == EHALRoomPlayerPhase::Selecting && !View.SelectedVehicleId.IsNone())
	{
		// The authored preview can finish swapping its mesh after the selection has replicated.
		// Catch up on the existing room refresh without rebroadcasting the view or restarting the cue.
		if (const auto* Entry = FindSelectedCatalogEntry(View)) { UpdatePreviewStage(Entry); }
	}
}
void UHALPracticeRoomWidget::DeliverRoomView(const FHALRoomView& View)
{
	// Let the existing Blueprint decide its visibility afresh, then apply the exclusive MatchFlow mask.
	RestoreResultsSiblings(); ReceiveRoomView(View); ApplyRoomPresentation(View);
	RefreshPracticeMenuPresentation(View);
	if (View.bMenuVisible) { RefreshDrivingOption(); }
	// The authored pre-match menu is a plain UserWidget. Its Blueprint only shows it during practice.
	if (DrivingOptionMenu && !LocalMenuScreen && View.bRoomAvailable && View.Phase == EHALRoomPhase::Playing)
	{
		DrivingOptionMenu->SetVisibility(View.bMenuVisible ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		if (View.bMenuVisible) { SetMenuFocusTarget(DrivingMenuResumeButton); }
	}
	UpdatePracticeMenuOpenAnimation(View);
	UpdateSelectionPresentation(View);
}
void UHALPracticeRoomWidget::UpdateSelectionPresentation(const FHALRoomView& View)
{
	const FHALVehicleCatalogEntry* Entry = FindSelectedCatalogEntry(View);
	if (View.LocalPhase == EHALRoomPlayerPhase::Selecting)
	{
		// The designer supplies fixed marker slots and highlights the selected one.
		const auto* Selection = Cast<UUserWidget>(GetWidgetFromName(TEXT("VehicleSelectionWidget")));
		auto* Row = Selection ? Cast<UPanelWidget>(Selection->GetWidgetFromName(TEXT("VehicleIndicatorRow"))) : nullptr;
		if (Row)
		{
			for (int32 Index = 0; Index < Row->GetChildrenCount(); ++Index)
			{
				Row->GetChildAt(Index)->SetVisibility(View.Vehicles.IsValidIndex(Index)
					? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
			}
		}
	}
	const FText& Summary = Entry ? Entry->PrimarySkillDescription : FText::GetEmpty();
	if (SelectionSkillSummary && !SelectionSkillSummary->GetText().IdenticalTo(Summary))
	{
		SelectionSkillSummary->SetText(Summary);
	}
	if (SkillDetailsPopup) { SkillDetailsPopup->SetSelectedVehicle(Entry); }
	UpdatePreviewStage(Entry);
}
void UHALPracticeRoomWidget::UpdatePreviewStage(const FHALVehicleCatalogEntry* Entry)
{
	if (!Entry && StageVehicleId.IsNone()) { SetFullDetailPreviewMesh(nullptr); return; }
	// The designer owns the preview actor. Only its local UI material gets the cue.
	auto* Selection = RoomScreens.FindRef(EHALRoomScreen::Selection).Get();
	if (!Selection) { Selection = Cast<UUserWidget>(GetWidgetFromName(TEXT("VehicleSelectionWidget"))); }
	const auto* Property = Selection ? FindFProperty<FObjectPropertyBase>(Selection->GetClass(),TEXT("PreviewActor")) : nullptr;
	const auto* Preview = Property ? Cast<AActor>(Property->GetObjectPropertyValue_InContainer(Selection)) : nullptr;
	auto* Mesh = IsValid(Preview) ? Preview->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
	SetFullDetailPreviewMesh(Entry && Entry->bFullDetailSelectionPreview ? Mesh : nullptr);

	const auto* VehicleAsset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const FName VisibleId = Entry && VehicleAsset && Mesh->IsVisible() ? Entry->VehicleId : NAME_None;
	if (VisibleId.IsNone() && StageVehicleId.IsNone()) { return; }
	auto* Image = Selection ? Cast<UImage>(Selection->GetWidgetFromName(TEXT("VehiclePreviewImage"))) : nullptr;
	if (auto* Stage = Image ? Image->GetDynamicMaterial() : nullptr)
	{
		// The forward extent is independent of the display rotation. The MID ignores unchanged values.
		const float HalfLengthCm = VisibleId.IsNone() ? 0.f :
			float(VehicleAsset->GetBounds().BoxExtent.X * FMath::Abs(Mesh->GetComponentScale().X));
		Stage->SetScalarParameterValue(TEXT("StageHalfLengthCm"), HalfLengthCm);
		if (StageVehicleId != VisibleId)
		{
			// Slate's material Time uses the application clock, which survives world travel.
			Stage->SetScalarParameterValue(TEXT("StageStartSeconds"), VisibleId.IsNone() ? -1.f : float(FApp::GetCurrentTime() - GStartTime));
			StageVehicleId = VisibleId;
		}
	}
}
void UHALPracticeRoomWidget::OnSkillDetailsVisibilityChanged(ESlateVisibility NewVisibility)
{
	if (SkillDetailsPopup && NewVisibility != ESlateVisibility::Hidden && NewVisibility != ESlateVisibility::Collapsed)
	{
		// The popup can open between replication and the next published update of the main card.
		SkillDetailsPopup->SetSelectedVehicle(FindSelectedCatalogEntry(GetRoomView()));
	}
}
void UHALPracticeRoomWidget::SetFullDetailPreviewMesh(USkeletalMeshComponent* Mesh)
{
	if (FullDetailPreviewMesh.Get()==Mesh) { return; }
	if (auto* Previous=FullDetailPreviewMesh.Get())
	{
		Previous->bForceMipStreaming=false;
		if (Previous->IsRegistered()) { IStreamingManager::Get().NotifyPrimitiveUpdated(Previous); }
	}
	FullDetailPreviewMesh.Reset();
	if (Mesh && !Mesh->bForceMipStreaming)
	{
		Mesh->bForceMipStreaming=true;
		if (Mesh->IsRegistered()) { IStreamingManager::Get().NotifyPrimitiveUpdated(Mesh); }
		FullDetailPreviewMesh=Mesh;
	}
}
void UHALPracticeRoomWidget::RestoreResultsSiblings()
{
	for (const auto& Pair:ResultsHiddenSiblings)
	{ if (IsValid(Pair.Key)) { Pair.Key->SetVisibility(Pair.Value); } }
	ResultsHiddenSiblings.Reset();
}
void UHALPracticeRoomWidget::HideResultsSiblings()
{
	// Keep the path to MatchFlow visible; hide other Room content without changing its logic.
	for (UWidget* Branch=MatchFlowScreen; WidgetTree && Branch && Branch!=WidgetTree->RootWidget;)
	{
		auto* Parent=Branch->GetParent(); if (!Parent) { break; }
		for (int32 I=0;I<Parent->GetChildrenCount();++I)
		{
			auto* Sibling=Parent->GetChildAt(I); if (!Sibling || Sibling==Branch) { continue; }
			if (!ResultsHiddenSiblings.Contains(Sibling)) { ResultsHiddenSiblings.Add(Sibling,Sibling->GetVisibility()); }
			Sibling->SetVisibility(ESlateVisibility::Collapsed);
		}
		Branch=Parent;
	}
}

FHALRoomPresentation UHALPracticeRoomWidget::ResolvePresentation(const FHALRoomView& View)
{
	FHALRoomPresentation Result;
	if (!View.bRoomAvailable) { return Result; }
	if (View.bShowResults || View.Phase==EHALRoomPhase::Results) { Result.Screen=EHALRoomScreen::Results; return Result; }
	switch (View.Phase)
	{
	case EHALRoomPhase::Loading: Result.Screen=EHALRoomScreen::Loading; break;
	case EHALRoomPhase::Countdown: Result.Screen=EHALRoomScreen::Countdown; break;
	case EHALRoomPhase::Playing:
		Result.Screen=View.bSpectating?EHALRoomScreen::Spectator:EHALRoomScreen::Match;
		Result.bShowLocalMenu=View.bMenuVisible; break;
	case EHALRoomPhase::Open:
		if (View.LocalPhase==EHALRoomPlayerPhase::Ready)
		{ Result.Screen=EHALRoomScreen::Practice; Result.bShowLocalMenu=View.bMenuVisible; }
		else if (View.bCatalogLoaded && (View.LocalPhase==EHALRoomPlayerPhase::Selecting || View.LocalPhase==EHALRoomPlayerPhase::PreparingAvatar))
		{ Result.Screen=EHALRoomScreen::Selection; }
		break;
	default: break;
	}
	return Result;
}
bool UHALPracticeRoomWidget::IsRoomChild(const UUserWidget* Child) const
{
	if (!IsValid(Child) || Child==this || !Child->GetClass()->ImplementsInterface(UHALRoomScreenInterface::StaticClass())) { return false; }
	for (const UWidget* Item=Child;Item;)
	{
		if (Item==this) { return true; }
		Item=Item->GetParent()?static_cast<const UWidget*>(Item->GetParent()):Item->GetTypedOuter<UUserWidget>();
	}
	return false;
}
bool UHALPracticeRoomWidget::RegisterRoomScreen(EHALRoomScreen Screen, UUserWidget* Child)
{
	if (uint8(Screen)>uint8(EHALRoomScreen::Transition) || !IsRoomChild(Child) || Child==LocalMenuScreen) { return false; }
	for (const auto& Pair:RoomScreens) { if (Pair.Key!=Screen && Pair.Value==Child) { return false; } }
	if (RoomScreens.FindRef(Screen)==Child) { return true; }
	if (auto* Previous=RoomScreens.FindRef(Screen).Get())
	{
		IHALRoomScreenInterface::Execute_SetScreenActive(Previous,false); Previous->SetVisibility(ESlateVisibility::Collapsed);
		if (Previous==ActiveRoomScreen) { ActiveRoomScreen=nullptr; }
	}
	RoomScreens.Add(Screen,Child);
	if (auto* Native=Cast<UHALGameFlowScreenWidget>(Child)) { Native->SetRoomRoot(this); }
	IHALRoomScreenInterface::Execute_SetScreenActive(Child,false); Child->SetVisibility(ESlateVisibility::Collapsed);
	ApplyRoomPresentation(bHasPublishedView?PublishedView:GetRoomView());
	return true;
}
bool UHALPracticeRoomWidget::RegisterLocalMenu(UUserWidget* Child)
{
	if (!IsRoomChild(Child)) { return false; }
	for (const auto& Pair:RoomScreens) { if (Pair.Value==Child) { return false; } }
	if (LocalMenuScreen==Child) { return true; }
	if (LocalMenuScreen)
	{ IHALRoomScreenInterface::Execute_SetScreenActive(LocalMenuScreen,false); LocalMenuScreen->SetVisibility(ESlateVisibility::Collapsed); }
	LocalMenuScreen=Child;
	if (auto* Native=Cast<UHALGameFlowScreenWidget>(Child)) { Native->SetRoomRoot(this); }
	IHALRoomScreenInterface::Execute_SetScreenActive(Child,false); Child->SetVisibility(ESlateVisibility::Collapsed);
	// Force activation of the newly registered menu if it is already requested.
	Presentation.bShowLocalMenu=false;
	ApplyRoomPresentation(bHasPublishedView?PublishedView:GetRoomView());
	return true;
}
bool UHALPracticeRoomWidget::ManagesMatchHUD() const
{ return IsValid(MatchFlowScreen) || IsValid(RoomScreens.FindRef(EHALRoomScreen::Match)); }
void UHALPracticeRoomWidget::ApplyRoomPresentation(const FHALRoomView& View)
{
	const bool ExclusiveFlow=MatchFlowScreen && View.bRoomAvailable && (View.bShowResults || View.Phase==EHALRoomPhase::Results
		|| View.Phase==EHALRoomPhase::Loading || View.Phase==EHALRoomPhase::Countdown);
	if (!ExclusiveFlow) { RestoreResultsSiblings(); }
	if (RoomScreens.IsEmpty() && !LocalMenuScreen && !MatchFlowScreen) { return; }
	const auto Next=ResolvePresentation(View);
	auto* NextScreen=RoomScreens.FindRef(Next.Screen).Get();
	const bool InMatchFlow=View.bRoomAvailable && (View.bShowResults || View.Phase==EHALRoomPhase::Loading
		|| View.Phase==EHALRoomPhase::Countdown || View.Phase==EHALRoomPhase::Playing || View.Phase==EHALRoomPhase::Results);
	if (MatchFlowScreen && InMatchFlow) { NextScreen=MatchFlowScreen; }
	const bool Changed=ActiveRoomScreen!=NextScreen;
	const bool MenuChanged=!bPresentationApplied || Presentation.bShowLocalMenu!=Next.bShowLocalMenu;
	if (Changed && ActiveRoomScreen)
	{ if (auto* Native=Cast<UHALGameFlowScreenWidget>(ActiveRoomScreen)) { Native->UpdateActive(false); }
	  IHALRoomScreenInterface::Execute_SetScreenActive(ActiveRoomScreen,false); ActiveRoomScreen->SetVisibility(ESlateVisibility::Collapsed); }
	if (LocalMenuScreen && MenuChanged && !Next.bShowLocalMenu)
	{ IHALRoomScreenInterface::Execute_SetScreenActive(LocalMenuScreen,false); LocalMenuScreen->SetVisibility(ESlateVisibility::Collapsed); }
	const bool bHadPresentation=bPresentationApplied;
	const EHALRoomScreen PrevScreen=Presentation.Screen;
	Presentation=Next; bPresentationApplied=true; ActiveRoomScreen=NextScreen;
	if (NextScreen)
	{
		if (NextScreen==MatchFlowScreen) { NextScreen->SetVisibility(ESlateVisibility::SelfHitTestInvisible); }
		if (auto* Switcher=Cast<UWidgetSwitcher>(NextScreen->GetParent())) { Switcher->SetActiveWidget(NextScreen); }
		if (auto* Native=Cast<UHALGameFlowScreenWidget>(NextScreen)) { Native->PresentView(View); }
		else { IHALRoomScreenInterface::Execute_ApplyView(NextScreen,View); }
		if (Changed)
		{ NextScreen->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		  if (auto* Native=Cast<UHALGameFlowScreenWidget>(NextScreen)) { Native->UpdateActive(true); }
		  IHALRoomScreenInterface::Execute_SetScreenActive(NextScreen,true); }
	}
	if (LocalMenuScreen && Next.bShowLocalMenu)
	{
		if (auto* Native=Cast<UHALGameFlowScreenWidget>(LocalMenuScreen)) { Native->PrepareView(View); }
		IHALRoomScreenInterface::Execute_ApplyView(LocalMenuScreen,View);
		if (auto* Native=Cast<UHALGameFlowScreenWidget>(LocalMenuScreen)) { Native->FinishView(); }
		if (MenuChanged)
		{ LocalMenuScreen->SetVisibility(ESlateVisibility::SelfHitTestInvisible); IHALRoomScreenInterface::Execute_SetScreenActive(LocalMenuScreen,true); }
	}
	if (Changed || MenuChanged)
	{
		auto* FocusScreen=Next.bShowLocalMenu?LocalMenuScreen.Get():NextScreen;
		SetMenuFocusTarget(FocusScreen?IHALRoomScreenInterface::Execute_GetDefaultFocusTarget(FocusScreen):nullptr);
	}
	if (ExclusiveFlow) { HideResultsSiblings(); }
	if (bHadPresentation && PrevScreen==EHALRoomScreen::Selection && Next.Screen==EHALRoomScreen::Practice
		&& View.bRoomAvailable && View.Phase==EHALRoomPhase::Open)
	{
		if (auto* GI=GetGameInstance<UHALNetworkGameInstance>()) { GI->ShowLocalPracticeTransition(); }
	}
}
void UHALPracticeRoomWidget::ClearRoomScreens()
{
	StageVehicleId = NAME_None;
	SelectionSkillSummary = nullptr;
	if (SkillDetailsPopup)
	{
		SkillDetailsPopup->OnNativeVisibilityChanged.RemoveAll(this);
		SkillDetailsPopup = nullptr;
	}
	SetFullDetailPreviewMesh(nullptr);
	RestoreResultsSiblings();
	if (ActiveRoomScreen)
	{ if (auto* Native=Cast<UHALGameFlowScreenWidget>(ActiveRoomScreen)) { Native->UpdateActive(false); }
	  IHALRoomScreenInterface::Execute_SetScreenActive(ActiveRoomScreen,false); }
	if (LocalMenuScreen && Presentation.bShowLocalMenu) { IHALRoomScreenInterface::Execute_SetScreenActive(LocalMenuScreen,false); }
	RoomScreens.Reset(); LocalMenuScreen=nullptr; ActiveRoomScreen=nullptr; MatchFlowScreen=nullptr; Presentation={}; bPresentationApplied=false;
}
void UHALPracticeRoomWidget::RegisterDesignerScreens()
{
	if (!WidgetTree) { return; }
	if (const auto* Selection = Cast<UUserWidget>(GetWidgetFromName(TEXT("VehicleSelectionWidget"))))
	{
		SelectionSkillSummary = Cast<UTextBlock>(Selection->GetWidgetFromName(TEXT("SkillSummaryText")));
	}
	WidgetTree->ForEachWidget([&](UWidget* Widget)
	{
		if (auto* Details = Cast<UHALVehicleSkillDetailsWidget>(Widget))
		{
			if (!SkillDetailsPopup)
			{
				SkillDetailsPopup = Details;
				Details->OnNativeVisibilityChanged.AddUObject(this, &ThisClass::OnSkillDetailsVisibilityChanged);
			}
			return;
		}
		if (auto* HUD=Cast<UHALMatchHUDWidget>(Widget)) { RegisterRoomScreen(EHALRoomScreen::Match,HUD); return; }
		auto* Child=Cast<UHALGameFlowScreenWidget>(Widget); if (!Child) { return; }
		if (Child->bMatchFlowContainer)
		{
			if (!MatchFlowScreen)
			{ MatchFlowScreen=Child; Child->SetRoomRoot(this); Child->UpdateActive(false); Child->SetVisibility(ESlateVisibility::Collapsed); }
			return;
		}
		if (Child->Panel==EHALGameFlowPanel::LocalMenu) { RegisterLocalMenu(Child); return; }
		EHALRoomScreen Screen=EHALRoomScreen::Transition;
		switch (Child->Panel)
		{
		case EHALGameFlowPanel::Selection: Screen=EHALRoomScreen::Selection; break;
		case EHALGameFlowPanel::Practice: Screen=EHALRoomScreen::Practice; break;
		case EHALGameFlowPanel::Loading: Screen=EHALRoomScreen::Loading; break;
		case EHALGameFlowPanel::Countdown: Screen=EHALRoomScreen::Countdown; break;
		case EHALGameFlowPanel::Spectator: Screen=EHALRoomScreen::Spectator; break;
		case EHALGameFlowPanel::Results: Screen=EHALRoomScreen::Results; break;
		default: break;
		}
		RegisterRoomScreen(Screen,Child);
	});
}
