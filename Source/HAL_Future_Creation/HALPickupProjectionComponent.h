#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Engine/DeveloperSettings.h"
#include "HALPickupProjectionComponent.generated.h"

class UMaterialBillboardComponent;
class UMaterialInstanceDynamic;
class UNiagaraComponent;
class UNiagaraSystem;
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
 * Look shared by every pickup projection: a see-through holographic ball around the icon, hanging over a
 * ring on the ground, all in the pickup's own colour. The four colours keep clear of the seat colours and of one another;
 * each kind also carries one extra of its own around the ball, so it is not told apart by colour alone.
 * Opt-in healing variants can override the two materials with a framed cross, beam and collection pulse.
 */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Pickup Projection"))
class HAL_FUTURE_CREATION_API UHALPickupProjectionSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	/** One camera facing quad: the ball and its icon. Empty disables the hologram. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UMaterialInterface> PanelMaterial;
	/** Flat ring on the ground under the hologram. Empty disables the ring. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UMaterialInterface> GroundMaterial;
	/** Materials for components opting into the healing hologram; unavailable assets fall back to the shared look. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UMaterialInterface> HealPanelMaterial;
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UMaterialInterface> HealGroundMaterial;
	/** Unit plane (100 cm, facing up) the ring is drawn on. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UStaticMesh> GroundMesh;
	/** Trail a supply drop leaves in world space while it flies in: a band that narrows and fades behind the ball.
	 * Tinted with the pickup's colour through User.TrailColor; the system's own rate, lifetime and width shape it.
	 * Empty disables the trail. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UNiagaraSystem> FlightTrail;
	/** White-on-transparent icons; an empty slot keeps the material's own placeholder. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UTexture2D> HealIcon;
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UTexture2D> EnergyIcon;
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UTexture2D> GuardIcon;
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Assets") TSoftObjectPtr<UTexture2D> BoostIcon;

	/** Near white the icon and the ball's highlight are lifted towards so they read on the tinted ball. Linear. */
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

	/** Diameter of the ball or healing frame, world cm. Not multiplied by the owner's scale. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="10", ClampMax="1000", Units="cm")) float IconSize = 350.f;
	/** Radius of the ground ring, world cm. Not multiplied by the owner's scale. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="10", ClampMax="1000", Units="cm")) float GroundRadius = 350.f;
	/** Height of the ring above the component, cm: enough to clear the floor without z-fighting. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="0", ClampMax="200", Units="cm")) float GroundLift = 3.f;
	/** Height of the ball's centre above the component, world cm. The ball hangs over the pad's centre; higher leans further at the screen's edge. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="0", ClampMax="500", Units="cm")) float BallLift = 183.f;
	/** Healing frame centre above the floor, world cm. Leaves room for its projection beam. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="0", ClampMax="500", Units="cm")) float HealLift = 230.f;
	/** Size of a supply drop's landing ring when the throw starts, relative to its pickup range. It closes in to exactly the range on touchdown. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="1", ClampMax="4")) float LandingRingStartScale = 1.6f;
	/** How long the ball takes to burst once the pickup is taken. */
	UPROPERTY(Config, EditAnywhere, Category="Pickup Projection|Layout", meta=(ClampMin="0.05", ClampMax="2", Units="s")) float BurstSeconds = .4f;

	virtual FName GetCategoryName() const override { return TEXT("Game"); }
};

/**
 * Icon projection that marks a pickup in the arena, over a ring on the ground.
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
	/** The pickup was taken: plays its material's collection burst, then hides the projection. */
	UFUNCTION(BlueprintCallable, Category="Pickup Projection") void PlayCollected();
	/** Preview blinks: the pickup is announced here but cannot be taken yet. */
	UFUNCTION(BlueprintCallable, Category="Pickup Projection") void SetPreview(bool bNewPreview);
	UFUNCTION(BlueprintPure, Category="Pickup Projection") bool IsPreview() const { return bPreview; }
	/** Idle keeps only a faint neutral ring on the floor: a pad with nothing on it and nothing announced. */
	UFUNCTION(BlueprintCallable, Category="Pickup Projection") void SetIdle(bool bNewIdle);
	UFUNCTION(BlueprintPure, Category="Pickup Projection") bool IsIdle() const { return bIdle; }
	/** A drop is on its way: the ground ring blinks where it will land, closing in by RingScale (1 = its real range),
	 * while the ball travels BallOffset (world cm) away from its resting place. False settles the ball and the ring. */
	void SetIncoming(bool bNewIncoming, const FVector& BallOffset = FVector::ZeroVector, float RingScale = 1.f);
	bool IsIncoming() const { return bIncoming; }
	/** Ring radius in world cm for this instance, so a pickup's ring is its real pickup range. Zero or less uses the project setting. */
	void SetGroundRadius(float NewRadiusCm);
	float GetGroundRadius() const;

	/** Heal and energy are recovery; ram guard and speed boost are boosts. */
	static bool IsRecovery(EHALPickupProjectionKind InKind) { return InKind == EHALPickupProjectionKind::Heal || InKind == EHALPickupProjectionKind::Energy; }
	/** Quad of the hologram in world cm (width, height). The ball sits at its centre; the margin holds each kind's extra. */
	static FVector2D PanelSize(float IconSizeCm);

	UMaterialBillboardComponent* GetPanel() const { return Panel; }
	UStaticMeshComponent* GetGround() const { return Ground; }
	/** Trail of a drop in flight; null until the first throw, or where nothing renders. */
	UNiagaraComponent* GetFlightTrail() const { return Trail; }
	/** Cosmetic asset choice only. Existing pickups and pad previews keep their original shared look by default. */
	UPROPERTY(EditAnywhere, Category="Pickup Projection|Appearance") bool bUseHealingHologram = false;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

private:
	void Rebuild();
	void Clear();
	void ApplyIncoming();
	/** Draws the band behind the ball while it flies in; on touchdown the trail stops and what is left fades out where it is. */
	void UpdateTrail();

	UPROPERTY(EditAnywhere, Category="Pickup Projection") EHALPickupProjectionKind Kind = EHALPickupProjectionKind::Heal;
	/** Starting visibility; change it at runtime with SetProjectionShown. */
	UPROPERTY(EditAnywhere, Category="Pickup Projection") bool bShown = true;
	UPROPERTY(EditAnywhere, Category="Pickup Projection") bool bPreview = false;
	UPROPERTY(EditAnywhere, Category="Pickup Projection") bool bIdle = false;
	float GroundRadiusOverride = 0.f;
	bool bIncoming = false;
	FVector IncomingOffset = FVector::ZeroVector;
	float IncomingRingScale = 1.f;
	/** Resting ball height and ring scale from the last build, relative to this component. */
	FVector PanelRest = FVector::ZeroVector;
	FVector GroundRest = FVector::OneVector;

	UPROPERTY(Transient) TObjectPtr<UMaterialBillboardComponent> Panel;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Ground;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> PanelMID;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> GroundMID;
	UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> Trail;
	bool bHealingGround = false;
	FTimerHandle BurstTimer;
};
