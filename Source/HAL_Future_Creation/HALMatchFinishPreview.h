#pragma once

#include "Components/ActorComponent.h"
#include "HALMatchFinishPreview.generated.h"

class AHALVehicleRecall;
class ATestVehiclePawn;
class UHALGameFlowScreenWidget;
class UHALMatchFinishWidget;
class UHALVehicleCatalog;
class UUserWidget;

/** Short-lived, local rehearsal attached to the driver by the development console. */
UCLASS(Transient, Config=Game)
class UHALMatchFinishPreview : public UActorComponent
{
	GENERATED_BODY()
public:
	UHALMatchFinishPreview();
	static void Run(const TArray<FString>& Args, UWorld* World);
private:
	bool BeginPreview(APlayerController& PC, ATestVehiclePawn& Car);
	virtual void TickComponent(float Delta, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	void Close();

	UPROPERTY(Config) TSoftClassPtr<UHALGameFlowScreenWidget> MatchFlowClass;
	UPROPERTY(Config) TSoftObjectPtr<UHALVehicleCatalog> VehicleCatalog;
	UPROPERTY(Transient) TObjectPtr<UHALMatchFinishWidget> Screen;
	TWeakObjectPtr<ATestVehiclePawn> HiddenCar;
	TWeakObjectPtr<AActor> PreviousViewTarget;
	TWeakObjectPtr<AHALVehicleRecall> Recall;
	TMap<TWeakObjectPtr<UUserWidget>,float> HUDOpacities;
	bool bHUDFaded = false;
	FTimerHandle CloseTimer;
};
