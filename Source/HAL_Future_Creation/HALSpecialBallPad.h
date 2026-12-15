#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DataAsset.h"
#include "GameFramework/Actor.h"
#include "HALMatchAudio.h"
#include "HALSpecialBallPad.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class AHALSpecialBall;

UENUM(BlueprintType)
enum class EHALPadBall : uint8 { None UMETA(Hidden), Explosive, BlackHole, Meteor, TimedBomb, Homing };
ENUM_RANGE_BY_FIRST_AND_LAST(EHALPadBall, EHALPadBall::Explosive, EHALPadBall::Homing);

namespace HALSpecialBall
{
	EHALPadBall KindOf(const AHALSpecialBall& Ball);
}

/** One supply clock and one shuffled pool for all pads in a match. */
UCLASS(BlueprintType)
class HAL_FUTURE_CREATION_API UHALSpecialBallSupplyDefinition : public UHALSoundProfile
{
	GENERATED_BODY()
public:
	/** Time from entering Playing to the first ball, including its warning. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin=".1", ClampMax="600", Units="s")) float FirstDropSeconds = 15.f;
	/** Game seconds between scheduled waves across the whole arena. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin=".1", ClampMax="600", Units="s")) float DropInterval = 25.f;
	/** Number of distinct pads that charge together. Each can deliver one ball. Limited by the number placed. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="1", UIMax="16")) int32 PadsPerWave = 1;
	/** Portion of the supply interval during which the selected pads visibly charge before delivery. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin=".1", ClampMax="20", Units="s")) float WarningSeconds = 3.f;
	/** Game seconds an occupied pad may wait for clearance independently of the other pads. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="0", ClampMax="10", Units="s")) float BlockedGrace = 2.f;
	/** Each distinct enabled type occurs once per shuffled bag. Skipped reservations return to the bag. */
	UPROPERTY(EditAnywhere, Category="Supply") TArray<EHALPadBall> BallPool = {EHALPadBall::Explosive, EHALPadBall::BlackHole, EHALPadBall::Meteor, EHALPadBall::TimedBomb, EHALPadBall::Homing};
	/** Distance between the bottom of the spawned sphere and the traced drive surface. */
	UPROPERTY(EditAnywhere, Category="Placement", meta=(ClampMin="3", ClampMax="50", Units="cm")) float SpawnClearance = 8.f;
	UPROPERTY(EditAnywhere, Category="Appearance") TObjectPtr<UStaticMesh> PadMesh;
	/** Visible diameter of the fixture. Gameplay clearance uses the selected ball's radius. */
	UPROPERTY(EditAnywhere, Category="Appearance", meta=(ClampMin="50", ClampMax="800", Units="cm")) float PadDiameter = 700.f;
	/** Total relief above the local deck finish. */
	UPROPERTY(EditAnywhere, Category="Appearance", meta=(ClampMin="1", ClampMax="10", Units="cm")) float PadThickness = 3.f;
};

USTRUCT()
struct FHALSpecialBallPadWarning
{
	GENERATED_BODY()
	UPROPERTY() EHALPadBall Ball = EHALPadBall::None;
	/** Set only on a successful reservation, never on cancellation or timeout. */
	UPROPERTY() EHALPadBall Delivered = EHALPadBall::None;
	UPROPERTY() double StartedAt = 0.;
	UPROPERTY() float Duration = 0.f;
};

/** Place the root on the driving floor. Only the spawned ball has collision. */
UCLASS()
class HAL_FUTURE_CREATION_API AHALSpecialBallPad : public AActor
{
	GENERATED_BODY()
public:
	AHALSpecialBallPad();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	bool FindSpawnCenter(float BallRadius, float Clearance, FVector& OutCenter) const;
	const FHALSpecialBallPadWarning& GetWarning() const { return Warning; }
	/** Lower values get the first opportunity when a new match starts. */
	UPROPERTY(EditInstanceOnly, Category="Special Ball Pad", meta=(ClampMin="0", ClampMax="999")) int32 RotationOrder = 0;
	/** Local deck trim above the driving plane. Only lifts the artwork; leave the actor root on the collision floor. */
	UPROPERTY(EditInstanceOnly, Category="Special Ball Pad", meta=(ClampMin="0", ClampMax="20", Units="cm")) float DeckFinishOffset = 0.f;
private:
	friend class UHALSpecialBallSupply;
	void SetWarning(EHALPadBall Ball, float Duration = 0.f, EHALPadBall Delivered = EHALPadBall::None);
	UFUNCTION() void OnRep_Warning();
	void ApplyMesh();
	UPROPERTY(VisibleAnywhere, Category="Special Ball Pad") TObjectPtr<UStaticMeshComponent> Surface;
	UPROPERTY(ReplicatedUsing=OnRep_Warning) FHALSpecialBallPadWarning Warning;
};

/** Server-only timers on the match GameState. Pads replicate just their current warning. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALSpecialBallSupply : public UActorComponent
{
	GENERATED_BODY()
public:
	void SetPlaying(bool bPlaying);
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
private:
	friend struct FHALFeverNetworkTestAccess;
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
	friend class FHALSpecialBallSupplyTest;
	friend class FHALSpecialBallWaveTest;
#endif
	struct FPadDrop
	{
		TWeakObjectPtr<AHALSpecialBallPad> Pad;
		EHALPadBall Kind;
		float Radius;
		double ExpiresAt = 0.;
	};
	void ScheduleCycle(float Interval, float MissedWarning = 0.f, float RemainingFraction = 1.f);
	void ApplyFever(const class UHALMatchFeverDefinition* Fever);
	void BeginCycle();
	void Announce();
	void Deliver();
	EHALPadBall PeekNextBall();
	bool ResolveDrop(const FPadDrop& Drop, double Now);
	void RetryBlockedDrops();
	void ScheduleRetry();
	void ClearDrops();
	bool CanSupply() const;
	float WarningDuration = 0.f;
	float IntervalMultiplier = 1.f;
	float PendingInterval = 0.f, PendingWarningCarry = 0.f, FullIdleSeconds = 0.f;
	double SelectionDeadline = 0.;
	int32 NextPad = 0;
	EHALPadBall LastDrawn = EHALPadBall::None;
	TArray<EHALPadBall> Bag;
	TArray<TWeakObjectPtr<AHALSpecialBallPad>> Pads;
	TArray<FPadDrop> Wave;
	TArray<FPadDrop> BlockedDrops;
	UPROPERTY(Transient) TObjectPtr<UHALSpecialBallSupplyDefinition> Settings;
	FTimerHandle Timer;
	FTimerHandle RetryTimer;
};
