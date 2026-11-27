#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HALEnergyAreaEffect.h"
#include "HALExpandingAreaGeometry.h"
#include "HALExpandingEnergyArea.generated.h"

class UHALEnergyAreaReceiver;
class UHALHealingAreaGizmoComponent;

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALExpandingEnergyAreaConfig
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin="0", ClampMax="60", Units="s")) float ExpansionSeconds = 2.f;
	/** Hold after expansion; total lifetime is expansion + hold. */
	UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin="0.01", ClampMax="120", Units="s")) float DurationSeconds = 5.f;
	/** World cm, independent of actor rotation and scale. */
	UPROPERTY(EditAnywhere, Category="Shape", meta=(ClampMin="1", ClampMax="10000", Units="cm")) float MaximumRadius = 500.f;
	UPROPERTY(EditAnywhere, Category="Shape", meta=(ClampMin="1", ClampMax="1000", Units="cm")) float HalfHeight = 200.f;
	UPROPERTY(EditAnywhere, Category="Energy") FHALEnergyAreaRecipe Energy;
	bool IsValid() const;
	float RadiusAt(double Age) const { return HALExpandingArea::RadiusAt(Age, ExpansionSeconds, MaximumRadius); }
	bool IsExpired(double Age) const { return Age >= double(ExpansionSeconds) + DurationSeconds; }
};

/** Server-authoritative expanding energy cylinder. All living vehicles, including the creator, qualify. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API AHALExpandingEnergyArea : public AActor
{
	GENERATED_BODY()
public:
	AHALExpandingEnergyArea();
	bool ConfigureArea(const FHALExpandingEnergyAreaConfig& Config);
	const FHALExpandingEnergyAreaConfig& GetAreaConfig() const { return Settings; }
	UFUNCTION(BlueprintPure, Category="Energy Area") float GetCurrentRadius() const;
	bool IsDebugDrawEnabled() const { return bDebugDraw; }
	/** Cosmetic, authority-only notification after the resource transaction accepts additional energy. */
	void NotifyDebugEnergy(AActor* Vehicle, float ActualEnergy, float CurrentEnergy, float MaxEnergy);
#if WITH_EDITOR
	bool ShouldShowEditorGizmo() const { return bShowEditorGizmo; }
#endif
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FHALEnergyAreaLifecycleTest;
	friend class FHALEnergyAreaDebugTextTest;
#endif
	double Age() const;
	void UpdateArea();
	UFUNCTION(NetMulticast, Unreliable) void MulticastDebugEnergy(AActor* Vehicle, float ActualEnergy, float CurrentEnergy, float MaxEnergy);
	UPROPERTY(EditAnywhere, Replicated, Category="Energy Area|Debug", meta=(DisplayName="Debug Draw")) bool bDebugDraw = false;
#if WITH_EDITORONLY_DATA
	/** Selected-actor maximum cylinder preview, independent of the in-game Debug Draw checkbox. */
	UPROPERTY(EditAnywhere, Category="Energy Area|Debug", meta=(DisplayName="Show Editor Gizmo")) bool bShowEditorGizmo = true;
	UPROPERTY(VisibleAnywhere, Category="Energy Area|Debug") TObjectPtr<UHALHealingAreaGizmoComponent> EditorGizmo;
#endif
	UPROPERTY(EditAnywhere, Replicated, Category="Energy Area") FHALExpandingEnergyAreaConfig Settings;
	UPROPERTY(Replicated) double StartedAt = -1;
	FTimerHandle UpdateTimer;
	TSet<TWeakObjectPtr<UHALEnergyAreaReceiver>> Occupants;
};
