#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "HALFrontEndViewTypes.h"
#include "HALVehiclePerformanceLibrary.generated.h"

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALVehiclePerformance
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Vehicle Performance")
	float MaxForwardSpeedKmh = 0.f;

	UPROPERTY(BlueprintReadOnly, Category="Vehicle Performance")
	float ForwardAccelerationMps2 = 0.f;

	UPROPERTY(BlueprintReadOnly, Category="Vehicle Performance")
	float BrakeDecelerationMps2 = 0.f;

	UPROPERTY(BlueprintReadOnly, Category="Vehicle Performance")
	float SteeringAngularAccelerationRadPerSec2 = 0.f;

	UPROPERTY(BlueprintReadOnly, Category="Vehicle Performance")
	float FullRechargeSeconds = 0.f;
};

UCLASS()
class HAL_FUTURE_CREATION_API UHALVehiclePerformanceLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Read the selected vehicle's base tuning. May load its class on first selection.
	 * Returns false and clears Performance when the selection cannot be resolved. */
	UFUNCTION(BlueprintCallable, Category="UI|Vehicle Selection")
	static bool GetSelectedVehiclePerformance(const FHALRoomView& View, FHALVehiclePerformance& Performance);

	/** Compute each driving maximum over the complete catalog. An empty or invalid catalog yields zeroes. */
	UFUNCTION(BlueprintCallable, Category="UI|Vehicle Selection")
	static bool GetVehiclePerformanceMaximums(const FHALRoomView& View, float& MaxForwardSpeedKmh,
		float& ForwardAccelerationMps2, float& BrakeDecelerationMps2, float& SteeringAngularAccelerationRadPerSec2);
};
