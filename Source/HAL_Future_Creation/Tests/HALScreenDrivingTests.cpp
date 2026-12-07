#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALDrivingControls.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALScreenDrivingDirections, "HAL.FutureCreation.Vehicle.ScreenDriving.Directions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHALScreenDrivingDirections::RunTest(const FString&)
{
	const FQuat View = FRotator(-85., 35., 0.).Quaternion();
	const FVector Up = HALScreenDrive::GroundDirection(FVector2D(0.,1.), View);
	const FVector Right = HALScreenDrive::GroundDirection(FVector2D(1.,0.), View);
	TestTrue(TEXT("Screen up follows camera yaw on the floor"), Up.Equals(FRotator(0.,35.,0.).Vector()));
	TestTrue(TEXT("Screen right follows the yawed camera"), Right.Equals(FRotator(0.,125.,0.).Vector()));
	const FVector2D Diagonal(.32,.42);
	const FVector Target = HALScreenDrive::GroundDirection(Diagonal, View);
	TestTrue(TEXT("Analog deflection survives camera projection"), FMath::IsNearlyEqual(Target.Size(), Diagonal.Size()));
	TestTrue(TEXT("Hook prompt and stick use inverse axes"), HALScreenDrive::ScreenAxes(Target, View).Equals(Diagonal.GetSafeNormal()));
	TestTrue(TEXT("Facing screen down, lightly pushing screen up requests reverse"), HALScreenDrive::WantsStickReverse(-Up, .2 * Up, false));
	TestTrue(TEXT("A 45 degree rear diagonal enters reverse"), HALScreenDrive::WantsStickReverse(Up, -Up+Right, false));
	const FVector RearCorrection = (-Up).RotateAngleAxis(52., FVector::UpVector);
	TestFalse(TEXT("A turn just outside the entry cone stays forward"), HALScreenDrive::WantsStickReverse(Up, RearCorrection, false));
	TestTrue(TEXT("The same direction holds reverse when backing up"), HALScreenDrive::WantsStickReverse(Up, RearCorrection, true));
	TestFalse(TEXT("Swinging past the exit angle returns to forward steering"),
		HALScreenDrive::WantsStickReverse(Up, (-Up).RotateAngleAxis(-61., FVector::UpVector), true));
	TestFalse(TEXT("A side push is a forward turn"), HALScreenDrive::WantsStickReverse(Up, Right, false));
	TestFalse(TEXT("Center releases reverse intent"), HALScreenDrive::WantsStickReverse(Up, FVector::ZeroVector, true));
	float Last = 1.f;
	TestEqual(TEXT("Facing down, screen right calls for left wheel"), HALScreenDrive::Steering(-Up,Right,0.f,false,Last),-1.f);
	TestEqual(TEXT("A 180-degree steering target retains the previous turn side"), HALScreenDrive::Steering(-Up,Up,0.f,false,Last),-1.f);
	TestEqual(TEXT("Jitter across the 180-degree boundary cannot reverse the turn"), HALScreenDrive::Steering(-Up,Up-.02*Right,0.f,false,Last),-1.f);
	TestEqual(TEXT("Centered wheel when aligned"), HALScreenDrive::Steering(Up,Up,0.f,false,Last),0.f);
	TestTrue(TEXT("Anticipates yaw when gripping"), HALScreenDrive::Steering(Up,Up,60.f,false,Last)<0.f);
	TestEqual(TEXT("Drift does not auto-countersteer away angular momentum"), HALScreenDrive::Steering(Up,Up,60.f,true,Last),0.f);
	return true;
}
#endif
