#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Controller.h"
#include "TestVehiclePawn.h"
#include "HALTitleDemoVehicle.generated.h"

class ABasicBallActor;
class AHALElectricWallGimmick;

UENUM(BlueprintType)
enum class EHALTitleDemoBehavior : uint8
{
	None,
	ChaseBall,
	ChaseSpecialBall,
	AttackWithBall,
	ChaseRival,
	FreeRoam,
	SeekGimmick
};

/** Title-screen only non-player controller. Owns a transient AHALPlayerState so the demo car uses the formal GAS, skill and recovery paths. Never a PlayerController: no input context, camera or recovery prompt. */
UCLASS(NotBlueprintable, Transient)
class HAL_FUTURE_CREATION_API AHALTitleDemoController : public AController
{
	GENERATED_BODY()
public:
	virtual void PostInitializeComponents() override;
	virtual void InitPlayerState() override;
	void AssignDemoPlayerId(int32 Id);
};

/** Immortal autonomous brawler for the title/menu attract scene. Place 2-4 in M_MainEntry and pick a Definition per instance. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API AHALTitleDemoVehicle : public ATestVehiclePawn
{
	GENERATED_BODY()
public:
	AHALTitleDemoVehicle();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void PreInitializeComponents() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void FellOutOfWorld(const UDamageType& DamageType) override;

	UPROPERTY(EditAnywhere, Category="Title Demo|Vehicle") bool bHideForwardArrow = true;

	UPROPERTY(EditAnywhere, Category="Title Demo|AI") bool bEnableAI = true;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0.02", ClampMax="0.5", Units="s")) float AIUpdateInterval = 0.12f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0.2", ClampMax="1.0")) float BaseThrottle = 0.85f;
	/** Heading error that produces full steering. */
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="10", ClampMax="120", Units="Degrees")) float SteeringFullAngleDeg = 45.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0", ClampMax="1")) float SteeringWobbleAmplitude = 0.3f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0.05", ClampMax="5", Units="Hz")) float SteeringWobbleFrequency = 0.7f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="10", ClampMax="180", Units="Degrees")) float DriftAngleThresholdDeg = 55.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0", ClampMax="5000", Units="CentimetersPerSecond")) float DriftMinSpeed = 600.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0", ClampMax="1000", Units="CentimetersPerSecond")) float StuckSpeed = 140.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0.2", ClampMax="10", Units="s")) float StuckSeconds = 0.75f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0.1", ClampMax="5", Units="s")) float ReverseEscapeSeconds = 0.85f;
	UPROPERTY(EditAnywhere, Category="Title Demo|AI", meta=(ClampMin="0.0", ClampMax="3.0", Units="s")) float EscapeDriftSeconds = 0.7f;

	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="1.0", ClampMax="20.0", Units="s")) float BehaviorDurationMin = 3.5f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="1.0", ClampMax="30.0", Units="s")) float BehaviorDurationMax = 7.0f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="100", ClampMax="2000", Units="Centimeters")) float SeparationRadius = 460.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="0", ClampMax="1.5")) float SeparationWeight = 0.65f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="100", ClampMax="2000", Units="Centimeters")) float CrowdRadius = 560.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="0.3", ClampMax="10.0", Units="s")) float CrowdDisperseSeconds = 0.8f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="100", ClampMax="2000", Units="Centimeters")) float RoamWaypointReachRadius = 450.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="100", ClampMax="1500", Units="Centimeters")) float GimmickReachRadius = 350.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Behavior", meta=(ClampMin="500", ClampMax="20000", Units="Centimeters")) float GimmickSearchRadius = 4500.f;

	UPROPERTY(EditAnywhere, Category="Title Demo|Special Balls") bool bEnableDemoSpecialBallSpawns = true;
	UPROPERTY(EditAnywhere, Category="Title Demo|Special Balls", meta=(ClampMin="1.0", ClampMax="60.0", Units="s")) float SpecialBallInitialDelay = 6.0f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Special Balls", meta=(ClampMin="3.0", ClampMax="120.0", Units="s")) float SpecialBallSpawnInterval = 22.0f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Special Balls", meta=(ClampMin="1", ClampMax="8")) int32 MaxActiveDemoSpecialBalls = 1;

	UPROPERTY(EditAnywhere, Category="Title Demo|Hazard Escape", meta=(ClampMin="0.1", ClampMax="5.0", Units="s")) float HazardReverseSeconds = 0.85f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Hazard Escape", meta=(ClampMin="0.2", ClampMax="10.0", Units="s")) float HazardFleeSeconds = 1.8f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Hazard Escape", meta=(ClampMin="0.5", ClampMax="20.0", Units="s")) float ElectricAvoidCooldown = 5.0f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Hazard Escape", meta=(ClampMin="100", ClampMax="2000", Units="Centimeters")) float ElectricAvoidRadius = 520.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Hazard Escape", meta=(ClampMin="100", ClampMax="1500", Units="Centimeters")) float ElectricAvoidMargin = 320.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Hazard Escape", meta=(ClampMin="0", ClampMax="2.0")) float ElectricAvoidSteerWeight = 1.15f;

	UPROPERTY(EditAnywhere, Category="Title Demo|Ball", meta=(ClampMin="0", ClampMax="10", Units="s")) float MinBallHoldSeconds = 0.45f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Ball", meta=(ClampMin="0.1", ClampMax="20", Units="s")) float MaxBallHoldSeconds = 2.2f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Ball", meta=(ClampMin="1", ClampMax="90", Units="Degrees")) float LaunchAimHalfAngleDeg = 22.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Ball", meta=(ClampMin="100", ClampMax="20000", Units="Centimeters")) float LaunchMaxRange = 2500.f;

	UPROPERTY(EditAnywhere, Category="Title Demo|Skills") bool bEnableSkills = true;
	UPROPERTY(EditAnywhere, Category="Title Demo|Skills", meta=(ClampMin="100", ClampMax="20000", Units="Centimeters")) float SkillTriggerRange = 1400.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Skills", meta=(ClampMin="1", ClampMax="180", Units="Degrees")) float SkillAimHalfAngleDeg = 65.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Skills", meta=(ClampMin="0", ClampMax="60", Units="s")) float InitialSkillDelayMin = 1.5f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Skills", meta=(ClampMin="0", ClampMax="60", Units="s")) float InitialSkillDelayMax = 4.5f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Skills", meta=(ClampMin="0", ClampMax="60", Units="s")) float PostSkillDelayMin = 5.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Skills", meta=(ClampMin="0", ClampMax="60", Units="s")) float PostSkillDelayMax = 9.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Skills", meta=(ClampMin="0", ClampMax="10", Units="s")) float BatarangDetonateDelay = 0.6f;

	UPROPERTY(EditAnywhere, Category="Title Demo|Recovery", meta=(ClampMin="0.05", ClampMax="1", Units="s")) float AutoRecoveryTapInterval = 0.18f;
	/** Safety: still upside-down after this long -> teleport to spawn. */
	UPROPERTY(EditAnywhere, Category="Title Demo|Recovery", meta=(ClampMin="1", ClampMax="60", Units="s")) float FlipResetSeconds = 8.f;

	/** Average of all demo cars' starting locations is used as the arena center. */
	UPROPERTY(EditAnywhere, Category="Title Demo|Arena") bool bAutoArenaCenter = true;
	UPROPERTY(EditAnywhere, Category="Title Demo|Arena", meta=(EditCondition="!bAutoArenaCenter")) FVector ArenaCenter = FVector::ZeroVector;
	/** Beyond this 2D distance from the center the car steers back. 0 disables. */
	UPROPERTY(EditAnywhere, Category="Title Demo|Arena", meta=(ClampMin="0", ClampMax="50000", Units="Centimeters")) float ArenaReturnRadius = 3500.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Arena", meta=(ClampMin="100", ClampMax="100000", Units="Centimeters")) float FallResetDepth = 1200.f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Arena", meta=(ClampMin="0", ClampMax="1000", Units="Centimeters")) float RespawnLift = 60.f;

	/** Restores CurrentHP to MaxHP every AI update (backup for the flow-permission damage gate). */
	UPROPERTY(EditAnywhere, Category="Title Demo|Health") bool bKeepHealthFull = true;

	/** Optional camera actor (e.g. Camera_MainMenu) that follows this car by world offset only; rotation never follows, so flips/spins never roll the view. */
	UPROPERTY(EditInstanceOnly, Category="Title Demo|Camera") TObjectPtr<AActor> FollowCameraActor;
	/** 0 = snap. */
	UPROPERTY(EditAnywhere, Category="Title Demo|Camera", meta=(ClampMin="0", ClampMax="30")) float CameraFollowSpeed = 4.f;

	/** Freeze physics, AI, balls and ticks while the Entry UI is still in Attract or Connecting state. */
	UPROPERTY(EditAnywhere, Category="Title Demo|Performance") bool bStartSleepingUntilMenu = true;
	UPROPERTY(EditAnywhere, Category="Title Demo|Performance", meta=(ClampMin="0.2", ClampMax="5.0", Units="s")) float WorldActorCacheInterval = 1.0f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Performance", meta=(ClampMin="0.1", ClampMax="2.0", Units="s")) float BallCacheInterval = 0.45f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Performance", meta=(ClampMin="0.0", ClampMax="2.0", Units="s")) float ReturnWarmupDelaySeconds = 0.35f;
	UPROPERTY(EditAnywhere, Category="Title Demo|Performance", meta=(ClampMin="0.0", ClampMax="0.5", Units="s")) float StaggerWakeIntervalSeconds = 0.06f;

	static void SetWorldTitleDemoActive(UWorld* World, bool bActive, float WarmupDelaySeconds = 0.f);
	void SetDemoActive(bool bActive, float DelaySeconds = 0.f);
	bool IsDemoActive() const { return bDemoActive; }

