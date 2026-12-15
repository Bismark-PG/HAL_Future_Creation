#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DeveloperSettings.h"
#include "GameFramework/Actor.h"
#include "HALMatchAudio.h"
#include "HALVehiclePickup.h"
#include "HALPickupPad.generated.h"

class UHALPickupProjectionComponent;
class UStaticMeshComponent;
struct FHALMatchBallArena;

/** Independent item supply clock/pool. Each drop is thrown in from outside the arena and lands on a random free spot,
 * preferring spots near groups of players. Also the sound profile of the incoming cue. */
UCLASS(BlueprintType)
class HAL_FUTURE_CREATION_API UHALPickupSupplyDefinition : public UHALSoundProfile
{
	GENERATED_BODY()
public:
	/** Time from entering Playing to the first landing, including its flight. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="0.1", ClampMax="600", Units="s")) float FirstDropSeconds = 15.f;
	/** One drop per arena, landing to landing. Includes the next flight. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="0.1", ClampMax="600", Units="s")) float DropInterval = 25.f;
	/** How long a turn keeps looking for a free landing spot before it is skipped without using up the bag. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="0", ClampMax="10", Units="s")) float BlockedGrace = 2.f;
	/** At most one configured class per Kind; each enabled Kind appears once per successful bag. */
	UPROPERTY(EditAnywhere, Category="Supply") TArray<TSubclassOf<AHALVehiclePickup>> PickupPool;

	/** Time in the air. The landing spot is marked for this long and the item cannot be taken until it lands. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="0.3", ClampMax="10", Units="s")) float FlightSeconds = 2.f;
	/** Height of the arc above the straight line from the throw to the landing spot, at its middle. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="100", ClampMax="20000", Units="cm")) float ArcHeight = 1800.f;
	/** The throw starts this far outside the arena's edge, on the side nearest the landing spot. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="0", ClampMax="20000", Units="cm")) float LaunchOutside = 1500.f;
	/** Throw height above the arena floor, roughly the stands. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="0", ClampMax="10000", Units="cm")) float LaunchHeight = 900.f;
	/** Largest sideways turn of the throw away from straight in from the nearest edge, either way. */
	UPROPERTY(EditAnywhere, Category="Flight", meta=(ClampMin="0", ClampMax="80", Units="deg")) float LaunchSpread = 35.f;

	/** Random spots tried per drop: half anywhere on the floor, half around players. */
	UPROPERTY(EditAnywhere, Category="Landing", meta=(ClampMin="1", ClampMax="128")) int32 CandidateCount = 24;
	/** 0 picks among valid spots evenly; 1 weighs each spot by its crowd squared, relative to the most crowded spot tried. */
	UPROPERTY(EditAnywhere, Category="Landing", meta=(ClampMin="0", ClampMax="1")) float CrowdBias = .8f;
	/** How far a player still counts toward a spot's crowd. Also the spread of the spots tried around players. */
	UPROPERTY(EditAnywhere, Category="Landing", meta=(ClampMin="100", ClampMax="20000", Units="cm")) float CrowdRadius = 2500.f;
	/** A landing spot is never closer than this to a car, so it is not taken the instant it lands. */
	UPROPERTY(EditAnywhere, Category="Landing", meta=(ClampMin="0", ClampMax="5000", Units="cm")) float MinVehicleDistance = 600.f;
	/** Kept clear inside the arena's playable edge. */
	UPROPERTY(EditAnywhere, Category="Landing", meta=(ClampMin="0", ClampMax="5000", Units="cm")) float EdgeMargin = 600.f;
	/** On extra maps that name no arena, spots are tried within this distance of the players' middle. */
	UPROPERTY(EditAnywhere, Category="Landing", meta=(ClampMin="500", ClampMax="20000", Units="cm")) float FallbackSearchRadius = 3000.f;
	/** Bottom of the free-space sphere above the drive surface, keeping the sphere clear of the floor. */
	UPROPERTY(EditAnywhere, Category="Landing", meta=(ClampMin="3", ClampMax="50", Units="cm")) float SpawnClearance = 8.f;
	bool IsValid() const;
};

