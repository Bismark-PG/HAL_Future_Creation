#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HALStageSparkFountain.generated.h"

class UDynamicMeshComponent;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;

/** Fixed cosmetic stage jet. Local +X sets the horizontal direction of the plume. */
UCLASS()
class HAL_FUTURE_CREATION_API AHALStageSparkFountain : public AActor
{
	GENERATED_BODY()
public:
	enum class ECue : uint8 { Kickoff, Elimination, Fever };

	AHALStageSparkFountain();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Tick(float DeltaSeconds) override;
	static void Celebrate(UWorld* World, double ServerStart, ECue Cue);

	/** Infield fixtures play for knockouts and Fever. Grandstand fixtures play at kickoff and Fever. */
	UPROPERTY(EditInstanceOnly, Category="Show") bool bInfield = false;
	UPROPERTY(EditAnywhere, Category="Show", meta=(EditCondition="bInfield")) TObjectPtr<UStaticMesh> NozzleMesh;

	/** Fever timing group. Fixtures in the same group and location type start together. */
	UPROPERTY(EditAnywhere,Category="Show",meta=(ClampMin="0",ClampMax="1")) int32 Pair = 0;
	UPROPERTY(EditAnywhere,Category="Show") int32 PatternSeed = 1;
	UPROPERTY(EditAnywhere,Category="Show",meta=(ClampMin="10",ClampMax="85",Units="deg")) float Elevation = 56.f;
	UPROPERTY(EditAnywhere,Category="Show",meta=(ClampMin="100",ClampMax="6500",Units="cm/s")) float SparkSpeed = 2400.f;
	UPROPERTY(EditAnywhere,Category="Show",meta=(ClampMin="0.2",ClampMax="3",Units="s")) float JetSeconds = .85f;
	UPROPERTY(EditAnywhere,Category="Show") TObjectPtr<UMaterialInterface> SparkMaterial;
	/** Number of streaks emitted over one infield volley. */
	UPROPERTY(EditAnywhere,Category="Show",meta=(EditCondition="bInfield",ClampMin="32",ClampMax="800")) int32 InfieldStreakCount = 420;
#if !UE_BUILD_SHIPPING
	static AHALStageSparkFountain* NearestInfield(UWorld* World, const FVector& Location);
	static void Preview(const TArray<FString>& Args, UWorld* World);
#endif
private:
	struct FStreak
	{
		FVector Origin, Velocity;
		float Birth, Life, Width, Trail;
		FLinearColor Color;
	};
	void Schedule(double StartAt, ECue Cue);
	float EmissionSeconds() const;
	void PrepareInfieldStreaks();
	void DrawInfieldJet(float Age);
	void DrawJet(float Age);
	UPROPERTY(VisibleAnywhere,Category="Show") TObjectPtr<UDynamicMeshComponent> Jet;
	UPROPERTY(VisibleAnywhere,Category="Show") TObjectPtr<UStaticMeshComponent> Nozzle;
	TArray<FStreak> Streaks;
	double Start = -1.;
	ECue ActiveCue = ECue::Kickoff;
	bool bPreviewOnly = false;
	bool bLaunched = false;
	bool bCrackled = false;
};
