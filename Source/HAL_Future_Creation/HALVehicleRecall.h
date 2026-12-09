#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameFramework/Actor.h"
#include "HALVehicleRecall.generated.h"

class ATestVehiclePawn;
class UDynamicMeshComponent;
class UMaterialInterface;
class UMeshComponent;

/** Match-local artwork and timing. Material variants retain each production livery. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALVehicleRecallStyle : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="Scan") TMap<TSoftObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInterface>> Surfaces;
	UPROPERTY(EditAnywhere, Category="Scan") TObjectPtr<UMaterialInterface> FallbackSurface;
	UPROPERTY(EditAnywhere, Category="Scan", meta=(DisplayName="Scan and Fragment Material")) TObjectPtr<UMaterialInterface> GlintMaterial;
	/** Full length of a newly detached tile as a fraction of vehicle length. */
	UPROPERTY(EditAnywhere, Category="Fragments", meta=(ClampMin="0.05", ClampMax="0.25")) float FragmentLengthRatio = .14f;
	/** Rearward travel over a tile's lifetime, as a fraction of vehicle length. */
	UPROPERTY(EditAnywhere, Category="Fragments", meta=(ClampMin="0.05", ClampMax="0.65")) float FragmentTravelRatio = .28f;
	/** Seconds until a detached rectangle has shrunk and faded completely. */
	UPROPERTY(EditAnywhere, Category="Fragments", meta=(Units="s", ClampMin="0.08", ClampMax="0.35")) float FragmentSeconds = .18f;
	/** Time to read a grounded impact before the sweep. An airborne car starts scanning immediately. */
	UPROPERTY(EditAnywhere, Category="Timing", meta=(Units="s", ClampMin="0", ClampMax="0.3")) float ImpactLead = .10f;
	UPROPERTY(EditAnywhere, Category="Timing", meta=(Units="s", ClampMin="0.15", ClampMax="1")) float ScanSeconds = .42f;
	UPROPERTY(EditAnywhere, Category="Timing", meta=(Units="s", ClampMin="0.1", ClampMax="1")) float CameraBlendSeconds = .32f;
	/** Real time spent reading a combat hit that decides the round. */
	UPROPERTY(EditAnywhere, Category="Timing|Final Hit", meta=(Units="s", ClampMin="0", ClampMax="0.6")) float FinalHitSeconds = .35f;
	UPROPERTY(EditAnywhere, Category="Timing|Final Hit", meta=(ClampMin="0.1", ClampMax="1")) float FinalHitPlaybackRate = .4f;
};

/** Captured by the authority at the contact that actually removed the last HP. */
struct FHALFinalContact
{
	double Time = 0.;
	FTransform Body;
	FVector Point;
	FVector Normal;
};

USTRUCT()
struct FHALRecallPart
{
	GENERATED_BODY()
	UPROPERTY() TObjectPtr<class USkeletalMesh> Skeletal;
	UPROPERTY() TObjectPtr<class UStaticMesh> Static;
	UPROPERTY() FTransform Relative;
	UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> Materials;
	UPROPERTY() TArray<FTransform> BonePose;
};

/** One self-contained cue. It can arrive after the original gameplay pawn has been destroyed. */
USTRUCT()
struct FHALVehicleRecallCue
{
	GENERATED_BODY()
	UPROPERTY() FGuid Driver;
	UPROPERTY() int64 Round = 0;
	UPROPERTY() double StartTime = 0;
	UPROPERTY() float Lead = 0;
	UPROPERTY() float Duration = .42f;
	UPROPERTY() float FragmentSeconds = .18f;
	UPROPERTY() FTransform Body;
	UPROPERTY() FVector_NetQuantize10 Velocity;
	UPROPERTY() FVector_NetQuantize100 AngularRadians;
	UPROPERTY() FBox Bounds = FBox(ForceInit);
	UPROPERTY() TArray<FHALRecallPart> Parts;
	UPROPERTY() bool bHasFloor = false;
	UPROPERTY() float FloorZ = 0;
	UPROPERTY() float GravityZ = -980;
	UPROPERTY() float SlowSeconds = 0.f;
	UPROPERTY() float PlaybackRate = 1.f;
	UPROPERTY() FVector_NetQuantize10 ContactPoint;
	UPROPERTY() FVector_NetQuantizeNormal ContactNormal;

	void SetFinalContact(const FHALFinalContact& Contact, const UHALVehicleRecallStyle& Style);
	float VisualAge(float RealAge) const { return RealAge - FMath::Clamp(RealAge, 0.f, SlowSeconds) * (1.f - PlaybackRate); }
	double EndTime() const { return StartTime + Lead + Duration + FragmentSeconds + SlowSeconds * (1.f - PlaybackRate); }
	FTransform PoseAt(float Age) const;
};

/** A local, collision-free copy of the retired visible vehicle. Never participates in match rules. */
UCLASS(NotBlueprintable, Transient)
class HAL_FUTURE_CREATION_API AHALVehicleRecall : public AActor
{
	GENERATED_BODY()
public:
	AHALVehicleRecall();
	static bool Capture(ATestVehiclePawn& Pawn, const UHALVehicleRecallStyle& Style, FHALVehicleRecallCue& Out);
	/** Only render the captured pose. The caller owns the original pawn and camera. */
	static AHALVehicleRecall* SpawnVisual(UWorld& World, const FHALVehicleRecallCue& Cue, const UHALVehicleRecallStyle& Style);
	static AHALVehicleRecall* Play(UWorld& World, const FHALVehicleRecallCue& Cue, const UHALVehicleRecallStyle& Style);
	virtual void Tick(float DeltaSeconds) override;
	bool IsFinalImpact() const { return Data.SlowSeconds>0.f; }
private:
	friend class FHALRecallRenderFrames;
	void BuildParts(const UHALVehicleRecallStyle& Style);
	void DrawAt(float Age);
	void PrepareFragments(const UHALVehicleRecallStyle& Style);
	void DrawScanFX(float Age, float Cut, const FTransform& Pose);
	struct FFragment
	{
		float Born, HalfLength, Twist;
		FVector Origin, Velocity, Drift, LengthAxis, WidthAxis;
	};
	TArray<FFragment> Fragments;
	UPROPERTY() FHALVehicleRecallCue Data;
	UPROPERTY() TArray<TObjectPtr<UMeshComponent>> Meshes;
	UPROPERTY() TObjectPtr<UDynamicMeshComponent> ScanFX;
};
