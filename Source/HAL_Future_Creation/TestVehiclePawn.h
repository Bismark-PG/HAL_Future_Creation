// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "AbilitySystemInterface.h"
#include "VehicleInputCmd.h"
#include "VehicleNetPhysicsData.h"
#include "VehicleConfigurationTypes.h"
#include "HALCombatTypes.h"
#include "HALAbilityTypes.h"
#include "HALBallPresentationTypes.h"
#include "TestVehiclePawn.generated.h"

class UArcadeVehicleMovementComponent;
class AHALBatarang;
class ABasicBallActor;
class UHALShockedPresentationComponent;
class UHALVehicleDoodleStatusComponent;
class UHALBattleTopComponent;
class UHALBullChargeComponent;
class UHALSideShiftComponent;
class UHALHookComponent;
class UHALPursuitTargetComponent;
class AHALPlayerState;
class UArrowComponent;
class UBallControlComponent;
class UCameraComponent;
class UInputAction;
class UInputMappingContext;
class UNetworkPhysicsComponent;
class UNetworkPhysicsSettingsComponent;
class UPhysicsConstraintComponent;
class UPrimitiveComponent;
class USceneComponent;
class USpringArmComponent;
class UStaticMeshComponent;
class UVehicleHealthComponent;
class UHALImpactReceiverComponent;
class UHALMovementEffectBridge;
class UHALAbilitySystemComponent;
class UHALMovementAreaReceiver;
class UHALHealingAreaReceiver;
class UHALEnergyAreaReceiver;
class UHALBoostAreaReceiver;
class UHALVehiclePresentationComponent;
class UHALVehicleStatusFXComponent;
class UHALDamageFeedbackComponent;
class UVehicleRecoveryComponent;
class USkeletalMeshComponent;
class UHALDynamicCameraComponent;
struct FInputActionValue;
struct FHALVehicleLifecycleSeed;

/** Minimal player vehicle used to validate MVP-A ground handling. */
class UVehicleDefinition;

UCLASS()
class HAL_FUTURE_CREATION_API ATestVehiclePawn : public APawn, public IAbilitySystemInterface
{
	GENERATED_BODY()
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALVehicleAbilityTestAccess;
	friend struct FHALSideShiftTestAccess;
	friend struct FHALCameraTestAccess;
#endif

public:
	ATestVehiclePawn();

	virtual void PreInitializeComponents() override;
	virtual void PostInitializeComponents() override;
	virtual void OnConstruction(const FTransform& Transform) override;
	EVehicleConfigurationSource GetConfigurationSource() const { return ConfigurationSource; }
	const UVehicleDefinition* GetVehicleDefinition() const { return Definition; }
	/** Immutable per-Avatar snapshot; not read back from a mutable source DA during binding. */
	const FHALVehicleAbilityConfig& GetVehicleAbilityConfig() const { return RuntimeAbilities; }
	bool IsConfigurationValid() const { return bConfigurationValid && !bLifecycleRetired; }
	/** Game-thread command before per-effect physics restrictions. */
	FVehicleInputCmd GetVehicleInputIntent() const { return CurrentInputCommand; }
	/** Receiving an effect is independent from owning input or being allowed to cast a skill. */
	virtual bool CanReceiveSkillEffects() const;
	bool GetLifecycleSeed(FHALVehicleLifecycleSeed& Out) const;
	void RetireForVehicleTransition();
	void RefreshAbilitySystemBinding() { InitializeAbilitySystem(); }
	/** Local UI transition sends neutral intent through the ordinary input/history path. */
	void NeutralizeInputForMenu();
	/** Remove only this vehicle's IMC while a local menu owns input. Re-add ignores held keys until release. */
	void SetMenuInputActive(bool bMenu);
	void RefreshDrivingControls();
	void PollHookSelection();
	bool GetScreenHookAxis(FVector2D& OutAxis) const;
	/** Stable Avatar/ASC/room ownership, separate from the physics step's ability to drive. */
	bool IsLocalInputAvatarLinked() const;
	/** Requires one ready movement sample per binding; temporary recovery cannot undo that initialization. */
	bool IsLocalInputInitialized();
#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* Property) const override;
#endif

