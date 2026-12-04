#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DeveloperSettings.h"
#include "GameFramework/Actor.h"
#include "HALMatchAudio.h"
#include "HALVehiclePickup.h"
#include "HALPickupPad.generated.h"

class UMaterialInterface;
class UHALPickupProjectionComponent;
class UStaticMesh;
class UStaticMeshComponent;

/** Independent item supply clock/pool. Visual defaults are copied from the special-ball supply DA. */
UCLASS(BlueprintType)
class HAL_FUTURE_CREATION_API UHALPickupSupplyDefinition : public UHALSoundProfile
{
	GENERATED_BODY()
public:
	/** Time from entering Playing to first delivery, including its warning. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="0.1", ClampMax="600", Units="s")) float FirstDropSeconds = 15.f;
	/** One delivery per arena, not one delivery per pad. Includes the next warning. */
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="0.1", ClampMax="600", Units="s")) float DropInterval = 25.f;
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="0.1", ClampMax="20", Units="s")) float WarningSeconds = 1.5f;
	UPROPERTY(EditAnywhere, Category="Supply", meta=(ClampMin="0", ClampMax="10", Units="s")) float BlockedGrace = 2.f;
	/** At most one configured class per Kind; each enabled Kind appears once per successful bag. */
	UPROPERTY(EditAnywhere, Category="Supply") TArray<TSubclassOf<AHALVehiclePickup>> PickupPool;
	/** Bottom of the interaction sphere above the drive surface, keeping the sphere clear of the floor. */
	UPROPERTY(EditAnywhere, Category="Placement", meta=(ClampMin="3", ClampMax="50", Units="cm")) float SpawnClearance = 8.f;
	UPROPERTY(EditAnywhere, Category="Appearance") TObjectPtr<UStaticMesh> PadMesh;
	UPROPERTY(EditAnywhere, Category="Appearance", meta=(ClampMin="50", ClampMax="800", Units="cm")) float PadDiameter = 350.f;
	UPROPERTY(EditAnywhere, Category="Appearance", meta=(ClampMin="1", ClampMax="10", Units="cm")) float PadThickness = 3.f;
	/** Optional ring that floats level over the pad. Laid flat on its thinnest axis, keeping its own proportions. */
	UPROPERTY(EditAnywhere, Category="Appearance|Orbit") TObjectPtr<UStaticMesh> OrbitMesh;
	/** Empty keeps the mesh's own material. The project's orbit material spins the ring in the shader, so nothing ticks. */
	UPROPERTY(EditAnywhere, Category="Appearance|Orbit") TObjectPtr<UMaterialInterface> OrbitMaterial;
	UPROPERTY(EditAnywhere, Category="Appearance|Orbit", meta=(ClampMin="50", ClampMax="800", Units="cm")) float OrbitDiameter = 420.f;
	/** Top of the ring above the pad's root. Vehicles pass through it: it never collides. */
	UPROPERTY(EditAnywhere, Category="Appearance|Orbit", meta=(ClampMin="0", ClampMax="500", Units="cm")) float OrbitHeight = 40.f;
	bool IsValid() const;
};

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="HAL Pickup Supply"))
class HAL_FUTURE_CREATION_API UHALPickupSupplySettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UPROPERTY(Config, EditAnywhere, Category="Pickup Supply") TSoftObjectPtr<UHALPickupSupplyDefinition> Supply;
};

USTRUCT()
struct FHALPickupPadWarning
{
	GENERATED_BODY()
	UPROPERTY() bool bVisible = false;
	UPROPERTY() EHALVehiclePickupKind Kind = EHALVehiclePickupKind::Healing;
	UPROPERTY() double StartedAt = 0.;
	UPROPERTY() float Duration = 0.f;
};

/** Place its root on the driving floor. Platform is cosmetic, with the same footprint as special-ball pads. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API AHALPickupPad : public AActor
{
	GENERATED_BODY()
public:
	AHALPickupPad();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	bool FindSpawnCenter(float PickupRadius, float Clearance, FVector& OutCenter) const;
	const FHALPickupPadWarning& GetWarning() const { return Warning; }
	/** Blinking icon of the announced pickup; cosmetic. */
	UHALPickupProjectionComponent* GetPreview() const { return Preview; }
	UStaticMeshComponent* GetOrbit() const { return Orbit; }
	/** Lays a mesh flat on its thinnest local axis, the +axis face up at TopZ, its widest side scaled to Diameter.
	 * Thickness <= 0 keeps the mesh's own proportions. False when the box has no volume. */
	static bool FitFlat(const FBox& Box, double Diameter, double Thickness, double TopZ, FTransform& OutRelative);
	UPROPERTY(EditInstanceOnly, Category="Pickup Pad", meta=(ClampMin="0", ClampMax="999")) int32 RotationOrder = 0;
	/** Artwork only, leaving the root on the collision floor. */
	UPROPERTY(EditInstanceOnly, Category="Pickup Pad", meta=(ClampMin="0", ClampMax="20", Units="cm")) float DeckFinishOffset = 0.f;
private:
	friend class UHALPickupSupply;
	void SetWarning(bool bVisible, EHALVehiclePickupKind Kind = EHALVehiclePickupKind::Healing, float Duration = 0.f);
	void ApplyMesh();
	UFUNCTION() void OnRep_Warning();
	UPROPERTY(VisibleAnywhere, Category="Pickup Pad") TObjectPtr<UStaticMeshComponent> Surface;
	UPROPERTY(VisibleAnywhere, Category="Pickup Pad") TObjectPtr<UStaticMeshComponent> Orbit;
	UPROPERTY(VisibleAnywhere, Category="Pickup Pad") TObjectPtr<UHALPickupProjectionComponent> Preview;
	UPROPERTY(ReplicatedUsing=OnRep_Warning) FHALPickupPadWarning Warning;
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
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALPickupSupplyTestAccess;
	friend struct FHALPickupSupplyNetworkAccess;
#endif
	void ScheduleCycle(float Interval, float MissedWarning = 0.f);
	void BeginCycle();
	void Announce();
	void Deliver();
	void FinishCycle();
	void ClearSupply();
	bool CanSupply() const;
	UPROPERTY(Transient) TObjectPtr<UHALPickupSupplyDefinition> Settings;
	UPROPERTY(Transient) TArray<TSubclassOf<AHALVehiclePickup>> Bag;
	TArray<TWeakObjectPtr<AHALPickupPad>> Pads;
	TArray<TWeakObjectPtr<AHALVehiclePickup>> SpawnedPickups;
	TWeakObjectPtr<AHALPickupPad> AnnouncedPad;
	TOptional<EHALVehiclePickupKind> LastDelivered;
	FTimerHandle Timer;
	double RetryUntil = 0.;
	float WarningDuration = 0.f, SpawnRadius = 0.f;
	int32 NextPad = 0;
	bool bRunning = false;
};
