#include "HALVehicleTestGameMode.h"

#include "HALVehicleTestPlayerController.h"
#include "HALMatchGameState.h"
#include "HALPlayerState.h"
#include "HALAbilitySystemComponent.h"
#include "HALVehicleLifecycleTypes.h"
#include "TestVehiclePawn.h"
#include "PassiveTestVehicle.h"
#include "HALSkillTestDummy.h"
#include "VehicleDefinition.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "ArcadeVehicleMovementComponent.h"
#include "HALHealthAttributeSet.h"
#include "HALRoomComponent.h"
#include "HAL/IConsoleManager.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Console.h"
#include "Engine/GameViewportClient.h"
#include "TimerManager.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogHALVehicleTest, Log, All);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
namespace
{
	constexpr float AirborneLeadSeconds = .20f;

	void FrameTestLaunch(AHALVehicleTestPlayerController& PC, const ATestVehiclePawn& Car,
		const FVehicleImpactAction& Launch, const UHALVehicleRecallStyle& Style)
	{
		auto* Camera = PC.IsObservationCameraActive() ? PC.GetObservationCamera() : nullptr;
		const auto* Body = Cast<UPrimitiveComponent>(Car.GetRootComponent());
		if (!Camera || !Body) { return; }
		PC.FinishCameraNavigation();

		// Keep the chosen side angle. Fit the car and its upcoming arc into the vertical field of view.
		const FVector Velocity = Body->GetPhysicsLinearVelocity();
		const double Duration = AirborneLeadSeconds + Style.ImpactLead + Style.ScanSeconds;
		const double UpSpeed = FMath::Max(Velocity.Z, double(Launch.MinimumUpwardSpeed));
		const double Gravity = FMath::Abs(double(Car.GetWorld()->GetGravityZ()));
		const double PeakTime = FMath::Min(Duration, UpSpeed / FMath::Max(1., Gravity));
		FVector HalfTravel = (Velocity + Launch.DeltaVelocity) * (.5 * Duration);
		HalfTravel.Z = .5 * PeakTime * (UpSpeed - .5 * Gravity * PeakTime);
		int32 Width = 0, Height = 0;
		PC.GetViewportSize(Width, Height);
		const double Aspect = Width > 0 && Height > 0 ? double(Width) / Height : 16. / 9.;
		const double HalfFov = FMath::DegreesToRadians(Camera->GetCameraComponent()->FieldOfView * .5);
		const double FitAngle = FMath::Atan(FMath::Tan(HalfFov) / FMath::Max(1., Aspect));
		const double Radius = Body->Bounds.SphereRadius + HalfTravel.Size();
		const double Distance = FMath::Max(FVector::Dist(Camera->GetActorLocation(), Body->Bounds.Origin), Radius / FMath::Sin(FitAngle));
		Camera->SetActorLocation(Body->Bounds.Origin + HalfTravel - Camera->GetActorForwardVector() * Distance);
	}

	FAutoConsoleCommandWithWorld TestAirKO(TEXT("hal.TestAirKO"),
		TEXT("Launch your own car, recall it mid-roll, then respawn the same model in the solo vehicle test."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			auto* Mode = World && World->IsGameWorld() ? World->GetAuthGameMode<AHALVehicleTestGameMode>() : nullptr;
			if (Mode) { Mode->PreviewAirKnockout(); }
			else { UE_LOG(LogHALVehicleTest, Display, TEXT("hal.TestAirKO requires Play in a local vehicle test such as Fred_TestScene.")); }
		}), ECVF_Cheat);
}

