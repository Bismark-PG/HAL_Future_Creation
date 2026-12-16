// Copyright Epic Games, Inc. All Rights Reserved.

#include "HALTravelLoadingWidget.h"

#include "Algo/Count.h"
#include "HALNetworkGameInstance.h"
#include "HALPracticePlayerCardWidget.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	const FName ProgressParameter(TEXT("Progress"));
	const FName PlayerCardNames[] = {
		TEXT("PlayerCard_P1"), TEXT("PlayerCard_P2"), TEXT("PlayerCard_P3"), TEXT("PlayerCard_P4")
	};
}

int32 UHALTravelLoadingWidget::GetDisplayedPercent() const
{
	return FMath::Clamp(FMath::RoundToInt(DisplayedProgress * 100.f), 0, 100);
}

TArray<FHALTravelRosterSlot> UHALTravelLoadingWidget::GetTravelRoster() const
{
	if (const UHALNetworkGameInstance* GI = GetGameInstance<UHALNetworkGameInstance>())
	{
		return GI->GetTravelRosterSnapshot();
	}
	return {};
}

void UHALTravelLoadingWidget::StartPresentation()
{
	bPresenting = true;
	bHoldActive = false;
	bCompletedHold = false;
	WaitElapsed = 0.f;
	HoldElapsed = 0.f;
	OnHoldFinished = nullptr;

	const float MinHold = FMath::Max(0.f, FMath::Min(ExtraHoldMinSeconds, ExtraHoldMaxSeconds));
	const float MaxHold = FMath::Max(MinHold, ExtraHoldMaxSeconds);
	ChosenExtraHoldSeconds = FMath::FRandRange(MinHold, MaxHold);

	if (bRandomizeProgressStyle)
	{
		const int32 Pick = FMath::RandHelper(3);
		ActiveStyle = Pick == 0 ? EHALTravelProgressStyle::FastStallSurge
			: (Pick == 1 ? EHALTravelProgressStyle::DoubleHitchBurst : EHALTravelProgressStyle::SlowCrawlRocket);
	}
	else
	{
		ActiveStyle = FixedProgressStyle;
	}

	auto* TipLabel = Cast<UTextBlock>(GetWidgetFromName(TEXT("TXT_TipContext")));
	if (!TipLabel)
	{
		TipLabel = TipText;
	}
	if (TipLabel && !RandomTips.IsEmpty())
	{
		const FText& Picked = RandomTips[FMath::RandHelper(RandomTips.Num())];
		const FString Raw = Picked.ToString();
		TipLabel->SetText(Raw.Contains(TEXT("\\n")) ? FText::FromString(Raw.Replace(TEXT("\\n"), TEXT("\n"))) : Picked);
	}
	RefreshPlayerRoster();

	HoldStartProgress = 0.05f;
	LastBroadcastPercent = -1;
	ResolveMaterialProgressWidgets();
	ApplyTextStyle();
	ApplyProgressVisual(HoldStartProgress);
	OnTravelPresentationStarted();
}

void UHALTravelLoadingWidget::RefreshPlayerRoster()
{
	const TArray<FHALTravelRosterSlot> Roster = GetTravelRoster();
	for (int32 SeatIndex = 0; SeatIndex < UE_ARRAY_COUNT(PlayerCardNames); ++SeatIndex)
	{
		auto* Card = Cast<UHALPracticePlayerCardWidget>(GetWidgetFromName(PlayerCardNames[SeatIndex]));
		if (!Card)
		{
			continue;
		}
		const FHALTravelRosterSlot* RosterSeat = Roster.FindByPredicate([SeatIndex](const FHALTravelRosterSlot& Entry)
		{
			return Entry.SeatIndex == SeatIndex;
		});
		const bool bOccupied = RosterSeat && RosterSeat->bOccupied;
		const FName VehicleId = bOccupied ? RosterSeat->VehicleId : NAME_None;
		const FText VehicleName = bOccupied && !RosterSeat->VehicleName.IsEmpty() ? RosterSeat->VehicleName
			: (VehicleId.IsNone() ? FText::GetEmpty() : FText::FromName(VehicleId));
		Card->SetPlayerCardData(SeatIndex + 1, VehicleName, bOccupied ? RosterSeat->VehicleIcon.Get() : nullptr,
			UHALPracticePlayerCardWidget::ResolveVehicleAccent(VehicleId), bOccupied);
		Card->SetHostIndicator(bOccupied && RosterSeat->bIsHost);
	}

	if (auto* PlayerCount = Cast<UTextBlock>(GetWidgetFromName(TEXT("TXT_PlayerCount"))))
	{
		const int32 OccupiedSeats = static_cast<int32>(Algo::CountIf(Roster,
			[](const FHALTravelRosterSlot& Seat) { return Seat.bOccupied; }));
		PlayerCount->SetText(FText::Format(NSLOCTEXT("HALTravelLoading", "RosterPlayerCount", "{0} / 4 PLAYERS"), OccupiedSeats));
	}
}

