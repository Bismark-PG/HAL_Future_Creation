#include "HALSpecialBallIndicator.h"
#include "BasicBallActor.h"
#include "HALSpecialBallPad.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "SceneView.h"

namespace
{
	// Unit-width artwork. The dark keyline keeps the open shapes legible on both steel and bright FX.
	const FColor Ink(23, 32, 49), Ivory(255, 237, 204), Amber(255, 173, 51);

	struct FBadgeMesh
	{
		const FGeometry& Geometry;
		FVector2f Origin;
		float Scale;
		float Brightness = 1.f;
		TArray<FSlateVertex> Vertices;
		TArray<SlateIndex> Indices;

		SlateIndex Vertex(FVector2f P, FColor Color)
		{
			if (Brightness < 1.f)
			{
				Color.R = FMath::RoundToInt(Color.R * Brightness);
				Color.G = FMath::RoundToInt(Color.G * Brightness);
				Color.B = FMath::RoundToInt(Color.B * Brightness);
			}
			return SlateIndex(Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(
				Geometry.GetAccumulatedRenderTransform(), Origin + Scale * P, FVector2f(.5f), Color)));
		}

		void Polygon(std::initializer_list<FVector2f> Points, FColor Color)
		{
			const SlateIndex First = SlateIndex(Vertices.Num());
			for (FVector2f P : Points)
			{
				const SlateIndex Last = Vertex(P, Color);
				if (Last >= First + 2) { Indices.Append({First, SlateIndex(Last-1), Last}); }
			}
		}

		void Disc(FVector2f Center, float Radius, FColor Color)
		{
			constexpr int32 Sides = 16;
			static const auto Circle = []
			{
				TStaticArray<FVector2f,Sides> Unit;
				for (int32 I=0; I<Sides; ++I)
				{
					const float Angle=UE_TWO_PI*I/Sides;
					Unit[I]=FVector2f(FMath::Cos(Angle),FMath::Sin(Angle));
				}
				return Unit;
			}();
			const SlateIndex Hub = Vertex(Center, Color);
			for (int32 I = 0; I < Sides; ++I)
			{
				const SlateIndex V = Vertex(Center + Radius * Circle[I], Color);
				Indices.Append({Hub, V, SlateIndex(Hub + 1 + (I+1) % Sides)});
			}
		}

		void Stroke(std::initializer_list<FVector2f> Points, float Width, FColor Color)
		{
			FVector2f Prev = *Points.begin();
			for (FVector2f P : Points)
			{
				if (P != Prev)
				{
					const FVector2f Dir = (P-Prev).GetSafeNormal();
					const FVector2f Side = FVector2f(-Dir.Y,Dir.X) * (.5f * Width);
					Polygon({Prev + Side, P + Side, P - Side, Prev - Side}, Color);
				}
				Disc(P, .5f * Width, Color);
				Prev = P;
			}
		}
	};

	void Brackets(FBadgeMesh& Mesh, FColor Color)
	{
		for (const float Sign : {-1.f, 1.f})
		{
			Mesh.Polygon({{Sign*.50f,-.365f},{Sign*.50f,.365f},{Sign*.39f,.335f},{Sign*.39f,-.335f}},Color);
			for (const float Y : {-1.f, 1.f})
			{
				Mesh.Polygon({{Sign*.50f,Y*.365f},{Sign*.425f,Y*.44f},{Sign*.25f,Y*.44f},
					{Sign*.25f,Y*.402f},{Sign*.305f,Y*.335f},{Sign*.39f,Y*.335f}},Color);
			}
		}
	}

	void Symbol(FBadgeMesh& Mesh, EHALPadBall Kind, bool bOutline)
	{
		if (Kind == EHALPadBall::TimedBomb)
		{
			const FColor Tint = bOutline ? Ink : Amber;
			Mesh.Stroke({{-.052f,-.372f},{-.424f,.257f},{-.437f,.308f},{-.414f,.354f},{-.36f,.372f},
				{.36f,.372f},{.414f,.354f},{.437f,.308f},{.424f,.257f},{.052f,-.372f},{0,-.407f},{-.052f,-.372f}},
				bOutline ? .133f : .085f, Tint);
			Mesh.Stroke({{0,-.15f},{0,.054f},{.173f,.15f}}, bOutline ? .108f : .073f, Tint);
			return;
		}
		Brackets(Mesh, bOutline ? Ink : Ivory);
		switch (Kind)
		{
		case EHALPadBall::BlackHole:
		{
			const FColor Tint = bOutline ? Ink : FColor(207,169,255);
			Mesh.Disc(FVector2f::ZeroVector, .138f, Tint);
			for (int32 Blade = 0; Blade < 4; ++Blade)
			{
				// A tapered, curved ribbon winds into the hub, leaving open steel between the four blades.
				FVector2f Left = FVector2f::ZeroVector, Right = FVector2f::ZeroVector;
				for (int32 Step = 0; Step <= 8; ++Step)
				{
					const float T = float(Step) / 8.f;
					const float Angle = Blade * UE_HALF_PI + T * 1.43f;
					const FVector2f Along(FMath::Cos(Angle), FMath::Sin(Angle)), Across(-Along.Y, Along.X);
					const FVector2f Mid = (.092f + .218f*T)*Along;
					const FVector2f Half = (.072f*(1.f-T) + .044f*FMath::Sin(UE_PI*T))*Across;
					if (Step) { Mesh.Polygon({Left, Right, Mid-Half, Mid+Half}, Tint); }
					Left = Mid+Half; Right = Mid-Half;
				}
			}
			break;
		}
		case EHALPadBall::Explosive:
		{
			const FColor Tint = bOutline ? Ink : FColor(255,164,76);
			for (int32 I = 0; I < 8; ++I)
			{
				const auto Point = [](float Angle, float R) { return R*FVector2f(FMath::Cos(Angle),FMath::Sin(Angle)); };
				const float A = I*UE_PI/4.f;
				Mesh.Polygon({FVector2f::ZeroVector, Point(A-.19f,.14f),Point(A,.30f),Point(A+.19f,.14f)},Tint);
			}
			Mesh.Disc(FVector2f::ZeroVector,.144f,Tint);
			break;
		}
		case EHALPadBall::Meteor:
		{
			const FColor Tint = bOutline ? Ink : FColor(255,138,112);
			Mesh.Polygon({{-.21f,.06f},{.07f,-.24f},{-.012f,.064f},{-.12f,.22f}},Tint);
			Mesh.Polygon({{-.15f,.075f},{.245f,-.27f},{.073f,.11f},{-.12f,.22f}},Tint);
			Mesh.Disc({-.085f,.108f},.143f,Tint);
			break;
		}
		case EHALPadBall::Homing:
		{
			const FColor Tint = bOutline ? Ink : FColor(99,226,231);
			Mesh.Polygon({{-.164f,.05f},{.043f,-.158f},{.237f,-.235f},{.17f,-.039f},{-.043f,.171f}},Tint);
			Mesh.Polygon({{-.09f,-.027f},{-.26f,.018f},{-.26f,.114f},{-.125f,.108f}},Tint);
			Mesh.Polygon({{.033f,.087f},{-.001f,.254f},{-.11f,.259f},{-.104f,.12f}},Tint);
			break;
		}
		default: break;
		}
	}
}

