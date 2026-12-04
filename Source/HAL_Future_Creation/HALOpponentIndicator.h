#pragma once

#include "CoreMinimal.h"

struct FConvexVolume;
struct FGeometry;
class FSlateResourceHandle;
class FSlateWindowElementList;

/** An upright seat plate on one local camera's frame. Position is normalized, direction is in screen pixels. */
struct FHALOpponentIndicator
{
	FGuid PlayerKey;
	int32 Number = 0;
	FLinearColor Color = FLinearColor::White;
	FVector2D Direction = FVector2D::ZeroVector;
	FVector2D Position = FVector2D(-1.);
	float Opacity = 0.f;

	static TOptional<FVector2D> OffscreenBearing(const FConvexVolume& Frustum, const FMatrix& ViewProjection,
		FIntPoint ViewSize, const FBox& VehicleBounds);
	void Update(const TOptional<FVector2D>& Bearing, float DeltaSeconds, float FadeIn, float FadeOut);
	/** Pixel bounds of the upright plate plus its oriented tip, relative to the plate centre. */
	FBox2D Footprint(double Height) const;
	/** Slide along the edge around priority HUD and previously placed seats. Returns false if the edge is full. */
	bool Place(FVector2D ViewSize, double Height, TConstArrayView<FBox2D> Occupied);
	void Draw(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
		const FSlateResourceHandle& Resource, float HeightFraction) const;
};
