// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "HALVehiclePresentationTypes.h"
#include "Engine/EngineTypes.h"
#include "HAL/CriticalSection.h"
#include "Templates/Atomic.h"
#include "VehicleInputCmd.h"
#include "VehicleConfigurationTypes.h"
#include "Chaos/ParticleHandleFwd.h"
#include "VehicleNetPhysicsData.h"
#include "ArcadeVehicleMovementComponent.generated.h"

struct FArcadeVehicleConfig;
struct FBodyInstance;

class UPrimitiveComponent;
class FVehicleRewindCallback;
namespace Chaos { class FPBDRigidsSolver; class FCollisionContactModifier; }

/**
	* Applies arcade driving forces to a Chaos-simulated primitive.
	*
	* This first MVP-A pass intentionally covers flat-ground driving, grip,
	* steering, and handbrake drifting only. Suspension and landing assistance
	* remain separate future systems.
	*/
UCLASS(ClassGroup = (Vehicle), meta = (BlueprintSpawnableComponent))
class HAL_FUTURE_CREATION_API UArcadeVehicleMovementComponent : public UActorComponent, public INetworkPhysicsActionHandler_Internal
{
	GENERATED_BODY()

public:
	UArcadeVehicleMovementComponent();

	/** Initialization only; never resets gameplay state after BeginPlay. */
	bool ApplyConfiguration(const FArcadeVehicleConfig& Config);
	FHALDriveTuningValues GetAuthoredDriving() const;

#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* Property) const override;
#endif

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnUnregister() override;
	virtual void Activate(bool bReset = false) override;
	virtual void Deactivate() override;
	virtual void AsyncPhysicsTickComponent(float DeltaTime, float SimTime) override;
	virtual void ApplyAction_Internal(const TInstancedStruct<FNetworkPhysicsActionPayload>& ActionInstance) override;

	void SetUpdatedPrimitive(UPrimitiveComponent* InPrimitive);
	void SetInputCommand(const FVehicleInputCmd& InInputCommand);
	void SetNetworkInput(const FVehicleNetInputData& InInputData);
	void EnableNetworkPhysicsHistory();
	void SetHistoryInputBlocked(bool bBlocked);
	void RefreshPhysicsTick();
	void BuildHistoryInput(FVehicleNetInputData& OutInput, int32 PhysicsFrame) const;
	void ApplyHistoryInput(const FVehicleNetInputData& InInput, int32 PhysicsFrame);
	void BuildHistoryState(FVehicleNetStateData& OutState, int32 PhysicsFrame) const;
	void ApplyHistoryState(const FVehicleNetStateData& InState);
	void ResetInputCommand();
	void QueueRecoil(const FVector& DeltaVelocity);
	bool QueueImpact(FVehicleImpactAction& Action, const FGuid& AttackId = FGuid(), uint32 PulseSequence = 0);
	/** Capture an accepted killing impulse even if the pawn retires before Chaos publishes its next step. Game thread only. */
	void ArmEliminationPresentation() { bObserveEliminationImpact = true; }
	void GetEliminationVelocity(FVector& Linear, FVector& Angular) const;
	bool QueueBounceBack(const FVector& Direction, float Distance, float Duration, uint32 SourceId = 0, const FVector* EntryOrigin = nullptr);
	bool PredictBounceBack(const FVector& Direction, float Distance, float Duration, uint32 SourceId, const FVector* EntryOrigin = nullptr);
	void ObserveBounceAuthority(int32 LocalFrame, uint32 Sequence);
	int32 GetPredictedBounceCount() const { return PredictedBounceCount.Load(); }
	int32 GetLastPredictedBounceFrame() const { return PendingBouncePredictionFrame.Load(); }
	int32 GetBounceAuthorityFrame() const { return BounceAuthorityFrame.Load(); }
	int32 GetLastPhysicsFrame() const { return LastPhysicsFrame.Load(); }
	/** Number of local resimulation runs observed by this physics component; diagnostic only. */
	int32 GetResimulationRunCount() const { return ResimulationRunCount.Load(); }
	bool CaptureNetState(FVehicleNetStateData& OutState) const;
	bool RestoreNetState(const FVehicleNetStateData& State);
	void ConfigureMovementEffects(FGuid Epoch, UNetworkPhysicsComponent* History, bool bAuthority, int32 PlayerId);
	void SetMovementTickOffsetReady(bool bReady) { bMovementTickOffsetReady.Store(bReady); }
	bool QueueMovementParameters(const FHALMovementSnapshot& Value);
	void ReceiveAnnouncedSideShift(const FHALMovementSnapshot& Definition);
	FHALMovementStatus GetMovementEffectStatus() const;
	bool BrakeEngagesReverse(float ForwardSpeedCmS) const { return ForwardSpeedCmS <= ReverseEngageSpeed; }
	float SteeringTravelSign(float ForwardSpeedCmS, bool bHandbrake) const;
	/** Thread-safe copy of the last actually consumed input; for cosmetic observers only. */
	FHALVehiclePresentationInput GetPresentationInput() const;
	/** Authority gameplay query: last physics-consumed driving demand after control permission gates. */
	FVehicleInputCmd GetAcceptedDrivingInput() const;
	FVehicleStabilityObservation GetStabilityObservation() const;
	/** Game-thread prediction for the tap prompt only. Cannot establish physics support. */
	FVector PredictRecoveryLanding(const FVehicleStabilityObservation& Sample) const;
	FVehicleContactObservation GetContactObservation() const;
	bool IsBounceBackActive() const;
	bool QueueRecovery(const FVehicleRecoveryPhysicsState& Value);

