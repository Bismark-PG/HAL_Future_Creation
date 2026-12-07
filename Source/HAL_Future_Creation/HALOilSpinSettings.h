#pragma once

#include "Engine/DeveloperSettings.h"
#include "HALOilSpinSettings.generated.h"

/** Handling shared by skill oil and arena oil, regardless of the source or vehicle model. */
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
	/** Minimum speed along the ground to start a spin. Parked vehicles can drive out. */
	UPROPERTY(Config, EditAnywhere, Category="Oil Spin", meta=(ClampMin="10", ClampMax="1500", Units="cm/s"))
	float MinimumSpeed = 100.f;
};
