#include "HALPlayerStatusRowWidget.h"
#include "HALGameFlowWidgets.h"
#include "Engine/Font.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
	using FHALCoverPolygon = TArray<FVector2f, TInlineAllocator<8>>;

	/** The sweep front is the line X + (Height - Y) * Lean = constant, so the lower-left corner is reached first. */
	struct FSweep
	{
		float Height, Lean;
		float At(FVector2f P) const { return P.X + (Height - P.Y) * Lean; }
	};

	/** Keeps the part of a convex polygon where Sign * (Sweep(P) - Limit) <= 0. */
	FHALCoverPolygon Clip(const FHALCoverPolygon& In, const FSweep& Sweep, float Limit, float Sign)
	{
		FHALCoverPolygon Out;
		for (int32 I = 0; I < In.Num(); ++I)
		{
			const FVector2f A = In[I], B = In[(I + 1) % In.Num()];
			const float DA = Sign * (Sweep.At(A) - Limit), DB = Sign * (Sweep.At(B) - Limit);
			if (DA <= 0.f) { Out.Add(A); }
			if ((DA < 0.f && DB > 0.f) || (DA > 0.f && DB < 0.f)) { Out.Add(A + (B - A) * (DA / (DA - DB))); }
		}
		return Out;
	}

	void Fill(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FHALCoverPolygon& Poly,
		FLinearColor Color, bool bFeatherEdges)
	{
		if (Poly.Num() < 3 || Color.A <= 0.f) { return; }

		// Build the fringe in render coordinates so its width stays one pixel at any HUD scale.
		FHALCoverPolygon Points;
		for (const FVector2f& P : Poly)
		{
			const FVector2f Position = TransformPoint(G.GetAccumulatedRenderTransform(), P);
			if (Points.IsEmpty() || !Position.Equals(Points.Last(), UE_KINDA_SMALL_NUMBER)) { Points.Add(Position); }
		}
		if (Points.Num() > 1 && Points[0].Equals(Points.Last(), UE_KINDA_SMALL_NUMBER)) { Points.Pop(EAllowShrinking::No); }
		const int32 Count = Points.Num();
		if (Count < 3) { return; }

		float TwiceArea = 0.f;
		for (int32 I = 1; I + 1 < Count; ++I)
		{
			TwiceArea += FVector2f::CrossProduct(Points[I] - Points[0], Points[I + 1] - Points[0]);
		}
		if (FMath::IsNearlyZero(TwiceArea)) { return; }

		const FColor Solid = Color.ToFColor(true);
		TArray<FSlateVertex> Vertices;
		TArray<SlateIndex> Indices;
		Vertices.Reserve(Count * (bFeatherEdges ? 3 : 1));
		Indices.Reserve((Count - 2) * 3 + (bFeatherEdges ? Count * 9 : 0));
		const auto AddVertex = [&Vertices](FVector2f Position, const FColor& Tint)
		{
			Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), Position, FVector2f(.5f), Tint));
		};
		for (const FVector2f& Point : Points) { AddVertex(Point, Solid); }
		for (int32 I = 1; I + 1 < Count; ++I) { Indices.Append({0, SlateIndex(I), SlateIndex(I + 1)}); }

		if (bFeatherEdges)
		{
			const FColor Transparent(Solid.R, Solid.G, Solid.B, 0);
			const float Winding = TwiceArea > 0.f ? 1.f : -1.f;
			for (int32 I = 0; I < Count; ++I)
			{
				const int32 Next = (I + 1) % Count;
				const FVector2f Edge = (Points[Next] - Points[I]).GetSafeNormal();
				const FVector2f Outward = Winding * FVector2f(Edge.Y, -Edge.X);
				const SlateIndex OuterStart = SlateIndex(Vertices.Num());
				const SlateIndex OuterEnd = SlateIndex(OuterStart + 1);
				AddVertex(Points[I] + Outward, Transparent);
				AddVertex(Points[Next] + Outward, Transparent);
				Indices.Append({SlateIndex(I), OuterStart, OuterEnd, SlateIndex(I), OuterEnd, SlateIndex(Next)});
			}
			// Bevel the fringe at corners to avoid long spikes on very thin sweep polygons.
			for (int32 I = 0; I < Count; ++I)
			{
				const int32 Previous = (I + Count - 1) % Count;
				Indices.Append({SlateIndex(I), SlateIndex(Count + 2 * Previous + 1), SlateIndex(Count + 2 * I)});
			}
		}

		const auto Resource = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush"));
		FSlateDrawElement::MakeCustomVerts(Out, Layer, Resource, Vertices, Indices, nullptr, 0, 0);
	}

	float EaseOutCubic(float T) { return 1.f - FMath::Cube(1.f - FMath::Clamp(T, 0.f, 1.f)); }
	FLinearColor Faded(FLinearColor Color, float Alpha) { Color.A *= Alpha; return Color; }
}

