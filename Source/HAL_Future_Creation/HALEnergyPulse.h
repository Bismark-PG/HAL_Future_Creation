#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "GameFramework/Actor.h"
#include "HALCombatTypes.h"
#include "HALEnergyPulse.generated.h"

class UArrowComponent;
class UDynamicMeshComponent;
class UHALMatchFeverDefinition;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;

USTRUCT(BlueprintType)
struct FHALEnergyPulseTuning
{
	GENERATED_BODY()

	/** Time from one discharge to the next during normal play, including charge and flight. */
	UPROPERTY(EditAnywhere, Category="Timing", meta=(Units="s", ClampMin="0.1", ClampMax="180"))
	float ShotInterval = 10.f;
	/** Length of the four-step warning. */
	UPROPERTY(EditAnywhere, Category="Timing", meta=(Units="s", ClampMin="0.1", ClampMax="15"))
	float ChargeSeconds = 1.f;
	/** Time for the leading edge to reach the end of the lane. */
	UPROPERTY(EditAnywhere, Category="Timing", meta=(Units="s", ClampMin="0.05", ClampMax="5"))
	float FlightSeconds = .25f;
	/** End sparks play during recovery, after the last hit. */
	UPROPERTY(EditAnywhere, Category="Timing", meta=(Units="s", ClampMin="0.05", ClampMax="5"))
	float DissolveSeconds = .4f;
	/** Ground distance from the ring to the end brackets. Independent of mesh scale. */
	UPROPERTY(EditAnywhere, Category="Lane", meta=(Units="cm", ClampMin="100", ClampMax="10000"))
	float Range = 1200.f;
	/** Full width between the outer edges of the two warning lines. */
	UPROPERTY(EditAnywhere, Category="Lane", meta=(Units="cm", ClampMin="50", ClampMax="3000"))
	float Width = 550.f;
	/** Height of the effective pulse above the track. The ring is centred at half height. */
	UPROPERTY(EditAnywhere, Category="Lane", meta=(Units="cm", ClampMin="50", ClampMax="1000"))
	float Height = 360.f;
	/** Maximum front-to-back thickness of the moving packet. */
	UPROPERTY(EditAnywhere, Category="Lane", meta=(Units="cm", ClampMin="20", ClampMax="1500"))
	float PacketDepth = 240.f;
};

/** A periodic server clock survives late join, relevancy changes and missing shot notifications. */
USTRUCT()
struct FHALEnergyPulseCycle
{
	GENERATED_BODY()
	UPROPERTY() double FirstChargeAt = -1.;
	UPROPERTY() int64 FirstShot = 1;
	UPROPERTY() double Period = 10.;
	UPROPERTY() FHALEnergyPulseTuning Tuning;
	int64 ShotAt(double Now, double& Start) const;
	double PeriodFor(float WaitMultiplier) const;
};

enum class EHALPulsePhase : uint8 { Idle, Charging, Firing, Dissolving };

