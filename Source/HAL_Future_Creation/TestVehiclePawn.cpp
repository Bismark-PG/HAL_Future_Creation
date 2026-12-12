// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestVehiclePawn.h"
#include "HALBallPresentationComponent.h"
#include "HALMatchAudio.h"
#include "SpringPunchGimmick.h"
#include "HALBatarang.h"
#include "HALBatarangAbility.h"
#include "Net/UnrealNetwork.h"
#include "VehicleRecoveryComponent.h"
#include "HALImpactReceiverComponent.h"
#include "UObject/UnrealType.h"
#include "VehicleDefinition.h"
#include "VehicleConfigurationApplication.h"
#include "VehicleKnockbackSettings.h"
#include "HALAbilitySystemComponent.h"
#include "HALShockedPresentationComponent.h"
#include "HALVehicleDoodleStatusComponent.h"
#include "HALBattleTopComponent.h"
#include "HALBullChargeComponent.h"
#include "HALSideShiftComponent.h"
#include "HALHookComponent.h"
#include "HALPursuitTargetComponent.h"
#include "HALMovementEffectBridge.h"
#include "HALMovementAreaReceiver.h"
#include "HALHealingAreaReceiver.h"
#include "HALEnergyAreaReceiver.h"
#include "HALBoostAreaReceiver.h"
#include "HALVehiclePresentationComponent.h"
#include "HALVehicleStatusFXSubsystem.h"
#include "HALVehicleStatusFXComponent.h"
#include "HALDamageFeedbackComponent.h"
#include "Engine/GameInstance.h"
#include "HALDynamicCameraComponent.h"
#include "HALGameFlowPermissions.h"
#include "HALVehicleLifecycleTypes.h"
#include "EngineUtils.h"
#include "HALPlayerState.h"
#include "HALVehicleTestPlayerController.h"
#include "HALVehicleTestGameMode.h"
#include "HALGameplayTags.h"

#include "ArcadeVehicleMovementComponent.h"
#include "BallControlComponent.h"
#include "BasicBallActor.h"
#include "Camera/CameraComponent.h"
#include "Components/ArrowComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputMappingContext.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "TimerManager.h"
#include "VehicleHealthComponent.h"

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarHALVehicleNetLog(
	TEXT("hal.VehicleNetLog"), 0,
	TEXT("Vehicle network logging: 0=off, 1=launch/rejections/timeouts, 2=also log accepted input snapshots."));
#endif

ATestVehiclePawn::ATestVehiclePawn()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	SetReplicateMovement(true);
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	// A new subobject name avoids reusing the old Blueprint's Box component template.
	CollisionRoot = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("VehiclePhysicsBody"));
	SetRootComponent(CollisionRoot);
	CollisionRoot->SetMobility(EComponentMobility::Movable);
	CollisionRoot->SetHiddenInGame(true);
	CollisionRoot->SetCollisionProfileName(TEXT("PhysicsActor"));
	CollisionRoot->SetSimulatePhysics(true);
	CollisionRoot->SetEnableGravity(true);
	CollisionRoot->SetLinearDamping(0.15f);
	CollisionRoot->SetAngularDamping(0.8f);
	CollisionRoot->BodyInstance.SetMassOverride(800.0f, true);
	CollisionRoot->SetNotifyRigidBodyCollision(true);
	CollisionRoot->BodyInstance.bUseCCD = true;
	CollisionRoot->OnComponentHit.AddDynamic(this, &ThisClass::OnCollisionRootHit);

	VisualMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("VisualMesh"));
	VisualMesh->SetupAttachment(CollisionRoot);
	VisualMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	VisualMesh->SetSimulatePhysics(false);

	SkeletalVisual = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("SkeletalVisual"));
	SkeletalVisual->SetupAttachment(CollisionRoot);
	SkeletalVisual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SkeletalVisual->SetSimulatePhysics(false);
	SkeletalVisual->SetVisibility(false);
	SkeletalVisual->SetHiddenInGame(true);
	VehiclePresentation = CreateDefaultSubobject<UHALVehiclePresentationComponent>(TEXT("VehiclePresentation"));
	StatusFXPresentation = CreateDefaultSubobject<UHALVehicleStatusFXComponent>(TEXT("StatusFXPresentation"));
	DamageFeedback=CreateDefaultSubobject<UHALDamageFeedbackComponent>(TEXT("DamageFeedback"));

	ForwardArrow = CreateDefaultSubobject<UArrowComponent>(TEXT("ForwardArrow"));
	ForwardArrow->SetupAttachment(CollisionRoot);
	ForwardArrow->SetRelativeLocation(FVector(110.0f, 0.0f, 0.0f));
	ForwardArrow->ArrowColor = FColor::Cyan;
	ForwardArrow->ArrowSize = 1.5f;
	ForwardArrow->SetHiddenInGame(false);

	ArcadeMovement = CreateDefaultSubobject<UArcadeVehicleMovementComponent>(TEXT("ArcadeMovement"));
	ArcadeMovement->SetUpdatedPrimitive(CollisionRoot);
	VehicleRecovery = CreateDefaultSubobject<UVehicleRecoveryComponent>(TEXT("VehicleRecovery"));
	NetworkPhysicsSettings = CreateDefaultSubobject<UNetworkPhysicsSettingsComponent>(TEXT("VehicleNetworkPhysicsSettings"));
	NetworkPhysicsHistory = CreateDefaultSubobject<UNetworkPhysicsComponent>(TEXT("VehicleNetworkPhysicsHistory"));
	NetworkPhysicsHistory->SetAutoActivate(false);
	MovementEffectBridge = CreateDefaultSubobject<UHALMovementEffectBridge>(TEXT("MovementEffectBridge"));
	ShockedPresentation = CreateDefaultSubobject<UHALShockedPresentationComponent>(TEXT("ShockedPresentation"));
	DoodleStatus = CreateDefaultSubobject<UHALVehicleDoodleStatusComponent>(TEXT("DoodleStatus"));
	BattleTop = CreateDefaultSubobject<UHALBattleTopComponent>(TEXT("BattleTop"));
	BullCharge = CreateDefaultSubobject<UHALBullChargeComponent>(TEXT("BullCharge"));
	SideShift = CreateDefaultSubobject<UHALSideShiftComponent>(TEXT("SideShift"));
	HookThrow = CreateDefaultSubobject<UHALHookComponent>(TEXT("HookThrow"));
	PursuitTarget = CreateDefaultSubobject<UHALPursuitTargetComponent>(TEXT("PursuitTarget"));
	MovementAreaReceiver = CreateDefaultSubobject<UHALMovementAreaReceiver>(TEXT("MovementAreaReceiver"));
	HealingAreaReceiver = CreateDefaultSubobject<UHALHealingAreaReceiver>(TEXT("HealingAreaReceiver"));
	EnergyAreaReceiver = CreateDefaultSubobject<UHALEnergyAreaReceiver>(TEXT("EnergyAreaReceiver"));
	BoostAreaReceiver = CreateDefaultSubobject<UHALBoostAreaReceiver>(TEXT("BoostAreaReceiver"));

	BallControlPoint = CreateDefaultSubobject<USceneComponent>(TEXT("BallControlPoint"));
	BallControlPoint->SetupAttachment(CollisionRoot);
	BallControlPoint->SetRelativeLocation(FVector(170.0f, 0.0f, 20.0f));

	BallConstraint = CreateDefaultSubobject<UPhysicsConstraintComponent>(TEXT("BallConstraint"));
	BallConstraint->SetupAttachment(BallControlPoint);
	BallConstraint->SetRelativeTransform(FTransform::Identity);
	BallConstraint->SetHiddenInGame(true);

	BallControl = CreateDefaultSubobject<UBallControlComponent>(TEXT("BallControl"));
	BallControl->SetVehicleComponents(CollisionRoot, BallControlPoint, BallConstraint);
	Health = CreateDefaultSubobject<UVehicleHealthComponent>(TEXT("Health"));
	ImpactReceiver = CreateDefaultSubobject<UHALImpactReceiverComponent>(TEXT("ImpactReceiver"));

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(CollisionRoot);
	CameraBoom->SetUsingAbsoluteRotation(true);
	CameraBoom->SetRelativeRotation(FRotator(-60.0f, 0.0f, 0.0f));
	CameraBoom->TargetArmLength = 1200.0f;
	CameraBoom->bDoCollisionTest = false;
	CameraBoom->bEnableCameraLag = true;
	CameraBoom->CameraLagSpeed = 8.0f;

	TopDownCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("TopDownCamera"));
	TopDownCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	TopDownCamera->bUsePawnControlRotation = false;
	DynamicCamera = CreateDefaultSubobject<UHALDynamicCameraComponent>(TEXT("DynamicCamera"));
}