	UFUNCTION(BlueprintPure, Category = "Arcade Vehicle|Debug")
	bool IsGrounded() const { return bGrounded; }

	UFUNCTION(BlueprintPure, Category = "Arcade Vehicle|Debug")
	float GetForwardSpeed() const { return ForwardSpeed; }

private:
	friend class FVehicleRewindCallback;
	void RegisterContactChassis(UPrimitiveComponent* Chassis);
	void ModifyDrivingContacts(Chaos::FCollisionContactModifier& Modifier, float DeltaTime);
	FVehicleContactDrivingConfig ContactDriving;
	uint32 RegisteredChassisId = 0;
	// Borrowed only between presimulation and contact modification of the same solver step.
	Chaos::FGeometryParticleHandle* ContactDriveParticle = nullptr;
	FVector ContactDriveUp = FVector::UpVector;
	FVector ContactDriveForward = FVector::ForwardVector;
	FVector ContactDriveCenter = FVector::ZeroVector;
	FVector ContactPropulsion = FVector::ZeroVector;
	float JamSeconds = 0;
	float RequestedContactYaw = 0;
	void RegisterRewindTick();
	void UnregisterRewindTick();
	FVehicleRewindCallback* RewindTick = nullptr;
	Chaos::FPBDRigidsSolver* RewindTickSolver = nullptr;
	friend class FVehicleWallEscapeContactTest;
	friend class FHALImpactPhysicsThreadTest;
	friend class FHALNonHistoryImpactWakeTest;
	friend struct FHALBlackHoleImpactTestAccess;
	friend class FHALMovementSolverTest;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALVehicleStabilityTestAccess;
	friend struct FHALWaterCannonTestAccess;
	friend struct FHALBatarangTestAccess;
	friend struct FHALBattleTopTestAccess;
	friend struct FHALBullChargeTestAccess;
	friend struct FHALSideShiftTestAccess;
	friend struct FHALTornadoTestAccess;
	friend struct FHALSmokeTestAccess;
	friend struct FHALHookTestAccess;
	friend struct FHALHookSolverTestAccess;
	friend struct FHALSkillTestDummyTestAccess;
	friend struct FHALRecoveryTestAccess;
	friend struct FHALVehicleTestAccess;
	friend struct FHALPresentationTestAccess;
	friend struct FHALCameraTestAccess;
#endif
	void ApplyPendingMovementConfiguration();
	void ApplyMovementAction(const FVehicleMovementParameterAction& Action);
	void PrepareMovementFrame(Chaos::FPBDRigidsSolver* Solver, int32 LocalFrame, bool bReplay);
	void ImportMovementTimeline(const FHALMovementTimeline& Timeline, Chaos::FPBDRigidsSolver* Solver, int32 LocalFrame, bool bRequestRewind);
	void RememberMovementAction(const FHALMovementSnapshot& Value);
	void CollectMovementAuthority(Chaos::FPBDRigidsSolver* Solver, int32 LocalFrame);
	bool RequestMovementRewind(Chaos::FPBDRigidsSolver* Solver, int32 LocalFrame, int32 RequestedLocalFrame, bool bRequireCheckpoint = false);
	void SimulateVehicleStep(const FVehicleNetInputData& StepInput, float DeltaTime);
	void ConsumeNonHistoryImpacts_Internal(int32 PhysicsFrame);
	float ProjectedBodyHalfHeight() const;
	bool UpdateGroundContact(const FVector& BodyLocation, FVector& OutGroundNormal, float* OutGap = nullptr) const;
	bool UpdateRecoverySupport(const FVector& BodyLocation, FVector& OutGroundNormal, float* OutGap = nullptr) const;
	FVehicleRecoveryConfig RecoveryRules;
	FVector LocalBodyCenter = FVector::ZeroVector, LocalBodyExtent = FVector::ZeroVector;
	FQuat GroundProbeRotation = FQuat::Identity; // Physics-owned, from the Internal body.
	bool bPoseDriveAllowed = false;
	float PoseStableSeconds = 0;
	FVehicleBounceBackState BounceBackPhysics, PendingBounceBack;
	FVehicleContactObservation PublishedContact;
	FVehicleBounceBackState PublishedBounceBack; // Protected by PendingPhysicsDataLock.
	bool bPendingBounceBack = false;
	bool bPendingBounceHasEntry = false;
	FVector PendingBounceEntry = FVector::ZeroVector;
	uint32 NextBounceBackSequence = 0;
	TAtomic<int32> BounceAuthorityFrame { INDEX_NONE };
	TAtomic<uint32> BounceAuthoritySequence { 0 };
	TAtomic<int32> PendingBouncePredictionFrame { INDEX_NONE };
	TAtomic<int32> PredictedBounceCount { 0 };
	// Protected by PendingPhysicsDataLock. Tokens never rewind or repeat within a component lifetime.
	uint32 NextBouncePredictionToken = 0, PendingBouncePredictionToken = 0, PendingBouncePredictionSequence = 0;
	int32 PendingBouncePredictionExpiry = INDEX_NONE;
	TAtomic<uint32> ResolvedBouncePredictionToken { 0 };
	uint32 RetiredBouncePredictionToken = 0; // Previous movement epochs only; protected by the same lock.
	TSet<uint32> RejectedBouncePredictionTokens;
	FVehicleRecoveryPhysicsState RecoveryPhysics;
	FVehicleRecoveryPhysicsState PendingRecovery;
	bool bPendingRecovery = false;
	FVehicleStabilityObservation PublishedStability; // Protected by PendingPhysicsDataLock.
	void UpdateWallEscape(const FTransform& BodyTransform, const FVector& GroundNormal, const FVector& ForwardDirection,
		const FVector& Velocity, float DeltaTime);
	void ResetWallEscape();
	void ApplyLongitudinalForces(FBodyInstance& Body, const FVector& ForwardDirection, float CurrentForwardSpeed, float DeltaTime = 1.f / 60.f, float DriverWeight = 1.f);
	/** Optional Drag-only adapter. Leaves the caller's original driving frame untouched without active Drag propulsion. */
	void ResolveDragDriveFrame(FBodyInstance& Body, FVector& InOutForwardDirection, float& InOutForwardSpeed) const;
	void ApplyLateralGrip(FBodyInstance& Body, const FVector& RightDirection, float CurrentLateralSpeed, float DriverWeight = 1.f);
	void ApplySteering(FBodyInstance& Body, const FVector& GroundNormal, float CurrentForwardSpeed,
		float CurrentYawRate, float DeltaTime, float AreaSwayAcceleration, float DriverWeight, float OilAcceleration);