/** Wall mount at road height. Local +X points out of the circular aperture into the arena. */
UCLASS()
class HAL_FUTURE_CREATION_API AHALEnergyPulse : public AActor
{
	GENERATED_BODY()
public:
	AHALEnergyPulse();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(EditAnywhere, Category="Pulse", meta=(ShowOnlyInnerProperties))
	FHALEnergyPulseTuning Settings;
	/** Initial wait before the first charge, useful for staggering multiple emitters. */
	UPROPERTY(EditAnywhere, Category="Pulse|Timing", meta=(Units="s", ClampMin="0", ClampMax="180"))
	float FirstChargeDelay = 9.f;

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UPROPERTY(EditAnywhere, Category="Pulse|Combat", meta=(ClampMin="0", ClampMax="10000"))
	float BaseDamage = 15.f;
	UPROPERTY(EditAnywhere, Category="Pulse|Combat")
	EHALImpactTier ImpactTier = EHALImpactTier::Heavy;
	UPROPERTY(EditAnywhere, Category="Pulse|Combat")
	EHALImpactPushPreset PushPreset = EHALImpactPushPreset::ExtraLong;
	/** Forward speed delivered to loose simulated balls, capped by the packet speed. */
	UPROPERTY(EditAnywhere, Category="Pulse|Combat", meta=(Units="cm/s", ClampMin="0", ClampMax="10000"))
	float BallPushSpeed = 2800.f;
	/** Visual ring diameter. Does not scale the range or the hit volume. */
	UPROPERTY(EditAnywhere, Category="Pulse|Appearance", meta=(Units="cm", ClampMin="50", ClampMax="2000"))
	float RingDiameter = 400.f;
	UPROPERTY(EditDefaultsOnly, Category="Pulse|Art") TObjectPtr<UStaticMesh> RingAsset;
	UPROPERTY(EditDefaultsOnly, Category="Pulse|Art") TObjectPtr<UStaticMesh> PlaneAsset;
	UPROPERTY(EditDefaultsOnly, Category="Pulse|Art") TObjectPtr<UStaticMesh> PacketAsset;
	UPROPERTY(EditDefaultsOnly, Category="Pulse|Art") TObjectPtr<UMaterialInterface> RingLightMaterial;
	UPROPERTY(EditDefaultsOnly, Category="Pulse|Art") TObjectPtr<UMaterialInterface> LaneMaterial;
	UPROPERTY(EditDefaultsOnly, Category="Pulse|Art") TObjectPtr<UMaterialInterface> FieldMaterial;
	UPROPERTY(EditDefaultsOnly, Category="Pulse|Art") TObjectPtr<UMaterialInterface> PacketMaterial;
	UPROPERTY(EditDefaultsOnly, Category="Pulse|Art") TObjectPtr<UMaterialInterface> SparkMaterial;

private:
	UPROPERTY(VisibleAnywhere, Category="Pulse") TObjectPtr<USceneComponent> Mount;
	UPROPERTY(VisibleAnywhere, Category="Pulse") TObjectPtr<UStaticMeshComponent> Ring;
	UPROPERTY(VisibleAnywhere, Category="Pulse") TObjectPtr<UStaticMeshComponent> Lane;
	UPROPERTY(VisibleAnywhere, Category="Pulse") TObjectPtr<UStaticMeshComponent> Field;
	UPROPERTY(VisibleAnywhere, Category="Pulse") TObjectPtr<UStaticMeshComponent> Packet;
	UPROPERTY(VisibleAnywhere, Category="Pulse") TObjectPtr<UDynamicMeshComponent> Sparks;
	UPROPERTY(ReplicatedUsing=OnRep_Cycle) FHALEnergyPulseCycle Cycle;
	UFUNCTION() void OnRep_Cycle();
	void ApplyFever(const UHALMatchFeverDefinition* Fever);
	void UpdatePulse();
	void SweepPacket(float Front);
	void BeginShot(int64 Shot);
	void ResolveVehicle(AActor& Target, UPrimitiveComponent& Body, const FVector& Point);
	// Keep confirmed contacts off the shared match-sound multicast during simultaneous trap bursts.
	UFUNCTION(NetMulticast, Unreliable) void MulticastPulseHitSound(FVector_NetQuantize Point);
	void ConfigureArt(const FHALEnergyPulseTuning& Tuning);
	void PositionField(const FHALEnergyPulseTuning& Tuning, bool bAtEnd);
	void Present(EHALPulsePhase Phase, float Alpha, double Start);
	void DrawSparks(EHALPulsePhase Phase, float Alpha);
	FTimerHandle WakeTimer;
	FHALCombatAction Attack;
	TSet<TWeakObjectPtr<AActor>> PushedBalls;
	int64 LastShot = 0;
	float PreviousFront = -1.f;
	EHALPulsePhase VisiblePhase = EHALPulsePhase::Idle;
	friend class FHALEnergyPulseLiveRun;
	friend struct FHALFeverNetworkTestAccess;
};
