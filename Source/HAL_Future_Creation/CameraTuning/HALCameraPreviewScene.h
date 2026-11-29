#pragma once

#if WITH_EDITOR
#include "HALCameraRehearsal.h"
#include "PreviewScene.h"
#include "Styling/SlateBrush.h"

class USkeletalMeshComponent;
class UStaticMeshComponent;
class USceneCaptureComponent2D;

/** Contains visual components only. Its world has neither a game instance nor a physics scene. */
class FHALCameraPreviewScene
{
public:
	explicit FHALCameraPreviewScene(const class UVehicleDefinition* OwnVehicle);
	void Draw(const FHALCameraRehearsal& Rehearsal);
	const FSlateBrush* Image() const { return &Brush; }
private:
	void AddPunch();
	struct FPunchPart
	{
		UStaticMeshComponent* Mesh;
		FVector Rest;
		bool bExtends;
	};
	FPreviewScene Scene;
	FSlateBrush Brush;
	USkeletalMeshComponent* Cars[4]{};
	FTransform VehicleOffsets[4];
	UStaticMeshComponent* Ball = nullptr;
	TArray<FPunchPart> PunchParts;
	USceneCaptureComponent2D* Capture = nullptr;
};
#endif