private:
	void SpawnDemoController();
	void ApplyDemoSleepState();
	void ApplyDemoWakeState();
	static void SetTitleWorldBallsActive(UWorld* World, bool bActive);
	void RefreshActorCaches(double Now);
	void UpdateAI();
	void ResetToSpawn();
	void KeepHealthFull();
	void ResolveArenaCenter();

	void PickNextBehavior(double Now, EHALTitleDemoBehavior Exclude);
	bool StepElectricHazardEscape(double Now, FVehicleInputCmd& OutCmd);
	bool StepChaseBall(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased);
	bool StepChaseSpecialBall(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased);
	void StepAttackWithBall(double Now, ABasicBallActor* Held, FVector& OutGoal, ATestVehiclePawn*& OutChased);
	bool StepChaseRival(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased);
	bool StepFreeRoam(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased);
	bool StepSeekGimmick(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased);

	FVector PickRandomRoamPoint(const FVector& AwayFrom = FVector::ZeroVector, bool bPreferAway = false) const;
	ATestVehiclePawn* PickRandomRival(const ATestVehiclePawn* Exclude = nullptr) const;
	ATestVehiclePawn* FindNearestRival() const;
	ABasicBallActor* FindNearestFreeBall() const;
	ABasicBallActor* FindNearestFreeSpecialBall() const;
	ATestVehiclePawn* FindBallHolder() const;
	AActor* PickRandomGimmick(double Now) const;
	AHALElectricWallGimmick* FindNearestActiveElectricHazard(float MaxRadius, FVector* OutClosestPoint = nullptr) const;
	bool AdjustGoalAroundElectricHazards(const FVector& MyLoc, const FVector& MyFwd, const AActor* AllowedGimmick, FVector& InOutGoal);
	float ComputeElectricAvoidSteer(const FVector& MyLoc, const FVector& MyFwd, const AActor* AllowedGimmick) const;
	bool IsPointNearElectricHazard(const FVector& Point, float ExtraMargin) const;
	float ComputeSeparationSteer(const FVector& MyLoc, const FVector& MyFwd, const ATestVehiclePawn* AllowedTarget) const;

	bool TryLaunchHeldBall();
	void UpdateBatarangFollowUp(double Now);
	bool CanUseSkillNow() const;
	void TrySpawnDemoSpecialBall();

	UPROPERTY(Transient) TObjectPtr<AHALTitleDemoController> DemoController;
	FTimerHandle AITimer;
	FTimerHandle SpecialBallTimer;
	FTransform SpawnTransform;
	FVector CameraOffset = FVector::ZeroVector;
	FVector ResolvedArenaCenter = FVector::ZeroVector;
	bool bArenaCenterResolved = false;
	float WobblePhase = 0.f;
	double NextSkillTime = 0.;
	double BallHeldSince = -1.;
	TWeakObjectPtr<ABasicBallActor> HeldBallSeen;
	double LastRecoveryTap = -1.;
	double FlippedSince = -1.;
	double StuckSince = -1.;
	double EscapeUntil = -1.;
	double EscapeDriftUntil = -1.;
	float EscapeSteer = 1.f;
	double BatarangPinnedSince = -1.;
	uint32 DemoLaunchSequence = 0;

	EHALTitleDemoBehavior CurrentBehavior = EHALTitleDemoBehavior::None;
	EHALTitleDemoBehavior PreviousBehavior = EHALTitleDemoBehavior::None;
	double BehaviorExpiresAt = 0.;
	TWeakObjectPtr<ATestVehiclePawn> TargetRival;
	TWeakObjectPtr<AActor> TargetGimmick;
	FVector RoamWaypoint = FVector::ZeroVector;
	double CrowdedSince = -1.;

	bool bWasElectricShocked = false;
	FVector HazardOrigin = FVector::ZeroVector;
	double HazardReverseUntil = -1.;
	double HazardFleeUntil = -1.;
	double AvoidElectricUntil = -1.;
	float HazardEscapeSteer = 1.f;
	TWeakObjectPtr<AHALElectricWallGimmick> AvoidingElectricHazard;
	int8 AvoidingElectricSide = 0;

	int32 DemoSlot = 0;
	bool bDemoActive = true;
	bool bDemoStateExternallyControlled = false;
	bool bWakesTitleBalls = false;
	FTimerHandle DemoWakeTimer;
	FTimerHandle StandaloneFallbackTimer;
	TArray<TWeakObjectPtr<UActorComponent>> PausedTickComponents;
	TArray<TWeakObjectPtr<ATestVehiclePawn>> CachedRivals;
	TArray<TWeakObjectPtr<AHALElectricWallGimmick>> CachedElectricHazards;
	TArray<TWeakObjectPtr<AActor>> CachedStaticGimmicks;
	TArray<TWeakObjectPtr<ABasicBallActor>> CachedBalls;
	double NextWorldCacheRefreshAt = -1.;
	double NextBallCacheRefreshAt = -1.;
};
