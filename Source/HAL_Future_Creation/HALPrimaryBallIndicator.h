#pragma once

#include "CoreMinimal.h"

struct FGeometry;
class FSlateResourceHandle;
class FSlateWindowElementList;

/** Position in the owning player's view (0..1), direction in screen pixels, size relative to the short edge. */
struct FHALPrimaryBallIndicator
{
	FVector2D Position;
	FVector2D Direction;
	float SizeFraction;

	static TOptional<FHALPrimaryBallIndicator> Project(const FMatrix& ViewProjection, FIntPoint ViewSize,
		const FVector& BallCenter, float BallRadius, float SizeFraction, bool bShowScoreStrip);
	void Draw(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
		const FSlateResourceHandle& Resource) const;
};
