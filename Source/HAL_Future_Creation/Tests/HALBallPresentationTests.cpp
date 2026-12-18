#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "HALLegacyCombatTestRules.h"
#include "../HALBallPresentationComponent.h"
#include "../HALHomingBall.h"
#include "../BasicBallActor.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "TimerManager.h"
#include <limits>

struct FHALBallPresentationTestAccess
{
	static void State(ABasicBallActor* B,EBasicBallState State,uint32 Sequence,AActor* Holder)
	{ B->RepState.State=State; B->RepState.StateSequence=Sequence; B->RepState.Holder=Holder; B->OnRep_BallRepState(); }
	static void Capture(ABasicBallActor& Ball, AActor& Holder, uint32 Sequence, const FHALBallCaptureStart& Start)
	{ Ball.RepState.CaptureStart = Start; State(&Ball, EBasicBallState::Controlled, Sequence, &Holder); }
	static void Receive(UHALBallPresentationComponent* C,const FHALBallRelativePose& Pose)
	{ C->ReplicatedPose=Pose; C->OnRep_RelativePose(); }
	static void Tick(UHALBallPresentationComponent* C,float Delta) { C->UpdateClient(Delta); }
	static void Flight(UHALBallPresentationComponent* C,const FHALBallFlightSample& Sample) { C->ReceiveFlight(Sample); }
	static FVector Project(UHALBallPresentationComponent* C,const FHALBallFlightSample& Sample,bool& bClipped)
	{ FVector Velocity; return C->ProjectFlight(Sample,.15f,nullptr,Velocity,bClipped); }
	static void SetRequest(UHALBallPresentationComponent* C,uint32 Request) { C->PendingShot=Request; }
	static void AgeFlightReceipt(UHALBallPresentationComponent& C, double Seconds) { C.FlightReceiveTime -= Seconds; }
	static uint32 Request(UHALBallPresentationComponent* C) { return C->PendingShot; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBallCaptureClockTest,"HAL.FutureCreation.Ball.ConfirmedCaptureClock",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALBallCaptureClockTest::RunTest(const FString&)
{
	const auto Options = UWorld::InitializationValues().CreatePhysicsScene(true).CreateNavigation(false)
		.CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false);
	auto* W = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Options);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(W);
	W->SetGameState(W->SpawnActor<AGameStateBase>());
	auto* Holder = W->SpawnActor<AActor>();
	auto* Anchor = NewObject<USphereComponent>(Holder);
	Holder->AddInstanceComponent(Anchor); Holder->SetRootComponent(Anchor); Anchor->RegisterComponent();
	auto* Ball = W->SpawnActor<ABasicBallActor>();
	Ball->DispatchBeginPlay(); Ball->SetRole(ROLE_SimulatedProxy);
	// An aligned free ball must still use the very first solved sample without an extra ease-in.
	Ball->SetActorLocation(FVector(200,0,0), false, nullptr, ETeleportType::TeleportPhysics);
	auto* Display = Ball->GetBallPresentation();
	const FVector Root = Ball->GetActorLocation();
	W->TimeSeconds = 2.;
	FHALBallCaptureStart Start;
	Start.ServerSeconds = 1.94; Start.Position = FVector(200,0,0);
	FHALBallRelativePose First;
	First.Holder = Holder; First.StateSequence = 1; First.PhysicsFrame = 10;
	First.ServerPublishSeconds = 1.97f; First.Position = FVector(199,0,0); First.LinearVelocity = FVector(-30,0,0);
	TestTrue(TEXT("Before Host confirmation only the physics display is active"), Ball->GetCaptureAge() < 0.f && Display->GetVisualMode() == EHALBallVisualMode::Physics);
	Display->ReceiveRelativePose(First);
	FHALBallPresentationTestAccess::Tick(Display,.016f);
	TestEqual(TEXT("A motion sample alone cannot announce a capture"), Display->GetVisualMode(), EHALBallVisualMode::Physics);
	Ball->ReceiveConfirmedCapture(Holder, 1, Start);
	FHALBallPresentationTestAccess::Tick(Display,.016f);
	TestEqual(TEXT("First solved motion can display before gameplay replication"), Display->GetVisualMode(), EHALBallVisualMode::Relative);
	TestTrue(TEXT("First Host sample is drawn at its elapsed age"), Display->GetDisplayedRootPose().GetLocation().Equals(FVector(198.1,0,0),.01));
	TestTrue(TEXT("Early cue grants neither ball ownership nor physical movement"), Ball->GetBallState() == EBasicBallState::Free && Ball->GetActorLocation().Equals(Root));
	W->TimeSeconds += .025;
	Ball->ReceiveConfirmedCapture(Holder, 1, Start);
	// The actor's state can arrive after the held-pose extrapolation window has expired.
	W->TimeSeconds += .6;
	W->GetTimerManager().Tick(.625f);
	TestTrue(TEXT("Confirmed effects survive late gameplay replication"), Ball->GetPresentationState().Holder == Holder && Ball->GetBallState() == EBasicBallState::Free);
	FHALBallPresentationTestAccess::Capture(*Ball, *Holder, 1, Start);
	TestTrue(TEXT("Duplicate and property confirmation preserve the capture clock"), FMath::IsNearlyEqual(Ball->GetCaptureAge(), .685f, .001f));
	FHALBallPresentationTestAccess::State(Ball, EBasicBallState::Free, 2, nullptr);
	Ball->ReceiveConfirmedCapture(Holder, 1, Start);
	TestTrue(TEXT("Late capture cannot restore released ownership marks"), Ball->GetCaptureAge() < 0.f && Ball->GetPresentationState().State == EBasicBallState::Free);
	W->TimeSeconds += 1.;
	FHALBallPresentationTestAccess::Capture(*Ball, *Holder, 3, Start);
	FHALBallRelativePose Sample;
	Sample.Holder = Holder; Sample.StateSequence = 3; Sample.PhysicsFrame = 72;
	Sample.ServerPublishSeconds = W->GetTimeSeconds(); Sample.Position = FVector(165,0,0);
	FHALBallPresentationTestAccess::Receive(Display, Sample);
	FHALBallPresentationTestAccess::Tick(Display,.016f);
	TestTrue(TEXT("When the fast cue is lost a late property joins the solved pose without replay"), Display->GetDisplayedRootPose().GetLocation().Equals(Sample.Position,.01));
	Start.ServerSeconds = W->GetTimeSeconds(); Start.Velocity = FVector(20,0,0);
	FHALBallPresentationTestAccess::Capture(*Ball, *Holder, 5, Start);
	W->TimeSeconds += .05;
	FHALBallPresentationTestAccess::Tick(Display,.016f);
	TestTrue(TEXT("State-first arrival carries existing free-ball motion from the Host world position"), Display->GetDisplayedRootPose().GetLocation().Equals(FVector(201,0,0),.01));
	Display->ResetPortalDisplay(0, 5);
	FHALBallPresentationTestAccess::Tick(Display,.016f);
	TestEqual(TEXT("Portal exit cannot replay the entrance world anchor"), Display->GetVisualMode(), EHALBallVisualMode::Physics);

