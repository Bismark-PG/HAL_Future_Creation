#include "HALIncomingBallWidget.h"
#include "HALMatchGameState.h"
#include "HALPlayerController.h"
#include "HALRoomComponent.h"
#include "HALVehiclePresentationComponent.h"
#include "TestVehiclePawn.h"
#include "VehicleHealthComponent.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "SceneView.h"
#include "Styling/CoreStyle.h"

void UHALIncomingBallWidget::UpdateLocalCarMarker(const FSceneViewProjectionData& View)
{
	const auto* PC = GetOwningPlayer<AHALPlayerController>();
	const auto* Car = PC ? PC->GetPawn<ATestVehiclePawn>() : nullptr;
	if (!IsValid(Car) || Car->IsHidden() || !Car->IsLocalInputAvatarLinked() || PC->IsLocalDrivingMenuOpen()) { return; }
	const auto* Match = GetWorld()->GetGameState<AHALMatchGameState>();
	if (Match && Match->GetRoom()->IsEnabled())
	{
		const auto& Room = Match->GetRoom()->GetData();
		if ((Room.Phase != EHALRoomPhase::Open && Room.Phase != EHALRoomPhase::Countdown && Room.Phase != EHALRoomPhase::Playing)
			|| PC->WantsRoomMenu() || Room.Match.bComplete || PC->IsRoundSpectating() || PC->IsWatchingElimination()) { return; }
	}
	const auto* Health = Car->FindComponentByClass<UVehicleHealthComponent>();
	if (Health && Health->IsHealthReady() && Health->GetCurrentHP() <= 0.f) { return; }
	const auto* Body = Car->FindComponentByClass<UHALVehiclePresentationComponent>();
	const FBox Bounds = Body ? Body->GetVisibleVehicleBounds() : FBox(ForceInit);
	if (!Bounds.IsValid) { return; }

	// Use the visible body, including network smoothing and different body sizes. The tip stays upright in screen space.
	const FIntRect Rect = View.GetConstrainedViewRect();
	const FMatrix Projection = View.ComputeViewProjectionMatrix();
	FVector2D Center;
	if (!FSceneView::ProjectWorldToScreen(Bounds.GetCenter(), Rect, Projection, Center) || !Rect.Contains(Center.IntPoint())) { return; }
	double Top = Center.Y;
	for (int32 I = 0; I < 8; ++I)
	{
		const FVector Corner(I & 1 ? Bounds.Max.X : Bounds.Min.X, I & 2 ? Bounds.Max.Y : Bounds.Min.Y, I & 4 ? Bounds.Max.Z : Bounds.Min.Z);
		FVector2D Screen;
		if (!FSceneView::ProjectWorldToScreen(Corner, Rect, Projection, Screen)) { return; }
		Top = FMath::Min(Top, Screen.Y);
	}
	const FIntRect PlayerRect = View.GetViewRect();
	LocalCarMarker = (FVector2D(Center.X, Top) - FVector2D(PlayerRect.Min)) / FVector2D(PlayerRect.Size());
}

void UHALIncomingBallWidget::DrawLocalCarMarker(const FGeometry& Geometry, FSlateWindowElementList& Elements,
	int32 Layer, const FSlateResourceHandle& Resource) const
{
	const FVector2D Size = Geometry.GetLocalSize();
	const double Height = FMath::Clamp(Size.GetMin() * .021, 14., 26.);
	const FVector2D Tip = LocalCarMarker.GetValue() * Size - FVector2D(0., Height * .14);
	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", FMath::RoundToInt(Height * .60));
	static const FString Label(TEXT("YOU"));
	const FVector2D TextSize = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Label, Font);
	const FVector2D PlateSize(TextSize.X + Height * .70, FMath::Max(Height, TextSize.Y));
	const FVector2D Origin = Tip - FVector2D(PlateSize.X * .5, PlateSize.Y + Height * .40);
	if (Origin.X < 0. || Origin.Y < 0. || Origin.X + PlateSize.X > Size.X) { return; }

	static const FLinearColor Ink(.014f, .020f, .035f, .92f);
	static const FLinearColor Ivory(1.f, .96f, .82f);
	TArray<FSlateVertex> Arrow;
	for (const FVector2D P : {FVector2D(-.32, -.46), FVector2D(.32, -.46), FVector2D::ZeroVector})
	{
		Arrow.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Geometry.GetAccumulatedRenderTransform(),
			FVector2f(Tip + P * Height), FVector2f(.5f), Ivory.ToFColor(true)));
	}
	static const TArray<SlateIndex> Indices{0, 1, 2};
	FSlateDrawElement::MakeCustomVerts(Elements, Layer, Resource, Arrow, Indices, nullptr, 0, 0);
	static const FSlateRoundedBoxBrush Plate(FLinearColor::White, 3.f, Ivory.CopyWithNewOpacity(.7f), 1.f);
	FSlateDrawElement::MakeBox(Elements, Layer+1, Geometry.ToPaintGeometry(PlateSize, FSlateLayoutTransform(Origin)),
		&Plate, ESlateDrawEffect::None, Ink);
	FSlateDrawElement::MakeText(Elements, Layer+2, Geometry.ToPaintGeometry(TextSize,
		FSlateLayoutTransform(Origin + (PlateSize - TextSize) * .5)), Label, Font, ESlateDrawEffect::None, FLinearColor::White);
}
