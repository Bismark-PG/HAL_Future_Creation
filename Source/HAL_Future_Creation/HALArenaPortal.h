#pragma once

#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"
#include "HALArenaPortal.generated.h"

class AHALArenaPortal;
class ABasicBallActor;
class UBoxComponent;
class UStaticMeshComponent;

/** A crossing splits one motion segment into two. Map is a rigid world-to-world transform. */
struct FHALPortalCrossing
{
	AHALArenaPortal* Entry = nullptr;
	AHALArenaPortal* Exit = nullptr;
	FVector Intersection = FVector::ZeroVector;
	FTransform Map = FTransform::Identity;
	double Fraction = 0.;
	float EntrySide = 1.f;
};

USTRUCT()
struct FHALPortalBodyPose
{
	GENERATED_BODY()
	UPROPERTY() TObjectPtr<AActor> Actor;
	UPROPERTY() FVector_NetQuantize10 Position;
	UPROPERTY() FRotator Rotation = FRotator::ZeroRotator;
	UPROPERTY() FVector_NetQuantize10 Velocity;
	UPROPERTY() FVector_NetQuantize10 AngularVelocity;
	UPROPERTY() uint32 LastEntryFlightSegment = 0;
	UPROPERTY() uint32 EntryCaptureSequence = 0;
	/** Apply a confirmed discontinuity on this peer, discarding stale targets and swept segments. */
	void Apply(bool bCrossed) const;
};

/** Only worlds with a placed pair sample rigid bodies. Scripted movers query their own swept steps. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALPortalWorld : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	void AddGate(AHALArenaPortal& Gate);
	void RemoveGate(AHALArenaPortal& Gate);
	void SampleBodies(AHALArenaPortal& Gate);
	bool FindCrossing(AActor& Actor, const FVector& From, const FVector& To, float Radius, FHALPortalCrossing& Out);
	bool HasSmallExit(const FHALPortalCrossing& Crossing, AActor& Actor, float Radius, const FVector& Lift) const;
	void Commit(AActor& Actor, const FHALPortalCrossing& Crossing);
private:
	void SampleBody(AActor& Actor, ABasicBallActor* Held);
	TArray<TWeakObjectPtr<AHALArenaPortal>> Gates;
	struct FBodySample
	{
		FVector Position;
		FVector Velocity;
	};
	TMap<TWeakObjectPtr<AActor>, FBodySample> Previous;
	TMap<TWeakObjectPtr<AActor>, TWeakObjectPtr<AHALArenaPortal>> ExitLocks;
	FDelegateHandle SpawnHandle;
};

/** Origin is on the drivable floor. Local X is the front, both faces are entrances. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API AHALArenaPortal : public AActor
{
	GENERATED_BODY()
public:
	AHALArenaPortal();
	UPROPERTY(EditInstanceOnly, Category="Portal") TObjectPtr<AHALArenaPortal> OtherGate;
	UPROPERTY(EditDefaultsOnly, Category="Portal|Art") TObjectPtr<UStaticMesh> RingAsset;
	UPROPERTY(EditDefaultsOnly, Category="Portal|Art") TObjectPtr<UMaterialInterface> MarkerMaterial;
	UPROPERTY(EditDefaultsOnly, Category="Portal|Art") TObjectPtr<UMaterialInterface> MembraneMaterial;
	/** Maximum distance each face bows out, as a percentage of Opening Radius. Adjust the visual surface independently of the crossing plane. */
	UPROPERTY(EditAnywhere, Category="Portal|Art", meta=(DisplayName="Membrane Bulge (%)", ClampMin="0", ClampMax="100", UIMin="0", UIMax="50"))
	float MembraneBulgePercent = 20.f;
	/** Inside radius of the metal arch in cm. The lens is cosmetic. */
	UPROPERTY(EditAnywhere, Category="Portal", meta=(ClampMin="150", ClampMax="1500", Units="cm")) float OpeningRadius = 560.f;
	/** Height of the ring axis above the road. Its lower arc is buried. */
	UPROPERTY(EditAnywhere, Category="Portal", meta=(Units="cm")) float AxisHeight = 85.f;
	bool Contains(const FVector& WorldPoint, float Margin = 0.f) const;
	bool CrossSegment(const FVector& From, const FVector& To, float Radius, FHALPortalCrossing& Out);
	void ShowTransit(const FHALPortalCrossing& Pass);
	void ShowBlocked(float EntrySide);
	void PlaceBodies(const TArray<FHALPortalBodyPose>& Poses, bool bBlocked);
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaTime) override;
private:
	UFUNCTION(NetMulticast, Reliable) void MulticastPass(FVector_NetQuantize10 EntryPoint, FVector_NetQuantize10 ExitPoint);
	UFUNCTION(NetMulticast, Unreliable) void MulticastBlocked(bool bFront);
	UFUNCTION(NetMulticast, Reliable) void MulticastTransit(const TArray<FHALPortalBodyPose>& Poses);
	void ConfigurePresentation();
	void PulseMembrane(const FVector& WorldPoint, float LocalTime);
	UPROPERTY() TObjectPtr<UStaticMesh> MembraneShape;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Ring;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Marker;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Membrane;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UBoxComponent> LeftFrame;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UBoxComponent> RightFrame;
	double LastBlockedFlash = -1.;
	uint8 NextPulse = 0;
};
