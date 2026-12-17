#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/NetSerialization.h"
#include "HALMatchBallLifecycle.generated.h"

class ABasicBallActor;
class UDynamicMeshComponent;
class UMaterialInterface;
class UHALExplosiveBallDefinition;
class UHALBlackHoleBallDefinition;
class UHALMeteorBallDefinition;
class UHALTimedBombBallDefinition;
class UHALHomingBallDefinition;
class UHALSpecialBallDefinition;
class UHALSpecialBallSupplyDefinition;

UENUM()
enum class EHALBallCue : uint8 { Arrival, Expiration, Impact, MountedImpact };

/** World-space bounds of a circular playing surface. Heights are relative to FloorCenter.Z. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALMatchBallArena
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Arena") TSoftObjectPtr<UWorld> MatchMap;
	/** Ordinary ball Blueprint and its DA, also used when a map has no placed primary. */
	UPROPERTY(EditAnywhere, Category="Arena") TSoftClassPtr<ABasicBallActor> PrimaryBallClass;
	UPROPERTY(EditAnywhere, Category="Arena", meta=(Units="cm")) FVector FloorCenter = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, Category="Arena", meta=(ClampMin="100", Units="cm")) float PlayableRadius = 8250.f;
	UPROPERTY(EditAnywhere, Category="Arena", meta=(ClampMin="10", Units="cm")) float FallDepth = 300.f;
	/** Brief excursions across the perimeter can return naturally. No ceiling limits legal flights. */
	UPROPERTY(EditAnywhere, Category="Recovery", meta=(ClampMin="0", ClampMax="5", Units="s")) float OutsideGraceSeconds = .35f;
	UPROPERTY(EditAnywhere, Category="Recovery", meta=(ClampMin="0.25", ClampMax="5", Units="s")) float ReturnWarningSeconds = 1.f;
	/** Distance below the floor for a vehicle's physics centre. Zero disables vehicle rescue on this map. */
	UPROPERTY(EditAnywhere, Category="Vehicle Rescue", meta=(ClampMin="0", ClampMax="5000", Units="cm")) float VehicleFallDepth = 200.f;
	/** Only a sustained fall can relocate the vehicle, regardless of self-righting availability. */
	UPROPERTY(EditAnywhere, Category="Vehicle Rescue", meta=(ClampMin="0", ClampMax="5", Units="s")) float VehicleFallGraceSeconds = .3f;

	bool Contains(const FVector& Position) const;
	bool IsValid() const;
};

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="HAL Match Ball"))
class HAL_FUTURE_CREATION_API UHALMatchBallSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	/** Register maps that keep a primary ball in play. Practice uses the open room; matches use the playing phase. */
	UPROPERTY(Config, EditAnywhere, Category="Match Ball") TArray<FHALMatchBallArena> Arenas;
	const FHALMatchBallArena* FindArena(const UWorld& World) const;
	/** Ground cue material. A vector parameter named Color, when present, receives the cyan cue tint. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation") TSoftObjectPtr<UMaterialInterface> ReturnRingMaterial;
	/** Nominal size of the offscreen primary-ball arrow, as a fraction of the local view's shorter edge. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin="0.025", ClampMax="0.10"))
	float PrimaryArrowScreenFraction = .052f;
	/** Width of the free special-ball badge relative to the shorter side of the local view. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin=".025", ClampMax=".07"))
	float SpecialBadgeScreenFraction = .038f;
	/** Width of the offscreen delivery icon relative to the shorter side of the local view. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin=".025", ClampMax=".10"))
	float SupplyNoticeScreenFraction = .065f;
	/** Maximum time a successful offscreen supply drop can be highlighted. Zero disables the edge notice. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin="0", ClampMax="15", Units="s"))
	float SupplyNoticeSeconds = 8.f;
	/** Bright-to-bright cycles per second on the offscreen delivery icon and direction tip. Zero keeps them steady. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin="0", ClampMax="2", Units="Hz"))
	float SupplyNoticePulseHz = 1.5f;
	/** Lowest color intensity during a pulse. The dark outline stays solid at every phase. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin=".15", ClampMax="1"))
	float SupplyNoticeMinBrightness = .28f;
	/** Local spill from one visible special ball, in lumens. Nearby balls share the brightness. Zero disables it. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation|Special Ball Lights", meta=(ClampMin="0", ClampMax="680", Units="lm"))
	float SpecialBallLightLumens = 150.f;
	/** Maximum reach of the unshadowed spill, in cm. Does not affect gameplay or the arena responses. */
	UPROPERTY(Config, EditAnywhere, Category="Presentation|Special Ball Lights", meta=(ClampMin="200", ClampMax="800", Units="cm"))
	float SpecialBallLightRadius = 650.f;
	/** Default type for the placeable explosive ball and its development spawn command. */
	UPROPERTY(Config, EditAnywhere, Category="Special Balls") TSoftObjectPtr<UHALExplosiveBallDefinition> ExplosiveBallType;
	UPROPERTY(Config, EditAnywhere, Category="Special Balls") TSoftObjectPtr<UHALBlackHoleBallDefinition> BlackHoleBallType;
	UPROPERTY(Config, EditAnywhere, Category="Special Balls") TSoftObjectPtr<UHALMeteorBallDefinition> MeteorBallType;
	UPROPERTY(Config, EditAnywhere, Category="Special Balls") TSoftObjectPtr<UHALTimedBombBallDefinition> TimedBombBallType;
	UPROPERTY(Config, EditAnywhere, Category="Special Balls") TSoftObjectPtr<UHALHomingBallDefinition> HomingBallType;
	/** Shared by all special-ball pads placed in a match. */
	UPROPERTY(Config, EditAnywhere, Category="Special Balls") TSoftObjectPtr<UHALSpecialBallSupplyDefinition> SpecialBallSupply;
};

