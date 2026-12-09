#include "HALMatchHUDWidget.h"
#include "HALFeverHUDOverlay.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanelSlot.h"
#include "Engine/World.h"
#include "HALMatchGameState.h"
#include "HALMatchFeverDefinition.h"
#include "HALRoomComponent.h"
#include "HALAbilitySystemComponent.h"
#include "HALGameFlowPermissions.h"
#include "TestVehiclePawn.h"
#include "Styling/CoreStyle.h"
#include "TimerManager.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> UHALMatchHUDWidget::RebuildWidget()
{
	if (FeverArt) { FeverArt->SetFever(-1., false); }
	// A future Designer subclass may replace the layout without changing the data source.
	TSharedRef<SWidget> Clock = WidgetTree && WidgetTree->RootWidget ? Super::RebuildWidget() : MakeNativeClock();
	auto Overlay = SNew(SOverlay);
	ClockPanel = SNew(SBox)[Clock];
	Overlay->AddSlot()[ClockPanel.ToSharedRef()];
	const auto Amber = FLinearColor(1.f,.59f,.095f);
	FeverBadge = SNew(SBorder).Visibility(EVisibility::Collapsed)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Amber)
		.Padding(FMargin(9,2))
		[SNew(STextBlock).Text(NSLOCTEXT("HALMatch", "Fever", "FEVER")).Font(FCoreStyle::GetDefaultFontStyle("BoldItalic", 21)).ColorAndOpacity(FLinearColor(.045f,.013f,.025f))];
	TWeakObjectPtr<UWidget> TimerWidget = WidgetTree ? WidgetTree->FindWidget(TEXT("TimeBorder")) : nullptr;
	const TWeakObjectPtr<UWidget> RightPlayer = GetWidgetFromName(TEXT("PlayerRow03"));
	const TWeakObjectPtr<UWidget> LastPlayer = GetWidgetFromName(TEXT("PlayerRow04"));
	const TWeakPtr<SWidget> SmallBadge = FeverBadge;
	const auto* TimerSlot = TimerWidget.IsValid() ? Cast<UCanvasPanelSlot>(TimerWidget->Slot) : nullptr;
	const FVector2D ClockPosition = TimerSlot ? TimerSlot->GetPosition() : FVector2D(0,24);
	const FVector2D ClockAlignment = TimerSlot ? TimerSlot->GetAlignment() : FVector2D(.5,0);
	const auto ClockSize = [this, TimerWidget]() -> FVector2D
	{
		if (const auto* Timer = TimerWidget.Get()) { return Timer->GetDesiredSize(); }
		return (CountdownText ? CountdownText->GetDesiredSize() : FVector2D(100,40)) + FVector2D(48,16);
	};
	FeverBanner = SNew(SBorder).Visibility(EVisibility::Collapsed)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Amber).Padding(FMargin(26,3))
		[SNew(STextBlock).Text(NSLOCTEXT("HALMatch", "Fever", "FEVER")).Font(FCoreStyle::GetDefaultFontStyle("BoldItalic", 38))
			.ColorAndOpacity(FLinearColor(.045f,.013f,.025f))];
	Overlay->AddSlot()[SNew(SConstraintCanvas).Visibility(EVisibility::SelfHitTestInvisible)
		+ SConstraintCanvas::Slot().Anchors(FAnchors(.5f,0.f)).AutoSize(true).Alignment(FVector2D(0,.5))
		.Offset_Lambda([ClockPosition, ClockAlignment, ClockSize, SmallBadge, RightPlayer, LastPlayer] {
			const FVector2D Size = ClockSize();
			if ((RightPlayer.IsValid() && RightPlayer->IsVisible()) || (LastPlayer.IsValid() && LastPlayer->IsVisible()))
			{
				// In a full grid the third driver's portrait sits immediately to the right of the clock.
				const auto Badge = SmallBadge.Pin();
				const FVector2D BadgeSize = Badge ? Badge->GetDesiredSize() : FVector2D::ZeroVector;
				const FVector2D Bottom = ClockPosition + (FVector2D(.5,1) - ClockAlignment) * Size;
				return FMargin(Bottom.X - BadgeSize.X*.5, Bottom.Y + 4 + BadgeSize.Y*.5, 0, 0);
			}
			const FVector2D RightCenter = ClockPosition + (FVector2D(1,.5) - ClockAlignment) * Size;
			return FMargin(RightCenter.X + 8, RightCenter.Y, 0, 0);
		})[FeverBadge.ToSharedRef()]
		+ SConstraintCanvas::Slot().Anchors(FAnchors(.5f,0.f)).AutoSize(true).Alignment(FVector2D(.5,0))
		.Offset_Lambda([ClockPosition, ClockAlignment, ClockSize] {
			const FVector2D Bottom = ClockPosition + (FVector2D(.5,1) - ClockAlignment) * ClockSize();
			return FMargin(Bottom.X, Bottom.Y + 10, 0, 0);
		})
		[FeverBanner.ToSharedRef()]];
	Overlay->AddSlot()[SAssignNew(FeverArt, SHALFeverHUDOverlay, this, NativeClockPlate, CountdownText)];
	return Overlay;
}
TSharedRef<SWidget> UHALMatchHUDWidget::MakeNativeClock()
{
	return SNew(SOverlay)
	+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(0,24,0,0))
	[
		SAssignNew(NativeClockPlate, SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor(1.f,1.f,1.f,.5f))
		.Padding(FMargin(24,8))
		[
			SAssignNew(CountdownText,STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular",32))
			.ColorAndOpacity(FLinearColor::Black)
			.Justification(ETextJustify::Center)
		]
	];
}
void UHALMatchHUDWidget::ReleaseSlateResources(bool bReleaseChildren)
{
	if (FeverArt) { FeverArt->SetFever(-1., false); }
	Super::ReleaseSlateResources(bReleaseChildren);
	FeverArt.Reset(); NativeClockPlate.Reset();
	CountdownText.Reset();
	FeverBadge.Reset(); FeverBanner.Reset();
	ClockPanel.Reset();
}
FHALUltimateEnergyView UHALMatchHUDWidget::GetLocalUltimateEnergy() const
{
	if (UsesRoomView()) { return GetCachedRoomView().LocalUltimateEnergy; }
	const auto* Pawn = Cast<ATestVehiclePawn>(GetOwningPlayerPawn());
	const auto* ASC = Pawn ? Cast<UHALAbilitySystemComponent>(Pawn->GetAbilitySystemComponent()) : nullptr;
	return ASC && ASC->GetAvatarActor() == Pawn ? ASC->GetUltimateEnergyView() : FHALUltimateEnergyView();
}
FText UHALMatchHUDWidget::GetCountdownText() const
{
	if (UsesRoomView())
	{
		const auto& RoomView=GetCachedRoomView();
		if (!RoomView.bRoomAvailable || RoomView.bShowResults || RoomView.Phase!=EHALRoomPhase::Playing
			|| !RoomView.Match.bActive || RoomView.Match.bComplete || !FMath::IsFinite(RoomView.MatchRemaining)) { return FText::GetEmpty(); }
		const int32 Seconds=FMath::CeilToInt(FMath::Clamp(RoomView.MatchRemaining,0.f,3600.f));
		return FText::FromString(FString::Printf(TEXT("%02d:%02d"),Seconds/60,Seconds%60));
	}
	const auto* State=GetWorld()?GetWorld()->GetGameState<AHALMatchGameState>():nullptr;
	if (!State) { return FText::GetEmpty(); }
	const auto& Data=State->GetRoom()->GetData();
	if (Data.Phase!=EHALRoomPhase::Playing || !Data.Match.bActive || Data.Match.bComplete) { return FText::GetEmpty(); }
	const double Remaining=Data.Match.EndServerTime-State->GetServerWorldTimeSeconds();
	if (!FMath::IsFinite(Remaining)) { return FText::GetEmpty(); }
	const int32 Seconds=FMath::CeilToInt(FMath::Clamp(Remaining,0.0,3600.0));
	return FText::FromString(FString::Printf(TEXT("%02d:%02d"),Seconds/60,Seconds%60));
}
void UHALMatchHUDWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetIsFocusable(false);
	RefreshCountdown();
	if (auto* World=GetWorld(); World && !UsesRoomView()) { World->GetTimerManager().SetTimer(RefreshTimer,this,&ThisClass::RefreshCountdown,.1f,true); }
}
void UHALMatchHUDWidget::NativeDestruct()
{
	if (FeverArt) { FeverArt->SetFever(-1., false); }
	if (auto* World=GetWorld()) { World->GetTimerManager().ClearTimer(RefreshTimer); }
	Super::NativeDestruct();
}
void UHALMatchHUDWidget::OnRoomViewApplied(const FHALRoomView& View)
{
	if (auto* World=GetWorld()) { World->GetTimerManager().ClearTimer(RefreshTimer); }
	ReceiveMatchView(View); RefreshCountdown();
}
void UHALMatchHUDWidget::OnScreenActiveChanged(bool bActive)
{
	if (auto* World=GetWorld()) { World->GetTimerManager().ClearTimer(RefreshTimer); }
	RefreshCountdown();
}
void UHALMatchHUDWidget::RefreshCountdown()
{
	const FText Text=GetCountdownText();
	const auto Energy = GetLocalUltimateEnergy();
	const bool bRoomManaged = UsesRoomView();
	const auto& RoomView = GetCachedRoomView();
	const bool ScreenActive = !bRoomManaged || IsRoomScreenActive();
	const auto* MatchState = !bRoomManaged && GetWorld() ? GetWorld()->GetGameState<AHALMatchGameState>() : nullptr;
	const auto& MatchData = MatchState ? MatchState->GetRoom()->GetData().Match : RoomView.Match;
	const bool FeverVisible = ScreenActive && !Text.IsEmpty() && MatchData.IsFeverActive();
	const bool Announcing = FeverVisible && MatchData.IsFeverBannerVisible(MatchState ? MatchState->GetServerWorldTimeSeconds() : RoomView.ServerWorldTimeSeconds);
	if (FeverBanner) { FeverBanner->SetVisibility(Announcing ? EVisibility::HitTestInvisible : EVisibility::Collapsed); }
	if (FeverBadge) { FeverBadge->SetVisibility(FeverVisible && !Announcing ? EVisibility::HitTestInvisible : EVisibility::Collapsed); }
	const bool Driving = ScreenActive && (bRoomManaged ? RoomView.bShowUltimateEnergy
		: Energy.Cost > 0 && HALGameFlow::Permissions(GetWorld(), GetOwningPlayerPawn()).bAbilities);
	if (FeverArt) { FeverArt->SetFever(FeverVisible ? MatchData.FeverStartedAt : -1., Driving); }
	SetVisibility(ScreenActive && (!Text.IsEmpty() || Driving) ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	if (ClockPanel) { ClockPanel->SetVisibility(ScreenActive && (!Text.IsEmpty() || Driving) ? EVisibility::HitTestInvisible : EVisibility::Collapsed); }
	if (CountdownText) { CountdownText->SetText(Text); }
}