	UPROPERTY(Transient)
	TObjectPtr<UPrimitiveComponent> UpdatedPrimitive;

	FVehicleInputCmd PendingInputCommand;
	uint32 PendingNetworkInputSequence = 0;
	mutable FCriticalSection PendingPhysicsDataLock;
	FHALVehiclePresentationInput PublishedPresentationInput; // Protected by PendingPhysicsDataLock.
	FVehicleInputCmd InputCommand;
	FVehicleInputCmd PublishedAcceptedDrivingInput; // Protected by PendingPhysicsDataLock.
	FVehicleNetInputData LastPhysicsInput;
	FVehicleNetInputData AppliedHistoryInput;
	TAtomic<bool> bUseNetworkPhysicsHistory{false};
	TAtomic<bool> bShouldRunPhysics{false};
	TAtomic<bool> bOwnsLocalInput{false};
	TAtomic<bool> bHistoryInputBlocked{true};
	TAtomic<int32> LastPhysicsFrame{INDEX_NONE};
	TAtomic<int32> ResimulationRunCount{0};
	bool bWasResimulating = false; // Physics thread only.
	mutable uint32 NextInputSequence = 0;
	FVector PendingRecoilDeltaVelocity = FVector::ZeroVector;
	struct FQueuedVehicleImpact
	{
		FVehicleImpactAction Action;
#if !UE_BUILD_SHIPPING
		FGuid AttackId;
		uint32 PulseSequence = 0;
		int32 SubmitFrame = INDEX_NONE;
#endif
	};
	// Authority-only transfer to the existing physics tick, not owner input/history.
	static constexpr int32 MaximumPendingImpacts = 128;
	TArray<FQueuedVehicleImpact> PendingImpacts; // Protected by PendingPhysicsDataLock.
	bool bObserveEliminationImpact = false;
	bool bHasEliminationImpact = false;
	FVector EliminationLinear = FVector::ZeroVector;
	FVector EliminationAngular = FVector::ZeroVector;
	TAtomic<bool> bHasPendingImpacts{false};
	UPROPERTY(Transient) TObjectPtr<UNetworkPhysicsComponent> MovementHistory;
	FGuid MovementEpochExternal;
	bool bMovementResetPending = false;
	bool bStandaloneMovementPending = false;
	FVehicleMovementParameterAction PendingStandaloneMovement;
	FHALMovementStatus PublishedMovementStatus; // Protected by PendingPhysicsDataLock.
	TAtomic<bool> bMovementAuthority{false};
	TAtomic<bool> bMovementTickOffsetReady{false};
	TAtomic<int32> MovementPlayerId{INDEX_NONE};
	// Everything below is physics-thread-owned. No ASC or effect handles are accessed here.
	FGuid MovementEpoch;
	FHALMovementTimeline MovementAuthorityTimeline;
	TArray<FHALMovementSnapshot> MovementActions;
	TArray<FHALMovementSnapshot,TInlineAllocator<2>> PendingOwnerShiftActions; // GT to PT, protected by PendingPhysicsDataLock.
	FHALMovementSnapshot CurrentMovement;
	FHALSideShiftTurnState SideShiftTurn;
	bool bSideShiftTurnSteering=false;
	float SideShiftTurnAcceleration=0;
	int32 CurrentMovementServerFrame = INDEX_NONE;
	FVector CurrentMovementScales = FVector::OneVector;
	struct FUsedMovementFrame
	{
		int32 LocalFrame = INDEX_NONE;
		FGuid Epoch;
		FHALMovementSnapshot Value;
		FVector ConsumedScales = FVector::OneVector;
		bool bMapped = false;
	};
	TArray<FUsedMovementFrame> UsedMovementFrames;
	TSet<int32> ProcessedMovementStates;
	int32 MovementWindowFrames = 128;
	int32 MovementRewindRequests = 0;
	int32 MovementLastRewind = INDEX_NONE;
	int32 LatestMovementAuthorityFrame = INDEX_NONE;
	bool bMovementRecovery = false;
	bool bMovementDriveAllowed = true;
#if !UE_BUILD_SHIPPING
	bool bLoggedFirstPhysicsStep = false;
	// Cosmetic diagnostics only. Shared with the GT under PendingPhysicsDataLock; never replayed.
	struct FImpactDiagnosticTrace
	{
		FGuid AttackId;
		FString OwnerName;
		uint32 EventSequence = 0, PulseSequence = 0;
		int32 SubmitFrame = INDEX_NONE, FirstFrame = INDEX_NONE, LastFrame = INDEX_NONE, NextSample = 0;
		FVector SubmitPosition = FVector::ZeroVector, FirstPosition = FVector::ZeroVector;
	};
	TArray<FImpactDiagnosticTrace> ImpactDiagnosticTraces;
	TAtomic<bool> bHasImpactDiagnosticTraces{false};
	void SampleImpactDiagnostics_Internal(int32 PhysicsFrame);
#endif

