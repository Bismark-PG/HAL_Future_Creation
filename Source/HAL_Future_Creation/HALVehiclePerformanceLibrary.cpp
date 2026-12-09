#include "HALVehiclePerformanceLibrary.h"

#include "HALVehicleCatalog.h"
#include "TestVehiclePawn.h"
#include "VehicleDefinition.h"

static bool ReadVehiclePerformance(const UHALVehicleCatalog* Catalog, FName VehicleId, FHALVehiclePerformance& Performance)
{
	Performance = {};
	if (!Catalog || VehicleId.IsNone())
	{
		return false;
	}

	FString Error;
	const UClass* VehicleClass = Catalog->Resolve(VehicleId, Error);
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

bool UHALVehiclePerformanceLibrary::GetSelectedVehiclePerformance(const FHALRoomView& View, FHALVehiclePerformance& Performance)
{
	return ReadVehiclePerformance(View.LoadedCatalog, View.SelectedVehicleId, Performance);
}

bool UHALVehiclePerformanceLibrary::GetVehiclePerformanceMaximums(const FHALRoomView& View, float& MaxForwardSpeedKmh,
	float& ForwardAccelerationMps2, float& BrakeDecelerationMps2, float& SteeringAngularAccelerationRadPerSec2)
{
	MaxForwardSpeedKmh = 0.f;
	ForwardAccelerationMps2 = 0.f;
	BrakeDecelerationMps2 = 0.f;
	SteeringAngularAccelerationRadPerSec2 = 0.f;
	const UHALVehicleCatalog* Catalog = View.LoadedCatalog;
	if (!Catalog || Catalog->Vehicles.IsEmpty())
	{
		return false;
	}

	FHALVehiclePerformance Highest;
	TSet<FName> SeenIds;
	for (const FHALVehicleCatalogEntry& Entry : Catalog->Vehicles)
	{
		// Resolve looks up by ID, so duplicates cannot be resolved unambiguously.
		FHALVehiclePerformance Current;
		if (SeenIds.Contains(Entry.VehicleId) || !ReadVehiclePerformance(Catalog, Entry.VehicleId, Current))
		{
			return false;
		}
		SeenIds.Add(Entry.VehicleId);
		Highest.MaxForwardSpeedKmh = FMath::Max(Highest.MaxForwardSpeedKmh, Current.MaxForwardSpeedKmh);
		Highest.ForwardAccelerationMps2 = FMath::Max(Highest.ForwardAccelerationMps2, Current.ForwardAccelerationMps2);
		Highest.BrakeDecelerationMps2 = FMath::Max(Highest.BrakeDecelerationMps2, Current.BrakeDecelerationMps2);
		Highest.SteeringAngularAccelerationRadPerSec2 = FMath::Max(Highest.SteeringAngularAccelerationRadPerSec2, Current.SteeringAngularAccelerationRadPerSec2);
	}

	MaxForwardSpeedKmh = Highest.MaxForwardSpeedKmh;
	ForwardAccelerationMps2 = Highest.ForwardAccelerationMps2;
	BrakeDecelerationMps2 = Highest.BrakeDecelerationMps2;
	SteeringAngularAccelerationRadPerSec2 = Highest.SteeringAngularAccelerationRadPerSec2;
	return true;
}
