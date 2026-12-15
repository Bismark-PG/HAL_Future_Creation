#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "HALLegacyCombatTestRules.h"
#include "../VehicleDefinition.h"
#include "../VehicleKnockbackSettings.h"
#include "../PassiveTestVehicle.h"
#include "../BasicBallActor.h"
#include "../TestVehiclePawn.h"
#include "../ArcadeVehicleMovementComponent.h"
#include "../BallControlComponent.h"
#include "../VehicleHealthComponent.h"
#include "../HALPlayerState.h"
#include "../CombatResolver.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"
#include "Camera/CameraComponent.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "EnhancedInputComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerState.h"
#include "UObject/UnrealType.h"
#include <limits>

namespace
{
	struct FConfigurationTestWorld
	{
		FScopedHALLegacyCombatTestRules LegacyRules;
		UWorld* World;
		FConfigurationTestWorld()
		{
			const UWorld::InitializationValues Values = UWorld::InitializationValues()
				.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
				.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false)
				.ShouldSimulatePhysics(false).EnableTraceCollision(true).SetTransactional(false);
			World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
				true, ERHIFeatureLevel::Num, &Values);
		}
		~FConfigurationTestWorld() { if (World) { World->DestroyWorld(false); } }
	};

	void SetDefinition(AActor* Actor, UObject* Definition)
	{
		const FEnumProperty* Source = FindFProperty<FEnumProperty>(Actor->GetClass(), TEXT("ConfigurationSource"));
		check(Source);
		Source->GetUnderlyingProperty()->SetIntPropertyValue(Source->ContainerPtrToValuePtr<void>(Actor),
			static_cast<uint64>(EVehicleConfigurationSource::Definition));
		const FObjectProperty* Reference = FindFProperty<FObjectProperty>(Actor->GetClass(), TEXT("Definition"));
		check(Reference);
		Reference->SetObjectPropertyValue_InContainer(Actor, Definition);
	}

	UVehicleDefinition* MakePassiveDefinition()
	{
		UVehicleDefinition* Definition = NewObject<UVehicleDefinition>();
		Definition->CollisionShape = EVehicleCollisionShape::Box;
		Definition->Visual.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		Definition->bReadyForUse = true;
		return Definition;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConfigurationValidationTest,
	"HAL.FutureCreation.Configuration.Validation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConfigurationValidationTest::RunTest(const FString& Parameters)
{
	FString Error;
	UVehicleDefinition* Definition = MakePassiveDefinition();
	TestTrue(TEXT("A complete passive box configuration is valid"), Definition->Validate(Error));
	Definition->bReadyForUse = false;
	TestFalse(TEXT("Unreviewed seed values cannot enter gameplay"), Definition->Validate(Error));
	Definition->bReadyForUse = true;
	Definition->Physics.Body.LinearDamping = std::numeric_limits<float>::quiet_NaN();
	TestFalse(TEXT("NaN cannot bypass editor ClampMin metadata"), Definition->Validate(Error));
	FArcadeVehicleConfig Movement;
	Movement.WallEscape.WallEscapeExitSpeed = Movement.WallEscape.WallEscapeEnterSpeed - 1;
	TestFalse(TEXT("Invalid wall escape hysteresis is rejected"), Movement.Validate(Error));
	FBallControlConfig Control;
	Control.Launch.MaxRecoilDeltaSpeed = Control.Launch.BaseRecoilDeltaSpeed - 1;
	TestFalse(TEXT("Recoil limits must agree"), Control.Validate(Error, Movement.Drive.MaxForwardSpeed));
	Control = FBallControlConfig();
	Control.Launch.LaunchSpeedAtMaxForwardSpeed = 5000.f;
	TestFalse(TEXT("A tuned shot needs a drive speed reference"), Control.Validate(Error, 0.f));
	Control.Launch.LaunchSpeedAtMaxForwardSpeed = Control.Launch.LaunchSpeedIncrement - 1.f;
	TestFalse(TEXT("Negative speed inheritance is rejected"), Control.Validate(Error, 2400.f));
	Control.Launch.LaunchSpeedAtMaxForwardSpeed = std::numeric_limits<float>::quiet_NaN();
	TestFalse(TEXT("Non-finite shot speed is rejected"), Control.Validate(Error, 2400.f));
	FVehicleKnockbackConfig Rules;
	Rules.HeavyImpactSpeedThreshold = Rules.MediumImpactSpeedThreshold - 1;
	TestFalse(TEXT("Invalid combat thresholds are rejected"), Rules.Validate(Error));
	UVehicleLocalConfig* Local = NewObject<UVehicleLocalConfig>();
	Local->bReadyForUse = true;
	TestFalse(TEXT("Ready alone cannot substitute for real input references"), Local->Validate(Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConfigurationLifecycleTest,
	"HAL.FutureCreation.Configuration.InitializationAndIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConfigurationLifecycleTest::RunTest(const FString& Parameters)
{
	FConfigurationTestWorld Fixture;
	if (!TestNotNull(TEXT("Transient world"), Fixture.World)) { return false; }
	UVehicleDefinition* Definition = MakePassiveDefinition();
	Definition->Health.Health.MaxHP = 150;
	Definition->Physics.Body.SetMassOverride(321, true);
	APassiveTestVehicle* First = Fixture.World->SpawnActor<APassiveTestVehicle>();
	APassiveTestVehicle* Second = Fixture.World->SpawnActor<APassiveTestVehicle>();
	SetDefinition(First, Definition);
	SetDefinition(Second, Definition);
	First->PreInitializeComponents();
	Second->PreInitializeComponents();
	First->DispatchBeginPlay();
	Second->DispatchBeginPlay();
	UVehicleHealthComponent* FirstHealth = First->FindComponentByClass<UVehicleHealthComponent>();
	UVehicleHealthComponent* SecondHealth = Second->FindComponentByClass<UVehicleHealthComponent>();
	TestTrue(TEXT("Valid definition is selected before gameplay"), First->IsConfigurationValid());
	TestEqual(TEXT("Health BeginPlay sees configured starting HP"), FirstHealth->GetCurrentHP(), 150.0f);
	UBoxComponent* Body = CastChecked<UBoxComponent>(First->GetRootComponent());
	TestTrue(TEXT("Actual Chaos body mass agrees with configuration"), FMath::IsNearlyEqual(Body->GetMass(), 321.0f, 0.1f));
	AActor* Source = Fixture.World->SpawnActor<AActor>();
	FVehicleHitContext Hit;
	Hit.SourceActor = Source;
	Hit.TargetActor = First;
	TestTrue(TEXT("Existing resolver applies damage"), FCombatResolver::ResolveVehicleHit(Hit, 25, 1).bResolved);
	TestEqual(TEXT("Damage changes only first instance"), FirstHealth->GetCurrentHP(), 125.0f);
	TestEqual(TEXT("Other vehicle retains independent HP"), SecondHealth->GetCurrentHP(), 150.0f);
	TestEqual(TEXT("Shared asset remains immutable"), Definition->Health.Health.MaxHP, 150.0f);
	TestFalse(TEXT("Applying base configuration after BeginPlay is forbidden"), FirstHealth->ApplyConfiguration(Definition->Health));
	TestEqual(TEXT("Rejected reapply does not reset damaged HP"), FirstHealth->GetCurrentHP(), 125.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConfigurationFailureTest,
	"HAL.FutureCreation.Configuration.NoFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConfigurationFailureTest::RunTest(const FString& Parameters)
{
	FConfigurationTestWorld Fixture;
	if (!TestNotNull(TEXT("Transient world"), Fixture.World)) { return false; }
	APassiveTestVehicle* Invalid = Fixture.World->SpawnActor<APassiveTestVehicle>();
	UVehicleDefinition* Definition = MakePassiveDefinition();
	Definition->BoxExtent = FVector(999);
	Definition->Health.Health.MaxHP = -1;
	SetDefinition(Invalid, Definition);
	AddExpectedError(TEXT("invalid passive VehicleDefinition"), EAutomationExpectedErrorFlags::Contains, 1);
	Invalid->PreInitializeComponents();
	TestFalse(TEXT("Invalid definition blocks gameplay"), Invalid->IsConfigurationValid());
	UBoxComponent* Body = CastChecked<UBoxComponent>(Invalid->GetRootComponent());
	TestTrue(TEXT("Whole definition validated before geometry changes"), Body->GetUnscaledBoxExtent().Equals(FVector(100, 70, 35)));
	TestFalse(TEXT("Invalid actor cannot simulate with fallback values"), Body->IsSimulatingPhysics());
	TestEqual(TEXT("Invalid actor has no gameplay collision"), Body->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	ABasicBallActor* Ball = Fixture.World->SpawnActor<ABasicBallActor>();
	TestFalse(TEXT("A free ball cannot be acquired by an invalid vehicle"), Ball->BeginControl(Invalid));
	APassiveTestVehicle* Target = Fixture.World->SpawnActor<APassiveTestVehicle>();
	FVehicleHitContext Hit;
	Hit.SourceActor = Invalid;
	Hit.TargetActor = Target;
	TestFalse(TEXT("Invalid configuration cannot cause a damage result"), FCombatResolver::ResolveVehicleHit(Hit, 25, 1).bResolved);
	TestEqual(TEXT("Target HP is unchanged"), Target->FindComponentByClass<UVehicleHealthComponent>()->GetCurrentHP(), 100.0f);
	SetDefinition(Ball, nullptr);
	AddExpectedError(TEXT("invalid BallDefinition"), EAutomationExpectedErrorFlags::Contains, 1);
	Ball->PreInitializeComponents();
	TestFalse(TEXT("Missing ball reference does not silently fall back"), Ball->IsConfigurationValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConfigurationRulesTest,
	"HAL.FutureCreation.Configuration.CombatRulesSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConfigurationRulesTest::RunTest(const FString& Parameters)
{
	FConfigurationTestWorld Fixture;
	UVehicleKnockbackSettings* Settings = NewObject<UVehicleKnockbackSettings>();
	Settings->ConfigurationSource = EVehicleConfigurationSource::Legacy;
	Settings->MediumImpactSpeedThreshold = 777;
	FVehicleKnockbackConfig Rules;
	TestTrue(TEXT("Legacy settings remain effective"), Settings->GetRuntimeRules(Rules));
	TestEqual(TEXT("Legacy custom value is preserved"), Rules.MediumImpactSpeedThreshold, 777.0f);
	Settings->ConfigurationSource = EVehicleConfigurationSource::Definition;
	Settings->CombatRules = nullptr;
	TestFalse(TEXT("Definition rules cannot be lazily loaded in the hit path"), Settings->GetRuntimeRules(Rules));
	AddExpectedError(TEXT("Invalid CombatRules"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("Missing global rules block initialization"), Settings->InitializeRules());
	TestFalse(TEXT("Legacy thresholds cannot substitute for missing definition"), Settings->GetRuntimeRules(Rules));
	UCombatRulesDefinition* Definition = NewObject<UCombatRulesDefinition>();
	Definition->bReadyForUse = true;
	Definition->BallImpacts.MediumImpactSpeedThreshold = 888;
	Settings = NewObject<UVehicleKnockbackSettings>();
	Settings->ConfigurationSource = EVehicleConfigurationSource::Definition;
	Settings->CombatRules = Definition;
	TestTrue(TEXT("Reviewed global rules are cached before gameplay"), Settings->InitializeRules());
	Definition->BallImpacts.MediumImpactSpeedThreshold = 999;
	TestTrue(TEXT("Cached rules available"), Settings->GetRuntimeRules(Rules));
	TestEqual(TEXT("Editing shared template does not mutate active match rules"), Rules.MediumImpactSpeedThreshold, 888.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConfigurationPlayerBallTest,
	"HAL.FutureCreation.Configuration.PlayerAndBallInitialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConfigurationPlayerBallTest::RunTest(const FString& Parameters)
{
	FConfigurationTestWorld Fixture;
	if (!TestNotNull(TEXT("Transient world"), Fixture.World)) { return false; }
	UVehicleDefinition* Definition = NewObject<UVehicleDefinition>();
	const auto* SavedPlayer = LoadObject<UVehicleDefinition>(nullptr, TEXT("/Game/Data/MVP_B/DA_Vehicle_Car_01.DA_Vehicle_Car_01"));
	Definition->CollisionMesh = SavedPlayer ? SavedPlayer->CollisionMesh.Get() : nullptr;
	if (!TestNotNull(TEXT("Existing read-only convex mesh"), Definition->CollisionMesh.Get())) { return false; }
	Definition->Visual.Mesh = Definition->CollisionMesh;
	Definition->bReadyForUse = true;
	Definition->LocalConfig = NewObject<UVehicleLocalConfig>();
	UVehicleLocalConfig* Local = Definition->LocalConfig;
	Local->bReadyForUse = true;
	Local->DefaultMappingContext = NewObject<UInputMappingContext>();
	Local->SteeringAction = NewObject<UInputAction>();
	Local->ThrottleAction = NewObject<UInputAction>();
	Local->BrakeAction = NewObject<UInputAction>();
	Local->HandbrakeAction = NewObject<UInputAction>();
	Local->LaunchAction = NewObject<UInputAction>();
	FString InputError;
	TestTrue(TEXT("Existing local configs may omit recovery input"),Local->Validate(InputError));
	auto* RecoveryAction = NewObject<UInputAction>();
	Local->SelfRightAction = RecoveryAction;
	RecoveryAction->ValueType = EInputActionValueType::Axis1D;
	TestFalse(TEXT("Recovery input must be Digital bool"),Local->Validate(InputError));
	RecoveryAction->ValueType = EInputActionValueType::Boolean;
	Local->SelfRightAction = Local->LaunchAction;
	TestFalse(TEXT("Recovery must not reuse launch action"),Local->Validate(InputError));
	Local->SelfRightAction = RecoveryAction;
	TestTrue(TEXT("Independent recovery input is valid"),Local->Validate(InputError));
	Local->Camera.FieldOfView = 100;
	Definition->Physics.Body.SetMassOverride(1234.f, true);
	Definition->Movement.Steering.SteeringAngularAcceleration = 12;
	Definition->Movement.Drive.MaxForwardSpeed = 2600.f;
	Definition->BallControl.Launch.LaunchSpeedIncrement = 4567;
	Definition->BallControl.Launch.LaunchSpeedAtMaxForwardSpeed = 5000.f;
	Definition->Health.Health.MaxHP = 180;
	ATestVehiclePawn* Player = Fixture.World->SpawnActor<ATestVehiclePawn>();
	const auto* ForwardArrow = Player->FindComponentByClass<UArrowComponent>();
	if (!TestNotNull(TEXT("Forward marker remains available for editing"), ForwardArrow)) { return false; }
	TestTrue(TEXT("Native vehicle hides its forward marker during play"), ForwardArrow->bHiddenInGame);
	Player->SetPlayerState(Fixture.World->SpawnActor<AHALPlayerState>());
	SetDefinition(Player, Definition);
	Player->PreInitializeComponents();
	TestTrue(TEXT("Default vehicle definition keeps the marker for editing only"),
		ForwardArrow->GetVisibleFlag() && ForwardArrow->bHiddenInGame);
	const FObjectProperty* RecoveryInput = FindFProperty<FObjectProperty>(Player->GetClass(),TEXT("SelfRightAction"));
	TestTrue(TEXT("Definition mode copies recovery input before BeginPlay/possession"),
		RecoveryInput && RecoveryInput->GetObjectPropertyValue_InContainer(Player)==RecoveryAction);
#if WITH_EDITOR
	TestFalse(TEXT("Definition mode intentionally locks old Pawn input defaults"),Player->CanEditChange(RecoveryInput));
	TestTrue(TEXT("Local DA remains the editable input source"),Local->CanEditChange(FindFProperty<FObjectProperty>(Local->GetClass(),TEXT("SelfRightAction"))));
#endif
	auto* EnhancedInput = NewObject<UEnhancedInputComponent>(Player);
	Player->SetupPlayerInputComponent(EnhancedInput);
	int32 RecoveryBindings = 0;
	for (const auto& Binding : EnhancedInput->GetActionEventBindings())
	{ if (Binding->GetAction()==RecoveryAction) { ++RecoveryBindings; } }
	TestEqual(TEXT("Configured recovery reaches Enhanced Input press/release/cancel bindings"),RecoveryBindings,3);
	Player->DispatchBeginPlay();
	TestTrue(TEXT("Convex player configuration becomes valid"), Player->IsConfigurationValid());
	TestEqual(TEXT("Player HP initializes from definition"), Player->FindComponentByClass<UVehicleHealthComponent>()->GetCurrentHP(), 180.0f);
	TestEqual(TEXT("Local camera configuration is applied"), Player->FindComponentByClass<UCameraComponent>()->FieldOfView, 100.0f);
	const FObjectProperty* Input = FindFProperty<FObjectProperty>(Player->GetClass(), TEXT("DefaultMappingContext"));
	TestTrue(TEXT("Input reference is available before possession consumers"), Input->GetObjectPropertyValue_InContainer(Player) == Local->DefaultMappingContext);
	UArcadeVehicleMovementComponent* Movement = Player->FindComponentByClass<UArcadeVehicleMovementComponent>();
	const FFloatProperty* Steering = FindFProperty<FFloatProperty>(Movement->GetClass(), TEXT("SteeringAngularAcceleration"));
	TestEqual(TEXT("Movement uses definition instead of native seed"), Steering->GetPropertyValue_InContainer(Movement), 12.0f);
	UBallControlComponent* Control = Player->FindComponentByClass<UBallControlComponent>();
	const FFloatProperty* LaunchSpeed = FindFProperty<FFloatProperty>(Control->GetClass(), TEXT("LaunchSpeedIncrement"));
	TestEqual(TEXT("Control sees configured values before timer startup"), LaunchSpeed->GetPropertyValue_InContainer(Control), 4567.0f);
	auto* VehicleBody = CastChecked<UPrimitiveComponent>(Player->GetRootComponent());
	TestTrue(TEXT("Driving body uses the DA mass"), FMath::IsNearlyEqual(VehicleBody->GetMass(), 1234.f, .1f));
	VehicleBody->SetPhysicsLinearVelocity(FVector(2600, 0, 0));
	FVector Shot;
	TestTrue(TEXT("Shot uses the same drive limit as movement"),
		Control->GetNormalShotVelocity(Shot) && Shot.Equals(FVector(5000, 0, 0), .1));
	TestFalse(TEXT("Control rejects live base reload"), Control->ApplyConfiguration(Definition->BallControl, Definition->Movement.Drive.MaxForwardSpeed));
	TestFalse(TEXT("Movement rejects live base reload"), Movement->ApplyConfiguration(Definition->Movement));
	UBallDefinition* BallDefinition = NewObject<UBallDefinition>();
	BallDefinition->bReadyForUse = true;
	BallDefinition->Visual.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	BallDefinition->Physics.Body.LinearDamping = 1;
	BallDefinition->Gameplay.Damage.KnockbackStrengthMultiplier = 5;
	ABasicBallActor* Ball = Fixture.World->SpawnActor<ABasicBallActor>();
	SetDefinition(Ball, BallDefinition);
	Ball->PreInitializeComponents();
	Ball->DispatchBeginPlay();
	TestTrue(TEXT("Ball definition becomes valid"), Ball->IsConfigurationValid());
	TestTrue(TEXT("Ball actual mass matches configured body"), FMath::IsNearlyEqual(Ball->GetPhysicsRoot()->GetMass(), 35.0f, 0.1f));
	TestEqual(TEXT("Ball authored damping replaces native seed"), Ball->GetPhysicsRoot()->GetLinearDamping(), 1.0f);
	USphereComponent* BallBody = Ball->GetPhysicsRoot();
	const FCollisionResponseContainer AuthoredResponses = BallBody->GetCollisionResponseToChannels();
	const ECollisionEnabled::Type AuthoredCollisionMode = BallBody->GetCollisionEnabled();
	BallBody->SetCollisionResponseToAllChannels(ECR_Ignore);
	TestTrue(TEXT("Ignoring client contacts keeps the ball physics body available for PI"), BallBody->IsSimulatingPhysics());
	TestEqual(TEXT("Client contact filtering retains physics collision mode"),
		BallBody->GetCollisionEnabled(), AuthoredCollisionMode);
	BallBody->SetCollisionResponseToChannels(AuthoredResponses);
	Control->ConfigureConstraint(Ball);
	UPhysicsConstraintComponent* BallJoint = Player->FindComponentByClass<UPhysicsConstraintComponent>();
	UPrimitiveComponent* JointChild = nullptr;
	UPrimitiveComponent* JointParent = nullptr;
	FName ChildBone;
	FName ParentBone;
	BallJoint->GetConstrainedComponents(JointChild, ChildBone, JointParent, ParentBone);
	TestEqual(TEXT("Controlled ball is the joint child"), JointChild, static_cast<UPrimitiveComponent*>(Ball->GetPhysicsRoot()));
	TestEqual(TEXT("Predicted vehicle is the dominating joint parent"), JointParent, static_cast<UPrimitiveComponent*>(Player->GetRootComponent()));
	TestTrue(TEXT("Held ball cannot feed constraint force into vehicle"), BallJoint->ConstraintInstance.IsParentDominatesEnabled());
	Control->ReleaseConstraint();
	TestTrue(TEXT("Configured free ball supports existing control transition"), Ball->BeginControl(Player));
	TestEqual(TEXT("Ball state remains instance-owned"), Ball->GetBallState(), EBasicBallState::Controlled);
	TestEqual(TEXT("Acquisition publishes one state sequence"), Ball->GetBallRepState().StateSequence, 1u);
	TestEqual(TEXT("Acquisition publishes its holder with state"), Ball->GetBallRepState().Holder.Get(), static_cast<AActor*>(Player));
	TestFalse(TEXT("A second acquisition cannot steal a held ball"), Ball->BeginControl(Player));
	TestEqual(TEXT("Rejected acquisition does not advance the sequence"), Ball->GetBallRepState().StateSequence, 1u);
	TestTrue(TEXT("Existing launch transition is preserved"), Ball->LaunchFromControl(Player, Player, FVector(1000, 0, 0)));
	TestEqual(TEXT("Launched ball retains instigator"), Ball->GetLaunchedBy(), static_cast<AActor*>(Player));
	TestEqual(TEXT("Launch publishes one state sequence"), Ball->GetBallRepState().StateSequence, 2u);
	TestNull(TEXT("Launch clears holder in the same snapshot"), Ball->GetBallRepState().Holder.Get());
	TestFalse(TEXT("Duplicate launch cannot change state"), Ball->LaunchFromControl(Player, Player, FVector(1000, 0, 0)));
	TestEqual(TEXT("Rejected launch does not advance the sequence"), Ball->GetBallRepState().StateSequence, 2u);
	ABasicBallActor* DropBall = Fixture.World->SpawnActor<ABasicBallActor>();
	SetDefinition(DropBall, BallDefinition);
	DropBall->PreInitializeComponents();
	DropBall->DispatchBeginPlay();
	TestTrue(TEXT("Second ball can be held for a drop test"), DropBall->BeginControl(Player));
	TestTrue(TEXT("Forced release returns the ball to Free"), DropBall->ReleaseFromControl(Player, 0.75f));
	TestEqual(TEXT("Release advances the atomic state sequence"), DropBall->GetBallRepState().StateSequence, 2u);
	TestFalse(TEXT("Reacquire lock blocks the releasing vehicle"), DropBall->BeginControl(Player));
	APassiveTestVehicle* OtherVehicle = Fixture.World->SpawnActor<APassiveTestVehicle>();
	TestTrue(TEXT("A different ready vehicle can claim the released ball"), DropBall->BeginControl(OtherVehicle));
	TestEqual(TEXT("New holder wins the server-side claim"), DropBall->GetBallRepState().Holder.Get(), static_cast<AActor*>(OtherVehicle));
	TestEqual(TEXT("Ball template is not mutated by gameplay"), BallDefinition->Gameplay.Damage.KnockbackStrengthMultiplier, 5.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBallContestedPickupTest,
	"HAL.FutureCreation.Ball.ContestedPickupLocks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBallContestedPickupTest::RunTest(const FString& Parameters)
{
	FConfigurationTestWorld Fixture;
	UWorld* World = Fixture.World;
	if (!TestNotNull(TEXT("Transient world"), World)) { return false; }
	auto* A = World->SpawnActor<ATestVehiclePawn>();
	auto* B = World->SpawnActor<ATestVehiclePawn>();
	auto* C = World->SpawnActor<ATestVehiclePawn>();
	auto* Ball = World->SpawnActor<ABasicBallActor>();
	auto* Other = World->SpawnActor<ABasicBallActor>();
	if (!A || !B || !C || !Ball || !Other) { AddError(TEXT("Contested pickup fixture failed to spawn")); return false; }
	World->TimeSeconds = 10.;
	TestTrue(TEXT("A drops with a lock"), Ball->BeginControl(A) && Ball->ReleaseFromControl(A, .75f));
	World->TimeSeconds += .05;
	TestTrue(TEXT("B can immediately claim A's drop"), Ball->BeginControl(B));
	TestTrue(TEXT("B drops with its own lock"), Ball->ReleaseFromControl(B, .75f));
	TestFalse(TEXT("B's drop cannot unlock A"), Ball->BeginControl(A));
	TestFalse(TEXT("B also remains locked"), Ball->BeginControl(B));
	TestEqual(TEXT("Rejected claims publish no extra state"), Ball->GetBallStateSequence(), 4u);
	TestTrue(TEXT("The lock is local to this ball"), Other->CanBeControlledBy(A) && Other->CanBeControlledBy(B));
	TestTrue(TEXT("An uninvolved C is eligible"), Ball->BeginControl(C));
	TestTrue(TEXT("A zero duration drop leaves C eligible"), Ball->ReleaseFromControl(C, 0.f) && Ball->CanBeControlledBy(C));
	World->TimeSeconds = 10.749;
	TestFalse(TEXT("A's deadline survives a second handoff"), Ball->CanBeControlledBy(A));
	World->TimeSeconds = 10.75;
	TestTrue(TEXT("At A's deadline A is eligible"), Ball->CanBeControlledBy(A));
	TestFalse(TEXT("B's independent deadline has not elapsed"), Ball->CanBeControlledBy(B));
	TestTrue(TEXT("A can reacquire after expiry"), Ball->BeginControl(A));
	const uint32 BeforeExit = Ball->GetBallStateSequence();
	TestTrue(TEXT("B can exit while A holds the ball"), Ball->HandleVehicleExit(B));
	TestFalse(TEXT("Exit cleanup is idempotent"), Ball->HandleVehicleExit(B));
	TestEqual(TEXT("Removing a hidden deadline cannot interrupt A's grip"), Ball->GetBallStateSequence(), BeforeExit);
	TestTrue(TEXT("A drops the ball again"), Ball->ReleaseFromControl(A, .75f));
	TestTrue(TEXT("Exit cleared only B's lock"), Ball->CanBeControlledBy(B) && !Ball->CanBeControlledBy(A));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBallVehicleExitCleanupTest,
	"HAL.FutureCreation.Ball.VehicleExitCleanup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBallVehicleExitCleanupTest::RunTest(const FString& Parameters)
{
	FConfigurationTestWorld Fixture;
	if (!TestNotNull(TEXT("Transient world"), Fixture.World)) { return false; }
	ATestVehiclePawn* LeavingPawn = Fixture.World->SpawnActor<ATestVehiclePawn>();
	APlayerState* PlayerState = Fixture.World->SpawnActor<APlayerState>();
	PlayerState->SetPlayerId(42);
	LeavingPawn->SetPlayerState(PlayerState);

	ABasicBallActor* HeldBall = Fixture.World->SpawnActor<ABasicBallActor>();
	TestTrue(TEXT("Vehicle acquires ball"), HeldBall->BeginControl(LeavingPawn));
	TestTrue(TEXT("Owner exit releases held ball"), HeldBall->HandleVehicleExit(LeavingPawn));
	TestEqual(TEXT("Released ball becomes Free"), HeldBall->GetBallState(), EBasicBallState::Free);
	TestNull(TEXT("Released ball has no departing holder"), HeldBall->GetBallRepState().Holder.Get());
	TestNull(TEXT("Released ball has no departing lock"), HeldBall->GetBallRepState().ReacquireLockedVehicle.Get());
	TestEqual(TEXT("Owner exit publishes one new snapshot"), HeldBall->GetBallStateSequence(), 2u);
	TestFalse(TEXT("Repeated cleanup is idempotent"), HeldBall->HandleVehicleExit(LeavingPawn));
	TestEqual(TEXT("Repeated cleanup keeps sequence"), HeldBall->GetBallStateSequence(), 2u);

	ABasicBallActor* LaunchedBall = Fixture.World->SpawnActor<ABasicBallActor>();
	TestTrue(TEXT("Vehicle acquires second ball"), LaunchedBall->BeginControl(LeavingPawn));
	TestTrue(TEXT("Vehicle launches second ball"),
		LaunchedBall->LaunchFromControl(LeavingPawn, LeavingPawn, FVector(1000.0f, 0.0f, 0.0f)));
	TestEqual(TEXT("Launch records stable player identity"), LaunchedBall->GetBallRepState().LastLauncherPlayerId, 42);
	TestTrue(TEXT("Exit clears launched Pawn reference"), LaunchedBall->HandleVehicleExit(LeavingPawn));
	TestEqual(TEXT("Already launched ball remains live"), LaunchedBall->GetBallState(), EBasicBallState::Launched);
	TestNull(TEXT("Launched ball no longer retains destroyed Pawn"), LaunchedBall->GetBallRepState().LastLauncherPawn.Get());
	TestEqual(TEXT("Launched ball retains stable player identity"), LaunchedBall->GetBallRepState().LastLauncherPlayerId, 42);
	TestEqual(TEXT("Launcher cleanup publishes one new snapshot"), LaunchedBall->GetBallStateSequence(), 3u);

	ABasicBallActor* LockedBall = Fixture.World->SpawnActor<ABasicBallActor>();
	TestTrue(TEXT("Vehicle acquires third ball"), LockedBall->BeginControl(LeavingPawn));
	TestTrue(TEXT("Vehicle releases third ball with reacquire lock"), LockedBall->ReleaseFromControl(LeavingPawn, 0.75f));
	TestTrue(TEXT("Exit clears existing reacquire lock"), LockedBall->HandleVehicleExit(LeavingPawn));
	TestNull(TEXT("No expired Pawn remains in lock"), LockedBall->GetBallRepState().ReacquireLockedVehicle.Get());
	TestEqual(TEXT("Clearing lock publishes one new snapshot"), LockedBall->GetBallStateSequence(), 3u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNormalShotHeadingTest, "HAL.FutureCreation.Ball.NormalShotHeading",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNormalShotHeadingTest::RunTest(const FString&)
{
	FConfigurationTestWorld Fixture;
	auto* Holder = Fixture.World->SpawnActor<AActor>();
	auto* Body = NewObject<UBoxComponent>(Holder);
	Holder->SetRootComponent(Body);
	Body->SetCollisionProfileName(TEXT("PhysicsActor"));
	Body->RegisterComponent();
	Body->SetSimulatePhysics(true);
	auto* Control = NewObject<UBallControlComponent>(Holder);
	Control->SetVehicleComponents(Body, nullptr, nullptr);
	const double Increment = FBallControlLaunchConfig().LaunchSpeedIncrement;

	const auto CheckShot = [&](const TCHAR* Label, FRotator Pose, FVector LocalVelocity)
	{
		Body->SetWorldRotation(Pose, false, nullptr, ETeleportType::TeleportPhysics);
		const FVector Forward = Body->GetForwardVector();
		const FVector Velocity = Pose.RotateVector(LocalVelocity);
		Body->SetPhysicsLinearVelocity(Velocity);
		FVector Shot;
		if (!TestTrue(Label, Control->GetNormalShotVelocity(Shot))) { return; }
		const FVector Combined = Velocity + Increment * Forward;
		const FVector Heading = Forward.GetSafeNormal2D();
		TestTrue(FString::Printf(TEXT("%s keeps launch speed and vertical motion"), Label),
			FMath::IsNearlyEqual(Shot.Size2D(), Combined.Size2D(), .1) && FMath::IsNearlyEqual(Shot.Z, Combined.Z, .1));
		if (Heading.IsZero() || Combined.Size2D() < .1)
		{
			TestTrue(FString::Printf(TEXT("%s has no horizontal aim to redirect"), Label), Shot.Equals(Combined, .1));
		}
		else
		{
			TestTrue(FString::Printf(TEXT("%s follows the chassis heading"), Label), Shot.GetSafeNormal2D().Equals(Heading, .0001));
		}
	};
	CheckShot(TEXT("Standstill"), FRotator(0,65,0), FVector::ZeroVector);
	CheckShot(TEXT("Straight drive"), FRotator(0,-40,0), FVector(1600,0,0));
	CheckShot(TEXT("Reverse"), FRotator(0,80,0), FVector(-650,0,0));
	CheckShot(TEXT("Reverse faster than the shot increment"), FRotator::ZeroRotator, FVector(-Increment-200,0,0));
	CheckShot(TEXT("Zero net speed"), FRotator::ZeroRotator, FVector(-Increment,0,0));
	CheckShot(TEXT("Left drift"), FRotator(0,65,0), FVector(1200,-800,0));
	CheckShot(TEXT("Right drift"), FRotator(0,-40,0), FVector(1200,800,0));
	CheckShot(TEXT("Airborne lateral motion"), FRotator(27,80,15), FVector(1300,1200,500));
	CheckShot(TEXT("Vertical nose"), FRotator(90,30,0), FVector(700,400,0));

	FBallControlConfig Config;
	Config.Launch.LaunchSpeedAtMaxForwardSpeed = 5000.f;
	Body->SetWorldRotation(FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
	const auto CheckTunedShot = [&](const TCHAR* Label, FVector Velocity, double ExpectedSpeed)
	{
		Body->SetPhysicsLinearVelocity(Velocity);
		FVector Shot;
		TestTrue(Label, Control->GetNormalShotVelocity(Shot) && Shot.Equals(FVector(ExpectedSpeed, 0, Velocity.Z), .1));
	};
	Config.Launch.LaunchSpeedIncrement = 3200.f;
	TestTrue(TEXT("Small vehicle tuning applies"), Control->ApplyConfiguration(Config, 2400.f));
	CheckTunedShot(TEXT("Small vehicle stopped"), FVector::ZeroVector, 3200);
	CheckTunedShot(TEXT("Small vehicle half speed"), FVector(1200,0,0), 4100);
	CheckTunedShot(TEXT("Small vehicle above reference"), FVector(3000,0,0), 5450);
	CheckTunedShot(TEXT("Reverse subtracts scaled speed"), FVector(-900,0,0), 2525);
	CheckTunedShot(TEXT("Drift preserves bearing and vertical motion"), FVector(0,1200,250), FMath::Sqrt(3200.*3200. + 900.*900.));
	Config.Launch.LaunchSpeedIncrement = 3600.f;
	TestTrue(TEXT("Large vehicle tuning applies"), Control->ApplyConfiguration(Config, 2800.f));
	CheckTunedShot(TEXT("Large vehicle stopped"), FVector::ZeroVector, 3600);
	CheckTunedShot(TEXT("Large vehicle at reference"), FVector(2800,0,0), 5000);
	CheckTunedShot(TEXT("Large vehicle above reference"), FVector(3500,0,0), 5350);
	TestTrue(TEXT("Drive tuning recalculates inheritance"), Control->ApplyConfiguration(Config, 2000.f));
	CheckTunedShot(TEXT("New drive reference still hits target"), FVector(2000,0,0), 5000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlledBallProxyPresentationTest,
	"HAL.FutureCreation.Ball.ControlledProxyPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FControlledBallProxyPresentationTest::RunTest(const FString& Parameters)
{
	FConfigurationTestWorld Fixture;
	ABasicBallActor* Ball = Fixture.World->SpawnActor<ABasicBallActor>();
	Ball->DispatchBeginPlay();
	USphereComponent* Body = Ball->GetPhysicsRoot();
	const ECollisionEnabled::Type OriginalMode = Body->GetCollisionEnabled();
	const ECollisionChannel OriginalObjectType = Body->GetCollisionObjectType();
	const FCollisionResponseContainer OriginalResponses = Body->GetCollisionResponseToChannels();
	const bool bOriginalGravity = Body->IsGravityEnabled();
	Ball->SetRole(ROLE_SimulatedProxy);
	Ball->RepState.State = EBasicBallState::Controlled;
	Ball->RepState.StateSequence = 1;
	Ball->OnRep_BallRepState();
	TestTrue(TEXT("Controlled proxy keeps its physics body for PI"), Body->IsSimulatingPhysics());
	TestEqual(TEXT("Controlled proxy keeps physics-compatible collision mode"), Body->GetCollisionEnabled(), OriginalMode);
	TestEqual(TEXT("Controlled proxy ignores vehicle contacts"), Body->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	TestEqual(TEXT("Controlled proxy ignores wall contacts"), Body->GetCollisionResponseToChannel(ECC_WorldStatic), ECR_Ignore);
	TestFalse(TEXT("Controlled proxy does not free-fall without a local joint"), Body->IsGravityEnabled());

	Ball->RepState.State = EBasicBallState::Free;
	Ball->RepState.StateSequence = 2;
	Ball->OnRep_BallRepState();
	TestTrue(TEXT("Free proxy retains physics simulation"), Body->IsSimulatingPhysics());
	TestEqual(TEXT("Free proxy restores its collision mode"), Body->GetCollisionEnabled(), OriginalMode);
	TestEqual(TEXT("Free proxy restores its object type"), Body->GetCollisionObjectType(), OriginalObjectType);
	TestTrue(TEXT("Free proxy restores authored channel responses"),
		Body->GetCollisionResponseToChannels() == OriginalResponses);
	TestEqual(TEXT("Free proxy restores authored gravity"), Body->IsGravityEnabled(), bOriginalGravity);
	return true;
}

#endif
