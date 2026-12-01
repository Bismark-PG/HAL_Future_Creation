#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DeveloperSettings.h"
#include "GameFramework/Actor.h"
#include "HALMatchAudio.h"
#include "HALVehiclePickup.h"
#include "HALPickupPad.generated.h"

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
	UPROPERTY(EditInstanceOnly, Category="Pickup Pad", meta=(ClampMin="0", ClampMax="999")) int32 RotationOrder = 0;
	/** Artwork only, leaving the root on the collision floor. */
	UPROPERTY(EditInstanceOnly, Category="Pickup Pad", meta=(ClampMin="0", ClampMax="20", Units="cm")) float DeckFinishOffset = 0.f;
private:
	friend class UHALPickupSupply;
	void SetWarning(bool bVisible, EHALVehiclePickupKind Kind = EHALVehiclePickupKind::Healing, float Duration = 0.f);
	void ApplyMesh();
	UFUNCTION() void OnRep_Warning();
	UPROPERTY(VisibleAnywhere, Category="Pickup Pad") TObjectPtr<UStaticMeshComponent> Surface;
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
