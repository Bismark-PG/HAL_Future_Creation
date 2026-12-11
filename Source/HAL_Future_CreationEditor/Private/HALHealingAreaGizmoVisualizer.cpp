#include "HALHealingAreaGizmoVisualizer.h"
#include "HALExpandingHealingArea.h"
#include "HALExpandingEnergyArea.h"
#include "HALExpandingBoostArea.h"
#include "HALHealingAreaGizmoComponent.h"
#include "Engine/World.h"
#include "PrimitiveDrawInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneView.h"

namespace
{
	class FHALHealingAreaGizmoVisualizer final : public FComponentVisualizer
	{
	public:
		void DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI) override
		{
			const auto* Anchor = Cast<UHALHealingAreaGizmoComponent>(Component);
			const auto* Healing = Anchor ? Cast<AHALExpandingHealingArea>(Anchor->GetOwner()) : nullptr;
			const auto* Energy = Anchor ? Cast<AHALExpandingEnergyArea>(Anchor->GetOwner()) : nullptr;
			const auto* Boost = Anchor ? Cast<AHALExpandingBoostArea>(Anchor->GetOwner()) : nullptr;
			const AActor* Area = Healing ? static_cast<const AActor*>(Healing) : Energy ? static_cast<const AActor*>(Energy) : Boost;
			const bool bShow = Healing ? Healing->ShouldShowEditorGizmo() : Energy ? Energy->ShouldShowEditorGizmo() : Boost && Boost->ShouldShowEditorGizmo();
			if (!Area || !View || !View->Family || !PDI || !bShow || !Area->GetWorld()
				|| Area->GetWorld()->IsGameWorld() || View->Family->EngineShowFlags.Game) { return; }
			const float Radius = Healing ? Healing->GetAreaConfig().MaximumRadius : Energy ? Energy->GetAreaConfig().MaximumRadius : Boost->GetAreaConfig().MaximumRadius;
			const float HalfHeight = Healing ? Healing->GetAreaConfig().HalfHeight : Energy ? Energy->GetAreaConfig().HalfHeight : Boost->GetAreaConfig().HalfHeight;
			if (!FMath::IsFinite(Radius) || Radius <= 0 || !FMath::IsFinite(HalfHeight) || HalfHeight <= 0) { return; }
			// The real area is a world-XY cylinder; ignore every authored rotation/scale.
			const FVector Center = Area->GetActorLocation();
			const FLinearColor BoundsColor(.1f, .7f, .8f);
			const FLinearColor AreaColor = Boost ? FLinearColor(1.f, .4f, 0.f) : Energy ? FLinearColor::Yellow : FLinearColor::Green;
			DrawWireCylinder(PDI, Center, FVector::ForwardVector, FVector::RightVector, FVector::UpVector,
				BoundsColor, Radius, HalfHeight, 64, SDPG_World, 1.f);
			DrawCircle(PDI, Center, FVector::ForwardVector, FVector::RightVector, AreaColor,
				Radius, 64, SDPG_World, 2.f);
			// Center-plane radius and full vertical extent make placement/height mismatches visible.
			PDI->DrawLine(Center - FVector::UpVector * HalfHeight,
				Center + FVector::UpVector * HalfHeight, BoundsColor, SDPG_World, 2.f);
			PDI->DrawLine(Center, Center + FVector::ForwardVector * Radius, AreaColor, SDPG_World, 1.f);
		}
	};
}

TSharedRef<FComponentVisualizer> MakeHALHealingAreaGizmoVisualizer()
{
	return MakeShared<FHALHealingAreaGizmoVisualizer>();
}
