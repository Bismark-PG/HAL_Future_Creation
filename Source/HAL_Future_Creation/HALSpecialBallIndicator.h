#pragma once

#include "CoreMinimal.h"

enum class EHALPadBall : uint8;
enum class EBasicBallState : uint8;
struct FGeometry;
class FSlateResourceHandle;
class FSlateWindowElementList;

/** The same upright pictogram is used over a free ball and for a brief offscreen delivery. */
struct FHALSpecialBallIndicator
{
	EHALPadBall Kind;
	FVector2D Position;
	float SizeFraction;
	FVector2D Nib = FVector2D::ZeroVector;
	float Brightness = 1.f;

	static float SupplyBrightness(double SecondsSinceDrop, float PulseHz, float MinBrightness);
	/** The pickup brackets leave with possession; a mounted timed bomb keeps its smaller hazard sign. */
	static float WorldScale(EHALPadBall Kind, EBasicBallState State);
	static TOptional<FHALSpecialBallIndicator> AboveBall(EHALPadBall Kind, const FMatrix& ViewProjection,
		FIntPoint ViewSize, FVector ViewUp, FVector Center, float Radius, float WidthFraction, bool bShowScoreStrip);
	void Draw(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
		const FSlateResourceHandle& Resource) const;
};