void ATestVehiclePawn::BeginPlay()
{
	const UStaticMesh* PhysicsMesh = CollisionRoot->GetStaticMesh();
	const UBodySetup* BodySetup = PhysicsMesh ? PhysicsMesh->GetBodySetup() : nullptr;
	if (!BodySetup
		|| BodySetup->AggGeom.GetElementCount() == 0
		|| BodySetup->GetCollisionTraceFlag() == CTF_UseComplexAsSimple)
	{
		UE_LOG(
			LogTemp,
			Error,
			TEXT("%s: assign a Static Mesh with simple collision to VehiclePhysicsBody. "
				"Use Simple And Complex (not Use Complex Collision As Simple). Vehicle physics is disabled."),
			*GetNameSafe(this));
		CollisionRoot->SetSimulatePhysics(false);
		CollisionRoot->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	else if (BodySetup->AggGeom.ConvexElems.Num() == 0)
	{
		UE_LOG(
			LogTemp,
			Warning,
			TEXT("%s: VehiclePhysicsBody has simple collision but no convex hull. "
				"Generate a rounded convex hull for the wall-sliding test."),
			*GetNameSafe(this));
	}

	Super::BeginPlay();
	RefreshStatusFXBinding();
	// Existing saved Blueprints may override the component's constructor default.
	// Enable queries on the real body at runtime; never change its collision profile or simulation.
	if (HasAuthority() && bConfigurationValid) { CollisionRoot->SetGenerateOverlapEvents(true); }
	InitializeAbilitySystem();
	if (bNetworkPhysicsHistoryActive && ArcadeMovement)
	{
		ArcadeMovement->EnableNetworkPhysicsHistory();
		UE_LOG(LogTemp, Log, TEXT("%s: Network Physics vehicle history active."), *GetNameSafe(this));
	}
}

void ATestVehiclePawn::PawnClientRestart()
{
	Super::PawnClientRestart();
	ResetLocalInputReadiness(); DynamicCamera->ResetCamera(EHALCameraResetReason::ControllerChanged);
	InitializeAbilitySystem();

	if (ArcadeMovement) { ArcadeMovement->SetHistoryInputBlocked(false); }
	ResetInputCommand();
	AddDefaultInputContext();
	GetWorldTimerManager().ClearTimer(InputSendTimerHandle);
	if (ArcadeMovement) { ArcadeMovement->RefreshPhysicsTick(); }
	if (IsLocallyControlled() && !HasAuthority() && !bNetworkPhysicsHistoryActive)
	{
		const float SendInterval = 1.0f / FMath::Clamp(ClientInputSendRateHz, 1.0f, 60.0f);
		GetWorldTimerManager().SetTimer(InputSendTimerHandle, this, &ThisClass::SendInputSnapshot,
			SendInterval, true);
		SendInputSnapshot();
	}
}

void ATestVehiclePawn::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	if (VehicleRecovery) { VehicleRecovery->ResumeForOwner(); }
	InitializeAbilitySystem();
	if (ArcadeMovement)
	{
		ArcadeMovement->SetHistoryInputBlocked(false);
		ArcadeMovement->RefreshPhysicsTick();
	}
}

void ATestVehiclePawn::UnPossessed()
{
	ResetLocalInputReadiness(); DynamicCamera->ResetCamera(EHALCameraResetReason::OwnerExit);
	if (VehicleRecovery) { VehicleRecovery->CancelForOwnerExit(); }
	UninitializeAbilitySystem();
	if (ArcadeMovement) { ArcadeMovement->SetHistoryInputBlocked(true); }
	GetWorldTimerManager().ClearTimer(InputSendTimerHandle);
	GetWorldTimerManager().ClearTimer(RemoteInputTimeoutHandle);
	RemoveDefaultInputContext();
	ResetInputCommand();

	Super::UnPossessed();
	if (ArcadeMovement) { ArcadeMovement->RefreshPhysicsTick(); }
}

void ATestVehiclePawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (VehicleRecovery) { VehicleRecovery->CancelForOwnerExit(); }
	UninitializeAbilitySystem();
	if (ArcadeMovement) { ArcadeMovement->SetHistoryInputBlocked(true); }
	if (bNetworkPhysicsHistoryActive && NetworkPhysicsHistory)
	{
		NetworkPhysicsHistory->SetActionHandler(nullptr);
		NetworkPhysicsHistory->RemoveDataHistory();
		bNetworkPhysicsHistoryActive = false;
	}
	GetWorldTimerManager().ClearTimer(InputSendTimerHandle);
	GetWorldTimerManager().ClearTimer(RemoteInputTimeoutHandle);
	RemoveDefaultInputContext();
	ResetInputCommand();

	Super::EndPlay(EndPlayReason);
}

UAbilitySystemComponent* ATestVehiclePawn::GetAbilitySystemComponent() const
{
	const AHALPlayerState* State = GetPlayerState<AHALPlayerState>();
	return State ? State->GetAbilitySystemComponent() : nullptr;
}

void ATestVehiclePawn::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(ATestVehiclePawn, bReplicatedElectricBounceActive, COND_SimulatedOnly);
	DOREPLIFETIME_CONDITION(ATestVehiclePawn, ActiveBatarang, COND_OwnerOnly);
}

void ATestVehiclePawn::GatherCurrentMovement()
{
	Super::GatherCurrentMovement();
	bReplicatedElectricBounceActive = ArcadeMovement && ArcadeMovement->IsBounceBackActive();
}

void ATestVehiclePawn::OnRep_ElectricBounceActive()
{
	ShockedPresentation->RefreshShocked();
}

void ATestVehiclePawn::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	InitializeAbilitySystem();
}

