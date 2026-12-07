#include "HALOpponentIndicator.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "ConvexVolume.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
	// All dimensions in plate heights, shared by layout and paint.
	const FVector2D PlateHalf(.89, .5);

	struct FSeatTip
	{
		FVector2D A, B, Tip;
		explicit FSeatTip(FVector2D Dir)
		{
			const FVector2D Across(-Dir.Y, Dir.X);
			const double Reach = 1. / FMath::Max(FMath::Abs(Dir.X) / PlateHalf.X, FMath::Abs(Dir.Y) / PlateHalf.Y);
			const FVector2D Base = Dir * (Reach - .11);
			A = Base + Across * .25;
			B = Base - Across * .25;
			Tip = Dir * (Reach + .48);
		}
	};
}

TOptional<FVector2D> FHALOpponentIndicator::OffscreenBearing(const FConvexVolume& Frustum, const FMatrix& ViewProjection,
	FIntPoint ViewSize, const FBox& Bounds)
{
	if (!Bounds.IsValid || ViewSize.X <= 0 || ViewSize.Y <= 0) { return {}; }
	const FVector Center = Bounds.GetCenter();
	if (Frustum.IntersectBox(Center, Bounds.GetExtent())) { return {}; }
	const FVector4 Clip = ViewProjection.TransformFVector4(FVector4(Center, 1.));
	FVector2D Bearing(Clip.X * ViewSize.X, -Clip.Y * ViewSize.Y);
	// Dividing by W would reverse the pointer behind a pitched camera.
	return Bearing.Normalize() ? Bearing : FVector2D(0., 1.);
}

void FHALOpponentIndicator::Update(const TOptional<FVector2D>& Bearing, float DeltaSeconds, float FadeIn, float FadeOut)
{
	const float Duration = Bearing ? FadeIn : FadeOut;
	const float Step = Duration > 0.f ? FMath::Max(0.f, DeltaSeconds) / Duration : 1.f;
	Opacity = FMath::Clamp(Opacity + (Bearing ? Step : -Step), 0.f, 1.f);
	if (!Bearing) { return; }
	// Follow small camera/replication corrections. After a teleport, acquire the new side immediately.
	if (FVector2D::DotProduct(Direction, *Bearing) <= .25) { Direction = *Bearing; }
	else { Direction = FMath::Lerp(Direction, *Bearing, 1. - FMath::Exp(-18. * DeltaSeconds)).GetSafeNormal(); }
}

FBox2D FHALOpponentIndicator::Footprint(double Height) const
{
	FBox2D Box(-PlateHalf * Height, PlateHalf * Height);
	const FSeatTip Tip(Direction);
	Box += Tip.A * Height;
	Box += Tip.B * Height;
	Box += Tip.Tip * Height;
	return Box;
}

bool FHALOpponentIndicator::Place(FVector2D ViewSize, double Height, TConstArrayView<FBox2D> Occupied)
{
	const FBox2D Shape = Footprint(Height);
	const double Padding = .23 * Height;
	const FVector2D Min = FVector2D(Padding) - Shape.Min;
	const FVector2D Max = ViewSize - FVector2D(Padding) - Shape.Max;
	const FVector2D Center = ViewSize * .5;
	const FVector2D Wall(Direction.X < 0. ? Min.X : Max.X, Direction.Y < 0. ? Min.Y : Max.Y);
	const double Tx = FMath::Abs(Direction.X) > UE_SMALL_NUMBER ? (Wall.X - Center.X) / Direction.X : MAX_dbl;
	const double Ty = FMath::Abs(Direction.Y) > UE_SMALL_NUMBER ? (Wall.Y - Center.Y) / Direction.Y : MAX_dbl;
	const FVector2D Ideal = Center + Direction * FMath::Min(Tx, Ty);
	const int32 Along = Tx < Ty ? 1 : 0;
	const int32 Fixed = 1 - Along;
	const double Low = Min[Along], High = Max[Along];
	TArray<FVector2D, TInlineAllocator<16>> Blocked;
	for (const FBox2D& Other : Occupied)
	{
		if (Ideal[Fixed] + Shape.Max[Fixed] + Padding <= Other.Min[Fixed] ||
			Ideal[Fixed] + Shape.Min[Fixed] - Padding >= Other.Max[Fixed]) { continue; }
		Blocked.Emplace(Other.Min[Along] - Shape.Max[Along] - Padding, Other.Max[Along] - Shape.Min[Along] + Padding);
	}
	// The nearest legal point is either the requested position or an endpoint of a blocked interval.
	double Best = 0., BestCost = MAX_dbl;
	auto Consider = [&](double V)
	{
		if (V < Low || V > High) { return; }
		for (const FVector2D& Range : Blocked) { if (V > Range.X && V < Range.Y) { return; } }
		double Cost = FMath::Abs(V - Ideal[Along]);
		if (Position.X >= 0.)
		{
			// A small preference for the previous slot avoids swapping sides around a stationary warning.
			Cost += .22 * FMath::Min(FMath::Abs(V - Position[Along] * ViewSize[Along]), Height * 2.);
		}
		if (Cost < BestCost) { BestCost = Cost; Best = V; }
	};
	Consider(FMath::Clamp(Ideal[Along], Low, High));
	for (const FVector2D& Range : Blocked) { Consider(Range.X); Consider(Range.Y); }
	if (BestCost == MAX_dbl) { Position = FVector2D(-1.); return false; }
	FVector2D Placed = Ideal;
	Placed[Along] = Best;
	Position = Placed / ViewSize;
	return true;
}

void FHALOpponentIndicator::Draw(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
	const FSlateResourceHandle& Resource, float HeightFraction) const
{
	if (Opacity <= 0.f || Position.X < 0.) { return; }
	const FVector2D Size = Geometry.GetLocalSize();
	const double Height = FMath::Min(Size.X, Size.Y) * HeightFraction;
	const FVector2D Center = Position * Size;
	const FSeatTip Tip(Direction);
	TArray<FSlateVertex> Vertices;
	const FColor Tint = Color.CopyWithNewOpacity(Opacity).ToFColor(true);
	for (const FVector2D P : {Tip.A, Tip.B, Tip.Tip})
	{
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Geometry.GetAccumulatedRenderTransform(),
			FVector2f(Center + P * Height), FVector2f(.5f), Tint));
	}
	static const TArray<SlateIndex> Indices{0, 1, 2};
	FSlateDrawElement::MakeCustomVerts(Elements, Layer, Resource, Vertices, Indices, nullptr, 0, 0);
	static const FSlateRoundedBoxBrush Plate(FLinearColor::White, 3.f);
	const FVector2D Half = PlateHalf * Height;
	FSlateDrawElement::MakeBox(Elements, Layer+1, Geometry.ToPaintGeometry(Half * 2., FSlateLayoutTransform(Center - Half)),
		&Plate, ESlateDrawEffect::None, FLinearColor(.017f, .022f, .032f, Opacity * .88f));
	const FString Label = FString::Printf(TEXT("P%d"), Number);
	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(6, FMath::RoundToInt(Height * .54)));
	const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FVector2D TextSize = Measure->Measure(Label, Font);
	FSlateDrawElement::MakeText(Elements, Layer+2, Geometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(Center - TextSize * .5)),
		Label, Font, ESlateDrawEffect::None, FLinearColor(.96f, .96f, .94f, Opacity));
}