double UHALPlayerStatusRowWidget::Now() { return FPlatformTime::Seconds(); }

float UHALPlayerStatusRowWidget::GetCoverDuration() const
{
	return FMath::Max(WipeSeconds, WipeSeconds * TextDelayFraction + TextPopSeconds);
}

void UHALPlayerStatusRowWidget::SetStatusPlayer(int32 PlayerNumber)
{
	const auto* Screen = GetTypedOuter<UHALGameFlowScreenWidget>();
	if (!Screen) { ResetCover(); return; }
	const FHALRoomView View = Screen->GetScreenView();
	const auto* Player = View.Match.Players.FindByPredicate([PlayerNumber](const auto& P){ return P.Number == PlayerNumber; });
	ApplyRoundLife(View.Match.RoundId, PlayerNumber, Player ? Player->Life : EHALRoundLife::None, Now());
}

void UHALPlayerStatusRowWidget::ApplyRoundLife(int64 Round, int32 PlayerNumber, EHALRoundLife Life, double InNow)
{
	if (Round != TrackedRound || PlayerNumber != TrackedNumber)
	{
		TrackedRound = Round; TrackedNumber = PlayerNumber; bSeenAlive = false;
		ResetCover();
	}
	if (PlayerNumber <= 0 || Life != EHALRoundLife::Eliminated)
	{
		bSeenAlive |= PlayerNumber > 0 && Life == EHALRoundLife::Alive;
		ResetCover();
		return;
	}
	if (bCovered) { return; }
	bCovered = true;
	// A HUD rebuilt or joined after the knockout shows the settled cover instead of replaying old news.
	CoverStartedAt = bSeenAlive ? InNow : InNow - 1000.;
	if (bSeenAlive) { StartRepaint(); }
	else if (const TSharedPtr<SWidget> Slate = GetCachedWidget()) { Slate->Invalidate(EInvalidateWidgetReason::Paint); }
}

void UHALPlayerStatusRowWidget::ResetCover()
{
	if (!bCovered) { return; }
	bCovered = false;
	StopRepaint();
	if (const TSharedPtr<SWidget> Slate = GetCachedWidget()) { Slate->Invalidate(EInvalidateWidgetReason::Paint); }
}

void UHALPlayerStatusRowWidget::StartRepaint()
{
	StopRepaint();
	const TSharedPtr<SWidget> Slate = GetCachedWidget();
	if (!Slate) { return; }
	RepaintTimer = Slate->RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateWeakLambda(this, [this](double, float)
	{
		if (const TSharedPtr<SWidget> Cached = GetCachedWidget()) { Cached->Invalidate(EInvalidateWidgetReason::Paint); }
		if (IsCoverAnimating(Now())) { return EActiveTimerReturnType::Continue; }
		RepaintTimer.Reset();
		return EActiveTimerReturnType::Stop;
	}));
}

void UHALPlayerStatusRowWidget::StopRepaint()
{
	if (RepaintTimer.IsValid())
	{
		if (const TSharedPtr<SWidget> Slate = GetCachedWidget()) { Slate->UnRegisterActiveTimer(RepaintTimer.ToSharedRef()); }
		RepaintTimer.Reset();
	}
}

