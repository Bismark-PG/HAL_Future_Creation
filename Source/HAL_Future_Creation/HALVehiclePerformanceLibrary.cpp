#include "HALVehiclePerformanceLibrary.h"

#include "HALVehicleCatalog.h"
#include "TestVehiclePawn.h"
#include "VehicleDefinition.h"

bool UHALVehiclePerformanceLibrary::GetSelectedVehiclePerformance(const FHALRoomView& View, FHALVehiclePerformance& Performance)
{
	Performance = {};
	if (!View.LoadedCatalog || View.SelectedVehicleId.IsNone())
	{
		return false;
	}

	FString Error;
	const UClass* VehicleClass = View.LoadedCatalog->Resolve(View.SelectedVehicleId, Error);
	if (!VehicleClass)
	{
		return false;
	}

	const UVehicleDefinition* Definition = VehicleClass->GetDefaultObject<ATestVehiclePawn>()->GetVehicleDefinition();
	const FArcadeDriveConfig& Drive = Definition->Movement.Drive;
	constexpr float CmPerSecondToKmh = 0.036f;
	constexpr float CmToMeters = 0.01f;
	Performance.MaxForwardSpeedKmh = Drive.MaxForwardSpeed * CmPerSecondToKmh;
	Performance.ForwardAccelerationMps2 = Drive.ForwardAcceleration * CmToMeters;
	Performance.BrakeDecelerationMps2 = Drive.BrakeDeceleration * CmToMeters;
	Performance.SteeringAngularAccelerationRadPerSec2 = Definition->Movement.Steering.SteeringAngularAcceleration;
	Performance.FullRechargeSeconds = Definition->Abilities.FullRechargeSeconds;
	return true;
}
