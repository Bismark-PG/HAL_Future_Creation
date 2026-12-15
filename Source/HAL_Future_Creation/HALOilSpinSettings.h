#pragma once

#include "Engine/DeveloperSettings.h"
#include "HALOilSpinSettings.generated.h"

class UVehicleDefinition;

USTRUCT()
struct FHALTrailSpin
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Oil Spin", meta=(ClampMin="1", ClampMax="3"))
	int32 Turns = 1;
	UPROPERTY(EditAnywhere, Category="Oil Spin", meta=(ClampMin="0.25", ClampMax="2", Units="s"))
	float Seconds = .75f;
};

/** Common defaults for arena oil and trails. Only a trail's emitter can override its turn. */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Oil Spin"))
class HAL_FUTURE_CREATION_API UHALOilSpinSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	virtual FName GetCategoryName() const override { return TEXT("Game"); }
	/** Minimum game time between starts on the same vehicle, including after leaving the oil. */
	UPROPERTY(Config, EditAnywhere, Category="Oil Spin", meta=(ClampMin="0.25", ClampMax="30", Units="s"))
	float RetriggerInterval = 1.5f;
	UPROPERTY(Config, EditAnywhere, Category="Oil Spin", meta=(ClampMin="0.25", ClampMax="2", Units="s"))
	float SpinSeconds = .75f;
	/** Steering, traction and propulsion progressively return during this final part of the spin. */
	UPROPERTY(Config, EditAnywhere, Category="Oil Spin", meta=(ClampMin="0.02", ClampMax="1", Units="s"))
	float HandbackSeconds = .15f;
	UPROPERTY(Config, EditAnywhere, Category="Oil Spin", meta=(ClampMin="90", ClampMax="540", Units="deg"))
	float TurnDegrees = 360.f;
	/** Keyed by the emitting vehicle DA. One continuous physical spin per trigger, in game seconds. */
	UPROPERTY(Config, EditAnywhere, Category="Oil Spin")
	TMap<TSoftObjectPtr<UVehicleDefinition>, FHALTrailSpin> TrailSpins;
	/** Minimum speed along the ground to start a spin. Parked vehicles can drive out. */
	UPROPERTY(Config, EditAnywhere, Category="Oil Spin", meta=(ClampMin="10", ClampMax="1500", Units="cm/s"))
	float MinimumSpeed = 100.f;
};