void UHALTravelLoadingWidget::ResolveMaterialProgressWidgets()
{
	if (MaterialProgress)
	{
		return;
	}

	const auto* Panel = Cast<UPanelWidget>(GetWidgetFromName(TEXT("CP_LoadingProgress")));
	auto* Image = Cast<UImage>(GetWidgetFromName(TEXT("IMG_LoadingProgress")));
	auto* Label = Cast<UTextBlock>(GetWidgetFromName(TEXT("TXT_Loading")));
	if (!Panel || !Image || !Label || Image->GetParent() != Panel || Label->GetParent() != Panel)
	{
		return;
	}

	const auto* SourceMaterial = Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject());
	float DefaultProgress;
	if (!SourceMaterial || !SourceMaterial->IsUIMaterial()
		|| !SourceMaterial->GetScalarParameterValue(FMaterialParameterInfo(ProgressParameter), DefaultProgress))
	{
		return;
	}

	MaterialProgress = Image->GetDynamicMaterial();
	if (MaterialProgress)
	{
		MaterialProgressText = Label;
		if (auto* LegacyGroup = GetWidgetFromName(TEXT("BarScaleBox")))
		{
			LegacyGroup->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}

void UHALTravelLoadingWidget::BeginFinishHold(TFunction<void()> InOnHoldFinished)
{
	if (!bPresenting)
	{
		if (InOnHoldFinished) { InOnHoldFinished(); }
		return;
	}
	if (bHoldActive)
	{
		if (InOnHoldFinished) { OnHoldFinished = MoveTemp(InOnHoldFinished); }
		return;
	}

	OnHoldFinished = MoveTemp(InOnHoldFinished);
	if (ChosenExtraHoldSeconds <= KINDA_SMALL_NUMBER && CompletionFlashSeconds <= KINDA_SMALL_NUMBER)
	{
		bHoldActive = true;
		bCompletedHold = true;
		ApplyProgressVisual(1.f);
		TFunction<void()> Callback = MoveTemp(OnHoldFinished);
		OnHoldFinished = nullptr;
		if (Callback) { Callback(); }
		return;
	}

	HoldStartProgress = DisplayedProgress;
	HoldElapsed = 0.f;
	bHoldActive = true;
}

void UHALTravelLoadingWidget::CancelPresentation()
{
	bPresenting = false;
	bHoldActive = false;
	bCompletedHold = false;
	OnHoldFinished = nullptr;
}

void UHALTravelLoadingWidget::NativePreConstruct()
{
	Super::NativePreConstruct();
	ApplyTextStyle();
}

void UHALTravelLoadingWidget::ApplyTextStyle()
{
	if (!MaterialProgressText && bOverridePercentTextColor && PercentText)
	{
		PercentText->SetColorAndOpacity(FSlateColor(PercentTextColor));
	}
}

void UHALTravelLoadingWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (!bPresenting || bCompletedHold) { return; }

	const float ClampedDt = FMath::Clamp(InDeltaTime, 0.f, 0.1f);
	if (!bHoldActive)
	{
		// Real travel/connection phase: creep gently so the bar feels alive before the destination loads.
		WaitElapsed += ClampedDt;
		const float WaitProgress = FMath::Lerp(0.05f, 0.30f, 1.f - FMath::Exp(-WaitElapsed * 1.4f));
		ApplyProgressVisual(FMath::Max(DisplayedProgress, WaitProgress));
		return;
	}

	HoldElapsed += ClampedDt;
	const float HoldDuration = FMath::Max(0.01f, ChosenExtraHoldSeconds);
	if (HoldElapsed < HoldDuration)
	{
		const float Alpha = FMath::Clamp(HoldElapsed / HoldDuration, 0.f, 1.f);
		const float Curved = EvaluateStaggeredCurve(Alpha);
		const float Next = FMath::Lerp(HoldStartProgress, 1.f, Curved);
		ApplyProgressVisual(FMath::Max(DisplayedProgress, Next));
		return;
	}

	ApplyProgressVisual(1.f);
	if (HoldElapsed >= HoldDuration + FMath::Max(0.f, CompletionFlashSeconds))
	{
		bCompletedHold = true;
		TFunction<void()> Callback = MoveTemp(OnHoldFinished);
		OnHoldFinished = nullptr;
		if (Callback) { Callback(); }
	}
}