void ATestVehiclePawn::InitializeAbilitySystem()
{
	AHALPlayerState* State = GetPlayerState<AHALPlayerState>();
	if (bLifecycleRetired || (State && !State->CanBindVehicleAvatar(this))) { return; }
	UHALAbilitySystemComponent* ASC = State ? State->GetHALAbilitySystemComponent() : nullptr;
	if (Health->GetBoundAbilitySystem() != ASC) { UninitializeAbilitySystem(); }
	if (!ASC)
	{
		if (HasAuthority() && GetController())
		{
			UE_LOG(LogTemp, Error, TEXT("%s: vehicle GAS needs HALPlayerState; set PlayerStateClass in the selected GameMode. No local HP fallback."), *GetNameSafe(this));
		}
		return;
	}
	ASC->InitAbilityActorInfo(State, this);
	BindVehicleAbilitySystem(ASC, State->GetPlayerId());
	if (HasAuthority() && bConfigurationValid) { State->GrantVehicleAbilities(); }
}

void ATestVehiclePawn::BindVehicleAbilitySystem(UHALAbilitySystemComponent* ASC, int32 MovementOwnerId)
{
	if (!ASC || ASC->GetAvatarActor() != this || !IsConfigurationValid()) { return; }
	if (Health->GetBoundAbilitySystem() != ASC) { UninitializeAbilitySystem(); }
	Health->BindToAbilitySystem(ASC);
	RefreshStatusFXBinding();
	ShockedPresentation->Bind(ASC);
	DoodleStatus->Bind(ASC, Health);
	MovementEffectBridge->Bind(ASC, MovementOwnerId);
	MovementAreaReceiver->Bind(ASC);
	HealingAreaReceiver->Bind(ASC);
	EnergyAreaReceiver->Bind(ASC);
	BoostAreaReceiver->Bind(ASC);
	if (HasAuthority() && bConfigurationValid)
	{
		ASC->InitializeCombat(RuntimeCombatConfig);
		ASC->InitializeImpact(ImpactReceiver->GetConfiguration());
		ASC->InitializeUltimateEnergy();
	}
}

bool ATestVehiclePawn::CanReceiveSkillEffects() const
{
	return !IsActorBeingDestroyed() && IsConfigurationValid() && Controller && Controller->GetPawn() == this
		&& Health && Health->IsHealthReady() && Health->GetCurrentHP() > 0
		&& HALGameFlow::Permissions(GetWorld(), this).bWorldInteractions;
}

void ATestVehiclePawn::UninitializeAbilitySystem()
{
	HookThrow->ClearForOwnerExit();
	DamageFeedback->ClearPresentation();
	ResetLocalInputReadiness();
	if (HasAuthority()) { BattleTop->Stop(); }
	if (HasAuthority()) { BullCharge->Stop(); }
	if (HasAuthority()) { SideShift->Shutdown(); }
	PursuitTarget->Clear();
	ShockedPresentation->Unbind();
	DoodleStatus->Unbind();
	StatusFXPresentation->Unbind();
	MovementAreaReceiver->Unbind();
	HealingAreaReceiver->Unbind();
	EnergyAreaReceiver->Unbind();
	BoostAreaReceiver->Unbind();
	MovementEffectBridge->Unbind();
	UHALAbilitySystemComponent* ASC = Health->GetBoundAbilitySystem();
	Health->UnbindFromAbilitySystem();
	if (ASC) { ASC->ClearAvatarIfCurrent(this); }
}

void ATestVehiclePawn::RefreshStatusFXBinding()
{
	if (bLifecycleRetired) { StatusFXPresentation->Unbind(); return; }
	auto* GI = GetGameInstance();
	StatusFXPresentation->Bind(VehiclePresentation, GI ? GI->GetSubsystem<UHALVehicleStatusFXSubsystem>() : nullptr,
		Definition, GetAbilitySystemComponent());
	if (auto* ASC = GetAbilitySystemComponent()) { StatusFXPresentation->ObserveAbilitySystem(ASC); }
}

bool ATestVehiclePawn::GetLifecycleSeed(FHALVehicleLifecycleSeed& Out) const
{
	if (!IsConfigurationValid()) { return false; }
	FHALVehicleLifecycleSeed Seed; Seed.MaxHP = Health->GetInitializationMaxHP(); Seed.Combat = RuntimeCombatConfig;
	Seed.Impact = ImpactReceiver->GetConfiguration();
	if (!Seed.Validate()) { return false; }
	Out = Seed; return true;
}
void ATestVehiclePawn::NeutralizeInputForMenu()
{
	if (!IsLocallyControlled()) { return; }
	ResetInputCommand(); DynamicCamera->ClearObservationInput();
	if (!HasAuthority() && !bNetworkPhysicsHistoryActive) { SendInputSnapshot(); }
}
void ATestVehiclePawn::SetMenuInputActive(bool bMenu)
{
	if (!IsLocallyControlled()) { return; }
	NeutralizeInputForMenu();
	if (bMenu) { RemoveDefaultInputContext(); }
	else { AddDefaultInputContext(); }
}
void ATestVehiclePawn::ResetLocalInputReadiness()
{
	bLocalInputInitialized=false; LocalInputController.Reset(); LocalInputPlayer.Reset(); LocalInputEpoch.Invalidate();
}
bool ATestVehiclePawn::IsLocalInputAvatarLinked() const
{
	const auto* Player=GetPlayerState<AHALPlayerState>(); const auto* ASC=Player?Player->GetHALAbilitySystemComponent():nullptr;
	const bool bRoomReady=Player && (AHALVehicleTestPlayerController::BypassesRoomReadiness(this)
		|| (Player->GetRoomData().Phase==EHALRoomPlayerPhase::Ready && Player->GetRoomData().ReadyAvatar==this));
	return IsLocallyControlled() && IsConfigurationValid() && GetController() && GetController()->GetPawn()==this
		&& bRoomReady
		&& ASC && ASC->GetOwnerActor()==Player && ASC->GetAvatarActor()==this && GetAbilitySystemComponent()==ASC
		&& ASC->IsHealthInitialized() && ASC->IsCombatInitialized() && ASC->IsImpactInitialized()
		&& Player->AreVehicleAbilitiesReady(this);
}
bool ATestVehiclePawn::IsLocalInputInitialized()
{
	const bool Linked=IsLocalInputAvatarLinked(); auto* Player=GetPlayerState<AHALPlayerState>();
	const auto Epoch=MovementEffectBridge->GetBindingEpoch(); const bool WasReady=bLocalInputInitialized;
	if (!Linked || LocalInputController.Get()!=GetController() || LocalInputPlayer.Get()!=Player || LocalInputEpoch!=Epoch)
	{
		bLocalInputInitialized=false; LocalInputController=GetController(); LocalInputPlayer=Player; LocalInputEpoch=Epoch;
	}
	const auto Physics=ArcadeMovement->GetMovementEffectStatus();
	if (Linked && Epoch.IsValid() && Physics.bReady && Physics.Value.Epoch==Epoch) { bLocalInputInitialized=true; }
	if (HALCamera::IsLoggingEnabled() && WasReady!=bLocalInputInitialized)
	{ UE_LOG(LogTemp,Log,TEXT("CameraAvatarReady %s Frame=%llu Linked=%d Initialized=%d PhysicsReady=%d Recovery=%d Epoch=%s"),*GetName(),GFrameCounter,Linked,bLocalInputInitialized,Physics.bReady,Physics.bRecovery,*Epoch.ToString()); }
	return bLocalInputInitialized;
}
void ATestVehiclePawn::RetireForVehicleTransition()
{
	if (!HasAuthority() || bLifecycleRetired) { return; }
	bLifecycleRetired = true;
	VehiclePresentation->ClearStatusFXBindings();
	BallControl->PrepareForOwnerExit();
	for (TActorIterator<ABasicBallActor> It(GetWorld()); It; ++It) { It->HandleVehicleExit(this); }
	VehicleRecovery->CancelForOwnerExit(); MovementAreaReceiver->ClearForOwnerExit();
	HealingAreaReceiver->ClearForOwnerExit();
	EnergyAreaReceiver->ClearForOwnerExit();
	BoostAreaReceiver->ClearForOwnerExit();
	UninitializeAbilitySystem(); ArcadeMovement->SetHistoryInputBlocked(true); ResetInputCommand();
	GetWorldTimerManager().ClearTimer(InputSendTimerHandle); GetWorldTimerManager().ClearTimer(RemoteInputTimeoutHandle);
	RemoveDefaultInputContext(); DynamicCamera->ResetCamera(EHALCameraResetReason::OwnerExit);
}

void ATestVehiclePawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	if (!bConfigurationValid) { return; }

	UEnhancedInputComponent* EnhancedInput = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!EnhancedInput)
	{
		UE_LOG(LogTemp, Error, TEXT("%s requires an Enhanced Input component."), *GetNameSafe(this));
		return;
	}

	PrepareScreenDriveMapping();
	EnhancedInput->BindAction(ScreenDriveAction,ETriggerEvent::Triggered,this,&ThisClass::OnScreenStick);
	EnhancedInput->BindAction(ScreenDriveAction,ETriggerEvent::Completed,this,&ThisClass::OnScreenStickReleased);
	EnhancedInput->BindAction(ScreenDriveAction,ETriggerEvent::Canceled,this,&ThisClass::OnScreenStickReleased);
	if (SteeringAction)
	{
		EnhancedInput->BindAction(SteeringAction, ETriggerEvent::Triggered, this, &ThisClass::OnSteeringInput);
		EnhancedInput->BindAction(SteeringAction, ETriggerEvent::Completed, this, &ThisClass::OnSteeringCompleted);
	}
	if (ThrottleAction)
	{
		EnhancedInput->BindAction(ThrottleAction, ETriggerEvent::Started, this, &ThisClass::OnThrottleStarted);
		EnhancedInput->BindAction(ThrottleAction, ETriggerEvent::Completed, this, &ThisClass::OnThrottleCompleted);
	}
	if (BrakeAction)
	{
		EnhancedInput->BindAction(BrakeAction, ETriggerEvent::Started, this, &ThisClass::OnBrakeStarted);
		EnhancedInput->BindAction(BrakeAction, ETriggerEvent::Completed, this, &ThisClass::OnBrakeCompleted);
	}
	if (HandbrakeAction)
	{
		EnhancedInput->BindAction(HandbrakeAction, ETriggerEvent::Started, this, &ThisClass::OnHandbrakeStarted);
		EnhancedInput->BindAction(HandbrakeAction, ETriggerEvent::Completed, this, &ThisClass::OnHandbrakeCompleted);
	}
	if (LaunchAction)
	{
		EnhancedInput->BindAction(LaunchAction, ETriggerEvent::Started, this, &ThisClass::OnLaunchStarted);
		EnhancedInput->BindAction(LaunchAction, ETriggerEvent::Completed, this, &ThisClass::OnLaunchCompleted);
	}
	if (PrimarySkillAction)
	{
		EnhancedInput->BindAction(PrimarySkillAction, ETriggerEvent::Started, this, &ThisClass::OnPrimarySkillStarted);
		EnhancedInput->BindAction(PrimarySkillAction, ETriggerEvent::Completed, this, &ThisClass::OnPrimarySkillCompleted);
		EnhancedInput->BindAction(PrimarySkillAction, ETriggerEvent::Canceled, this, &ThisClass::OnPrimarySkillCompleted);
	}
	if (SelfRightAction)
	{
		EnhancedInput->BindAction(SelfRightAction,ETriggerEvent::Started,this,&ThisClass::OnSelfRightStarted);
		EnhancedInput->BindAction(SelfRightAction,ETriggerEvent::Completed,this,&ThisClass::OnSelfRightCompleted);
		EnhancedInput->BindAction(SelfRightAction,ETriggerEvent::Canceled,this,&ThisClass::OnSelfRightCompleted);
	}
	if (CameraMouseAction) { EnhancedInput->BindAction(CameraMouseAction,ETriggerEvent::Triggered,this,&ThisClass::OnCameraMouse); }
	if (CameraStickAction)
	{
		EnhancedInput->BindAction(CameraStickAction,ETriggerEvent::Triggered,this,&ThisClass::OnCameraStick);
		EnhancedInput->BindAction(CameraStickAction,ETriggerEvent::Completed,this,&ThisClass::OnCameraStickCompleted);
		EnhancedInput->BindAction(CameraStickAction,ETriggerEvent::Canceled,this,&ThisClass::OnCameraStickCompleted);
	}

	if (!DefaultMappingContext || !SteeringAction || !ThrottleAction || !BrakeAction || !HandbrakeAction || !LaunchAction)
	{
		UE_LOG(
			LogTemp,
			Warning,
			TEXT("%s has unassigned Enhanced Input assets. Configure its Vehicle|Input defaults."),
			*GetNameSafe(this));
	}
}

void ATestVehiclePawn::AddDefaultInputContext()
{
	if (!bConfigurationValid || !IsLocallyControlled() || !DefaultMappingContext)
	{
		return;
	}

	APlayerController* PlayerController = Cast<APlayerController>(GetController());
	ULocalPlayer* LocalPlayer = PlayerController ? PlayerController->GetLocalPlayer() : nullptr;
	if (!LocalPlayer)
	{
		return;
	}

	if (UEnhancedInputLocalPlayerSubsystem* InputSubsystem =
		ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer))
	{
		InputSubsystem->RemoveMappingContext(DefaultMappingContext);
		FModifyContextOptions Options;
		Options.bIgnoreAllPressedKeysUntilRelease=true;
		InputSubsystem->AddMappingContext(DefaultMappingContext, 0, Options);
		DrivingInputSubsystem = InputSubsystem;
		RefreshDrivingControls();
	}
}

