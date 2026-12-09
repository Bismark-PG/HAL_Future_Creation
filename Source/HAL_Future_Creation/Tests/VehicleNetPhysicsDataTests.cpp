#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "../VehicleNetPhysicsData.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleLaunchPressYawTest, "HAL.FutureCreation.Ball.RemotePressYaw",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FVehicleLaunchPressYawTest::RunTest(const FString&)
{
	constexpr int32 HostFrame = 100;
	constexpr double Step = 1. / 60.;
	FVehicleLaunchRequest Request;
	Request.ServerPhysicsFrame = HostFrame + 7;
	const auto Check = [&](double HostYaw, double Rate, double RTT = 0.)
	{
		return Request.ValidatePressYaw(FRotator(0., HostYaw, 0.).Vector(),
			FVector(0., 0., FMath::DegreesToRadians(Rate)), HostFrame, Step, RTT);
	};
	TestEqual(TEXT("Missing bearing falls back"), Check(0., 150.), 0.);
	Request.CapturePressYaw(FRotator(0., -171., 0.).Vector());
	TestNearlyEqual(TEXT("A forward turn across 180 uses the pressed bearing"), Check(174., 150.), 15., .001);
	Request.CapturePressYaw(FRotator(0., 161., 0.).Vector());
	TestNearlyEqual(TEXT("Right and left use the same validation"), Check(176., -150.), -15., .001);
	TestEqual(TEXT("Opposite turn falls back"), Check(176., 150.), 0.);
	TestEqual(TEXT("Stationary body cannot aim independently"), Check(176., 0.), 0.);
	Request.ServerPhysicsFrame = HostFrame - 5;
	TestNearlyEqual(TEXT("An older valid press can point behind the current turn"), Check(176., 150.), -15., .001);
	Request.ServerPhysicsFrame = 1;
	TestEqual(TEXT("Stale timestamp falls back"), Check(176., 150.), 0.);
	Request.ServerPhysicsFrame = MAX_int32;
	TestEqual(TEXT("An unbounded lead falls back even at high ping"), Check(176., -150., 1500.), 0.);
	Request.ServerPhysicsFrame = HostFrame + 7;
	Request.CapturePressYaw(FRotator(0., 130., 0.).Vector());
	TestEqual(TEXT("Impact spin cannot authorize a wide correction"), Check(176., -800.), 0.);
	Request.CapturePressYaw(FVector::UpVector);
	TestEqual(TEXT("Vertical nose has no horizontal sample"), Check(0., 0.), 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleNetPhysicsInputValidationTest,
	"HAL.FutureCreation.Vehicle.PhysicsInput.Validation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleNetPhysicsInputValidationTest::RunTest(const FString& Parameters)
{
	const UPhysicsSettings* PhysicsSettings = UPhysicsSettings::Get();
	TestTrue(TEXT("Chaos async fixed physics is enabled"), PhysicsSettings->bTickPhysicsAsync);
	TestTrue(TEXT("Network physics prediction is enabled"), PhysicsSettings->PhysicsPrediction.bEnablePhysicsPrediction);
	TestTrue(TEXT("Physics step is 60 Hz"), FMath::IsNearlyEqual(
		PhysicsSettings->AsyncFixedTimeStepSize, 1.0f / 60.0f, 0.000001f));
	FVehicleNetInputData Input;
	Input.Cmd.Steering = std::numeric_limits<float>::quiet_NaN();
	Input.Cmd.Throttle = std::numeric_limits<float>::infinity();
	Input.Cmd.Brake = -0.5f;
	Input.Cmd.bLaunch = true;
	Input.Sanitize();
	TestEqual(TEXT("NaN steering is neutral"), Input.Cmd.Steering, 0.0f);
	TestEqual(TEXT("Infinite throttle is neutral"), Input.Cmd.Throttle, 0.0f);
	TestEqual(TEXT("Brake is clamped"), Input.Cmd.Brake, 0.0f);
	TestFalse(TEXT("Launch is not repeated as continuous physics input"), Input.Cmd.bLaunch);
	Input.Cmd.Steering = -2.0f;
	Input.Cmd.Throttle = 2.0f;
	Input.Sanitize();
	TestEqual(TEXT("Steering range"), Input.Cmd.Steering, -1.0f);
	TestEqual(TEXT("Throttle range"), Input.Cmd.Throttle, 1.0f);
	Input.InputSequence = 1;
	TestTrue(TEXT("Sanitized continuous input can be submitted"), Input.IsValidContinuousInput());
	Input.Cmd.Throttle = std::numeric_limits<float>::infinity();
	TestFalse(TEXT("Server rejects infinite throttle instead of clamping"), Input.IsValidContinuousInput());
	Input.Cmd.Throttle = 1.01f;
	TestFalse(TEXT("Server rejects out-of-range throttle"), Input.IsValidContinuousInput());
	Input.Cmd.Throttle = 1.0f;
	Input.Cmd.bLaunch = true;
	TestFalse(TEXT("Launch is rejected from continuous input"), Input.IsValidContinuousInput());
	Input.Cmd.bLaunch = false;
	TestTrue(TEXT("Newer input sequence accepted"), FVehicleNetInputData::IsNewerSequence(2, 1));
	TestFalse(TEXT("Duplicate input sequence rejected"), FVehicleNetInputData::IsNewerSequence(1, 1));
	TestFalse(TEXT("Reordered input sequence rejected"), FVehicleNetInputData::IsNewerSequence(1, 2));
	TestTrue(TEXT("Sequence wrap remains ordered"), FVehicleNetInputData::IsNewerSequence(1, MAX_uint32));
	TestFalse(TEXT("Zero sequence is reserved"), FVehicleNetInputData::IsNewerSequence(0, MAX_uint32));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehiclePhysicsHistorySerializationTest,
	"HAL.FutureCreation.Vehicle.PhysicsInput.HistorySerialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehiclePhysicsHistorySerializationTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Legacy vehicle keeps local command"), VehicleNetworkPhysics::ShouldUseLocalPendingInput(false, true, false));
	TestTrue(TEXT("History vehicle drives immediately from local command"), VehicleNetworkPhysics::ShouldUseLocalPendingInput(true, true, false));
	TestFalse(TEXT("Server remote vehicle consumes received history"), VehicleNetworkPhysics::ShouldUseLocalPendingInput(true, false, false));
	TestFalse(TEXT("Local rewind replays recorded input"), VehicleNetworkPhysics::ShouldUseLocalPendingInput(true, true, true));
	FVehiclePhysicsHistoryInput Source;
	Source.ServerFrame = 123;
	Source.Input.Cmd.Throttle = 0.75f;
	Source.Input.Cmd.Steering = -0.5f;
	Source.Input.Cmd.bHandbrake = true;
	Source.Input.InputSequence = 42;
	TArray<uint8> Buffer;
	bool bSuccess = false;
	{
		FMemoryWriter Writer(Buffer);
		Source.NetSerialize(Writer, nullptr, bSuccess);
	}
	TestTrue(TEXT("Input history writes"), bSuccess);
	FVehiclePhysicsHistoryInput Read;
	{
		FMemoryReader Reader(Buffer);
		Read.NetSerialize(Reader, nullptr, bSuccess);
	}
	TestTrue(TEXT("Input history reads"), bSuccess);
	TestEqual(TEXT("Server physics frame preserved"), Read.ServerFrame, Source.ServerFrame);
	TestEqual(TEXT("Input sequence preserved"), Read.Input.InputSequence, Source.Input.InputSequence);
	TestEqual(TEXT("Throttle preserved"), Read.Input.Cmd.Throttle, Source.Input.Cmd.Throttle);
	TestEqual(TEXT("Steering preserved"), Read.Input.Cmd.Steering, Source.Input.Cmd.Steering);
	TestTrue(TEXT("Handbrake preserved"), Read.Input.Cmd.bHandbrake);
	TestFalse(TEXT("Launch cannot enter input history"), Read.Input.Cmd.bLaunch);
	Read.DecayData(1.0f);
	TestEqual(TEXT("Expired history input releases throttle"), Read.Input.Cmd.Throttle, 0.0f);
	TestEqual(TEXT("Expired history input releases steering"), Read.Input.Cmd.Steering, 0.0f);
	TestFalse(TEXT("Expired history input releases handbrake"), Read.Input.Cmd.bHandbrake);

	const int32 ClassicBytes = Buffer.Num();
	Source.Input.Cmd.bScreenStick = true;
	Source.Input.Cmd.ScreenStickSide = .32f;
	Buffer.Reset();
	{
		FMemoryWriter Writer(Buffer);
		Source.NetSerialize(Writer, nullptr, bSuccess);
	}
	TestEqual(TEXT("Only active screen steering adds a lateral sample"), Buffer.Num(), ClassicBytes + int32(sizeof(float)));
	{
		FMemoryReader Reader(Buffer);
		Read.NetSerialize(Reader, nullptr, bSuccess);
	}
	TestTrue(TEXT("Server receives the screen stick flag"), bSuccess && Read.Input.Cmd.bScreenStick);
	TestEqual(TEXT("Wheel correction survives independently"), Read.Input.Cmd.Steering, -.5f);
	TestEqual(TEXT("Driver's skill side survives prediction replay"), Read.Input.Cmd.LateralIntent(), .32f);
	Read.DecayData(1.f);
	TestEqual(TEXT("Expired screen input releases skill direction too"), Read.Input.Cmd.LateralIntent(), 0.f);

	FVehiclePhysicsHistoryState StateSource;
	StateSource.ServerFrame = 456;
	StateSource.State.Position = FVector(120.0, -45.0, 18.0);
	StateSource.State.LinearVelocity = FVector(500.0, 0.0, 0.0);
	StateSource.State.bWallEscapeActive = true;
	StateSource.State.WallEscapeBlend = 0.5f;
	StateSource.State.WallEscapeNormals.Add(FVector::ForwardVector);
	Buffer.Reset();
	{
		FMemoryWriter Writer(Buffer);
		StateSource.NetSerialize(Writer, nullptr, bSuccess);
	}
	TestTrue(TEXT("State history writes"), bSuccess);
	FVehiclePhysicsHistoryState StateRead;
	{
		FMemoryReader Reader(Buffer);
		StateRead.NetSerialize(Reader, nullptr, bSuccess);
	}
	TestTrue(TEXT("State history reads"), bSuccess);
	TestEqual(TEXT("State server frame preserved"), StateRead.ServerFrame, StateSource.ServerFrame);
	TestTrue(TEXT("Position preserved"), StateRead.State.Position.Equals(StateSource.State.Position));
	TestTrue(TEXT("Velocity preserved"), StateRead.State.LinearVelocity.Equals(StateSource.State.LinearVelocity));
	TestTrue(TEXT("Wall memory preserved"), StateRead.State.bWallEscapeActive
		&& StateRead.State.WallEscapeNormals.Num() == 1
		&& StateRead.State.WallEscapeNormals[0].Equals(FVector::ForwardVector));
	return true;
}

#endif