	virtual void BeginPlay() override;
	virtual void PawnClientRestart() override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void OnRep_PlayerState() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	bool IsReplicatedElectricBounceActive() const { return bReplicatedElectricBounceActive; }
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;
	virtual void UnPossessed() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;

	UFUNCTION(BlueprintPure, Category = "Vehicle|Input")
	FVehicleInputCmd GetCurrentInputCommand() const { return CurrentInputCommand; }
	void ApplyVehicleInputCommand(const FVehicleInputCmd& Command);
	/** Local discrete request shared by Enhanced Input and the test console. No target or result parameters. */
	bool RequestPrimarySkill();
	/** The follow-up addresses this cast's server-owned dart, never a client-selected victim. */
	AHALBatarang* GetActiveBatarang() const { return ActiveBatarang; }
	/** Both physical edges share the Enhanced Input path. Only a fresh down edge submits a recovery tap. */
	void SetSelfRightHeld(bool bHeld);
	const UInputAction* GetSelfRightAction() const { return SelfRightAction; }
	const UInputAction* GetSteeringAction() const { return SteeringAction; }
	const UInputAction* GetThrottleAction() const { return ThrottleAction; }
	const UInputAction* GetBrakeAction() const { return BrakeAction; }
	const UInputAction* GetHandbrakeAction() const { return HandbrakeAction; }
	const UInputAction* GetLaunchAction() const { return LaunchAction; }
	const UInputAction* GetPrimarySkillAction() const { return PrimarySkillAction; }

protected:
	friend class AHALBatarang;
	friend class UHALBatarangAbility;
	UPROPERTY(Replicated) TObjectPtr<AHALBatarang> ActiveBatarang;
	UFUNCTION(Server,Reliable) void ServerBatarangInput(int8 Mirror, bool bDetonate, AHALBatarang* ExpectedDart);
	int8 BatarangThrowMirror = 1;
	virtual void InitializeAbilitySystem();
	/** Shared presentation/movement receivers; caller owns ASC identity and grants. */
	void BindVehicleAbilitySystem(UHALAbilitySystemComponent* ASC, int32 MovementOwnerId);
	void UninitializeAbilitySystem();
	virtual void GatherCurrentMovement() override;

	UPROPERTY(EditAnywhere, Category = "Vehicle|Configuration")
	EVehicleConfigurationSource ConfigurationSource = EVehicleConfigurationSource::Legacy;

	UPROPERTY(EditAnywhere, Category = "Vehicle|Configuration", meta = (EditCondition = "ConfigurationSource == EVehicleConfigurationSource::Definition"))
	TObjectPtr<UVehicleDefinition> Definition;

	UPROPERTY(VisibleInstanceOnly, Category = "Vehicle|Configuration")
	bool bConfigurationValid = true;

	bool ApplyDefinition(bool bPreview);