	UPROPERTY(VisibleInstanceOnly, Category = "Arcade Vehicle|Debug")
	bool bGrounded = false;

	UPROPERTY(VisibleInstanceOnly, Category = "Arcade Vehicle|Debug", meta = (Units = "cm/s"))
	float ForwardSpeed = 0.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Drive", meta = (ClampMin = "0.0", Units = "cm/s^2"))
	float ForwardAcceleration = 1800.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Drive", meta = (ClampMin = "0.0", Units = "cm/s^2"))
	float ReverseAcceleration = 1200.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Drive", meta = (ClampMin = "0.0", Units = "cm/s^2"))
	float BrakeDeceleration = 2800.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Drive", meta = (ClampMin = "0.0", Units = "cm/s"))
	float MaxForwardSpeed = 2400.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Drive", meta = (ClampMin = "0.0", Units = "cm/s"))
	float MaxReverseSpeed = 900.0f;

	/** Below this forward speed, Brake begins applying reverse acceleration. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Drive", meta = (ClampMin = "0.0", Units = "cm/s"))
	float ReverseEngageSpeed = 80.0f;

	/** Velocity-proportional coasting drag, in inverse seconds. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Drive", meta = (ClampMin = "0.0"))
	float CoastingDragRate = 0.35f;

	/** Extra correction applied only after a configured speed limit is exceeded. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Drive", meta = (ClampMin = "0.0"))
	float OverspeedCorrectionRate = 3.0f;

	/** Lateral velocity removed per second while driving normally. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Grip", meta = (ClampMin = "0.0"))
	float LateralGripRate = 8.0f;

	/** Lateral velocity removed per second while the handbrake is held. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Grip", meta = (ClampMin = "0.0"))
	float HandbrakeGripRate = 1.8f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Grip", meta = (ClampMin = "0.0", Units = "cm/s^2"))
	float MaxLateralGripAcceleration = 4500.0f;

	/** Maximum yaw angular acceleration in radians per second squared. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "0.0"))
	float SteeringAngularAcceleration = 4.5f;

	/** Vehicle speed at which normal steering reaches full authority. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "1.0", Units = "cm/s"))
	float FullSteeringSpeed = 800.0f;

	/** Steering fades to HighSpeedSteeringScale above this speed. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "0.0", Units = "cm/s"))
	float HighSpeedSteeringStart = 1600.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HighSpeedSteeringScale = 0.45f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "0.0"))
	float HandbrakeSteeringMultiplier = 1.45f;

	/** Minimum speed-derived steering authority while handbraking; allows grounded pivots at rest. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HandbrakeMinimumSteeringAuthority = 0.5f;

	/** While handbraking, reverse steering starts only below this backward speed to ignore small rebounds. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "0.0", UIMax = "500.0", Units = "cm/s"))
	float HandbrakeReverseSteeringSpeed = 150.0f;

	/** Normal yaw-rate damping per second. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "0.0"))
	float YawDampingRate = 2.2f;

	/** Reduced yaw-rate damping per second while drifting. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Steering", meta = (ClampMin = "0.0"))
	float HandbrakeYawDampingRate = 0.8f;

	/** Assist grounded, upright, low-speed throttle + handbrake + steering near static walls. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape")
	bool bEnableWallEscape = true;

	/** Maximum planar speed for entering the assist (includes lateral sliding). */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.0", Units = "cm/s"))
	float WallEscapeEnterSpeed = 300.0f;