/** A map that takes drops without a Match Ball arena entry of its own. */
USTRUCT()
struct HAL_FUTURE_CREATION_API FHALPickupExtraMap
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Pickup Supply") TSoftObjectPtr<UWorld> Map;
	/** Match map whose registered arena this one copies, so drops use its floor and come from outside its edge.
	 * Empty: there is no known edge, so drops land around the players and are thrown from just beyond that circle. */
	UPROPERTY(EditAnywhere, Category="Pickup Supply") TSoftObjectPtr<UWorld> ArenaOf;
	/** Throw every drop in from the same side instead of the one nearest its landing spot. */
	UPROPERTY(EditAnywhere, Category="Pickup Supply") bool bFixedEntrySide = false;
	/** World direction of that side from the arena's middle: 0 = +X, the top of the match camera's view; 90 = +Y, its right.
	 * The supply's LaunchSpread still turns each throw either way from here. */
	UPROPERTY(EditAnywhere, Category="Pickup Supply", meta=(EditCondition="bFixedEntrySide", ClampMin="-180", ClampMax="180", Units="deg")) float EntrySideYaw = 0.f;
	/** Land every drop around a player instead of anywhere on the floor, so a test map always drops within reach.
	 * Crowd weighting still picks between players; with no player on the floor drops fall back to the whole area. */
	UPROPERTY(EditAnywhere, Category="Pickup Supply") bool bDropNearPlayers = false;
	/** How far from a player those drops may land. They still keep the supply's MinVehicleDistance from every car,
	 * so this should be well above it. */
	UPROPERTY(EditAnywhere, Category="Pickup Supply", meta=(EditCondition="bDropNearPlayers", ClampMin="100", ClampMax="20000", Units="cm")) float NearPlayersRadius = 1500.f;
};

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="HAL Pickup Supply"))
class HAL_FUTURE_CREATION_API UHALPickupSupplySettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UPROPERTY(Config, EditAnywhere, Category="Pickup Supply") TSoftObjectPtr<UHALPickupSupplyDefinition> Supply;
	/** Drops run on maps with a Match Ball arena entry. Maps listed here get them too. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Supply") TArray<FHALPickupExtraMap> ExtraMaps;
};

/** Retired fixed drop site: drops now land at random arena spots. Kept so maps that still place one keep loading.
 * Its floor ring shows in the editor only, so it can be found and deleted; it draws nothing in play and nothing reads it. */
UCLASS(NotPlaceable)
class HAL_FUTURE_CREATION_API AHALPickupPad : public AActor
{
	GENERATED_BODY()
public:
	AHALPickupPad();
	virtual void BeginPlay() override;
	UHALPickupProjectionComponent* GetPreview() const { return Preview; }
private:
	UPROPERTY(VisibleAnywhere, Category="Pickup Pad") TObjectPtr<UStaticMeshComponent> Surface;
	UPROPERTY(VisibleAnywhere, Category="Pickup Pad") TObjectPtr<UHALPickupProjectionComponent> Preview;
};

/** Server-side match GameState component; no gameplay Tick or client spawn requests. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALPickupSupply : public UActorComponent
{
	GENERATED_BODY()
public:
	UHALPickupSupply();
	void SetPlaying(bool bPlaying);
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	/** How crowded a spot is: each player adds up to 1, fading with distance over Radius. */
	static float CrowdScore(const FVector& Point, TConstArrayView<FVector> Players, float Radius);
	/** Throw start for a landing spot: outside the arena edge nearest the spot, turned by Yaw degrees. */
	static FVector LaunchPoint(const FVector& ArenaCenter, double ArenaRadius, const FVector& Landing, double Outside, double Height, double YawDegrees);
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALPickupSupplyTestAccess;
	friend struct FHALPickupSupplyNetworkAccess;
#endif
	struct FArea { FVector Center = FVector::ZeroVector; double Radius = 0.; double FloorZ = 0.; bool bArena = false; };
	/** Next landing this many seconds from now; the throw goes up FlightSeconds earlier. */
	void ScheduleCycle(float SecondsToLanding);
	void BeginCycle();
	void Launch();
	void ClearSupply();
	bool CanSupply() const;
	/** This map's own arena entry, else the one its extra-map entry names; null when neither is valid. */
	const FHALMatchBallArena* FindArena() const;
	const FHALPickupExtraMap* FindExtraMap() const;
	bool ResolveArea(TConstArrayView<FVector> Players, FArea& Out) const;
	/** Floor point under XY on the arena deck, or false over a hole, a slope, a stand or an occupied spot. */
	bool FindLanding(const FArea& Area, const FVector& XY, TConstArrayView<FVector> Players, FVector& OutGround) const;
	/** Live cars' positions; eliminated and forfeited drivers do not count. */
	TArray<FVector> LivePlayers() const;
	bool ChooseLanding(TConstArrayView<FVector> Players, FVector& OutGround, FVector& OutLaunch);
	UPROPERTY(Transient) TObjectPtr<UHALPickupSupplyDefinition> Settings;
	UPROPERTY(Transient) TArray<TSubclassOf<AHALVehiclePickup>> Bag;
	TArray<TWeakObjectPtr<AHALVehiclePickup>> SpawnedPickups;
	TOptional<EHALVehiclePickupKind> LastDelivered;
	FRandomStream Random;
	FTimerHandle Timer;
	double RetryUntil = 0.;
	float SpawnRadius = 0.f;
	bool bRunning = false;
};
