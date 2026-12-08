#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HALHealingAreaEffect.h"
#include "HALExpandingAreaGeometry.h"
#include "HALExpandingHealingArea.generated.h"

class UHALHealingAreaReceiver;
class UHALHealingAreaGizmoComponent;
class UNiagaraComponent;
class UStaticMeshComponent;

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALExpandingHealingAreaConfig
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin="0", ClampMax="60", Units="s")) float ExpansionSeconds = 2.f;
	/** Hold after expansion; total lifetime is expansion + hold. */
	UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin="0.01", ClampMax="120", Units="s")) float DurationSeconds = 5.f;
	/** World cm, independent of actor rotation and scale. */
	UPROPERTY(EditAnywhere, Category="Shape", meta=(ClampMin="1", ClampMax="10000", Units="cm")) float MaximumRadius = 500.f;
	UPROPERTY(EditAnywhere, Category="Shape", meta=(ClampMin="1", ClampMax="1000", Units="cm")) float HalfHeight = 200.f;
	UPROPERTY(EditAnywhere, Category="Healing") FHALHealingAreaRecipe Healing;
	bool IsValid() const;
	float RadiusAt(double Age) const { return HALExpandingArea::RadiusAt(Age, ExpansionSeconds, MaximumRadius); }
	bool IsExpired(double Age) const { return Age >= double(ExpansionSeconds) + DurationSeconds; }
};

/** Server-authoritative expanding healing cylinder. All living vehicles, including the creator, qualify. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API AHALExpandingHealingArea : public AActor
{
	GENERATED_BODY()
public:
	AHALExpandingHealingArea();
	bool ConfigureArea(const FHALExpandingHealingAreaConfig& Config);
	const FHALExpandingHealingAreaConfig& GetAreaConfig() const { return Settings; }
	UFUNCTION(BlueprintPure, Category="Healing Area") float GetCurrentRadius() const;
	bool IsDebugDrawEnabled() const { return bDebugDraw; }
	/** Cosmetic, authority-only notification after this receiver's GE actually restores HP. */
	void NotifyDebugHealing(AActor* Vehicle, float ActualHealing, float CurrentHP, float MaxHP);
#if WITH_EDITOR
	bool ShouldShowEditorGizmo() const { return bShowEditorGizmo; }
#endif
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FHALHealingAreaLifecycleTest;
	friend class FHALHealingAreaDebugTextTest;
#endif
	double Age() const;
	void UpdateArea();
	/** Cosmetic only: follows the replicated radius until expansion ends, then stops its timer. */
	void UpdateAreaEffect();
	UFUNCTION(NetMulticast, Unreliable) void MulticastDebugHealing(AActor* Vehicle, float ActualHealing, float CurrentHP, float MaxHP);
	UPROPERTY(EditAnywhere, Replicated, Category="Healing Area|Debug", meta=(DisplayName="Debug Draw")) bool bDebugDraw = false;
#if WITH_EDITORONLY_DATA
	/** Selected-actor maximum cylinder preview, independent of the in-game Debug Draw checkbox. */
	UPROPERTY(EditAnywhere, Category="Healing Area|Debug", meta=(DisplayName="Show Editor Gizmo")) bool bShowEditorGizmo = true;
	UPROPERTY(VisibleAnywhere, Category="Healing Area|Debug") TObjectPtr<UHALHealingAreaGizmoComponent> EditorGizmo;
#endif
	UPROPERTY(EditAnywhere, Replicated, Category="Healing Area") FHALExpandingHealingAreaConfig Settings;
	UPROPERTY(Replicated) double StartedAt = -1;
	/** Looping area particles; assign the Niagara asset in the Blueprint. It receives the current radius (cm) as float user parameter FX_Radius. */
	UPROPERTY(VisibleAnywhere, Category="Healing Area|Presentation") TObjectPtr<UNiagaraComponent> AreaEffect;
	/** Flat ground marker for the current range; assign a 100 cm unit plane and its material in the Blueprint. Scaled so its width is the current diameter. */
	UPROPERTY(VisibleAnywhere, Category="Healing Area|Presentation") TObjectPtr<UStaticMeshComponent> AreaRing;
	FTimerHandle UpdateTimer;
	FTimerHandle AreaEffectTimer;
	TSet<TWeakObjectPtr<UHALHealingAreaReceiver>> Occupants;
};
