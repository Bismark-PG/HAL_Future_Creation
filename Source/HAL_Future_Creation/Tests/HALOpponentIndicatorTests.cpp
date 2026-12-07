#if WITH_DEV_AUTOMATION_TESTS
#include "../HALOpponentIndicator.h"
#include "Camera/CameraTypes.h"
#include "ConvexVolume.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALOpponentVisibilityTest, "HAL.FutureCreation.Presentation.OpponentIndicator.Visibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALOpponentVisibilityTest::RunTest(const FString&)
{
	for (FIntPoint Size : { FIntPoint(1600,900), FIntPoint(1024,768), FIntPoint(720,1280) })
	{
		FMinimalViewInfo View;
		View.FOV = 90.f;
		View.AspectRatio = float(Size.X) / Size.Y;
		const FMatrix Projection = View.CalculateProjectionMatrix();
		FConvexVolume Frustum;
		GetViewFrustumBounds(Frustum, Projection, true);
		const double Right = 1000. / Projection.M[0][0];
		const FVector Extent(140., 75., 30.);
		auto Project = [&](FVector Center)
		{
			return FHALOpponentIndicator::OffscreenBearing(Frustum, Projection, Size, FBox(Center - Extent, Center + Extent));
		};
		TestFalse(TEXT("Car origin outside but nose still visible"), Project({Right+50.,0,1000}).IsSet());
		auto RightMark = Project({Right+400.,0,1000});
		TestTrue(TEXT("Whole car outside to the right"), RightMark && RightMark->X > .99);
		auto Behind = Project({-Right,0,-1000});
		TestTrue(TEXT("Left stays left behind the camera"), Behind && Behind->X < -.99);
		FHALOpponentIndicator Mark;
		Mark.Update(RightMark,.08f,.16f,.1f);
		TestTrue(TEXT("Half faded in"), FMath::IsNearlyEqual(Mark.Opacity,.5f));
		Mark.Update({},.025f,.16f,.1f);
		TestTrue(TEXT("Re-entry reverses an unfinished fade"), FMath::IsNearlyEqual(Mark.Opacity,.25f));
		Mark.Update(Behind,.03f,.16f,.1f);
		TestTrue(TEXT("Teleport reacquires without swinging around the frame"), Mark.Direction.X < -.99);
		Mark.Update({},.2f,.16f,.1f);
		TestEqual(TEXT("Settled visible car has no plate"), Mark.Opacity,0.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALOpponentLayoutTest, "HAL.FutureCreation.Presentation.OpponentIndicator.PriorityLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALOpponentLayoutTest::RunTest(const FString&)
{
	for (const FVector2D Size : {FVector2D(1600,900), FVector2D(720,1280)})
	{
		const double Height = .027 * FMath::Min(Size.X,Size.Y);
		for (const FVector2D Dir : {FVector2D(1,0), FVector2D(0,-1), Size.GetSafeNormal(), -Size.GetSafeNormal()})
		{
			FHALOpponentIndicator Probe;
			Probe.Direction = Dir;
			if (!TestTrue(TEXT("Unobstructed bearing fits"), Probe.Place(Size,Height,{}))) { return false; }
			const FVector2D At = Probe.Position * Size;
			TArray<FBox2D> Occupied{FBox2D(At-FVector2D(Height),At+FVector2D(Height))};
			for (int32 Seat = 0; Seat < 3; ++Seat)
			{
				FHALOpponentIndicator Mark;
				Mark.Direction = Dir;
				if (!TestTrue(TEXT("All three co-directional seats fit around a priority warning"),Mark.Place(Size,Height,Occupied))) { return false; }
				const FVector2D Center = Mark.Position * Size;
				const FBox2D Shape = Mark.Footprint(Height);
				const FBox2D Bounds(Center + Shape.Min, Center + Shape.Max);
				TestTrue(TEXT("Plate and tip both inside viewport"), Bounds.Min.GetMin() >= 0. && Bounds.Max.X < Size.X && Bounds.Max.Y < Size.Y);
				for (const auto& Blocker : Occupied) { TestFalse(TEXT("No footprint overlap"),Bounds.Intersect(Blocker)); }
				const FVector2D Slot = Mark.Position;
				Mark.Place(Size,Height,Occupied);
				TestTrue(TEXT("Stable slot on repeated frames"),Slot.Equals(Mark.Position));
				Occupied.Add(Bounds);
			}
		}
	}
	return true;
}
#endif