	/** Hidden physics mesh. Assign a centered, low-profile mesh with simple convex collision. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UStaticMeshComponent> CollisionRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UStaticMeshComponent> VisualMesh;

	/** Optional visual-only mesh; collision and simulation remain on VehiclePhysicsBody. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<USkeletalMeshComponent> SkeletalVisual;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UHALVehiclePresentationComponent> VehiclePresentation;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Vehicle|Components")
	TObjectPtr<UHALVehicleStatusFXComponent> StatusFXPresentation;
	UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Vehicle|Components")
	TObjectPtr<UHALDamageFeedbackComponent> DamageFeedback;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Vehicle|Components")
	TObjectPtr<UHALShockedPresentationComponent> ShockedPresentation;
	/** Comic status marks over the car: stun stars and low health sweat. Presentation only. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Vehicle|Components")
	TObjectPtr<UHALVehicleDoodleStatusComponent> DoodleStatus;
	UPROPERTY(VisibleAnywhere, Category="Vehicle|Abilities")
	TObjectPtr<UHALBattleTopComponent> BattleTop;
	UPROPERTY(VisibleAnywhere, Category="Vehicle|Abilities")
	TObjectPtr<UHALBullChargeComponent> BullCharge;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Vehicle", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UHALSideShiftComponent> SideShift;
	UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Vehicle",meta=(AllowPrivateAccess="true"))
	TObjectPtr<UHALHookComponent> HookThrow;
	UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Vehicle|Components")
	TObjectPtr<UHALPursuitTargetComponent> PursuitTarget;

	/** Editor reference for the physical forward direction. Hidden during play by default. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UArrowComponent> ForwardArrow;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UArcadeVehicleMovementComponent> ArcadeMovement;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components") TObjectPtr<UVehicleRecoveryComponent> VehicleRecovery;

	/** Assign the UE Network Physics Settings Data Asset here to opt this vehicle into phase 4. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UNetworkPhysicsSettingsComponent> NetworkPhysicsSettings;

	/** Stable default subobject so the client can resolve replicated history on the initial actor bunch. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UNetworkPhysicsComponent> NetworkPhysicsHistory;
	bool bNetworkPhysicsHistoryActive = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<USceneComponent> BallControlPoint;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UPhysicsConstraintComponent> BallConstraint;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UBallControlComponent> BallControl;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UVehicleHealthComponent> Health;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UHALImpactReceiverComponent> ImpactReceiver;
	UPROPERTY(VisibleAnywhere, Category = "Vehicle|Components")
	TObjectPtr<UHALMovementEffectBridge> MovementEffectBridge;

	UPROPERTY(VisibleAnywhere, Category="Vehicle|Components")
	TObjectPtr<UHALMovementAreaReceiver> MovementAreaReceiver;
	UPROPERTY(VisibleAnywhere, Category="Vehicle|Components")
	TObjectPtr<UHALHealingAreaReceiver> HealingAreaReceiver;
	UPROPERTY(VisibleAnywhere, Category="Vehicle|Components")
	TObjectPtr<UHALEnergyAreaReceiver> EnergyAreaReceiver;
	UPROPERTY(VisibleAnywhere, Category="Vehicle|Components")
	TObjectPtr<UHALBoostAreaReceiver> BoostAreaReceiver;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<USpringArmComponent> CameraBoom;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UCameraComponent> TopDownCamera;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Vehicle|Components") TObjectPtr<UHALDynamicCameraComponent> DynamicCamera;

	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input")
	TObjectPtr<UInputMappingContext> DefaultMappingContext;

	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input")
	TObjectPtr<UInputAction> SteeringAction;

	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input")
	TObjectPtr<UInputAction> ThrottleAction;

	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input")
	TObjectPtr<UInputAction> BrakeAction;

	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input")
	TObjectPtr<UInputAction> HandbrakeAction;

	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input")
	TObjectPtr<UInputAction> LaunchAction;
	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input")
	TObjectPtr<UInputAction> PrimarySkillAction;
	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input") TObjectPtr<UInputAction> SelfRightAction;
	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input") TObjectPtr<UInputAction> CameraMouseAction;
	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Input") TObjectPtr<UInputAction> CameraStickAction;

	/** Unreliable client input snapshots per second until Network Physics history is wired in phase 4. */
	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Network", meta = (ClampMin = "1.0", ClampMax = "60.0", Units = "Hz"))
	float ClientInputSendRateHz = 30.0f;

	/** Server releases a held input after this many seconds without a fresh snapshot. */
	UPROPERTY(EditDefaultsOnly, Category = "Vehicle|Network", meta = (ClampMin = "0.1", ClampMax = "1.0", Units = "s"))
	float RemoteInputTimeoutSeconds = 0.25f;

private:
	UPROPERTY(ReplicatedUsing=OnRep_ElectricBounceActive)
	bool bReplicatedElectricBounceActive = false;

	UFUNCTION()
	void OnRep_ElectricBounceActive();


