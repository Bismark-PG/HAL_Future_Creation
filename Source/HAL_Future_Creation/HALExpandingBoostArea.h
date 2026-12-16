#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HALBoostAreaEffect.h"
#include "HALExpandingAreaGeometry.h"
#include "HALExpandingBoostArea.generated.h"

class UHALBoostAreaReceiver;
class UHALHealingAreaGizmoComponent;

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALExpandingBoostAreaConfig
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin="0", ClampMax="60", Units="s")) float ExpansionSeconds = 2.f;
	/** Hold after expansion. Also the full boost duration granted on leaving the area. */
	UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin="0.01", ClampMax="120", Units="s")) float DurationSeconds = 5.f;
	/** World cm, independent of actor rotation and scale. */
	UPROPERTY(EditAnywhere, Category="Shape", meta=(ClampMin="1", ClampMax="10000", Units="cm")) float MaximumRadius = 500.f;
	UPROPERTY(EditAnywhere, Category="Shape", meta=(ClampMin="1", ClampMax="1000", Units="cm")) float HalfHeight = 200.f;
	UPROPERTY(EditAnywhere, Category="Boost") FHALBoostAreaRecipe Boost;
	bool IsValid() const;
	float RadiusAt(double Age) const { return HALExpandingArea::RadiusAt(Age, ExpansionSeconds, MaximumRadius); }
	bool IsExpired(double Age) const { return Age >= double(ExpansionSeconds) + DurationSeconds; }
};

/** Server-authoritative expanding boost cylinder. All living vehicles, including the creator, qualify. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API AHALExpandingBoostArea : public AActor
{
	GENERATED_BODY()
public:
	AHALExpandingBoostArea();
	bool ConfigureArea(const FHALExpandingBoostAreaConfig& Config);
	const FHALExpandingBoostAreaConfig& GetAreaConfig() const { return Settings; }
	UFUNCTION(BlueprintPure, Category="Boost Area") float GetCurrentRadius() const;
	bool IsDebugDrawEnabled() const { return bDebugDraw; }
#if WITH_EDITOR
	bool ShouldShowEditorGizmo() const { return bShowEditorGizmo; }
#endif
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FHALBoostAreaLifecycleTest;
#endif
	double Age() const;
	void UpdateArea();
	UPROPERTY(EditAnywhere, Replicated, Category="Boost Area|Debug", meta=(DisplayName="Debug Draw")) bool bDebugDraw = false;
#if WITH_EDITORONLY_DATA
	/** Selected-actor maximum cylinder preview, independent of the in-game Debug Draw checkbox. */
	UPROPERTY(EditAnywhere, Category="Boost Area|Debug", meta=(DisplayName="Show Editor Gizmo")) bool bShowEditorGizmo = true;
	UPROPERTY(VisibleAnywhere, Category="Boost Area|Debug") TObjectPtr<UHALHealingAreaGizmoComponent> EditorGizmo;
#endif
	UPROPERTY(EditAnywhere, Replicated, Category="Boost Area") FHALExpandingBoostAreaConfig Settings;
	UPROPERTY(Replicated) double StartedAt = -1;
	FTimerHandle UpdateTimer;
	TSet<TWeakObjectPtr<UHALBoostAreaReceiver>> Occupants;
};