bool ATestVehiclePawn::ApplyDefinition(bool bPreview)
{
	DynamicCamera->Configure(nullptr);
	VehiclePresentation->Configure(nullptr, CollisionRoot, VisualMesh, SkeletalVisual, bPreview);
	if (ConfigurationSource == EVehicleConfigurationSource::Legacy) { return true; }
	FString Error;
	if (ConfigurationSource != EVehicleConfigurationSource::Definition || !Definition || !Definition->Validate(Error)
		|| Definition->CollisionShape != EVehicleCollisionShape::ConvexMesh)
	{
		UE_LOG(LogTemp, Error, TEXT("%s: invalid VehicleDefinition %s: %s. No default fallback."),
			*GetName(), *GetNameSafe(Definition), *Error);
		return false;
	}
	CollisionRoot->SetStaticMesh(Definition->CollisionMesh);
	VehicleConfiguration::ApplyBody(*CollisionRoot, Definition->Physics);
	FVehicleVisualConfig StaticVisual = Definition->Visual;
	FString StaticError;
	if (!StaticVisual.Validate(StaticError))
	{
		// Definition validation already guarantees a usable skeletal path. Never
		// apply an unused invalid static transform or retain an old preview mesh.
		StaticVisual = {};
		StaticVisual.bVisible = false;
		StaticVisual.bHiddenInGame = true;
	}
	VehicleConfiguration::ApplyVisual(*VisualMesh, StaticVisual);
	VehiclePresentation->Configure(Definition->Presentation, CollisionRoot, VisualMesh, SkeletalVisual, bPreview);
	BallControlPoint->SetRelativeTransform(Definition->BallControlPoint);
	ForwardArrow->SetRelativeTransform(Definition->ForwardArrowTransform);
	ForwardArrow->ArrowColor = Definition->ForwardArrowColor;
	ForwardArrow->ArrowSize = Definition->ForwardArrowSize;
	ForwardArrow->ArrowLength = Definition->ForwardArrowLength;
	ForwardArrow->SetVisibility(Definition->bForwardArrowVisible);
	ForwardArrow->SetHiddenInGame(Definition->bForwardArrowHiddenInGame);
	UVehicleLocalConfig* Local = Definition->LocalConfig;
	VehicleConfiguration::ApplyCamera(*CameraBoom, *TopDownCamera, Local->Camera);
	if (!bPreview) { DynamicCamera->Configure(Local); }
	if (!bPreview)
	{
		verify(ArcadeMovement->ApplyConfiguration(Definition->Movement));
		verify(BallControl->ApplyConfiguration(Definition->BallControl, Definition->Movement.Drive.MaxForwardSpeed));
		verify(Health->ApplyConfiguration(Definition->Health));
		RuntimeCombatConfig = Definition->Combat;
		RuntimeAbilities = Definition->Abilities;
		verify(ImpactReceiver->ApplyConfiguration(Definition->Impact));
		DefaultMappingContext = Local->DefaultMappingContext;
		SteeringAction = Local->SteeringAction;
		ThrottleAction = Local->ThrottleAction;
		BrakeAction = Local->BrakeAction;
		HandbrakeAction = Local->HandbrakeAction;
		LaunchAction = Local->LaunchAction;
		PrimarySkillAction = Local->PrimarySkillAction;
		SelfRightAction = Local->SelfRightAction;
		CameraMouseAction = Local->CameraMouseAction;
		CameraStickAction = Local->CameraStickAction;
		UE_LOG(LogTemp, Log, TEXT("%s: using VehicleDefinition %s."), *GetName(), *GetNameSafe(Definition));
	}
	return true;
}

void ATestVehiclePawn::RemoveDefaultInputContext()
{
	if (auto* Subsystem = DrivingInputSubsystem.Get(); Subsystem && (bScreenContextActive || bRequireStickCenter))
	{
		Subsystem->RemoveMappingContext(ScreenDriveContext);
	}
	bScreenContextActive = false;
	bRequireStickCenter = false;
	DrivingInputSubsystem.Reset();
	APlayerController* PlayerController = Cast<APlayerController>(GetController());
	ULocalPlayer* LocalPlayer = PlayerController ? PlayerController->GetLocalPlayer() : nullptr;
	if (!LocalPlayer)
	{
		return;
	}

	if (UEnhancedInputLocalPlayerSubsystem* InputSubsystem =
		ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer))
	{
		if (DefaultMappingContext)
		{
			InputSubsystem->RemoveMappingContext(DefaultMappingContext);
		}
	}
}

void ATestVehiclePawn::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
	if (!DynamicCamera->CalculateView(DeltaTime,OutResult)) { Super::CalcCamera(DeltaTime,OutResult); }
}
void ATestVehiclePawn::OnCameraMouse(const FInputActionValue& Value)
{
	if (AHALVehicleTestPlayerController::AllowsVehicleCameraMouseInput(GetController())) { DynamicCamera->AddMouseDelta(Value.Get<FVector2D>()); }
}
void ATestVehiclePawn::OnCameraStick(const FInputActionValue& Value) { DynamicCamera->SetStickInput(Value.Get<FVector2D>()); }
void ATestVehiclePawn::OnCameraStickCompleted(const FInputActionValue& Value) { DynamicCamera->SetStickInput(FVector2D::ZeroVector); }

void ATestVehiclePawn::PushInputCommand()
{
	if (bScreenContextActive) { ComposeScreenDrive(); }
	if (!HALGameFlow::Permissions(GetWorld(),this).bDrive)
	{
		CurrentInputCommand.Reset();
		ManualThrottle = ManualSteering = ManualBrake = 0.f;
		bStickRequestsReverse = false;
	}
	CurrentInputCommand.Sanitize();
	PollHookSelection();
	SideShift->ObserveHandbrake(CurrentInputCommand.bHandbrake);
	if ((HasAuthority() || bNetworkPhysicsHistoryActive) && ArcadeMovement)
	{
		ArcadeMovement->SetInputCommand(CurrentInputCommand);
	}
}

void ATestVehiclePawn::SendInputSnapshot()
{
	if (HasAuthority() || bNetworkPhysicsHistoryActive || !IsLocallyControlled() || !Controller || !ArcadeMovement) { return; }
	FVehicleNetInputData Input;
	Input.Cmd = CurrentInputCommand;
	Input.InputSequence = ++NextClientInputSequence;
	if (Input.InputSequence == 0) { Input.InputSequence = ++NextClientInputSequence; }
	Input.Sanitize();
	// Phase 4 will align the local solver frame with the server's history.
	ServerSubmitVehicleInput(Input);
}

void ATestVehiclePawn::ServerSubmitVehicleInput_Implementation(const FVehicleNetInputData& Input)
{
	const bool bOwnedPlayerPawn = Cast<APlayerController>(Controller) && Controller->GetPawn() == this;
	if (!HasAuthority() || !bOwnedPlayerPawn || !ArcadeMovement || !Input.IsValidContinuousInput()
		|| !FVehicleNetInputData::IsNewerSequence(Input.InputSequence, LastAcceptedServerInputSequence))
	{
#if !UE_BUILD_SHIPPING
		if (CVarHALVehicleNetLog.GetValueOnGameThread() > 0)
		{
			UE_LOG(LogTemp, Warning, TEXT("Vehicle input rejected: %s Seq=%u Last=%u Valid=%d Owned=%d"),
				*GetNameSafe(this), Input.InputSequence, LastAcceptedServerInputSequence,
				Input.IsValidContinuousInput() ? 1 : 0, bOwnedPlayerPawn ? 1 : 0);
		}
#endif
		return;
	}
	LastAcceptedServerInputSequence = Input.InputSequence;
	ArcadeMovement->SetNetworkInput(Input);
	GetWorldTimerManager().SetTimer(RemoteInputTimeoutHandle, this, &ThisClass::ExpireRemoteInput,
		FMath::Clamp(RemoteInputTimeoutSeconds, 0.1f, 1.0f), false);
#if !UE_BUILD_SHIPPING
	if (CVarHALVehicleNetLog.GetValueOnGameThread() > 1)
	{
		UE_LOG(LogTemp, Log, TEXT("Vehicle input accepted: %s Seq=%u ServerFrame=%d Throttle=%.2f Brake=%.2f Steering=%.2f Handbrake=%d"),
			*GetNameSafe(this), Input.InputSequence, ArcadeMovement->GetLastPhysicsFrame(),
			Input.Cmd.Throttle, Input.Cmd.Brake, Input.Cmd.Steering, Input.Cmd.bHandbrake ? 1 : 0);
	}
#endif
}

