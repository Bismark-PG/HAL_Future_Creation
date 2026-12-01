#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HALStageSparkFountain.generated.h"

class UDynamicMeshComponent;
class UMaterialInterface;

/** Placed on the inner grandstand lip. Local +X points into the playing area. */
UCLASS()
class HAL_FUTURE_CREATION_API AHALStageSparkFountain : public AActor
{
	GENERATED_BODY()
public:
	AHALStageSparkFountain();
	virtual void Tick(float DeltaSeconds) override;
	static void Celebrate(UWorld* World, double ServerStart, bool bFever);

	UPROPERTY(EditAnywhere,Category="Show",meta=(ClampMin="0",ClampMax="1")) int32 Pair = 0;
	UPROPERTY(EditAnywhere,Category="Show") int32 PatternSeed = 1;
	UPROPERTY(EditAnywhere,Category="Show",meta=(ClampMin="10",ClampMax="85",Units="deg")) float Elevation = 56.f;
	UPROPERTY(EditAnywhere,Category="Show",meta=(ClampMin="100",ClampMax="6500",Units="cm/s")) float SparkSpeed = 2400.f;
	UPROPERTY(EditAnywhere,Category="Show",meta=(ClampMin="0.2",ClampMax="3",Units="s")) float JetSeconds = .85f;
	UPROPERTY(EditAnywhere,Category="Show") TObjectPtr<UMaterialInterface> SparkMaterial;
private:
	void DrawJet(float Age);
	UPROPERTY(VisibleAnywhere,Category="Show") TObjectPtr<UDynamicMeshComponent> Jet;
	double Start = -1.;
	bool bFeverShow = false;
	bool bLaunched = false;
	bool bCrackled = false;
};
