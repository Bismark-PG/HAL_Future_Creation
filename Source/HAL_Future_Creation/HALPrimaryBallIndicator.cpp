#include "HALPrimaryBallIndicator.h"
#include "ConvexVolume.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"

TOptional<FHALPrimaryBallIndicator> FHALPrimaryBallIndicator::Project(const FMatrix& ViewProjection, FIntPoint ViewSize,
	const FVector& BallCenter, float BallRadius, float SizeFraction, bool bShowScoreStrip)
{
	if (ViewSize.X <= 0 || ViewSize.Y <= 0 || BallCenter.ContainsNaN()) { return {}; }
	const FVector4 Clip = ViewProjection.TransformFVector4(FVector4(BallCenter, 1.));
	if (Clip.W > 0. && FMath::Abs(Clip.X) <= Clip.W && FMath::Abs(Clip.Y) <= Clip.W && Clip.Z >= 0. && Clip.Z <= Clip.W) { return {}; }
	// A visible sliver of the shell is enough to recognize the ball, including while the carried mesh is smoothing.
	FConvexVolume Frustum;
	GetViewFrustumBounds(Frustum, ViewProjection, true);
	if (Frustum.IntersectSphere(BallCenter, BallRadius)) { return {}; }

	const FVector2D Size(ViewSize);
	const double ShortEdge = FMath::Min(Size.X, Size.Y);
	SizeFraction = FMath::Clamp(SizeFraction, .025f, .10f);
	// Clip X/Y already give the bearing. Dividing by a negative W would reverse it behind the camera.
	FVector2D Direction(Clip.X * Size.X, -Clip.Y * Size.Y);
	if (!Direction.Normalize()) { Direction = FVector2D(0., 1.); }
	const double Margin = ShortEdge * (.015 + .73 * SizeFraction);
	const FVector2D HalfFrame = .5 * Size - FVector2D(Margin);
	double Reach = 1. / FMath::Max(FMath::Abs(Direction.X) / HalfFrame.X, FMath::Abs(Direction.Y) / HalfFrame.Y);
	// Leave the timer/player strip and the bottom-centre energy meter readable. Taper the inset towards the corners.
	const double EdgeX = FMath::Abs(Reach * Direction.X / Size.X);
	const double HudWeight = 1. - FMath::SmoothStep(.12, .37, EdgeX);
	if (!FMath::IsNearlyZero(Direction.Y))
	{
		const double StripHeight = Direction.Y < 0. ? (bShowScoreStrip ? .105 : 0.) : .115;
		const double HudInset = ShortEdge * (StripHeight * HudWeight + .42 * SizeFraction);
		Reach = FMath::Min(Reach, (.5 * Size.Y - HudInset) / FMath::Abs(Direction.Y));
	}
	return FHALPrimaryBallIndicator{FVector2D(.5) + Direction * Reach / Size, Direction, SizeFraction};
}

void FHALPrimaryBallIndicator::Draw(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
	const FSlateResourceHandle& Resource) const
{
	const FVector2f Size(Geometry.GetLocalSize());
	const FVector2f Origin = FVector2f(Position) * Size;
	const float Scale = FMath::Min(Size.X, Size.Y) * SizeFraction;
	const FVector2f Forward(Direction), Across(-Forward.Y, Forward.X);
	const FVector2f Ball(-.17f, 0.f);
	const FColor Ink(20,32,57), Brass(230,175,78), Pearl(255,242,218), Cobalt(41,69,153);
	const FColor Dial(29,134,143), Star(216,255,246);
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	Vertices.Reserve(160);
	Indices.Reserve(390);
	auto Vertex = [&](FVector2f P, FColor Tint) -> SlateIndex
	{
		return SlateIndex(Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Geometry.GetAccumulatedRenderTransform(),
			Origin + Scale * (Forward * P.X + Across * P.Y), FVector2f(.5f), Tint)));
	};
	auto Triangle = [&](FVector2f A, FVector2f B, FVector2f C, FColor Tint)
	{
		Indices.Append({Vertex(A,Tint),Vertex(B,Tint),Vertex(C,Tint)});
	};
	auto Disc = [&](float Radius, FColor Tint)
	{
		constexpr int32 Sides = 28;
		static const auto Circle = []
		{
			TStaticArray<FVector2f,Sides> Points;
			for (int32 I=0; I<Sides; ++I)
			{
				const float Angle = I * UE_TWO_PI / Sides;
				Points[I] = FVector2f(FMath::Cos(Angle),FMath::Sin(Angle));
			}
			return Points;
		}();
		const SlateIndex Center = Vertex(Ball,Tint);
		const SlateIndex First = Center + 1;
		for (int32 I = 0; I < Sides; ++I)
		{
			Vertex(Ball + Radius * Circle[I],Tint);
			Indices.Append({Center,SlateIndex(First + I),SlateIndex(First + (I+1) % Sides)});
		}
	};
	// The projecting nib gives direction even when the medallion is only a few pixels wide.
	Triangle({.73f,0.f},{.02f,.33f},{.02f,-.33f},Ink);
	Triangle({.64f,0.f},{.08f,.255f},{.08f,-.255f},Brass);
	Triangle({.53f,0.f},{.13f,.16f},{.13f,-.16f},Pearl);
	Disc(.37f,Ink);
	Disc(.331f,Brass);
	Disc(.298f,Pearl);
	// A tilted cobalt orbit with brass edges crosses the ivory shell.
	const FVector2f Orbit(.92f,-.392f), Normal(-Orbit.Y,Orbit.X);
	auto Band = [&](float HalfWidth, FColor Tint)
	{
		const FVector2f Along = Orbit * FMath::Sqrt(.298f*.298f - HalfWidth*HalfWidth);
		const FVector2f Width = Normal * HalfWidth;
		const SlateIndex A=Vertex(Ball-Along-Width,Tint), B=Vertex(Ball+Along-Width,Tint);
		const SlateIndex C=Vertex(Ball+Along+Width,Tint), D=Vertex(Ball-Along+Width,Tint);
		Indices.Append({A,B,C,A,C,D});
	};
	Band(.093f,Brass);
	Band(.072f,Cobalt);
	Disc(.133f,Dial);
	for (float X : {-1.f,1.f})
	{
		for (float Y : {-1.f,1.f})
		{
			const FVector2f Inner = Ball + FVector2f(.033f*X,.033f*Y);
			Triangle(Ball,Ball+FVector2f(.112f*X,0),Inner,Star);
			Triangle(Ball,Inner,Ball+FVector2f(0,.112f*Y),Star);
		}
	}
	FSlateDrawElement::MakeCustomVerts(Elements,Layer,Resource,Vertices,Indices,nullptr,0,0);
}
