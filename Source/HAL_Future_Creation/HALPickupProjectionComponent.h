#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Engine/DeveloperSettings.h"
#include "HALPickupProjectionComponent.generated.h"

class UMaterialBillboardComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture2D;

/** Which pickup the projection advertises. Presentation only; the pickup's own rules live with the pickup. */
UENUM(BlueprintType)
enum class EHALPickupProjectionKind : uint8
{
	Heal UMETA(DisplayName="Heal"),
	Energy UMETA(DisplayName="Energy"),
	Guard UMETA(DisplayName="Ram Guard"),
	Boost UMETA(DisplayName="Speed Boost"),
};

/**
 * Look shared by every pickup projection. The frame, beam and ground ring are white because all four seat colours are
 * saturated: white reads as "belongs to nobody". Only the icon carries a hue, by category, in the two gaps the seat
 * colours leave on the hue wheel: recovery (heal, energy) in a round frame, boost (guard, speed) in a diamond frame.
 */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Pickup Projection"))
class HAL_FUTURE_CREATION_API UHALPickupProjectionSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	/** One camera facing quad: frame, icon and the beam down to the pad. Empty disables the hologram. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UMaterialInterface> PanelMaterial;
	/** Flat ring on the ground under the hologram. Empty disables the ring. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UMaterialInterface> GroundMaterial;
	/** Unit plane (100 cm, facing up) the ring is drawn on. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UStaticMesh> GroundMesh;
	/** White-on-transparent icons; an empty slot keeps the material's own placeholder. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UTexture2D> HealIcon;
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UTexture2D> EnergyIcon;
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UTexture2D> GuardIcon;
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UTexture2D> BoostIcon;

	/** Near white the icon is lifted towards so it reads on its own tinted plate. Linear. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Colour") FLinearColor FrameColor = FLinearColor(.87f, .86f, .80f, 1.f);
	// One hologram colour per pickup, each kept clear of the four seat colours and of one another. Linear.
	/** Heal: green, sRGB #74ED64. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Colour") FLinearColor HealColor = FLinearColor(.176f, .85f, .128f, 1.f);
	/** Energy: yellow, sRGB #EDF33C. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Colour") FLinearColor EnergyColor = FLinearColor(.843f, .9f, .045f, 1.f);
	/** Ram guard: cool white, the one neutral of the set. sRGB #E9F1FF. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Colour") FLinearColor GuardColor = FLinearColor(.82f, .88f, 1.f, 1.f);
	/** Speed boost: violet, sRGB #B580FF, midway between the blue and pink seats. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Colour") FLinearColor BoostColor = FLinearColor(.462f, .216f, 1.f, 1.f);
	const FLinearColor& ColorOf(EHALPickupProjectionKind InKind) const
	{
		return InKind == EHALPickupProjectionKind::Heal ? HealColor : InKind == EHALPickupProjectionKind::Energy ? EnergyColor
			: InKind == EHALPickupProjectionKind::Guard ? GuardColor : BoostColor;
	}

	/** Width of the icon frame, world cm. Not multiplied by the owner's scale. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="10", ClampMax="1000", Units="cm")) float IconSize = 110.f;
	/** Radius of the ground ring, world cm. Not multiplied by the owner's scale. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="10", ClampMax="1000", Units="cm")) float GroundRadius = 95.f;
	/** Height of the ring above the component, cm: enough to clear the floor without z-fighting. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="0", ClampMax="200", Units="cm")) float GroundLift = 3.f;
	/** Height of the beam's tip above the component, cm. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="0", ClampMax="500", Units="cm")) float BeamLift = 12.f;

	virtual FName GetCategoryName() const override { return TEXT("Game"); }
};

/**
 * Icon projection that marks a pickup in the arena: a camera facing hologram over a ring on the ground.
 * Put it on the pickup at floor level, choose the kind, and hide it while the pickup is not there to be taken.
 * One look, no states. Cosmetic only: never replicated, nothing reads it back, absent on a dedicated server.
 */
UCLASS(ClassGroup=(HAL), meta=(BlueprintSpawnableComponent))
class HAL_FUTURE_CREATION_API UHALPickupProjectionComponent : public USceneComponent
{
	GENERATED_BODY()
public:
	UHALPickupProjectionComponent();

	UFUNCTION(BlueprintCallable, Category="Pickup Projection") void SetKind(EHALPickupProjectionKind NewKind);
	UFUNCTION(BlueprintPure, Category="Pickup Projection") EHALPickupProjectionKind GetKind() const { return Kind; }
	/** Show while the pickup can be taken, hide once it is gone. Local to this machine: drive it from replicated pickup state. */
	UFUNCTION(BlueprintCallable, Category="Pickup Projection") void SetProjectionShown(bool bNewShown);
	UFUNCTION(BlueprintPure, Category="Pickup Projection") bool IsProjectionShown() const { return bShown; }
	/** Preview blinks: the pickup is announced here but cannot be taken yet. */
	UFUNCTION(BlueprintCallable, Category="Pickup Projection") void SetPreview(bool bNewPreview);
	UFUNCTION(BlueprintPure, Category="Pickup Projection") bool IsPreview() const { return bPreview; }

	/** Heal and energy are recovery (round frame); ram guard and speed boost are boosts (diamond frame). */
	static bool IsRecovery(EHALPickupProjectionKind InKind) { return InKind == EHALPickupProjectionKind::Heal || InKind == EHALPickupProjectionKind::Energy; }
	/** Quad of the hologram in world cm (width, height). The beam's tip sits at its centre, so the lower half is empty. */
	static FVector2D PanelSize(float IconSizeCm);

	UMaterialBillboardComponent* GetPanel() const { return Panel; }
	UStaticMeshComponent* GetGround() const { return Ground; }

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

private:
	void Rebuild();
	void Clear();

	UPROPERTY(EditAnywhere, Category="Pickup Projection") EHALPickupProjectionKind Kind = EHALPickupProjectionKind::Heal;
	/** Starting visibility; change it at runtime with SetProjectionShown. */
	UPROPERTY(EditAnywhere, Category="Pickup Projection") bool bShown = true;
	UPROPERTY(EditAnywhere, Category="Pickup Projection") bool bPreview = false;

	UPROPERTY(Transient) TObjectPtr<UMaterialBillboardComponent> Panel;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Ground;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> PanelMID;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> GroundMID;
};
