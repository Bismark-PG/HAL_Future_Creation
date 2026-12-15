#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALSlipperyTrailAbility.h"
#include "../HALOilSpinSettings.h"
#include "../VehicleDefinition.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSlipperyTrailGroundMeshTest, "HAL.FutureCreation.SlipperyTrail.GroundMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALSlipperyTrailGroundMeshTest::RunTest(const FString&)
{
	FHALSlipperyTrailShape Shape;
	Shape.InitialHalfWidth = 30;
	Shape.MaximumHalfWidth = 90;
	Shape.ExpansionSeconds = 2;
	FHALSlipperyTrailPresentation Look;
	Look.PaintEdge.bEnabled = false;
	TArray<FHALSlipperyTrailPoint> Path;
	Path.SetNum(3);
	Path[0].Ground = FVector(1000, 2000, 100);
	Path[0].GroundNormal = FVector(0, -.25, 1).GetSafeNormal();
	Path[1].Ground = Path[0].Ground + FVector(300, 0, 0);
	Path[1].GroundNormal = Path[0].GroundNormal;
	Path[1].EmissionAge = 1;
	Path[1].bLinked = true;
	Path[2].Ground = Path[0].Ground + FVector(650, 0, 0);
	Path[2].EmissionAge = 1.5f;

	const auto First = AHALSlipperyTrail::BuildGroundMesh(Path, Shape, Look, 0);
	TestTrue(TEXT("Stationary cast makes a single rounded patch"), First.TriangleCount() > 0);
	TestTrue(TEXT("Future samples do not draw ahead of the synchronized clock"),
		FMath::IsNearlyEqual(First.GetBounds().Max.X, 30., .001));

	FHALSlipperyTrailShape ConstantWidth = Shape;
	ConstantWidth.MaximumHalfWidth = ConstantWidth.InitialHalfWidth;
	const auto Between = AHALSlipperyTrail::BuildGroundMesh(Path, ConstantWidth, Look, 1.5f, .5f);
	TestTrue(TEXT("The visible edge advances halfway along the confirmed segment"), FMath::IsNearlyEqual(Between.GetBounds().Max.X, 180., .001));
	const auto BeforeBreak = AHALSlipperyTrail::BuildGroundMesh(Path, ConstantWidth, Look, 1.5f, 1.25f);
	TestTrue(TEXT("A future disconnected stroke never pulls the visible edge across the gap"), FMath::IsNearlyEqual(BeforeBreak.GetBounds().Max.X, 330., .001));

	const auto Mesh = AHALSlipperyTrail::BuildGroundMesh(Path, Shape, Look, 1.5f);
	TestTrue(TEXT("Linked and disconnected sections produce valid triangles"), Mesh.CheckValidity());
	const auto* UV = Mesh.Attributes()->PrimaryUV();
	for (const int32 Triangle : Mesh.TriangleIndicesItr())
	{
		const auto Vertices = Mesh.GetTriangle(Triangle);
		const auto Elements = UV->GetTriangle(Triangle);
		TestTrue(TEXT("Face points up for the top-down view"), Mesh.GetTriNormal(Triangle).Z > 0);
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FVector P = Mesh.GetVertex(Vertices[Corner]);
			TestTrue(TEXT("UV0 is fixed in ground units as the shape expands"),
				UV->GetElement(Elements[Corner]).Equals(FVector2f(P.X / Look.TextureTileSize, P.Y / Look.TextureTileSize), .0001f));
			TestTrue(TEXT("No triangles bridge the airborne gap"), P.X <= 345.001 || P.X >= 619.999);
			if (P.X <= 345.001)
			{
				TestTrue(TEXT("Mesh follows the sampled cross-slope"), FMath::IsNearlyEqual(P.Z, P.Y * .25 + Look.GroundLift, .001));
			}
		}
	}
	TestTrue(TEXT("Older point reaches a larger width than newer point"), FMath::IsNearlyEqual(Mesh.GetBounds().Max.Y, 75., .001));
	const FVector OutsideOriginal = Path[0].Ground + FVector(0, 76, 0);
	Look.PaintEdge.bEnabled = true;
	const auto Painted = AHALSlipperyTrail::BuildGroundMesh(Path, Shape, Look, 1.5f);
	TestTrue(TEXT("Visual overflow is independent of the logical footprint"), Painted.GetBounds().Max.Y > 75);
	TestFalse(TEXT("Decorative overflow never expands the slippery query"),
		AHALSlipperyTrail::Intersects(Path, Shape, 1.5f, OutsideOriginal, OutsideOriginal));
	Look.PaintEdge.bEnabled = false;
	const auto Full = AHALSlipperyTrail::BuildGroundMesh(Path, Shape, Look, 4);
	TestTrue(TEXT("Width clamps at the authored maximum"), FMath::IsNearlyEqual(Full.GetBounds().Max.Y, 90., .001));
	Shape.ExpansionSeconds = 20;
	const auto Ending = AHALSlipperyTrail::BuildGroundMesh(Path, Shape, Look, Shape.LifetimeSeconds);
	const auto Retiring = AHALSlipperyTrail::BuildGroundMesh(Path, Shape, Look, Shape.LifetimeSeconds + .5f);
	TestTrue(TEXT("Visual retirement retains the footprint after gameplay expires"), Ending.TriangleCount() > 0);
	TestTrue(TEXT("Expansion freezes at gameplay expiry, including for a late observer"),
		Ending.GetBounds().Min == Retiring.GetBounds().Min && Ending.GetBounds().Max == Retiring.GetBounds().Max);
	TestEqual(TEXT("Whole mesh disappears at the end of visual retirement"),
		AHALSlipperyTrail::BuildGroundMesh(Path, Shape, Look, Shape.LifetimeSeconds + Look.DissolveSeconds).TriangleCount(), 0);
	Look.DissolveSeconds = 0;
	TestEqual(TEXT("Zero visual retirement preserves immediate removal"),
		AHALSlipperyTrail::BuildGroundMesh(Path, Shape, Look, Shape.LifetimeSeconds).TriangleCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSlipperyTrailClientPathTest, "HAL.FutureCreation.SlipperyTrail.ClientPathDelivery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALSlipperyTrailClientPathTest::RunTest(const FString&)
{
	TArray<FHALSlipperyTrailPoint> Authority;
	for (int32 Index = 0; Index < 6; ++Index)
	{
		auto& Point = Authority.AddDefaulted_GetRef();
		Point.Ground = FVector(Index * 100., 0., 0.);
		Point.EmissionAge = .1f * Index;
		Point.bLinked = Index != 0 && Index != 4; // Portal between samples 3 and 4.
	}
	const TConstArrayView<FHALSlipperyTrailPoint> All(Authority);
	FHALSlipperyTrailClientPath Client;
	TestFalse(TEXT("A window before origin waits for the anchor"), Client.Merge(2, All.Slice(2, 4)));
	TestTrue(TEXT("The first point reveals newer received strokes"), Client.Merge(0, All.Left(1)));
	const auto& Drawn = Client.GetPoints();
	if (!TestEqual(TEXT("Only received points are shown"), Drawn.Num(), 5)) { return false; }
	TestFalse(TEXT("Lost section isn't bridged"), Drawn[1].bLinked);
	TestTrue(TEXT("Newer confirmed section stays visible"), Drawn[2].bLinked);
	TestTrue(TEXT("Regular history fills the missing point"), Client.Merge(0, All));
	if (!TestEqual(TEXT("Whole cast is recovered"), Drawn.Num(), 6)) { return false; }
	TestTrue(TEXT("Recovered neighboring samples connect"), Drawn[2].bLinked);
	TestFalse(TEXT("A portal break survives backfill"), Drawn[4].bLinked);
	TestFalse(TEXT("Delayed duplicate cannot replay an old stroke"), Client.Merge(2, All.Slice(2, 2)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSlipperyTrailDissolveTest, "HAL.FutureCreation.SlipperyTrail.DissolveClockAndValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALSlipperyTrailDissolveTest::RunTest(const FString&)
{
	auto* Config = NewObject<UHALSlipperyTrailConfig>();
	FString Error;
	auto& Look = Config->Presentation;
	TestEqual(TEXT("The first dissolve recipe lasts one second"), Look.DissolveSeconds, 1.f);
	TestEqual(TEXT("The surface is intact until gameplay ends"), Look.DissolveProgress(6.9f, 7), 0.f);
	TestEqual(TEXT("The exact gameplay deadline starts an intact retirement"), Look.DissolveProgress(7, 7), 0.f);
	TestEqual(TEXT("Late observation reconstructs elapsed progress from the same clock"), Look.DissolveProgress(7.5f, 7), .5f);
	TestEqual(TEXT("Late destruction packets cannot keep the surface visible"), Look.DissolveProgress(9, 7), 1.f);
	Look.DissolveSeconds = 0;
	TestTrue(TEXT("Immediate visual expiry is supported"), Config->Validate(Error));
	TestEqual(TEXT("Zero duration has no division by zero"), Look.DissolveProgress(7, 7), 1.f);
	Look.DissolveSeconds = 5.1f;
	TestFalse(TEXT("Excessive visual retention is rejected"), Config->Validate(Error));
	Look.DissolveSeconds = -1;
	TestFalse(TEXT("Negative retirement is rejected"), Config->Validate(Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSlipperyTrailFootprintTest, "HAL.FutureCreation.SlipperyTrail.FootprintAndSweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALSlipperyTrailFootprintTest::RunTest(const FString&)
{
	auto* Config = NewObject<UHALSlipperyTrailConfig>();
	FString Error;
	TestTrue(TEXT("Authored defaults are valid"), Config->Validate(Error));
	Config->Shape.LifetimeSeconds = Config->Emission.EmissionSeconds;
	TestFalse(TEXT("A residual lifetime is required"), Config->Validate(Error));

	FHALSlipperyTrailShape Shape;
	Shape.InitialHalfWidth = 30;
	Shape.MaximumHalfWidth = 100;
	Shape.ExpansionSeconds = 2;
	Shape.GroundHeightTolerance = 20;
	TArray<FHALSlipperyTrailPoint> Path;
	auto& Start = Path.AddDefaulted_GetRef();
	Start.Ground = FVector::ZeroVector;
	const auto Hit = [&](float Age, const FVector& Point) { return AHALSlipperyTrail::Intersects(Path, Shape, Age, Point, Point); };
	TestTrue(TEXT("Stationary cast starts with a round patch"), Hit(0, FVector(0, 25, 0)));
	TestFalse(TEXT("New patch does not start at max width"), Hit(0, FVector(0, 80, 0)));
	TestTrue(TEXT("Previously laid ground expands in place"), Hit(2, FVector(0, 80, 0)));
	TestFalse(TEXT("Expansion is capped"), Hit(5, FVector(0, 101, 0)));
	auto& End = Path.AddDefaulted_GetRef();
	End.Ground = FVector(300, 0, 15);
	End.EmissionAge = 2;
	End.bLinked = true;
	TestTrue(TEXT("A linked segment includes the tapered middle"), Hit(2, FVector(150, 61, 7)));
	TestFalse(TEXT("The wider end does not determine all widths"), Hit(2, FVector(230, 60, 10)));
	TestFalse(TEXT("Crossing on another floor does not apply"), Hit(2, FVector(150, 0, 35)));
	TestTrue(TEXT("A fast crossing hits even when both endpoints are outside"), AHALSlipperyTrail::Intersects(
		Path, Shape, 2, FVector(150, -135, 10), FVector(150, 135, 10)));
	TestFalse(TEXT("The entire path expires together"), Hit(Shape.LifetimeSeconds, FVector::ZeroVector));
	Path.Last().bLinked = false;
	TestFalse(TEXT("Unlinked landing leaves the intervening gap clear"), Hit(2, FVector(150, 0, 7)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSlipperyTrailSwayTest, "HAL.FutureCreation.SlipperyTrail.SingleSwayAndReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALSlipperyTrailSwayTest::RunTest(const FString&)
{
	FHALMovementAreaConfig TrailA, TrailB, Ice;
	TrailA.Kind = TrailB.Kind = Ice.Kind = EHALMovementAreaKind::Slippery;
	TrailA.LateralGripMultiplier = .3f;
	TrailB.LateralGripMultiplier = .4f;
	TrailA.Sway.Amplitude = 3.f;
	TrailB.Sway.Amplitude = 5.f;
	TrailB.Sway.PeriodSeconds = .8f;
	TrailB.Sway.RampSeconds = .1f;
	FHALMovementAreaSelection Selection;
	Selection.Include(TrailB); Selection.Include(Ice); Selection.Include(TrailA);
	TestEqual(TEXT("Conventional ice can provide the lowest grip"), Selection.Scales.Z, double(Ice.LateralGripMultiplier));
	TestEqual(TEXT("At most one yaw term wins"), Selection.Sway.Amplitude, 5.f);
	FHALMovementAreaSelection Reverse;
	Reverse.Include(TrailA); Reverse.Include(Ice); Reverse.Include(TrailB);
	TestTrue(TEXT("Sway winner is independent of registration order"), Selection.Sway == Reverse.Sway);

	FHALMovementSnapshot Enter;
	Enter.Epoch = FGuid::NewGuid();
	Enter.Revision = 1;
	Enter.bHasAreaState = true;
	Enter.AreaGrip.Target = float(Selection.Scales.Z);
	Enter.AreaSway = Selection.Sway;
	Enter.Stamp(nullptr, 100, .02f);
	const float FullSpeed = Enter.AreaSway.FullSpeed;
	TestTrue(TEXT("The torque alternates directions at fixed physics frames"),
		Enter.EvaluateSway(110, FullSpeed) > 4.99f && Enter.EvaluateSway(130, FullSpeed) < -4.99f);
	TestEqual(TEXT("No push at rest"), Enter.EvaluateSway(110, 0), 0.f);
	TestTrue(TEXT("A crawling car gets proportionally smaller sway"),
		FMath::IsNearlyEqual(Enter.EvaluateSway(110, .1f * FullSpeed), .5f));
	auto Change = Enter;
	Change.Revision = 2;
	Change.AreaSpeed.OrdinaryDelta = .25f;
	Change.Stamp(&Enter, 115, .02f);
	TestEqual(TEXT("Unrelated revisions keep the original phase"), Change.SwayStartFrame, 100);
	auto Leave = Change;
	Leave.Revision = 3;
	Leave.AreaSway = {};
	Leave.AreaGrip.Target = 1;
	Leave.Stamp(&Change, 132, .02f);
	TestEqual(TEXT("Sway stops at exit"), Leave.EvaluateSway(135, FullSpeed), 0.f);
	TestTrue(TEXT("Grip still recovers after sway stops"), Leave.EvaluateScales(135).Z < 1);

	FHALMovementTimeline Timeline;
	Timeline.Append(Enter, 120);
	Timeline.Append(Change, 120);
	Timeline.Append(Leave, 120);
	Timeline.ExtendTo(150, 120);
	TArray<uint8> Bytes;
	{ FMemoryWriter Writer(Bytes); TestTrue(TEXT("Sway timeline writes"), Timeline.Serialize(Writer)); }
	FHALMovementTimeline Received;
	{ FMemoryReader Reader(Bytes); TestTrue(TEXT("Sway timeline reads"), Received.Serialize(Reader)); }
	FHALMovementSnapshot Replay;
	TestTrue(TEXT("Replay after expiry retains earlier yaw and grip"),
		Received.Query(130, Replay) && Replay.Equals(Change) && Replay.EvaluateSway(130, FullSpeed) < -4.99f);
	TestTrue(TEXT("Wire exit clears sway without clearing the grip curve"),
		Received.Query(135, Replay) && Replay.Equals(Leave));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALOilSpinReplayTest, "HAL.FutureCreation.SlipperyTrail.OilSpinReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALOilSpinReplayTest::RunTest(const FString&)
{
	constexpr float Step = 1.f / 60.f;
	const auto* Rules = GetDefault<UHALOilSpinSettings>();
	const auto* Car11 = Rules->TrailSpins.Find(TSoftObjectPtr<UVehicleDefinition>(FSoftObjectPath(TEXT("/Game/Data/MVP_B/DA_Vehicle_Car_11.DA_Vehicle_Car_11"))));
	if (!TestNotNull(TEXT("Car11 trail has an emitter override"), Car11)) { return false; }
	TestEqual(TEXT("Car11 applies three turns"), Car11->Turns, 3);
	TestEqual(TEXT("Arena oil still has one turn"), Rules->TurnDegrees, 360.f);
	for (const float Angle : {-360.f, 360.f, -1080.f, 1080.f})
	{
		FHALMovementSnapshot Enter;
		Enter.Epoch = FGuid::NewGuid(); Enter.Revision = 1;
		Enter.bHasAreaState = true; Enter.AreaGrip.Target = .3f;
		Enter.OilSpin.Sequence = 1; Enter.OilSpin.SignedDegrees = Angle;
		Enter.OilSpin.Seconds = FMath::Abs(Angle)>360.f ? Car11->Seconds : .75f; Enter.OilSpin.HandbackSeconds = .15f;
		Enter.Stamp(nullptr, 100, Step);
		const int32 End = 100+Enter.OilSpin.Frames;
		TestTrue(TEXT("Stamped angle accepted"),Enter.OilSpin.IsValid(true));
		auto Exit = Enter;
		Exit.Revision++; Exit.AreaGrip.Target = 1;
		Exit.Stamp(&Enter, 102, Step);
		TestEqual(TEXT("A narrow strip cannot truncate or restart a turn"), Exit.OilSpin.StartFrame, 100);
		TestEqual(TEXT("Driver control is fully suppressed initially"), Exit.OilSpin.DriverWeight(120), 0.f);
		TestTrue(TEXT("Steering progressively returns in the last 150 ms"), Exit.OilSpin.DriverWeight(End-4) > 0.f && Exit.OilSpin.DriverWeight(End-4) < 1.f);
		TestEqual(TEXT("Full control returns at expiry"), Exit.OilSpin.DriverWeight(End), 1.f);
		float Turn = 0;
		for (int32 Frame = 100; Frame < End; ++Frame) { Turn += FMath::RadiansToDegrees(Exit.OilSpin.TargetYawRate(Frame, Step) * Step); }
		TestTrue(TEXT("Yaw curve integrates to the authored signed angle"), FMath::IsNearlyEqual(Turn, Angle, .01f));
		auto Next = Exit; Next.Revision++; Next.OilSpin.Sequence++;
		Next.Stamp(&Exit, 190, Step);
		TestEqual(TEXT("Second event starts on its own frame"), Next.OilSpin.StartFrame, 190);
		FHALMovementTimeline Timeline;
		Timeline.Append(Enter, 150); Timeline.Append(Exit, 150); Timeline.Append(Next, 150);
		TArray<uint8> Bytes;
		{ FMemoryWriter Writer(Bytes); TestTrue(TEXT("Write oil spin timeline"), Timeline.Serialize(Writer)); }
		FHALMovementTimeline Received;
		{ FMemoryReader Reader(Bytes); TestTrue(TEXT("Read oil spin timeline"), Received.Serialize(Reader)); }
		FHALMovementSnapshot Replay;
		TestTrue(TEXT("Late receipt reconstructs the turn through the oil exit"), Received.Query(121, Replay) && Replay.Equals(Exit));
	}
	return true;
}
#endif