void AHALVehicleTestGameMode::PreviewAirKnockout()
{
	if (GetWorldTimerManager().TimerExists(AirKnockoutTimer)) { return; }
	auto* PC = TestController.Get();
	auto* Car = PC ? PC->GetPawn<ATestVehiclePawn>() : nullptr;
	auto* PS = PC ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
	auto* State = GetGameState<AHALMatchGameState>();
	auto* Move = Car ? Car->FindComponentByClass<UArcadeVehicleMovementComponent>() : nullptr;
	if (!HasAuthority() || !PC || !PC->IsLocalController() || !Move || !PS || !State || !State->GetRecallStyle()
		|| !Car->IsConfigurationValid() || !PS->GetHALAbilitySystemComponent()->IsHealthInitialized())
	{
		UE_LOG(LogHALVehicleTest, Display, TEXT("hal.TestAirKO: wait for the local test vehicle and its recall style to load."));
		return;
	}

	const FVector Forward = FRotator(0., Car->GetActorRotation().Yaw, 0.).Vector();
	const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
	FVehicleImpactAction Launch;
	Launch.EventSequence = PS->GetVehicleLifecycle().ChangeSerial;
	Launch.DeltaVelocity = Right * 340. + Forward * 100.; // cm/s, side hit with a little carry
	Launch.bMinimumUpwardSpeed = true;
	Launch.MinimumUpwardSpeed = 720.f;
	Launch.bSetPlanarAngularVelocity = true;
	Launch.PlanarAngularVelocity = Forward * 5.6 + Right * 1.2; // rad/s, roll with some pitch
	if (!Move->QueueImpact(Launch))
	{
		UE_LOG(LogHALVehicleTest, Display, TEXT("hal.TestAirKO: the vehicle physics body is not ready yet."));
		return;
	}
	if (auto* Viewport = GetWorld()->GetGameViewport(); Viewport && Viewport->ViewportConsole && Viewport->ViewportConsole->ConsoleActive())
	{ Viewport->ViewportConsole->FakeGotoState(NAME_None); }

	FrameTestLaunch(*PC, *Car, Launch, *State->GetRecallStyle());
	// Let Chaos advance the actual pawn so the scan inherits this impact's airborne pose.
	GetWorldTimerManager().SetTimer(AirKnockoutTimer, FTimerDelegate::CreateUObject(this,
		&ThisClass::RecallAirborneTestCar, TWeakObjectPtr<ATestVehiclePawn>(Car)), AirborneLeadSeconds, false);
}

void AHALVehicleTestGameMode::RecallAirborneTestCar(TWeakObjectPtr<ATestVehiclePawn> LaunchedCar)
{
	auto* Car = LaunchedCar.Get();
	auto* PC = TestController.Get();
	auto* PS = PC ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
	auto* State = GetGameState<AHALMatchGameState>();
	if (!Car || !PS || !State || PC->GetPawn() != Car) { return; }

	// Fred normally keeps zero-HP cars drivable. Only this explicit local command forces a retirement.
	PS->GetHALAbilitySystemComponent()->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(), 0.f);
	const auto& Driver = PS->GetRoomData();
	const double ScanEnd = State->StartVehicleRecall(*Car, Driver.PlayerKey, State->GetRoom()->GetData().RoundId);
	if (ScanEnd < 0.)
	{
		UE_LOG(LogHALVehicleTest, Warning, TEXT("hal.TestAirKO: could not capture the car for the recall."));
		return;
	}

	const TSubclassOf<ATestVehiclePawn> Model = Car->GetClass();
	Car->RetireForVehicleTransition();
	PC->UnPossess();
	Car->Destroy();
	const float RespawnDelay = FMath::Max(0., ScanEnd - State->GetServerWorldTimeSeconds()) + .45f;
	GetWorldTimerManager().SetTimer(AirKnockoutTimer, FTimerDelegate::CreateWeakLambda(this, [this, Model]
	{
		auto* LocalPC = TestController.Get();
		if (LocalPC && !LocalPC->GetPawn()) { ChangeTestVehicle(LocalPC, Model); }
	}), RespawnDelay, false);
}
#endif

bool AHALVehicleTestGameMode::IsTestWorld(const UWorld* World)
{ return World && World->GetAuthGameMode<AHALVehicleTestGameMode>()!=nullptr; }