float FHALSpecialBallIndicator::SupplyBrightness(double SecondsSinceDrop, float PulseHz, float MinBrightness)
{
	const double Phase = FMath::Max(0., SecondsSinceDrop) * FMath::Clamp(PulseHz, 0.f, 2.f) * UE_TWO_PI;
	// Keep the symbol bright for most of each beat, with a brief smooth dip on the dark steel floor.
	const float Dip = .5f - .5f * float(FMath::Cos(Phase));
	const float Wave = 1.f - FMath::Square(FMath::Square(Dip));
	return FMath::Lerp(FMath::Clamp(MinBrightness, .15f, 1.f), 1.f, Wave);
}

float FHALSpecialBallIndicator::WorldScale(EHALPadBall Kind, EBasicBallState State)
{
	if (Kind == EHALPadBall::None) { return 0.f; }
	if (State == EBasicBallState::Free) { return 1.f; }
	return Kind == EHALPadBall::TimedBomb && State == EBasicBallState::Controlled ? .85f : 0.f;
}

TOptional<FHALSpecialBallIndicator> FHALSpecialBallIndicator::AboveBall(EHALPadBall Kind, const FMatrix& ViewProjection,
	FIntPoint ViewSize, FVector ViewUp, FVector Center, float Radius, float WidthFraction, bool bShowScoreStrip)
{
	const FIntRect Rect(FIntPoint::ZeroValue, ViewSize);
	FVector2D Body, Rim;
	if (!FSceneView::ProjectWorldToScreen(Center, Rect, ViewProjection, Body)
		|| Body.X < 0. || Body.X >= ViewSize.X || Body.Y < 0. || Body.Y >= ViewSize.Y
		|| !FSceneView::ProjectWorldToScreen(Center + ViewUp * Radius, Rect, ViewProjection, Rim)) { return {}; }
	const double Short = FMath::Min(ViewSize.X, ViewSize.Y);
	const double HalfBadge = Short * WidthFraction * .54;
	const double Gap = FMath::Abs(Rim.Y - Body.Y) + HalfBadge * 1.22;
	const double FromCenter = FMath::Abs(Body.X/ViewSize.X - .5);
	const double Top = HalfBadge + Short * (bShowScoreStrip && FromCenter < .25 ? .105 : .012);
	const double Bottom = ViewSize.Y - HalfBadge - Short * (FromCenter < .17 ? .115 : .012);
	double Y = Body.Y - Gap;
	if (Y < Top) { Y = Body.Y + Gap; }
	Y = FMath::Clamp(Y, Top, Bottom);
	const FVector2D Point(FMath::Clamp(Body.X, HalfBadge, ViewSize.X-HalfBadge), Y);
	return FHALSpecialBallIndicator{Kind, Point / FVector2D(ViewSize), WidthFraction};
}

void FHALSpecialBallIndicator::Draw(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
	const FSlateResourceHandle& Resource) const
{
	const FVector2f ViewSize(Geometry.GetLocalSize());
	const FVector2f Center = FVector2f(Position) * ViewSize;
	const float Width = FMath::Min(ViewSize.X,ViewSize.Y) * SizeFraction;
	FBadgeMesh Mesh{Geometry, Center, Width};
	Mesh.Vertices.Reserve(600);
	Mesh.Indices.Reserve(1400);
	for (const bool bOutline : {true, false})
	{
		Mesh.Brightness = bOutline ? 1.f : Brightness;
		Mesh.Scale = Width * (bOutline ? 1.075f : 1.f);
		Mesh.Origin = Center + (bOutline ? FVector2f(0.f, Width*.025f) : FVector2f::ZeroVector);
		Symbol(Mesh, Kind, bOutline);
		if (!Nib.IsZero())
		{
			const FVector2f Forward(Nib), Side(-Forward.Y,Forward.X);
			Mesh.Polygon({Forward*.80f, Forward*.59f + Side*.12f, Forward*.59f - Side*.12f},
				bOutline ? Ink : (Kind == EHALPadBall::TimedBomb ? Amber : Ivory));
		}
	}
	FSlateDrawElement::MakeCustomVerts(Elements, Layer, Resource, Mesh.Vertices, Mesh.Indices, nullptr, 0, 0);
}