USTRUCT()
struct FHALMatchBallReturnCue
{
	GENERATED_BODY()
	UPROPERTY() bool bVisible = false;
	UPROPERTY() FVector_NetQuantize10 Ground = FVector::ZeroVector;
};

/** The GameState owns the permanent match ball and distributes one-shot ball impact notifications. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALMatchBallLifecycle : public UActorComponent
{
	GENERATED_BODY()
public:
	UHALMatchBallLifecycle();
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UFUNCTION() void RefreshBallPhase();
	bool IsReturnAnnounced() const { return ReturnCue.bVisible; }
	const FVector& GetReturnGround() const { return ReturnCue.Ground; }
	/** A confirmed, short-lived arrival or hit played once over the already-open GameState channel. */
	UFUNCTION(NetMulticast, Reliable) void MulticastBallCue(UHALSpecialBallDefinition* Type, EHALBallCue Kind, FVector_NetQuantize10 Origin,
		float Radius, FVector_NetQuantizeNormal Normal, double ServerStarted);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FHALMatchBallLifecycleTest;
	friend class FHALMatchBallCueRenderTest;
#endif
	void PrepareArena(const FHALMatchBallArena& Settings);
	bool IsBallInPlay() const;
	void SetPlaying(bool bPlaying);
	void CheckPrimaryBall();
	bool FindReturnGround(const FVector& Around, FVector& OutGround) const;
	bool IsSafeGround(const FVector& XY, FVector& OutGround) const;
	void SetReturnCue(bool bVisible, const FVector& Ground = FVector::ZeroVector);
	UFUNCTION() void OnRep_ReturnCue();

	FHALMatchBallArena Arena;
	bool bPracticeWorld = false;
	UPROPERTY(Transient) TSubclassOf<ABasicBallActor> BallClass;
	TWeakObjectPtr<ABasicBallActor> PrimaryBall;
	FVector Home = FVector::ZeroVector;
	float BallRadius = 0.f;
	double OutsideSince = -1.;
	double ReturnAt = 0.;
	double NextSearchAt = 0.;
	FTimerHandle CheckTimer;
	UPROPERTY(ReplicatedUsing=OnRep_ReturnCue) FHALMatchBallReturnCue ReturnCue;
	UPROPERTY(Transient) TObjectPtr<UDynamicMeshComponent> WarningRing;
};