float UHALTravelLoadingWidget::EvaluateStaggeredCurve(float Alpha) const
{
	const float T = FMath::Clamp(Alpha, 0.f, 1.f);
	switch (ActiveStyle)
	{
	case EHALTravelProgressStyle::FastStallSurge:
		if (T < 0.32f) { return FMath::InterpEaseOut(0.f, 0.64f, T / 0.32f, 2.0f); }
		if (T < 0.74f) { return FMath::Lerp(0.64f, 0.76f, (T - 0.32f) / 0.42f); }
		return FMath::InterpEaseIn(0.76f, 1.f, (T - 0.74f) / 0.26f, 2.2f);

	case EHALTravelProgressStyle::DoubleHitchBurst:
		if (T < 0.26f) { return FMath::InterpEaseOut(0.f, 0.42f, T / 0.26f, 1.8f); }
		if (T < 0.42f) { return FMath::Lerp(0.42f, 0.45f, (T - 0.26f) / 0.16f); }
		if (T < 0.65f) { return FMath::InterpEaseOut(0.45f, 0.81f, (T - 0.42f) / 0.23f, 1.8f); }
		if (T < 0.84f) { return FMath::Lerp(0.81f, 0.85f, (T - 0.65f) / 0.19f); }
		return FMath::InterpEaseIn(0.85f, 1.f, (T - 0.84f) / 0.16f, 2.0f);

	case EHALTravelProgressStyle::SlowCrawlRocket:
	default:
		if (T < 0.52f) { return FMath::InterpEaseInOut(0.f, 0.28f, T / 0.52f, 1.6f); }
		return FMath::InterpEaseOut(0.28f, 1.f, (T - 0.52f) / 0.48f, 2.6f);
	}
}

void UHALTravelLoadingWidget::ApplyProgressVisual(float NewProgress)
{
	DisplayedProgress = FMath::Clamp(NewProgress, 0.f, 1.f);
	const int32 Percent = GetDisplayedPercent();

	if (MaterialProgress)
	{
		MaterialProgress->SetScalarParameterValue(ProgressParameter, DisplayedProgress);
	}
	else if (LoadingProgressBar)
	{
		LoadingProgressBar->SetPercent(DisplayedProgress);
	}
	if (Percent != LastBroadcastPercent)
	{
		if (MaterialProgressText)
		{
			MaterialProgressText->SetText(FText::Format(
				NSLOCTEXT("HALTravelLoading", "MaterialProgressLabel", "LOADING {0}%"), Percent));
		}
		else if (PercentText)
		{
			PercentText->SetText(FText::FromString(FString::Printf(TEXT("%d%%"), Percent)));
		}
	}
	if (Percent != LastBroadcastPercent || DisplayedProgress >= 1.f)
	{
		LastBroadcastPercent = Percent;
		OnLoadingProgressUpdated(DisplayedProgress, Percent);
	}
}