bool AHALVehicleTestGameMode::AllowsRecoveryAtZeroHP(const APawn* Pawn)
{
	const UWorld* World = Pawn ? Pawn->GetWorld() : nullptr;
	const auto* Mode = World ? World->GetAuthGameMode<AHALVehicleTestGameMode>() : nullptr;
	return Mode && Mode->TestController.IsValid() && Mode->TestController->GetPawn() == Pawn;
}

AHALVehicleTestGameMode::AHALVehicleTestGameMode()
{
	GameStateClass=AHALMatchGameState::StaticClass();
	PlayerStateClass=AHALPlayerState::StaticClass();
	PlayerControllerClass=AHALVehicleTestPlayerController::StaticClass();
	DefaultPawnClass=nullptr; // BP_VehicleTestGameMode selects the tuned Car_02 Blueprint.
	OpponentClass=AHALSkillTestDummy::StaticClass();
	bUseSeamlessTravel=false;
}

void AHALVehicleTestGameMode::InitGameState()
{
	Super::InitGameState();
	if (auto* State=GetGameState<AHALMatchGameState>()) { State->SetMatchPhase(EHALMatchPhase::Playing); }
	TestStatus=TEXT("Local test: Playing / no time limit");
}

void AHALVehicleTestGameMode::PreLogin(const FString& Options,const FString& Address,const FUniqueNetIdRepl& Id,FString& Error)
{
	Super::PreLogin(Options,Address,Id,Error);
	if (!Address.IsEmpty()) { Error=TEXT("SingleVehicleTest accepts only its local player. Use Play Standalone."); }
}

TArray<TSubclassOf<ATestVehiclePawn>> AHALVehicleTestGameMode::GetTestVehicleClasses() const
{
	TArray<TSubclassOf<ATestVehiclePawn>> Result;
	const auto Add=[&](UClass* Class)
	{
		if (Class && Class->IsChildOf(ATestVehiclePawn::StaticClass()) && !Class->IsChildOf(AHALSkillTestDummy::StaticClass())
			&& !Class->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists)) { Result.AddUnique(Class); }
	};
	Add(DefaultPawnClass);
	for (const auto& Class:TestVehicleClasses) { Add(Class); }
	return Result;
}

void AHALVehicleTestGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
	auto* PC=Cast<AHALVehicleTestPlayerController>(NewPlayer);
	if (!PC || (TestController.IsValid() && TestController.Get()!=PC))
	{
		TestStatus=TEXT("Use HALVehicleTestPlayerController and exactly one local player.");
		UE_LOG(LogHALVehicleTest,Error,TEXT("%s"),*TestStatus);
		return;
	}
	TestController=PC;
	ChangeTestVehicle(PC,DefaultPawnClass.Get());
}