	auto* Other = W->SpawnActor<AActor>();
	auto* OtherRoot = NewObject<USphereComponent>(Other);
	Other->AddInstanceComponent(OtherRoot); Other->SetRootComponent(OtherRoot); OtherRoot->RegisterComponent();
	Other->SetActorLocation(FVector(-620,0,0));
	uint32 Sequence = 5;
	const FHALBallPresentationConfig Defaults;
	for (const int32 Hz : {30, 60, 120})
	{
		const float Dt = 1.f / Hz;
		auto Step = [&]()
		{
			const FVector Previous = Display->GetDisplayedRootPose().GetLocation();
			W->TimeSeconds += Dt;
			FHALBallPresentationTestAccess::Tick(Display, Dt);
			const double Travel = FVector::Distance(Previous, Display->GetDisplayedRootPose().GetLocation());
			TestTrue(TEXT("A grip cannot teleport the mesh between stationary proxies"), Travel <= Defaults.CaptureCorrectionSpeed * Dt + .01);
		};
		auto Grip = [&](AActor* Car, double X)
		{
			Sequence += 2;
			Start.ServerSeconds = W->GetTimeSeconds() - .04;
			Start.Position = FVector(X,0,0);
			Start.Velocity = FVector::ZeroVector;
			FHALBallPresentationTestAccess::Capture(*Ball, *Car, Sequence, Start);
			Sample.Holder = Car;
			Sample.StateSequence = Sequence;
			Sample.PhysicsFrame += 10;
			Sample.ServerPublishSeconds = W->GetTimeSeconds();
			Sample.Position = FVector(200,0,0);
		};
		Grip(Other, -300.);
		Step();
		TestEqual(TEXT("State alone bridges to the new world anchor"), Display->GetVisualMode(), EHALBallVisualMode::Capture);
		FHALBallPresentationTestAccess::Receive(Display, Sample);
		Step();
		const auto Superseded = Sample;
		Grip(Holder, 350.);
		FHALBallPresentationTestAccess::Receive(Display, Sample);
		FHALBallPresentationTestAccess::Receive(Display, Superseded);
		for (int32 I=0; I<Hz/4; ++I) { Step(); }
		TestTrue(TEXT("A superseding grip converges to its own car"), Display->GetDisplayedRootPose().GetLocation().Equals(FVector(200,0,0), .01));
		Holder->SetActorRotation(FRotator(0,90,0));
		FHALBallPresentationTestAccess::Tick(Display, Dt);
		TestTrue(TEXT("Settled grip follows an abrupt turn immediately"), Display->GetDisplayedRootPose().GetLocation().Equals(FVector(0,200,0), .01));
		Holder->SetActorRotation(FRotator::ZeroRotator);
		FHALBallPresentationTestAccess::Tick(Display, Dt);
		TestTrue(TEXT("Grip corrections never move the physics root"), Ball->GetActorLocation().Equals(Root));
	}
	const FVector BeforeDrop = Display->GetDisplayedRootPose().GetLocation();
	FHALBallFlightSample Drop;
	Drop.Segment = 1; Drop.StateSequence = ++Sequence; Drop.ServerSeconds = W->GetTimeSeconds();
	Drop.bFreeFlight = true;
	Drop.Position = BeforeDrop + FVector(0,350,0); Drop.Velocity = FVector(800,0,0);
	FHALBallPresentationTestAccess::Flight(Display, Drop);
	for (int32 I=0; I<2; ++I)
	{
		// The first RPC arrives while this client still sees the old Controlled snapshot.
		if (I == 1) { FHALBallPresentationTestAccess::State(Ball, EBasicBallState::Free, Sequence, nullptr); }
		const FVector Previous = Display->GetDisplayedRootPose().GetLocation();
		FHALBallPresentationTestAccess::Tick(Display, 1.f / 60.f);
		TestEqual(TEXT("A hard drop enters fast free flight"), Display->GetVisualMode(), EHALBallVisualMode::Flight);
		const double Travel = FVector::Dist(Previous, Display->GetDisplayedRootPose().GetLocation());
		TestTrue(TEXT("A brief free flight continues from the visible grip"), Travel > 0. && Travel <= (Defaults.CaptureCorrectionSpeed + Drop.Velocity.Size()) / 60. + .01);
	}
	W->DestroyWorld(false); GEngine->DestroyWorldContext(W);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBallRelativeMathTest,"HAL.FutureCreation.Ball.RelativePoseContract",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALBallRelativeMathTest::RunTest(const FString&)
{
	FHALBallPresentationConfig Config; FString Error; TestTrue(TEXT("Default presentation config valid"),Config.Validate(Error));
	Config.SendRateHz=std::numeric_limits<float>::quiet_NaN(); TestFalse(TEXT("Nonfinite presentation rate rejected"),Config.Validate(Error));
	Config={}; Config.CaptureCorrectionSpeed=0.f; TestFalse(TEXT("A zero grip correction speed would stall handoffs"),Config.Validate(Error));
	Config={}; Config.MaximumExtrapolationSeconds=.2f; Config.StaleSeconds=.1f;
	TestFalse(TEXT("Extrapolation cannot outlive stale timeout"),Config.Validate(Error));
	const FTransform Holder(FRotator(0,90,0),FVector(1000,2000,0),FVector(3));
	const FTransform Relative(FRotator(0,0,40),FVector(200,0,20));
	const auto World=HALBallPresentation::Compose(Holder,Relative);
	TestTrue(TEXT("Vehicle turn immediately rotates the cm offset, without applying body scale twice"),World.GetLocation().Equals(FVector(1000,2200,20),.001));
	FHALBallRelativePose Older; Older.StateSequence=3; Older.PhysicsFrame=100;
	auto Newer=Older; Newer.PhysicsFrame=101;
	TestTrue(TEXT("New physics sample accepted"),Newer.IsNewerThan(Older));
	TestFalse(TEXT("Duplicate sample rejected"),Older.IsNewerThan(Older));
	Older.StateSequence=2; Older.PhysicsFrame=10000; TestFalse(TEXT("Old holder epoch cannot win with newer frame"),Older.IsNewerThan(Newer));
	Newer.StateSequence=1; Older.StateSequence=MAX_uint32; TestTrue(TEXT("Nonzero sequence wrap handled"),Newer.IsNewerThan(Older));
	FHALBallRelativePose Motion; Motion.Position=FVector(200,0,0); Motion.LinearVelocity=FVector(100,0,0); Motion.AngularVelocity=FVector(0,0,PI);
	const auto Predicted=HALBallPresentation::Extrapolate(Motion,10,.1f);
	TestTrue(TEXT("Long stall extrapolation is bounded to 10cm"),Predicted.GetLocation().Equals(FVector(210,0,0),.001));
	TestTrue(TEXT("Authoritative angular motion keeps ball rolling"),FMath::IsNearlyEqual(Predicted.Rotator().Yaw,18.,.01));
	TestTrue(TEXT("Negative age cannot rewind the sample"),HALBallPresentation::Extrapolate(Motion,-1,.1f).GetLocation().Equals(Motion.Position));
	FHALBallFlightSample First; First.Segment=MAX_uint32; First.ServerSeconds=12.;
	auto Bounce=First; Bounce.Segment=1;
	TestTrue(TEXT("Two impacts in one frame remain ordered across wrap"),Bounce.IsNewerThan(First));
	TestFalse(TEXT("Late pre-bounce packet rejected"),First.IsNewerThan(Bounce));
	TestFalse(TEXT("RPC and property for the same sample deduplicate"),Bounce.IsNewerThan(Bounce));
	auto Advance=Bounce; Advance.ServerSeconds+=.04;
	TestTrue(TEXT("New periodic point in the same flight accepted"),Advance.IsNewerThan(Bounce));
	FHALBallFlightSample Decoded;
	for (bool bFree : {true, false})
	{
		Advance.bFreeFlight = bFree;
		FBitWriter Bits(512, true);
		bool bWrote = false, bRead = false;
		Advance.NetSerialize(Bits, nullptr, bWrote);
		FBitReader Reader(Bits.GetData(), Bits.GetNumBits());
		Decoded.NetSerialize(Reader, nullptr, bRead);
		TestTrue(TEXT("Loose impacts and shots remain distinct across the wire"), bWrote && bRead
			&& Decoded.bFreeFlight == bFree && !Decoded.IsGuided() && Decoded.Segment == Advance.Segment);
	}
	Advance.ServerSeconds=std::numeric_limits<double>::quiet_NaN();
	TestFalse(TEXT("Nonfinite flight clock rejected"),Advance.IsNewerThan(Bounce));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALGuidedFlightPresentationTest,"HAL.FutureCreation.SpecialBall.Homing.NetworkPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALGuidedFlightPresentationTest::RunTest(const FString&)
{
	const auto Options = UWorld::InitializationValues().CreatePhysicsScene(true).CreateNavigation(false)
		.CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Options);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameState(World->SpawnActor<AGameStateBase>());
	auto* Missile = World->SpawnActor<AHALHomingBall>();
	Missile->PreInitializeComponents();
	Missile->DispatchBeginPlay();
	Missile->SetRole(ROLE_SimulatedProxy);
	FHALBallPresentationTestAccess::State(Missile, EBasicBallState::Launched, 2, nullptr);
	auto* Display = Missile->GetBallPresentation();
	World->TimeSeconds = 4.;
	FHALBallFlightSample Sample;
	Sample.StateSequence = 2; Sample.Segment = 1; Sample.ServerSeconds = 3.9;
	Sample.Position = FVector(2400., 200., 50.);
	Sample.Velocity = FVector(Missile->GetHomingType()->InitialSpeed, 0., 0.);
	Sample.GuidanceAge = 0.f; Sample.RemainingTurnDegrees = -7.f;
	FBitWriter Bits(512, true); bool bWrote = false, bRead = false;
	Sample.NetSerialize(Bits, nullptr, bWrote);
	FBitReader Reader(Bits.GetData(), Bits.GetNumBits());
	FHALBallFlightSample Received;
	Received.NetSerialize(Reader, nullptr, bRead);
	TestTrue(TEXT("Turn, speed, position and flight age arrive together"), bWrote && bRead && Received.IsGuided()
		&& Received.RemainingTurnDegrees == -7.f && Received.GuidanceAge == 0.f
		&& Received.Position.Equals(Sample.Position, .1) && Received.Velocity.Equals(Sample.Velocity, .1));
	const FVector BodyPosition = Missile->GetActorLocation();
	const FVector BodyVelocity = Missile->GetPhysicsRoot()->GetPhysicsLinearVelocity();
	auto Show = [&](const FHALBallFlightSample& S)
	{
		Display->ReceiveFlight(S);
		FHALBallPresentationTestAccess::Tick(Display, 1.f / 60);
		return Display->GetDisplayedRootPose().GetLocation();
	};
	const FVector Turn = Show(Received);
	TestTrue(TEXT("Exhaust starts from the first displayed flight even before the lock reference arrives"), Missile->IsActorTickEnabled());
	TestTrue(TEXT("The curved mesh advances and stops turning at the confirmed bearing"), Turn.X > Sample.Position.X && Turn.Y < Sample.Position.Y
		&& FMath::IsNearlyEqual(Missile->GetVisualFacingDirection().Rotation().Yaw, -7., .1));
	TestTrue(TEXT("A guidance sample cannot move the simulated body"), Missile->GetActorLocation().Equals(BodyPosition)
		&& Missile->GetPhysicsRoot()->GetPhysicsLinearVelocity().Equals(BodyVelocity));
	FHALBallFlightSample Exit = Sample;
	Exit.Segment = 2; Exit.Position.Y += 10000.; Exit.RemainingTurnDegrees = 0.f;
	Show(Exit); Display->ResetPortalDisplay(1);
	const FVector AfterLateEntry = Show(Sample);
	TestTrue(TEXT("A late entrance sample cannot pull the mesh back through a portal"), AfterLateEntry.Y >= Exit.Position.Y - .1);
	FHALBallFlightSample Stop = Exit;
	Stop.Segment = 3; Stop.Position.X += 60.; Stop.Velocity = FVector::ZeroVector;
	Show(Stop);
	TestTrue(TEXT("The terminal sample supersedes in-flight updates"), Show(Exit).Equals(Stop.Position, .1));
	FHALBallPresentationTestAccess::AgeFlightReceipt(*Display, 1.);
	TestTrue(TEXT("A delayed destruction holds the impact point with the exhaust off"),
		Show(Exit).Equals(Stop.Position, .1) && Display->GetVisualMode() == EHALBallVisualMode::Flight && !Missile->IsActorTickEnabled());
	World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBallFlightExpiryTest,"HAL.FutureCreation.Ball.FlightExpiryAndRecovery",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALBallFlightExpiryTest::RunTest(const FString&)
{
	const auto Options = UWorld::InitializationValues().CreatePhysicsScene(true).CreateNavigation(false)
		.CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false);
	auto* W = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Options);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(W);
	W->SetGameState(W->SpawnActor<AGameStateBase>());
	auto* Ball = W->SpawnActor<ABasicBallActor>();
	Ball->DispatchBeginPlay();
	Ball->SetRole(ROLE_SimulatedProxy);
	auto* View = Ball->GetBallPresentation();
	FHALBallPresentationConfig Config;
	View->Configure(Config);
	W->TimeSeconds = 8.;
	View->PrioritizeTransition(8.);
	TestTrue(TEXT("Final state stays prioritized after the shot"), View->HasMotionPriority(8.1));
	TestFalse(TEXT("A settled ball returns to normal priority"), View->HasMotionPriority(8. + Config.PriorityTailSeconds + .01));
	auto Step = [&]() { FHALBallPresentationTestAccess::Tick(View, .016f); };
	// The turn notification precedes the actor state. Never move the simulated body in this case.
	FHALBallFlightSample Sample;
	Sample.StateSequence = 1; Sample.Segment = 21; Sample.ServerSeconds = 7.85;
	Sample.Position = FVector(0, 0, 400); Sample.Velocity = FVector(1000, 0, 0);
	Ball->SetActorLocation(FVector(145, 0, 389), false, nullptr, ETeleportType::TeleportPhysics);
	View->ReceiveFlight(Sample); Step();
	TestEqual(TEXT("An in-budget sample projects immediately"), View->GetVisualMode(), EHALBallVisualMode::Flight);
	const double Before = View->GetDisplayedRootPose().GetLocation().X;
	Ball->SetActorLocation(FVector(160, 0, 389), false, nullptr, ETeleportType::TeleportPhysics);
	FHALBallPresentationTestAccess::AgeFlightReceipt(*View, .075);
	Step();
	TestEqual(TEXT("150 ms transit plus 75 ms display time exhausts a 200 ms projection"), View->GetVisualMode(), EHALBallVisualMode::FlightHandoff);
	TestTrue(TEXT("The first handoff frame follows a moving root"), View->GetDisplayedRootPose().GetLocation().X > Before);
	for (int32 I=0; I<10; ++I) { Step(); }
	W->TimeSeconds = 8.5;
	Sample.ServerSeconds = 8.164;
	Sample.Position.X = -200;
	View->ReceiveFlight(Sample); Step();
	TestEqual(TEXT("A later timestamp from a retired flight cannot rewind physics"), View->GetVisualMode(), EHALBallVisualMode::Physics);
	TestTrue(TEXT("The stale sample leaves the visible ball on the root"), View->GetDisplayedRootPose().GetLocation().Equals(Ball->GetActorLocation(), .1));
	Sample.ServerSeconds = 8.48; Sample.Position.X = 240;
	View->ReceiveFlight(Sample); Step();
	TestEqual(TEXT("A fresh point can recover the same segment after a gap"), View->GetVisualMode(), EHALBallVisualMode::Flight);
	const double Recovered = View->GetDisplayedRootPose().GetLocation().X;
	TestTrue(TEXT("Recovery closes the gap without a full-frame snap"), Recovered > 160. && Recovered < 200.);
	Sample.Segment++; Sample.ServerSeconds = 8.49; Sample.Position.X = 250; Sample.Velocity.X = -1000;
	View->ReceiveFlight(Sample); Step();
	TestTrue(TEXT("A new authoritative bounce changes direction immediately"), View->GetDisplayedVelocity().X < 0. && View->GetDisplayedRootPose().GetLocation().X > 210.);
	TestTrue(TEXT("An unconfirmed proxy body was never repositioned"), Ball->GetActorLocation().Equals(FVector(160, 0, 389), .1));
	W->DestroyWorld(false); GEngine->DestroyWorldContext(W);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALBallRelativeLifecycleTest,"HAL.FutureCreation.Ball.RelativeVisualLifecycleAndPhysicsIsolation",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALBallRelativeLifecycleTest::RunTest(const FString&)
{
	FScopedHALLegacyCombatTestRules Legacy;
	const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
	auto* W=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(W);
	auto* Holder=W->SpawnActor<AActor>(); auto* Anchor=NewObject<USphereComponent>(Holder);
	Holder->AddInstanceComponent(Anchor); Holder->SetRootComponent(Anchor); Anchor->SetCollisionEnabled(ECollisionEnabled::NoCollision); Anchor->RegisterComponent();
	auto* B=W->SpawnActor<ABasicBallActor>(); B->GetVisualMesh()->SetRelativeLocation(FVector(5,0,0));
	B->DispatchBeginPlay(); B->SetRole(ROLE_SimulatedProxy);
	auto* C=B->FindComponentByClass<UHALBallPresentationComponent>();
	if (!TestNotNull(TEXT("Native component available on ball"),C)) { W->DestroyWorld(false); GEngine->DestroyWorldContext(W); return false; }
	FHALBallPresentationConfig Config; Config.RelativeBlendSeconds=0; C->Configure(Config);
	const auto CollisionMode=B->GetPhysicsRoot()->GetCollisionEnabled(); const auto Responses=B->GetPhysicsRoot()->GetCollisionResponseToChannels();
	const auto PriorityFromSide = [&]() {
		return B->GetNetPriority(FVector(3000,0,0), FVector::ForwardVector, nullptr, Holder, nullptr, .1f, false);
	};
	const float FreePriority = PriorityFromSide();
	FHALBallPresentationTestAccess::State(B,EBasicBallState::Controlled,1,Holder);
	TestTrue(TEXT("A held ball gets scheduling priority even away from the viewer"),PriorityFromSide() > FreePriority);
	FHALBallRelativePose Pose; Pose.Holder=Holder; Pose.StateSequence=1; Pose.PhysicsFrame=50; Pose.Position=FVector(200,0,0);
	FHALBallPresentationTestAccess::Receive(C,Pose);
	for (int I=0;I<12;++I) { FHALBallPresentationTestAccess::Tick(C,.02f); }
	const auto PhysicsBefore=B->GetActorTransform(); const auto V=B->GetPhysicsRoot()->GetPhysicsLinearVelocity();
	Holder->SetActorLocationAndRotation(FVector(1000,0,0),FRotator(0,90,0));
	FHALBallPresentationTestAccess::Tick(C,.02f);
	TestEqual(TEXT("Relative mode active"),C->GetVisualMode(),EHALBallVisualMode::Relative);
	TestTrue(TEXT("Visible mesh follows turn/translation immediately, including authored offset"),B->GetVisualMesh()->GetComponentLocation().Equals(FVector(1000,205,0),.01));
	TestTrue(TEXT("Physics root not moved to local car"),B->GetActorTransform().Equals(PhysicsBefore));
	TestTrue(TEXT("No client velocity/impulse added"),B->GetPhysicsRoot()->GetPhysicsLinearVelocity().Equals(V));
	TestTrue(TEXT("Controlled Chaos state alive"),B->GetPhysicsRoot()->IsSimulatingPhysics());
	TestEqual(TEXT("Collision mode preserved"),B->GetPhysicsRoot()->GetCollisionEnabled(),CollisionMode);
	TestEqual(TEXT("Vehicle response stays ignored"),B->GetPhysicsRoot()->GetCollisionResponseToChannel(ECC_Pawn),ECR_Ignore);
	// A stale epoch with a large frame cannot take ownership of the visible ball.
	auto Stale=Pose; Stale.StateSequence=MAX_uint32; Stale.PhysicsFrame=9999; Stale.Position=FVector(1500,0,0);
	FHALBallPresentationTestAccess::Receive(C,Stale); FHALBallPresentationTestAccess::Tick(C,.02f);
	TestTrue(TEXT("Old sample cannot drag the ball away"),B->GetVisualMesh()->GetComponentLocation().Equals(FVector(1000,205,0),.01));
	const auto BeforeRelease=B->GetVisualMesh()->GetComponentLocation();
	FHALBallPresentationTestAccess::State(B,EBasicBallState::Launched,2,nullptr);
	TestEqual(TEXT("Ordinary priority after launch on a new channel"),PriorityFromSide(),FreePriority);
	FHALBallPresentationTestAccess::Tick(C,.02f);
	TestTrue(TEXT("State handoff starts at last visible world pose"),B->GetVisualMesh()->GetComponentLocation().Equals(BeforeRelease,.01));
	for (int I=0;I<15;++I) { FHALBallPresentationTestAccess::Tick(C,.02f); }
	TestEqual(TEXT("Handoff returns to PI within configured bound"),C->GetVisualMode(),EHALBallVisualMode::Physics);
	TestFalse(TEXT("Authored relative attachment restored"),B->GetVisualMesh()->IsUsingAbsoluteLocation());
	TestTrue(TEXT("Authored visual offset restored"),B->GetVisualMesh()->GetRelativeLocation().Equals(FVector(5,0,0)));
	TestTrue(TEXT("Leaving Controlled restores collision responses"),B->GetPhysicsRoot()->GetCollisionResponseToChannels()==Responses);
	TestTrue(TEXT("Leaving Controlled restores gravity"),B->GetPhysicsRoot()->IsGravityEnabled());
	FHALBallPresentationTestAccess::State(B,EBasicBallState::Controlled,3,Holder);
	Pose.StateSequence=3; Pose.PhysicsFrame=80; FHALBallPresentationTestAccess::Receive(C,Pose);
	for (int I=0;I<12;++I) { FHALBallPresentationTestAccess::Tick(C,.02f); }

	auto Tick = [&]() { FHALBallPresentationTestAccess::Tick(C,.02f); };
	auto ReceiveFresh = [&]() {
		++Pose.PhysicsFrame;
		Pose.ServerPublishSeconds = W->GetTimeSeconds();
		FHALBallPresentationTestAccess::Receive(C,Pose);
	};
	W->TimeSeconds += Config.StaleSeconds + .05f;
	FHALBallPresentationTestAccess::Receive(C,Pose); // Duplicate packets cannot renew the sample.
	Holder->SetActorLocationAndRotation(FVector(-150,400,0),FRotator(0,180,0));
	Tick();
	TestEqual(TEXT("Short sample gap holds the existing possession"),C->GetVisualMode(),EHALBallVisualMode::RelativeHold);
	const FTransform HeldPose = C->GetDisplayedRootPose();
	TestTrue(TEXT("During the gap the offset follows the turning car"),HeldPose.GetLocation().Equals(FVector(-350,400,0),.01));

	Pose.Position.X += 60;
	ReceiveFresh();
	Tick();
	TestEqual(TEXT("Fresh sample resumes relative presentation"),C->GetVisualMode(),EHALBallVisualMode::Relative);
	TestTrue(TEXT("Recovery starts where the ball was visible, even with normal smoothing off"),C->GetDisplayedRootPose().Equals(HeldPose,.01));
	Holder->SetActorRotation(FRotator(0,90,0));
	for (int I=0; I<3; ++I) { Tick(); }
	const FVector MidRecovery = Holder->GetActorTransform().InverseTransformPositionNoScale(C->GetDisplayedRootPose().GetLocation());
	TestTrue(TEXT("Recovery interpolates in the turning holder's frame"),MidRecovery.X > 200 && MidRecovery.X < 260 && FMath::IsNearlyZero(MidRecovery.Y,.01));
	for (int I=0; I<12; ++I) { Tick(); }
	TestTrue(TEXT("Recovery reaches the new authoritative offset"),C->GetDisplayedRootPose().GetLocation().Equals(FVector(-150,660,0),.01));

	W->TimeSeconds += Config.StaleSeconds + .05f;
	Tick();
	FHALBallPresentationTestAccess::State(B,EBasicBallState::Free,4,nullptr);
	Tick();
	TestEqual(TEXT("Confirmed drop exits a held offset on the first update"),C->GetVisualMode(),EHALBallVisualMode::Handoff);
	for (int I=0; I<10; ++I) { Tick(); }
	TestEqual(TEXT("Dropped ball returns to physics"),C->GetVisualMode(),EHALBallVisualMode::Physics);
	FHALBallPresentationTestAccess::State(B,EBasicBallState::Controlled,5,Holder);
	Tick();
	TestEqual(TEXT("Recapture cannot reuse the preceding possession"),C->GetVisualMode(),EHALBallVisualMode::Physics);
	Pose.StateSequence = 5;
	++Pose.PhysicsFrame; // Correct new epoch but already old when delivered.
	FHALBallPresentationTestAccess::Receive(C,Pose);
	Tick();
	TestEqual(TEXT("An old first sample cannot establish a hold"),C->GetVisualMode(),EHALBallVisualMode::Physics);
	ReceiveFresh();
	for (int I=0; I<10; ++I) { Tick(); }
	W->TimeSeconds += 2.f * Config.StaleSeconds + .05f;
	for (int I=0; I<10; ++I) { Tick(); }
	TestEqual(TEXT("Long silence returns to physics after the bounded hold"),C->GetVisualMode(),EHALBallVisualMode::Physics);
	ReceiveFresh();
	for (int I=0; I<10; ++I) { Tick(); }
	TestEqual(TEXT("Fresh data rebinds after the long outage"),C->GetVisualMode(),EHALBallVisualMode::Relative);
	W->TimeSeconds += Config.StaleSeconds + .05f;
	Tick();
	auto* NextHolder=W->SpawnActor<AActor>();
	auto* NextAnchor=NewObject<USceneComponent>(NextHolder);
	NextHolder->AddInstanceComponent(NextAnchor); NextHolder->SetRootComponent(NextAnchor); NextAnchor->RegisterComponent();
	NextHolder->SetActorLocation(FVector(600,800,0));
	FHALBallPresentationTestAccess::State(B,EBasicBallState::Controlled,6,NextHolder);
	Tick();
	TestEqual(TEXT("A holder switch ends the previous hold before the new pose arrives"),C->GetVisualMode(),EHALBallVisualMode::Handoff);
	ReceiveFresh(); // A delayed packet from the first holder.
	Tick();
	TestEqual(TEXT("Late data from the previous holder cannot resume the hold"),C->GetVisualMode(),EHALBallVisualMode::Handoff);
	Pose.StateSequence=6; Pose.Holder=NextHolder;
	ReceiveFresh();
	for (int I=0; I<10; ++I) { Tick(); }
	TestTrue(TEXT("The next holder uses its own offset"),C->GetDisplayedRootPose().GetLocation().Equals(FVector(860,800,0),.01));
	W->TimeSeconds += Config.StaleSeconds + .05f;
	Tick();
	NextHolder->Destroy();
	for (int I=0;I<15;++I) { FHALBallPresentationTestAccess::Tick(C,.02f); }
	TestEqual(TEXT("Holder destruction cannot leave absolute visual stuck"),C->GetVisualMode(),EHALBallVisualMode::Physics);
	// The launch event may beat possession replication; it can move only the displayed mesh until release is confirmed.
	FHALBallPresentationTestAccess::State(B,EBasicBallState::Controlled,7,Holder);
	const FVector HeldCenter=B->GetActorLocation();
	FHALBallFlightSample Flight; Flight.Segment=11; Flight.StateSequence=8; Flight.ServerSeconds=W->GetTimeSeconds();
	Flight.Position=HeldCenter+FVector(130,0,0); Flight.Velocity=FVector(2000,0,0);
	FHALBallPresentationTestAccess::Flight(C,Flight); Tick();
	TestEqual(TEXT("Flight event precedes replicated release"),C->GetVisualMode(),EHALBallVisualMode::Flight);
	TestTrue(TEXT("Early event leaves held sphere where it was"),B->GetActorLocation().Equals(HeldCenter,.01));
	TestTrue(TEXT("Early event advances displayed mesh"),C->GetDisplayedRootPose().GetLocation().X>=HeldCenter.X+120.);
	C->ResetPortalDisplay(11); Flight.ServerSeconds+=.05;
	FHALBallPresentationTestAccess::Flight(C,Flight); Tick();
	TestEqual(TEXT("Delayed sample from portal entrance stays retired"),C->GetVisualMode(),EHALBallVisualMode::Physics);
	Flight.Segment=12; FHALBallPresentationTestAccess::Flight(C,Flight); Tick();
	C->ResetPortalDisplay(11); Tick();
	TestEqual(TEXT("Late portal confirmation preserves exit-side flight"),C->GetVisualMode(),EHALBallVisualMode::Flight);
	FHALBallPresentationTestAccess::State(B,EBasicBallState::Controlled,9,Holder); Tick();
	TestTrue(TEXT("A new possession supersedes delayed flight"),C->GetVisualMode()!=EHALBallVisualMode::Flight);
	FHALBallPresentationTestAccess::SetRequest(C,23);
	C->ResolveLocalShot(22,false,{});
	TestEqual(TEXT("Rejection from an older press cannot cancel a new shot"),FHALBallPresentationTestAccess::Request(C),23u);
	C->ResolveLocalShot(23,false,{});
	TestEqual(TEXT("Matching rejection ends the tentative trajectory"),FHALBallPresentationTestAccess::Request(C),0u);
	TestEqual(TEXT("A rejected prediction does not change gameplay possession"),B->GetControlledBy(),Holder);

	auto* Wall=W->SpawnActor<AActor>();
	auto* Box=NewObject<UBoxComponent>(Wall); Wall->AddInstanceComponent(Box); Wall->SetRootComponent(Box);
	Box->SetBoxExtent(FVector(10,300,300)); Box->SetCollisionProfileName(TEXT("BlockAll"));
	Box->SetWorldLocation(FVector(5250,0,1500)); Box->RegisterComponent();
	Flight.Position=FVector(5000,0,1500); Flight.Velocity=FVector(5000,0,0);
	bool bClipped=false;
	const FVector Blocked=FHALBallPresentationTestAccess::Project(C,Flight,bClipped);
	TestTrue(TEXT("50 m/s extrapolation stops the sphere at the near wall face"),bClipped && Blocked.X>5100 && Blocked.X<=5241-B->GetPhysicsRoot()->GetScaledSphereRadius());
	W->DestroyWorld(false); GEngine->DestroyWorldContext(W);
	return true;
}
#endif