void UHALPlayerStatusRowWidget::NativePreConstruct()
{
	Super::NativePreConstruct();
	if (const TSharedPtr<SWidget> Slate = GetCachedWidget()) { Slate->Invalidate(EInvalidateWidgetReason::Paint); }
}

void UHALPlayerStatusRowWidget::NativeDestruct()
{
	StopRepaint();
	Super::NativeDestruct();
}

void UHALPlayerStatusRowWidget::ReleaseSlateResources(bool bReleaseChildren)
{
	StopRepaint();
	Super::ReleaseSlateResources(bReleaseChildren);
}

int32 UHALPlayerStatusRowWidget::NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Cull,
	FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
{
	Layer = Super::NativePaint(Args, Geometry, Cull, Out, Layer, Style, bEnabled);
	const bool bPreview = IsDesignTime() && bPreviewEliminated;
	if (!bCovered && !bPreview) { return Layer; }
	const FVector2f Size(Geometry.GetLocalSize());
	if (Size.X <= 1.f || Size.Y <= 1.f) { return Layer; }
	const float Age = bPreview ? 1000.f : GetCoverAge(Now());
	const float Opacity = Style.GetColorAndOpacityTint().A;
	const float W = Size.X, H = Size.Y;
	const FSweep Sweep{H, FrontLean};
	const float Wipe = FMath::Clamp(Age / FMath::Max(WipeSeconds, .01f), 0.f, 1.f);
	// The front starts at the lower-left corner and leaves past the upper-right one, stripe included.
	const float Front = EaseOutCubic(Wipe) * (Sweep.At({W, 0.f}) + EdgeWidth);

	const FHALCoverPolygon Row = {{0.f, 0.f}, {W, 0.f}, {W, H}, {0.f, H}};
	Fill(Geometry, Out, ++Layer, Clip(Row, Sweep, Front, 1.f), FLinearColor(0.f, 0.f, 0.f, DimOpacity * Opacity), false);
	// Slightly uneven corners echo the opening countdown plate.
	const FHALCoverPolygon Block = {{W * .025f, H * .1f}, {W, 0.f}, {W * .975f, H * .9f}, {0.f, H}};
	const FHALCoverPolygon Covered = Clip(Block, Sweep, Front, 1.f);
	Fill(Geometry, Out, ++Layer, Covered, Faded(BlockColor, Opacity), true);
	if (Wipe < 1.f && EdgeWidth > 0.f)
	{ Fill(Geometry, Out, ++Layer, Clip(Covered, Sweep, Front - EdgeWidth, -1.f), Faded(EdgeColor, Opacity), true); }

	const float Pop = (Age - WipeSeconds * TextDelayFraction) / FMath::Max(TextPopSeconds, .01f);
	if (Pop <= 0.f || EliminatedText.IsEmpty()) { return Layer; }
	const float Settle = EaseOutCubic(Pop);
	constexpr float ProbeSize = 20.f;
	FSlateFontInfo Font = BannerFont ? FSlateFontInfo(BannerFont, ProbeSize) : FCoreStyle::GetDefaultFontStyle("Bold", ProbeSize);
	const FString Label = EliminatedText.ToString();
	const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FVector2f Probe(Measure->Measure(Label, Font));
	if (Probe.X <= 0.f || Probe.Y <= 0.f) { return Layer; }
	Font.Size = FMath::Max(1.f, ProbeSize * FMath::Min(H * TextHeightFraction / Probe.Y, W * .8f / Probe.X));
	const FVector2f Text(Measure->Measure(Label, Font));
	const float Scale = FMath::Lerp(TextPopScale, 1.f, Settle);
	const FVector2f Center(W * .5f, H * .5f);
	FSlateDrawElement::MakeText(Out, ++Layer, Geometry.ToPaintGeometry(Text, FSlateLayoutTransform(Scale, Center - Text * Scale * .5f)),
		Label, Font, ESlateDrawEffect::None, Faded(TextColor, Opacity * FMath::Clamp(Pop, 0.f, 1.f)));
	return Layer;
}
