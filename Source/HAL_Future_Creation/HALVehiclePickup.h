#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HALVehiclePickup.generated.h"

class ATestVehiclePawn;
class USphereComponent;
class UStaticMeshComponent;
class UTextRenderComponent;
class UPrimitiveComponent;
class USoundBase;
class UNiagaraSystem;
class UHALPickupProjectionComponent;
enum class EHALPickupProjectionKind : uint8;

UENUM(BlueprintType)
enum class EHALVehiclePickupKind : uint8 { Healing, Energy, ImpactImmunity, Boost };

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALVehiclePickupConfig
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Pickup") EHALVehiclePickupKind Kind = EHALVehiclePickupKind::Healing;
	/** HP or energy points, not a percentage. Energy capacity is currently 100. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Pickup", meta=(ClampMin="0.01", ClampMax="10000")) float Amount = 25.f;
	/** Used by impact immunity and boost only; game seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Pickup", meta=(ClampMin="0.1", ClampMax="120", Units="s")) float DurationSeconds = 8.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Pickup", meta=(ClampMin="1", ClampMax="3")) float AccelerationMultiplier = 1.5f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Pickup", meta=(ClampMin="1", ClampMax="3")) float SpeedLimitMultiplier = 1.25f;
	/** Pickup range on the floor, world-space cm; unaffected by Actor scale. The pickup's origin sits on the driving floor
	 * and the range is a sphere around it, so a chassis touching the ground ring is inside. Same footprint as a special-ball pad. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Pickup", meta=(ClampMin="1", ClampMax="1000", Units="cm")) float Radius = 350.f;
	bool IsValid() const;
};

USTRUCT()
struct FHALPickupCollection
{
	GENERATED_BODY()
	UPROPERTY() bool bCollected = false;
	UPROPERTY() TObjectPtr<ATestVehiclePawn> Vehicle;
	/** Actual restored points, or accepted duration for timed items. */
	UPROPERTY() float ActualAmount = 0;
};

/** One-shot, server-authoritative vehicle pickup. No ASC, inventory, respawn or gameplay Tick. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API AHALVehiclePickup : public AActor
{
	GENERATED_BODY()
public:
	AHALVehiclePickup();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	/** C++ spawning only, before BeginPlay; BP class defaults provide the authoring interface. */
	bool ConfigurePickup(const FHALVehiclePickupConfig& Config);
	/** Authority-only transaction; also checks actual chassis overlap. No RPC. */
	bool TryCollect(ATestVehiclePawn* Vehicle);
	UFUNCTION(BlueprintPure, Category="Pickup") bool IsCollected() const { return Collection.bCollected; }
	const FHALVehiclePickupConfig& GetPickupConfig() const { return Settings; }
	USphereComponent* GetPickupBounds() const { return Bounds; }
	/** Cosmetic icon hologram that marks the item in the arena; shown until the item is collected. */
	UHALPickupProjectionComponent* GetProjection() const { return Projection; }
	/** Which icon stands for a pickup kind; shared with the pad's announcement. */
	static EHALPickupProjectionKind ProjectionKind(EHALVehiclePickupKind Kind);
	/** Cosmetic only. Values are authoritative; late joiners may receive the consumed state. */
	UFUNCTION(BlueprintImplementableEvent, BlueprintCosmetic, Category="Pickup")
	void ReceiveCollected(ATestVehiclePawn* Vehicle, float ActualAmount);
private:
	void RefreshCandidates();
	void UpdateAppearance();
	void UpdateDebugTimer();
	void DrawPickupDebug();
	UFUNCTION() void OnRep_Settings();
	UFUNCTION() void OnRep_Collection();
	UFUNCTION() void OnRep_DebugDraw();
	UFUNCTION() void OverlapBegan(UPrimitiveComponent* Component, AActor* Other, UPrimitiveComponent* OtherComponent,
		int32 BodyIndex, bool bFromSweep, const FHitResult& Hit);
	UFUNCTION() void OverlapEnded(UPrimitiveComponent* Component, AActor* Other, UPrimitiveComponent* OtherComponent, int32 BodyIndex);
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pickup", meta=(AllowPrivateAccess="true")) TObjectPtr<USphereComponent> Bounds;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pickup", meta=(AllowPrivateAccess="true")) TObjectPtr<UStaticMeshComponent> Visual;
	UPROPERTY(VisibleAnywhere, Category="Pickup") TObjectPtr<UTextRenderComponent> Label;
	UPROPERTY(VisibleAnywhere, Category="Pickup|Presentation") TObjectPtr<UHALPickupProjectionComponent> Projection;
	/** While the icon projection draws, hide the placeholder mesh and the name text. Turn off once PickupVisual holds real art that should show with it. */
	UPROPERTY(EditDefaultsOnly, Category="Pickup|Presentation") bool bProjectionReplacesPlaceholder = true;
	UPROPERTY(EditAnywhere, ReplicatedUsing=OnRep_Settings, Category="Pickup") FHALVehiclePickupConfig Settings;
	UPROPERTY(EditDefaultsOnly, Category="Pickup|Presentation") TObjectPtr<USoundBase> PickupSound;
	UPROPERTY(EditDefaultsOnly, Category="Pickup|Presentation") TObjectPtr<UNiagaraSystem> PickupFX;
	/** How long the car that took a healing or energy pickup keeps its colour flash before it fades. */
	UPROPERTY(EditDefaultsOnly, Category="Pickup|Presentation", meta=(ClampMin="0.05", ClampMax="5", Units="s")) float InstantFlashSeconds = .6f;
	/** Optional runtime sphere and accepted-result text; selected sphere is always available in Editor. */
	UPROPERTY(EditAnywhere, ReplicatedUsing=OnRep_DebugDraw, Category="Pickup|Debug") bool bDebugDraw = false;
	UPROPERTY(ReplicatedUsing=OnRep_Collection) FHALPickupCollection Collection;
	FTimerHandle RetryTimer, DebugTimer;
	bool bReady = false, bClaimInProgress = false, bFeedbackPlayed = false, bRefreshing = false;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALPickupTestAccess;
#endif
};