bool AHALVehicleTestGameMode::ChangeTestVehicle(AHALVehicleTestPlayerController* PC,TSubclassOf<ATestVehiclePawn> Class)
{
	const auto Fail=[&](const FString& Reason)
	{ TestStatus=Reason; UE_LOG(LogHALVehicleTest,Warning,TEXT("%s"),*Reason); return false; };
	if (!HasAuthority() || !PC || PC->GetWorld()!=GetWorld() || !PC->IsLocalController()
		|| (TestController.IsValid() && TestController.Get()!=PC)) { return Fail(TEXT("Vehicle test requires its local authoritative player.")); }
	const auto Classes=GetTestVehicleClasses();
	if (!Class || !Classes.Contains(Class)) { return Fail(TEXT("Set Default Pawn Class to BP_VehiclePawn_Car_02; add alternatives to Test Vehicle Classes.")); }
	auto* PS=PC->GetPlayerState<AHALPlayerState>();
	if (!PS || PS->GetVehicleLifecycle().ChangeSerial==MAX_uint32) { return Fail(TEXT("HALPlayerState or a valid vehicle lifecycle serial is unavailable.")); }
	AActor* Start=FindPlayerStart(PC);
	if (!Start) { return Fail(TEXT("Add a PlayerStart to SingleVehicleTest.")); }
	const FTransform Pose(Start->GetActorRotation(),Start->GetActorLocation());
	auto* Next=GetWorld()->SpawnActorDeferred<ATestVehiclePawn>(Class,Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Next) { return Fail(TEXT("Could not spawn the selected vehicle.")); }
	Next->FinishSpawning(Pose);
	FHALVehicleLifecycleSeed Seed;
	FString Error;
	auto* Old=Cast<ATestVehiclePawn>(PC->GetPawn());
	if (!Next->GetLifecycleSeed(Seed) || !PS->ValidateVehicleAbilities(Next,Error,Old))
	{ Next->Destroy(); return Fail(TEXT("Selected vehicle configuration/abilities are invalid. ")+Error); }

	// Inspect the actual configured Chaos body. Copied test vehicles are retired after a successful swap.
	auto* Body=Cast<UPrimitiveComponent>(Next->GetRootComponent());
	FComponentQueryParams Params(SCENE_QUERY_STAT(HALVehicleTestSpawn),Next);
	for (TActorIterator<ATestVehiclePawn> It(GetWorld());It;++It) { if (!It->IsA<AHALSkillTestDummy>()) { Params.AddIgnoredActor(*It); } }
	for (TActorIterator<APassiveTestVehicle> It(GetWorld());It;++It) { Params.AddIgnoredActor(*It); }
	TArray<FOverlapResult> Hits;
	if (!Body || !Body->IsQueryCollisionEnabled()) { Next->Destroy(); return Fail(TEXT("Selected vehicle has no queryable physics body.")); }
	GetWorld()->ComponentOverlapMultiByChannel(Hits,Body,Body->GetComponentLocation(),Body->GetComponentQuat(),Body->GetCollisionObjectType(),Params);
	if (Hits.ContainsByPredicate([](const FOverlapResult& Hit){ return Hit.bBlockingHit; }))
	{ Next->Destroy(); return Fail(TEXT("PlayerStart is blocked. Raise it above the floor or clear surrounding geometry.")); }
	PC->FinishCameraNavigation();
	if (!PS->ChangeVehicleAvatar(Next,PS->GetVehicleLifecycle().ChangeSerial+1))
	{ Next->Destroy(); return Fail(TEXT("Vehicle lifecycle transition failed. Select again or restart Play; see Output Log.")); }
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	// A manual selection wins over both pending stages of a preview.
	GetWorldTimerManager().ClearTimer(AirKnockoutTimer);
#endif
	PC->StartSpot=Start;
	TestController=PC;
	TArray<AActor*> Retire;
	for (TActorIterator<ATestVehiclePawn> It(GetWorld());It;++It) { if (*It!=Next && !It->IsA<AHALSkillTestDummy>()) { It->RetireForVehicleTransition(); Retire.Add(*It); } }
	for (TActorIterator<APassiveTestVehicle> It(GetWorld());It;++It) { Retire.Add(*It); }
	for (auto* Actor:Retire) { Actor->Destroy(); }
	PC->RefreshTestView();
	TestStatus=FString::Printf(TEXT("Playing / %s / GAS ready / no time limit"),*Class->GetName());
	UE_LOG(LogHALVehicleTest,Log,TEXT("%s"),*TestStatus);
	return true;
}

AHALSkillTestDummy* AHALVehicleTestGameMode::GetOpponentVehicle() const
{ return IsValid(Opponent) && !Opponent->IsActorBeingDestroyed() ? Opponent.Get() : nullptr; }

void AHALVehicleTestGameMode::RemoveOpponentVehicle()
{
	if (auto* Old=GetOpponentVehicle()) { Old->Destroy(); }
	Opponent=nullptr;
	OpponentStatus=TEXT("none");
}

