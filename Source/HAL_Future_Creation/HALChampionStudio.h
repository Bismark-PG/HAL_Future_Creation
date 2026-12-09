#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HALChampionStudio.generated.h"

class USceneCaptureComponent2D;
class UMeshComponent;
class UVehicleDefinition;

/** One local camera and one render target for all cars sharing first place. */
UCLASS(Transient, NotBlueprintable)
class AHALChampionStudio : public AActor
{
	GENERATED_BODY()
public:
	AHALChampionStudio();
	bool Frame(const TArray<const UVehicleDefinition*>& Winners);
	bool AreCarsReady() const;
	void CaptureAt(double Seconds, float DegreesPerSecond);
	class UTextureRenderTarget2D* GetTarget() const;
private:
	UPROPERTY() TObjectPtr<USceneCaptureComponent2D> Camera;
	UPROPERTY() TArray<TObjectPtr<UMeshComponent>> Cars;
	TArray<FTransform> RestPoses;
	TArray<FVector> Centers;
	TArray<FVector> Stations;
};
