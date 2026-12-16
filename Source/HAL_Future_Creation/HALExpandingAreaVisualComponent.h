#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "HALExpandingAreaVisualComponent.generated.h"

class UMaterialBillboardComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMeshComponent;

/** Local presentation only. The area actor supplies the live radius, including replicated start and expiry. */
UCLASS(Config=Game)
class HAL_FUTURE_CREATION_API UHALExpandingAreaVisualComponent : public USceneComponent
{
	GENERATED_BODY()
public:
	UHALExpandingAreaVisualComponent();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	void Refresh();
	void CreateVisuals(float HalfHeight, bool bBoost);

	/** Same animated ground material as the healing field. */
	UPROPERTY(Config) TSoftObjectPtr<UMaterialInterface> RingMaterial;
	/** Translucent, camera-facing icon material with texture alpha. */
	UPROPERTY(Config) TSoftObjectPtr<UMaterialInterface> SymbolMaterial;

	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Ring;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialBillboardComponent>> Symbols;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> SymbolMaterials;
	FTimerHandle RefreshTimer;
	FLinearColor Accent;
	bool bInitialized = false;
};