bool AHALVehicleTestGameMode::ChangeOpponentVehicle(AHALVehicleTestPlayerController* PC,TSubclassOf<ATestVehiclePawn> Class)
{
	// A refused change keeps whatever opponent is already on the floor.
	const auto Fail=[&](const FString& Reason)
	{ OpponentStatus=Reason; UE_LOG(LogHALVehicleTest,Warning,TEXT("Opponent: %s"),*Reason); return false; };
	if (!HasAuthority() || !PC || PC->GetWorld()!=GetWorld() || !PC->IsLocalController()
		|| (TestController.IsValid() && TestController.Get()!=PC)) { return Fail(TEXT("Vehicle test requires its local authoritative player.")); }
	if (!Class || !GetTestVehicleClasses().Contains(Class)) { return Fail(TEXT("Pick an opponent from the configured test vehicles.")); }
	UClass* SpawnClass=OpponentClass?OpponentClass.Get():AHALSkillTestDummy::StaticClass();
	// The opponent is the same car, not a copy of its numbers: it reads the chosen Blueprint's own Definition.
	const auto* Template=Class->GetDefaultObject<ATestVehiclePawn>();
	auto* Source=Template && Template->GetConfigurationSource()==EVehicleConfigurationSource::Definition
		?const_cast<UVehicleDefinition*>(Template->GetVehicleDefinition()):nullptr;
	if (!Source) { return Fail(FString::Printf(TEXT("%s has no Vehicle Definition to build an opponent from."),*Class->GetName())); }
	auto* Config=NewObject<UHALSkillTestDummyConfig>(this);
	Config->VehicleDefinition=Source;
	Config->Label=NSLOCTEXT("HALVehicleTest","Opponent","OPPONENT");
	FString Error;
	if (!Config->Validate(Error)) { return Fail(FString::Printf(TEXT("%s cannot be an opponent. %s"),*Class->GetName(),*Error)); }

	const APawn* Player=PC->GetPawn();
	const AActor* Anchor=Player?static_cast<const AActor*>(Player):FindPlayerStart(PC);
	if (!Anchor) { return Fail(TEXT("No player car or PlayerStart to place the opponent from.")); }
	FVector Forward=FVector::VectorPlaneProject(Anchor->GetActorForwardVector(),FVector::UpVector).GetSafeNormal();
	if (Forward.IsNearlyZero()) { Forward=FVector::ForwardVector; }
	const FTransform Pose((-Forward).Rotation(),Anchor->GetActorLocation()+Forward*OpponentSpawnDistanceCm+FVector::UpVector*OpponentSpawnLiftCm);
	auto* Next=GetWorld()->SpawnActorDeferred<AHALSkillTestDummy>(SpawnClass,Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Next) { return Fail(TEXT("Could not spawn the opponent.")); }
	Next->SetTestConfigForSpawn(Config);
	Next->FinishSpawning(Pose);
	if (!Next->IsConfigurationValid()) { Next->Destroy(); return Fail(FString::Printf(TEXT("%s failed its opponent configuration; see Output Log."),*Class->GetName())); }

	auto* Old=GetOpponentVehicle();
	auto* Body=Cast<UPrimitiveComponent>(Next->GetRootComponent());
	FComponentQueryParams Params(SCENE_QUERY_STAT(HALVehicleTestOpponent),Next);
	if (Old) { Params.AddIgnoredActor(Old); }
	TArray<FOverlapResult> Hits;
	if (!Body || !Body->IsQueryCollisionEnabled()) { Next->Destroy(); return Fail(TEXT("Opponent has no queryable physics body.")); }
	GetWorld()->ComponentOverlapMultiByChannel(Hits,Body,Body->GetComponentLocation(),Body->GetComponentQuat(),Body->GetCollisionObjectType(),Params);
	if (Hits.ContainsByPredicate([](const FOverlapResult& Hit){ return Hit.bBlockingHit; }))
	{ Next->Destroy(); return Fail(TEXT("No room ahead of your car. Turn toward open floor and apply again.")); }
	if (Old) { Old->Destroy(); }
	Opponent=Next;
	OpponentStatus=Class->GetName();
	OpponentStatus.RemoveFromEnd(TEXT("_C"));
	UE_LOG(LogHALVehicleTest,Log,TEXT("Opponent: %s"),*OpponentStatus);
	return true;
}