void ATestVehiclePawn::ExpireRemoteInput()
{
	if (!HasAuthority() || !ArcadeMovement) { return; }
	ArcadeMovement->ResetInputCommand();
#if !UE_BUILD_SHIPPING
	if (CVarHALVehicleNetLog.GetValueOnGameThread() > 0)
	{
		UE_LOG(LogTemp, Log, TEXT("Vehicle input timed out: %s LastSeq=%u"),
			*GetNameSafe(this), LastAcceptedServerInputSequence);
	}
#endif
}

void ATestVehiclePawn::ServerRequestLaunch_Implementation(const FVehicleLaunchRequest& Request)
{
	ProcessLaunchRequest(Request);
}

void ATestVehiclePawn::ProcessLaunchRequest(const FVehicleLaunchRequest& Request)
{
	if (!HasAuthority() || !Cast<APlayerController>(Controller) || Controller->GetPawn() != this
		|| !FVehicleNetInputData::IsNewerSequence(Request.LaunchSequence, LastProcessedLaunchSequence))
	{
#if !UE_BUILD_SHIPPING
		if (CVarHALVehicleNetLog.GetValueOnGameThread() > 0)
		{
			UE_LOG(LogTemp, Warning, TEXT("Vehicle launch duplicate/invalid: %s Seq=%u Last=%u"),
				*GetNameSafe(this), Request.LaunchSequence, LastProcessedLaunchSequence);
		}
#endif
		return;
	}
	LastProcessedLaunchSequence = Request.LaunchSequence;
	ABasicBallActor* HeldBall = BallControl ? BallControl->GetHeldBall() : nullptr;
	const bool bMatchingBall = IsValid(HeldBall)
		&& HeldBall == Request.ExpectedBall
		&& Request.ExpectedBallStateSequence != 0
		&& HeldBall->GetBallState() == EBasicBallState::Controlled
		&& HeldBall->GetControlledBy() == this
		&& HeldBall->GetBallStateSequence() == Request.ExpectedBallStateSequence;
	const int32 CurrentFrame = ArcadeMovement ? ArcadeMovement->GetLastPhysicsFrame() : INDEX_NONE;
	const bool bRecoilFramePlausible = !bNetworkPhysicsHistoryActive
		|| (CurrentFrame >= 0 && Request.ServerPhysicsFrame >= CurrentFrame - 60
			&& Request.ServerPhysicsFrame <= CurrentFrame + 4);
	FVector RecoilDeltaVelocity = FVector::ZeroVector;
	// The reported pose can refine bearing only. Possession, launch timing, speed and hits remain authoritative.
	double AimYawOffset = 0.;
	if (bMatchingBall && !IsLocallyControlled() && bNetworkPhysicsHistoryActive)
	{
		const APlayerState* State = GetPlayerState();
		AimYawOffset = Request.ValidatePressYaw(CollisionRoot->GetForwardVector(), CollisionRoot->GetPhysicsAngularVelocityInRadians(),
			CurrentFrame, GetDefault<UPhysicsSettings>()->AsyncFixedTimeStepSize, State ? State->GetPingInMilliseconds() : 0.);
	}
	const bool bAccepted = bMatchingBall && BallControl
		&& BallControl->LaunchHeldBall(RecoilDeltaVelocity, AimYawOffset);
	if (bNetworkPhysicsHistoryActive && NetworkPhysicsHistory)
	{
		FVehicleRecoilAction Action;
		Action.LaunchSequence = Request.LaunchSequence;
		Action.DeltaVelocity = bAccepted ? RecoilDeltaVelocity : FVector::ZeroVector;
		// A client-supplied past frame is diagnostic, never an authority to rewind the server.
		// Rejection emits zero so the owning client's prediction is corrected by history.
		NetworkPhysicsHistory->EnqueueImmediateAction_External(Action, Request.LaunchSequence, true);
	}
	else if (bAccepted && ArcadeMovement)
	{
		ArcadeMovement->QueueRecoil(RecoilDeltaVelocity);
	}
	const float LaunchServerTime = GetWorld()->GetTimeSeconds();
	if (bAccepted && VehiclePresentation) { VehiclePresentation->PublishAcceptedLaunch(Request.LaunchSequence, LaunchServerTime); }
	if (!IsLocallyControlled())
	{
		const bool bSurvivingBall = bAccepted && IsValid(HeldBall);
		ClientLaunchResult(Request.LaunchSequence, bAccepted,
			bSurvivingBall ? HeldBall->GetBallStateSequence() : 0, LaunchServerTime,
			bSurvivingBall && HeldBall->SupportsFlightPresentation() ? HeldBall->GetBallPresentation()->GetFlightSample() : FHALBallFlightSample{});
	}
#if !UE_BUILD_SHIPPING
	if (CVarHALVehicleNetLog.GetValueOnGameThread() > 0)
	{
		UE_LOG(LogTemp, Log, TEXT("Vehicle launch %s: %s Seq=%u ClientFrame=%d ReportedServerFrame=%d ActualServerFrame=%d RecoilFramePlausible=%d BallSeq=%u NoseYaw=%.2f PressYawRaw=%d AimOffset=%.2f"),
			bAccepted ? TEXT("accepted") : TEXT("rejected"), *GetNameSafe(this),
			Request.LaunchSequence, Request.ClientPhysicsFrame,
			Request.ServerPhysicsFrame, CurrentFrame, bRecoilFramePlausible ? 1 : 0,
			Request.ExpectedBallStateSequence, GetActorForwardVector().Rotation().Yaw, int32(Request.PressedYawCentidegrees), AimYawOffset);
	}
#else
	(void)bAccepted;
#endif
}

void ATestVehiclePawn::ClientLaunchResult_Implementation(
	uint32 LaunchSequence, bool bAccepted, uint32 BallStateSequence, float ServerTimeSeconds, const FHALBallFlightSample& Flight)
{
	if (!FVehicleNetInputData::IsNewerSequence(LaunchSequence, LastReceivedLaunchResultSequence)) { return; }
	LastReceivedLaunchResultSequence = LaunchSequence;
	if (PredictedShotBall.IsValid()) { PredictedShotBall->GetBallPresentation()->ResolveLocalShot(LaunchSequence,bAccepted,Flight); }
	if (VehiclePresentation) { VehiclePresentation->ReceiveLaunchResult(LaunchSequence, bAccepted, ServerTimeSeconds); }
#if !UE_BUILD_SHIPPING
	if (CVarHALVehicleNetLog.GetValueOnGameThread() > 0)
	{
		UE_LOG(LogTemp, Log, TEXT("Vehicle launch result: %s Seq=%u Accepted=%d BallSeq=%u"),
			*GetNameSafe(this), LaunchSequence, bAccepted ? 1 : 0, BallStateSequence);
	}
#else
	(void)bAccepted;
	(void)BallStateSequence;
#endif
}

