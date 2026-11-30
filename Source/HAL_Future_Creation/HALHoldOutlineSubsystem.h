#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Components/PrimitiveComponent.h"
#include "HALHoldOutlineSubsystem.generated.h"

class UMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class APostProcessVolume;

namespace HALHoldOutline
{
	/** One outline per held ball; four players can each hold one. Matches the Target0..3 parameters of the material. */
	inline constexpr int32 MaximumTargets = 4;
	/** True for a stencil value in the range reserved for holder outlines. Another stencil user (the damage flash) may borrow
	 * such a mesh for a short accent: it hands the value back, and the outline returns on its own. */
	HAL_FUTURE_CREATION_API bool IsReservedStencil(int32 Stencil);
	/** What the material needs to draw round one car, from where the car's centre and one body width beside it land on screen
	 * (pixels). OutCentre is in viewport UV; OutUnit (the body width) and OutBound (how far from the centre the outline can
	 * reach, BoundWidths body widths) are shares of the viewport height. False when the car has no size on screen. */
	HAL_FUTURE_CREATION_API bool ScreenShape(const FVector2D& CentrePx, const FVector2D& WidthEndPx, const FVector2D& ViewportSize,
		float BoundWidths, FVector2f& OutCentre, float& OutUnit, float& OutBound);
}

/**
 * Local, presentation only: draws the energy outline round every car that holds a ball, along the car's real silhouette.
 * The holder's visible meshes write a reserved custom stencil value and one post process material traces its edge, so every
 * vehicle model gets the outline without wiring. Driven by UHALBallComicFXComponent from the ball's replicated state; never
 * reads or writes HP, physics, acquisition or launch permission.
 */
UCLASS()
class HAL_FUTURE_CREATION_API UHALHoldOutlineSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return !Slots.IsEmpty() || !Returning.IsEmpty(); }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UHALHoldOutlineSubsystem, STATGROUP_Tickables); }
	/** Shows or refreshes Owner's outline (one per ball) on Holder. Scale is the hold marks' pop and shrink, 0 hides.
	 * False when every outline is in use or the input is unusable. */
	bool Show(const UObject* Owner, AActor* Holder, UMaterialInterface* OutlineMaterial, const FLinearColor& Colour, float Scale);
	void Hide(const UObject* Owner);
	int32 GetActiveCount() const;
	int32 GetLeasedMeshCount() const;
private:
	struct FLease
	{
		TWeakObjectPtr<UMeshComponent> Mesh;
		int32 PreviousStencil = 0;
		int32 AssignedStencil = 0;
		ERendererStencilMask PreviousMask = ERendererStencilMask::ERSM_Default;
		bool bPreviousCustomDepth = false;
	};
	struct FSlot
	{
		TWeakObjectPtr<const UObject> Owner;
		TWeakObjectPtr<AActor> Holder;
		FLinearColor Colour = FLinearColor::White;
		float Scale = 0;
		TArray<FLease> Meshes;
	};
	void RefreshMeshes(int32 Index);
	void RestoreMeshes(int32 Index);
	/** True when the lease is over; false while a borrower still has the mesh and will hand our value back. */
	static bool Restore(const FLease& Lease);
	void UpdateRendering();
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Source;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Material;
	UPROPERTY(Transient) TObjectPtr<APostProcessVolume> Volume;
	/** Empty, or MaximumTargets long: the index is the stencil offset and the material's target number. */
	TArray<FSlot> Slots;
	/** Leases that ended while the mesh was borrowed; finished once the borrower hands it back. */
	TArray<FLease> Returning;
};