	bool bLifecycleRetired = false;
	void ResetLocalInputReadiness();
	TWeakObjectPtr<AController> LocalInputController;
	TWeakObjectPtr<AHALPlayerState> LocalInputPlayer;
	FGuid LocalInputEpoch;
	bool bLocalInputInitialized=false;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALPresentationTestAccess;
#endif
	void RefreshStatusFXBinding();
	FVehicleCombatConfig RuntimeCombatConfig;
	UPROPERTY(Transient) FHALVehicleAbilityConfig RuntimeAbilities;
	void AddDefaultInputContext();
	void RemoveDefaultInputContext();
	void PushInputCommand();
	void ResetInputCommand();
	void SendInputSnapshot();
	void ExpireRemoteInput();
	void ProcessLaunchRequest(const FVehicleLaunchRequest& Request);
	bool DispatchAbilityInput(const FVehicleInputCmd& Request);

	UFUNCTION(Server, Unreliable)
	void ServerSubmitVehicleInput(const FVehicleNetInputData& Input);

	UFUNCTION(Server, Reliable)
	void ServerRequestLaunch(const FVehicleLaunchRequest& Request);

	UFUNCTION(Client, Reliable)
	void ClientLaunchResult(uint32 LaunchSequence, bool bAccepted, uint32 BallStateSequence, float ServerTimeSeconds,
		const FHALBallFlightSample& Flight);

	void OnSteeringInput(const FInputActionValue& Value);
	void OnSteeringCompleted(const FInputActionValue& Value);
	void PrepareScreenDriveMapping();
	void OnScreenStick(const FInputActionValue& Value);
	void OnScreenStickReleased(const FInputActionValue& Value);
	void ComposeScreenDrive();
	float SkillSide(const FVehicleInputCmd& Request) const;
	FQuat DrivingView() const;
	UPROPERTY(Transient) TObjectPtr<UInputAction> ScreenDriveAction;
	UPROPERTY(Transient) TObjectPtr<UInputMappingContext> ScreenDriveContext;
	TWeakObjectPtr<class UEnhancedInputLocalPlayerSubsystem> DrivingInputSubsystem;
	FVector2D ScreenStick = FVector2D::ZeroVector;
	float ManualSteering = 0.f, ManualThrottle = 0.f, ManualBrake = 0.f, LastScreenTurnSide = 1.f;
	bool bStickRequestsReverse = false;
	bool bScreenContextActive = false, bRequireStickCenter = false;
	void OnThrottleStarted(const FInputActionValue& Value);
	void OnThrottleCompleted(const FInputActionValue& Value);
	void OnBrakeStarted(const FInputActionValue& Value);
	void OnBrakeCompleted(const FInputActionValue& Value);
	void OnHandbrakeStarted(const FInputActionValue& Value);
	void OnHandbrakeCompleted(const FInputActionValue& Value);
	void OnLaunchStarted(const FInputActionValue& Value);
	void OnLaunchCompleted(const FInputActionValue& Value);
	void OnPrimarySkillStarted(const FInputActionValue& Value);
	void OnPrimarySkillCompleted(const FInputActionValue& Value);
	void OnSelfRightStarted(const FInputActionValue& Value);
	void OnSelfRightCompleted(const FInputActionValue& Value);
	void OnCameraMouse(const FInputActionValue& Value);
	void OnCameraStick(const FInputActionValue& Value);
	void OnCameraStickCompleted(const FInputActionValue& Value);

	double LastBodySound = -1.;
	UFUNCTION()
	void OnCollisionRootHit(
		UPrimitiveComponent* HitComponent,
		AActor* OtherActor,
		UPrimitiveComponent* OtherComponent,
		FVector NormalImpulse,
		const FHitResult& Hit);

	UPROPERTY(VisibleInstanceOnly, Category = "Vehicle|Input")
	FVehicleInputCmd CurrentInputCommand;

	FTimerHandle InputSendTimerHandle;
	FTimerHandle RemoteInputTimeoutHandle;
	uint32 NextClientInputSequence = 0;
	uint32 LastAcceptedServerInputSequence = 0;
	uint32 NextLaunchSequence = 0;
	uint32 LastProcessedLaunchSequence = 0;
	uint32 LastReceivedLaunchResultSequence = 0;
	TWeakObjectPtr<ABasicBallActor> PredictedShotBall;
};