void ATestVehiclePawn::ResetInputCommand()
{
	CurrentInputCommand.Reset();
	ManualSteering = ManualThrottle = ManualBrake = 0.f;
	ScreenStick = FVector2D::ZeroVector;
	bStickRequestsReverse = false;
	LastScreenTurnSide = 1.f;
	SideShift->ObserveHandbrake(false);
	if (ArcadeMovement)
	{
		ArcadeMovement->ResetInputCommand();
	}
}

void ATestVehiclePawn::OnSteeringInput(const FInputActionValue& Value)
{
	ManualSteering = CurrentInputCommand.Steering = Value.Get<float>();
	PushInputCommand();
}

void ATestVehiclePawn::OnSteeringCompleted(const FInputActionValue& Value)
{
	ManualSteering = CurrentInputCommand.Steering = 0.0f;
	PushInputCommand();
}

void ATestVehiclePawn::OnThrottleStarted(const FInputActionValue& Value)
{
	ManualThrottle = CurrentInputCommand.Throttle = 1.0f;
	PushInputCommand();
}

void ATestVehiclePawn::OnThrottleCompleted(const FInputActionValue& Value)
{
	ManualThrottle = CurrentInputCommand.Throttle = 0.0f;
	PushInputCommand();
}

void ATestVehiclePawn::OnBrakeStarted(const FInputActionValue& Value)
{
	ManualBrake = CurrentInputCommand.Brake = 1.0f;
	PushInputCommand();
}

void ATestVehiclePawn::OnBrakeCompleted(const FInputActionValue& Value)
{
	ManualBrake = CurrentInputCommand.Brake = 0.0f;
	PushInputCommand();
}

void ATestVehiclePawn::OnHandbrakeStarted(const FInputActionValue& Value)
{
	CurrentInputCommand.bHandbrake = true;
	PushInputCommand();
}

void ATestVehiclePawn::OnHandbrakeCompleted(const FInputActionValue& Value)
{
	CurrentInputCommand.bHandbrake = false;
	PushInputCommand();
}

void ATestVehiclePawn::OnLaunchStarted(const FInputActionValue& Value)
{
	if (HookThrow->BlocksActions()) { return; }
	if (UHALAbilitySystemComponent::IsActorStunned(this)) { return; }
	if (VehicleRecovery && VehicleRecovery->IsExecuting()) { return; }
	CurrentInputCommand.bLaunch = true;
	PushInputCommand();
	FVehicleLaunchRequest Request;
	Request.LaunchSequence = ++NextLaunchSequence;
	if (Request.LaunchSequence == 0) { Request.LaunchSequence = ++NextLaunchSequence; }
	Request.ClientPhysicsFrame = ArcadeMovement
		? ArcadeMovement->GetLastPhysicsFrame() : INDEX_NONE;
	ABasicBallActor* ObservedBall = HasAuthority() && BallControl ? BallControl->GetHeldBall() : nullptr;
	if (!HasAuthority())
	{
		for (TActorIterator<ABasicBallActor> It(GetWorld()); It; ++It)
		{
			if (It->GetBallState() != EBasicBallState::Controlled || It->GetControlledBy() != this) { continue; }
			if (ObservedBall) { ObservedBall = nullptr; break; } // Never predict ambiguous ownership.
			ObservedBall = *It;
		}
	}
	if (IsValid(ObservedBall) && !ObservedBall->AllowsNormalLaunch()) { return; }
	Request.ExpectedBall = ObservedBall;
	Request.ExpectedBallStateSequence = IsValid(ObservedBall)
		? ObservedBall->GetBallStateSequence() : 0;
	if (!HasAuthority() && IsLocallyControlled() && IsValid(ObservedBall) && BallControl)
	{
		Request.CapturePressYaw(CollisionRoot->GetForwardVector());
		FVector Velocity;
		if (BallControl->GetNormalShotVelocity(Velocity) && ObservedBall->GetBallPresentation()->PredictLocalShot(*this,Request.LaunchSequence,Velocity))
		{ PredictedShotBall = ObservedBall; }
		if (VehiclePresentation) { VehiclePresentation->PredictLaunchRebound(Request.LaunchSequence); }
	}
	if (bNetworkPhysicsHistoryActive && NetworkPhysicsHistory && Request.ClientPhysicsFrame >= 0
		&& NetworkPhysicsHistory->IsNetworkPhysicsTickOffsetAssigned())
	{
		const int32 TargetLocalFrame = Request.ClientPhysicsFrame + 1;
		Request.ServerPhysicsFrame = TargetLocalFrame
			+ UE::NetworkPhysicsUtils::GetNetworkPhysicsTickOffset_External(GetWorld());
		if (!HasAuthority() && IsValid(ObservedBall) && BallControl)
		{
			FVehicleRecoilAction Prediction;
			Prediction.LaunchSequence = Request.LaunchSequence;
			Prediction.DeltaVelocity = BallControl->CalculateRecoilDeltaVelocity();
			NetworkPhysicsHistory->EnqueueScheduledActionAtFrame_External(
				Prediction, Request.LaunchSequence, TargetLocalFrame, false);
		}
	}
	if (HasAuthority()) { ProcessLaunchRequest(Request); }
	else { ServerRequestLaunch(Request); }
}

void ATestVehiclePawn::OnLaunchCompleted(const FInputActionValue& Value)
{
	CurrentInputCommand.bLaunch = false;
	PushInputCommand();
}

bool ATestVehiclePawn::RequestPrimarySkill()
{
	FVehicleInputCmd Request = CurrentInputCommand;
	Request.bPrimarySkill = true;
	return DispatchAbilityInput(Request);
}

bool ATestVehiclePawn::DispatchAbilityInput(const FVehicleInputCmd& Request)
{
	if (!Request.bPrimarySkill || !IsLocallyControlled() || !bConfigurationValid) { return false; }
	UHALAbilitySystemComponent* ASC = Cast<UHALAbilitySystemComponent>(GetAbilitySystemComponent());
	// Discrete gameplay is dispatched once on the GT; it never enters the Chaos history/RPC payload.
	const auto* State=GetPlayerState<AHALPlayerState>();
	if(!ASC||!State||!State->AreVehicleAbilitiesReady(this)) { return false; }
	if(SideShift->UsesPrimary()) { return SideShift->Request(SkillSide(Request),Request.bHandbrake); }
	if (HookThrow->IsPrimaryFor(*ASC)) { return HookThrow->RequestCast(); }
	if (UHALBatarangAbility::ConfigFor(this))
	{
		if (ActiveBatarang && ActiveBatarang->GetState().Phase != EHALDartPhase::Pinned) { return false; }
		const int8 Mirror = SkillSide(Request) < -.15f ? -1 : 1;
		if (HasAuthority()) { ServerBatarangInput_Implementation(Mirror,ActiveBatarang != nullptr,ActiveBatarang); }
		else { ServerBatarangInput(Mirror,ActiveBatarang != nullptr,ActiveBatarang); }
		return true;
	}
	return ASC->TryActivateAbilityInput(HALGameplayTags::Input_Ability_Primary);
}