	/** Exit threshold; treated as at least EnterSpeed to avoid threshold chatter. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.0", Units = "cm/s"))
	float WallEscapeExitSpeed = 450.0f;

	/** Sweep the actual simple collision geometry this far forward to detect a nearby wall. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "1.0", ClampMax = "100.0", Units = "cm"))
	float WallEscapeProbeDistance = 15.0f;

	/** Ignore small steering-stick noise. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float WallEscapeMinimumSteering = 0.2f;

	/** Fraction of throttle acceleration retained INTO a wall at full assist; tangent is preserved. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float WallEscapeIntoWallThrottleScale = 0.05f;

	/** Desired yaw rate at full steering, in radians per second; not a hard physics velocity lock. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.0", UIMax = "6.0"))
	float WallEscapeTargetYawRate = 2.6f;

	/** Yaw-rate tracking gain in inverse seconds. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.0", UIMax = "30.0"))
	float WallEscapeYawResponseRate = 10.0f;

	/** Maximum assisted yaw correction, in radians per second squared. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.0", UIMax = "40.0"))
	float WallEscapeMaxYawAcceleration = 18.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.0", UIMax = "1.0", Units = "s"))
	float WallEscapeBlendInTime = 0.08f;

	/** Restore regular driving smoothly after releasing the combo, losing the wall or gaining speed. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Wall Escape", meta = (ClampMin = "0.0", UIMax = "1.0", Units = "s"))
	float WallEscapeBlendOutTime = 0.2f;

	UPROPERTY(VisibleInstanceOnly, Category = "Arcade Vehicle|Debug")
	bool bWallEscapeActive = false;

	UPROPERTY(VisibleInstanceOnly, Category = "Arcade Vehicle|Debug")
	float WallEscapeBlend = 0.0f;

	TArray<FVector> WallEscapeNormals;

	/** Cyan: probe; green normals: active; orange normals: fading out. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Debug")
	bool bDrawWallEscapeDebug = false;

	/** Extra trace distance below the physical body's bounds. */
	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Ground", meta = (ClampMin = "0.0", Units = "cm"))
	float GroundTraceExtraDistance = 30.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Ground")
	TEnumAsByte<ECollisionChannel> GroundTraceChannel = ECC_Visibility;

	UPROPERTY(EditDefaultsOnly, Category = "Arcade Vehicle|Debug")
	bool bDrawGroundDebug = false;
};