void ATestVehiclePawn::ServerBatarangInput_Implementation(int8 Mirror, bool bDetonate, AHALBatarang* ExpectedDart)
{
	if (Mirror != -1 && Mirror != 1) { return; }
	auto* ASC = Cast<UHALAbilitySystemComponent>(GetAbilitySystemComponent());
	const auto* PS = GetPlayerState<AHALPlayerState>();
	if (!ASC || !PS || !PS->AreVehicleAbilitiesReady(this) || !UHALBatarangAbility::ConfigFor(this)) { return; }
	if (bDetonate)
	{
		if (IsValid(ActiveBatarang) && ActiveBatarang == ExpectedDart) { ActiveBatarang->RequestDetonation(); }
		return;
	}
	if (!ActiveBatarang)
	{
		TGuardValue<int8> ReleaseSide(BatarangThrowMirror,Mirror);
		ASC->TryActivateAbilityInput(HALGameplayTags::Input_Ability_Primary);
	}
}

void ATestVehiclePawn::OnPrimarySkillStarted(const FInputActionValue& Value)
{
	CurrentInputCommand.bPrimarySkill = true;
	DispatchAbilityInput(CurrentInputCommand);
}

void ATestVehiclePawn::OnPrimarySkillCompleted(const FInputActionValue& Value)
{
	CurrentInputCommand.bPrimarySkill = false;
}

void ATestVehiclePawn::SetSelfRightHeld(bool bHeld)
{
	if (!IsLocallyControlled() || !Controller || !bConfigurationValid) { return; }
	if (CurrentInputCommand.bSelfRight == bHeld) { return; }
	if (bHeld && HookThrow->BlocksActions()) { return; }
	CurrentInputCommand.bSelfRight = bHeld; PushInputCommand();
	if (!HasAuthority() && !bNetworkPhysicsHistoryActive) { SendInputSnapshot(); }
	if (CurrentInputCommand.bSelfRight) { VehicleRecovery->PressRecovery(); }
}
void ATestVehiclePawn::OnSelfRightStarted(const FInputActionValue& Value) { SetSelfRightHeld(true); }
void ATestVehiclePawn::OnSelfRightCompleted(const FInputActionValue& Value) { SetSelfRightHeld(false); }

void ATestVehiclePawn::OnCollisionRootHit(
	UPrimitiveComponent* HitComponent,
	AActor* OtherActor,
	UPrimitiveComponent* OtherComponent,
	FVector NormalImpulse,
	const FHitResult& Hit)
{
	if (HasAuthority() && VehiclePresentation)
	{
		VehiclePresentation->HandleSparkContact(OtherComponent, NormalImpulse, Hit);
	}
	if (HasAuthority() && HitComponent && IsValid(OtherActor) && !OtherActor->IsA<ABasicBallActor>() && FMath::Abs(Hit.ImpactNormal.Z)<.74f
		&& (!OtherActor->IsA<ATestVehiclePawn>() || GetUniqueID()<OtherActor->GetUniqueID()))
	{
		const float DeltaSpeed=NormalImpulse.Size()/FMath::Max(1.f,HitComponent->GetMass());
		const double Now=GetWorld()->GetTimeSeconds();
		if (DeltaSpeed>125.f && Now-LastBodySound>.20)
		{
			LastBodySound=Now;
			HALSound::Broadcast(this,EHALMatchSound::BodyImpact,Hit.ImpactPoint,FMath::Clamp(DeltaSpeed/740.f,.20f,1.f));
		}
	}
	if (BallControl)
	{
		BallControl->HandleVehicleCollision(NormalImpulse, Hit);
	}
}


void ATestVehiclePawn::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (!HasActorBegunPlay() && !GetWorld()->IsGameWorld()) { ApplyDefinition(true); }
}

void ATestVehiclePawn::PreInitializeComponents()
{
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		// Blueprint editor and thumbnail previews spawn the actor into a world that never simulates.
		// OnConstruction already applies the preview configuration there, and the authoritative checks
		// below assume gameplay components a preview actor is not guaranteed to have.
		Super::PreInitializeComponents();
		return;
	}
	const bool bWantsNetworkHistory = NetworkPhysicsSettings && NetworkPhysicsSettings->SettingsDataAsset
		&& GetNetMode() != NM_Standalone && !AHALVehicleTestGameMode::IsTestWorld(GetWorld()) && UPhysicsSettings::Get()->PhysicsPrediction.bEnablePhysicsPrediction;
	if (NetworkPhysicsHistory) { NetworkPhysicsHistory->SetIsReplicated(bWantsNetworkHistory); }
	if (bWantsNetworkHistory)
	{
		SetPhysicsReplicationMode(EPhysicsReplicationMode::Resimulation);
	}
	bConfigurationValid = ApplyDefinition(false);
	if (!GetMutableDefault<UVehicleKnockbackSettings>()->InitializeRules()) { bConfigurationValid = false; }
	if (!ImpactReceiver || !ImpactReceiver->CheckConfiguredRules()) { bConfigurationValid = false; }
	if (!bConfigurationValid)
	{
		if (!CollisionRoot)
		{
			UE_LOG(LogTemp, Error, TEXT("%s: invalid configuration and no collision root to disable."), *GetName());
		}
		else
		{
			CollisionRoot->SetSimulatePhysics(false);
			CollisionRoot->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
	}
	Super::PreInitializeComponents();
}

void ATestVehiclePawn::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	// Keep ball contact on the fist while extension hits use the combat impulse only.
	CollisionRoot->SetCollisionResponseToChannel(ASpringPunchGimmick::ExtensionCollisionChannel, ECR_Ignore);
	const bool bHasSettings = NetworkPhysicsSettings && NetworkPhysicsSettings->SettingsDataAsset
		&& GetNetMode() != NM_Standalone && !AHALVehicleTestGameMode::IsTestWorld(GetWorld());
	if (bHasSettings && !UPhysicsSettings::Get()->PhysicsPrediction.bEnablePhysicsPrediction)
	{
		UE_LOG(LogTemp, Error, TEXT("%s: Network Physics asset assigned, but Physics Prediction is disabled in project settings."), *GetNameSafe(this));
	}
	else if (bHasSettings && ArcadeMovement && NetworkPhysicsHistory && CollisionRoot->IsSimulatingPhysics())
	{
		// Client initial component properties arrive before BeginPlay; history must exist first.
		NetworkPhysicsHistory->CreateDataHistory<FVehiclePhysicsHistoryTraits>(ArcadeMovement);
		NetworkPhysicsHistory->Activate(true);
		NetworkPhysicsHistory->SetActionHandler(ArcadeMovement);
		bNetworkPhysicsHistoryActive = true;
	}
}

#if WITH_EDITOR
bool ATestVehiclePawn::CanEditChange(const FProperty* Property) const
{
	if (ConfigurationSource == EVehicleConfigurationSource::Definition && Property
		&& Property->GetOwnerClass() == StaticClass() && Property->HasAnyPropertyFlags(CPF_Edit)
		&& Property->GetFName() != GET_MEMBER_NAME_CHECKED(ATestVehiclePawn, ConfigurationSource)
		&& Property->GetFName() != GET_MEMBER_NAME_CHECKED(ATestVehiclePawn, Definition)) { return false; }
	return Super::CanEditChange(Property);
}
#endif

void ATestVehiclePawn::ApplyVehicleInputCommand(const FVehicleInputCmd& Command)
{
	CurrentInputCommand = Command;
	CurrentInputCommand.Sanitize();
	if (SideShift)
	{
		SideShift->ObserveHandbrake(CurrentInputCommand.bHandbrake);
	}
	if (ArcadeMovement)
	{
		ArcadeMovement->SetInputCommand(CurrentInputCommand);
	}
}
