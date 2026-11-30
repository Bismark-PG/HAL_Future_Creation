#include "HALHoldOutlineSubsystem.h"
#include "HALBallComicFXSettings.h"
#include "HALSmokeScreenTypes.h"
#include "HALVehicleFXTargets.h"
#include "HALVehiclePresentationComponent.h"
#include "Components/MeshComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

bool HALHoldOutline::IsReservedStencil(int32 Stencil)
{
	const int32 First = GetDefault<UHALBallComicFXSettings>()->Comic.HoldOutlineFirstStencil;
	return Stencil >= First && Stencil < First + MaximumTargets;
}

bool HALHoldOutline::ScreenShape(const FVector2D& CentrePx, const FVector2D& WidthEndPx, const FVector2D& ViewportSize, float BoundWidths,
	FVector2f& OutCentre, float& OutUnit, float& OutBound)
{
	if (CentrePx.ContainsNaN() || WidthEndPx.ContainsNaN() || ViewportSize.ContainsNaN() || ViewportSize.X < 1 || ViewportSize.Y < 1
		|| !FMath::IsFinite(BoundWidths) || BoundWidths <= 0) { return false; }
	const double WidthPx = FVector2D::Distance(CentrePx, WidthEndPx);
	// Under a pixel wide there is no silhouette to trace.
	if (WidthPx < 1) { return false; }
	OutCentre = FVector2f(CentrePx / ViewportSize);
	OutUnit = float(WidthPx / ViewportSize.Y);
	OutBound = OutUnit * BoundWidths;
	return true;
}

bool UHALHoldOutlineSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && FApp::CanEverRender() && !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

void UHALHoldOutlineSubsystem::Deinitialize()
{
	for (int32 Index = 0; Index < Slots.Num(); ++Index) { RestoreMeshes(Index); }
	Slots.Reset();
	// Nothing is left to wait for: whatever a borrower hands back later is not ours to clear any more.
	Returning.Reset();
	if (Volume) { Volume->bEnabled = false; Volume->Destroy(); Volume = nullptr; }
	Material = nullptr;
	Source = nullptr;
	Super::Deinitialize();
}

bool UHALHoldOutlineSubsystem::Show(const UObject* Owner, AActor* Holder, UMaterialInterface* OutlineMaterial, const FLinearColor& Colour, float Scale)
{
	if (!Owner || !IsValid(Holder) || !IsValid(OutlineMaterial) || !FMath::IsFinite(Scale)) { return false; }
	if (!Source) { Source = OutlineMaterial; }
	Slots.SetNum(HALHoldOutline::MaximumTargets);
	int32 Index = Slots.IndexOfByPredicate([Owner](const FSlot& Slot) { return Slot.Owner.Get() == Owner; });
	if (Index == INDEX_NONE) { Index = Slots.IndexOfByPredicate([](const FSlot& Slot) { return !Slot.Owner.IsValid(); }); }
	if (Index == INDEX_NONE) { return false; }
	FSlot& Slot = Slots[Index];
	// A steal: the marks jump to the new holder, so the old car gives its stencil back at once.
	if (Slot.Holder.Get() != Holder) { RestoreMeshes(Index); }
	Slot.Owner = Owner;
	Slot.Holder = Holder;
	Slot.Colour = Colour;
	Slot.Scale = FMath::Max(Scale, 0.f);
	UpdateRendering();
	return true;
}

void UHALHoldOutlineSubsystem::Hide(const UObject* Owner)
{
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		if (Slots[Index].Owner.Get() == Owner) { RestoreMeshes(Index); Slots[Index] = {}; }
	}
	UpdateRendering();
}

bool UHALHoldOutlineSubsystem::Restore(const FLease& Lease)
{
	UMeshComponent* Mesh = Lease.Mesh.Get();
	if (!Mesh || !Mesh->bRenderCustomDepth) { return true; }
	if (Mesh->CustomDepthStencilValue == Lease.AssignedStencil && Mesh->CustomDepthStencilWriteMask == ERendererStencilMask::ERSM_Default)
	{
		Mesh->SetRenderCustomDepth(Lease.bPreviousCustomDepth);
		Mesh->SetCustomDepthStencilValue(Lease.PreviousStencil);
		Mesh->SetCustomDepthStencilWriteMask(Lease.PreviousMask);
		return true;
	}
	// Another outline owns it now: nothing of ours is left on it. Otherwise a borrower has it and will put our value back.
	return HALHoldOutline::IsReservedStencil(Mesh->CustomDepthStencilValue);
}

void UHALHoldOutlineSubsystem::RestoreMeshes(int32 Index)
{
	if (!Slots.IsValidIndex(Index)) { return; }
	for (const FLease& Lease : Slots[Index].Meshes)
	{
		if (!Restore(Lease)) { Returning.Add(Lease); }
	}
	Slots[Index].Meshes.Reset();
}

void UHALHoldOutlineSubsystem::RefreshMeshes(int32 Index)
{
	FSlot& Slot = Slots[Index];
	AActor* Holder = Slot.Holder.Get();
	const int32 Stencil = GetDefault<UHALBallComicFXSettings>()->Comic.HoldOutlineFirstStencil + Index;
	// The same visible meshes the status and damage effects use: never the hidden physics root.
	TArray<UMeshComponent*> Current;
	if (const auto* Provider = Holder->FindComponentByClass<UHALVehiclePresentationComponent>())
	{
		FHALVehicleFXTargetSnapshot Snapshot;
		Provider->CaptureStatusFXTargets(Snapshot);
		for (const FHALVehicleFXTarget& Target : Snapshot.Targets) { if (UMeshComponent* Mesh = Target.Mesh.Get()) { Current.Add(Mesh); } }
	}
	else if (auto* Mesh = Cast<UMeshComponent>(Holder->GetRootComponent()); Mesh && Mesh->IsVisible() && !Mesh->bHiddenInGame) { Current.Add(Mesh); }
	for (int32 Lease = Slot.Meshes.Num() - 1; Lease >= 0; --Lease)
	{
		if (!Current.Contains(Slot.Meshes[Lease].Mesh.Get()))
		{
			if (!Restore(Slot.Meshes[Lease])) { Returning.Add(Slot.Meshes[Lease]); }
			Slot.Meshes.RemoveAtSwap(Lease);
		}
	}
	for (UMeshComponent* Mesh : Current)
	{
		if (Slot.Meshes.ContainsByPredicate([Mesh](const FLease& Lease) { return Lease.Mesh.Get() == Mesh; })) { continue; }
		// Someone else is using this mesh's stencil (a damage flash in flight): try again next frame, never overwrite it.
		if (Mesh->bRenderCustomDepth) { continue; }
		FLease& Lease = Slot.Meshes.AddDefaulted_GetRef();
		Lease.Mesh = Mesh;
		Lease.PreviousStencil = Mesh->CustomDepthStencilValue;
		Lease.AssignedStencil = Stencil;
		Lease.PreviousMask = Mesh->CustomDepthStencilWriteMask;
		Lease.bPreviousCustomDepth = Mesh->bRenderCustomDepth;
		Mesh->SetCustomDepthStencilValue(Stencil);
		Mesh->SetCustomDepthStencilWriteMask(ERendererStencilMask::ERSM_Default);
		Mesh->SetRenderCustomDepth(true);
	}
}

void UHALHoldOutlineSubsystem::UpdateRendering()
{
	const FHALBallComicFXConfig& Config = GetDefault<UHALBallComicFXSettings>()->Comic;
	UWorld* World = GetWorld();
	// This machine's own view, as for the ball rings.
	const APlayerController* Viewer = World ? World->GetFirstPlayerController() : nullptr;
	int32 ViewX = 0, ViewY = 0;
	FVector ViewLocation;
	FRotator ViewRotation;
	if (Viewer) { Viewer->GetViewportSize(ViewX, ViewY); Viewer->GetPlayerViewPoint(ViewLocation, ViewRotation); }
	const FVector ViewRight = FRotationMatrix(ViewRotation).GetUnitAxis(EAxis::Y);
	FLinearColor Shape[HALHoldOutline::MaximumTargets], Place[HALHoldOutline::MaximumTargets];
	bool bAny = false;
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		FSlot& Slot = Slots[Index];
		Shape[Index] = Place[Index] = FLinearColor(0, 0, 0, 0);
		if (!Slot.Owner.IsValid()) { RestoreMeshes(Index); Slot = {}; continue; }
		AActor* Holder = Slot.Holder.Get();
		const UPrimitiveComponent* Body = Holder ? Cast<UPrimitiveComponent>(Holder->GetRootComponent()) : nullptr;
		// Holder gone, hidden or inside smoke: no outline, and nothing of ours left on its meshes.
		if (!Body || Holder->IsActorBeingDestroyed() || Holder->IsHidden() || Slot.Scale <= 0 || HALSmoke::IsConcealed(Holder))
		{ RestoreMeshes(Index); continue; }
		RefreshMeshes(Index);
		if (Slot.Meshes.IsEmpty() || !Viewer) { continue; }
		// The physics body's own box gives the car's width whichever way it faces; its world bounds give where it is.
		const FVector Extent = Body->CalcBounds(FTransform::Identity).BoxExtent * Body->GetComponentScale().GetAbs();
		const double Width = 2. * Extent.Y;
		FVector2D CentrePx, WidthEndPx;
		FVector2f Centre;
		float Unit = 0, Bound = 0;
		if (Width <= 0 || !Viewer->ProjectWorldLocationToScreen(Body->Bounds.Origin, CentrePx)
			|| !Viewer->ProjectWorldLocationToScreen(Body->Bounds.Origin + ViewRight * Width, WidthEndPx)
			|| !HALHoldOutline::ScreenShape(CentrePx, WidthEndPx, FVector2D(ViewX, ViewY), float(Extent.Size() / Width) + Config.HoldOutlineReachWidths,
				Centre, Unit, Bound)) { continue; }
		Shape[Index] = FLinearColor(float(Config.HoldOutlineFirstStencil + Index), Slot.Scale, Unit, 0);
		Place[Index] = FLinearColor(Centre.X, Centre.Y, Bound, 0);
		bAny = true;
	}
	if (!Slots.ContainsByPredicate([](const FSlot& Slot) { return Slot.Owner.IsValid(); })) { Slots.Reset(); }
	if (!bAny || !Source)
	{
		if (Volume) { Volume->bEnabled = false; }
		return;
	}
	if (!Material) { Material = UMaterialInstanceDynamic::Create(Source, this); }
	if (!Volume && World)
	{
		Volume = World->SpawnActor<APostProcessVolume>();
		if (Volume)
		{
			Volume->bUnbound = true;
			Volume->Priority = 90;
			Volume->BlendWeight = 1;
			Volume->Settings.AddBlendable(Material, 1);
		}
	}
	if (!Volume || !Material) { return; }
	Volume->bEnabled = true;
	Material->SetScalarParameterValue(Config.HoldOutlineDepthToleranceParameter, Config.HoldOutlineDepthToleranceCm);
	for (int32 Index = 0; Index < HALHoldOutline::MaximumTargets; ++Index)
	{
		const bool bUsed = Slots.IsValidIndex(Index) && Shape[Index].R > 0;
		Material->SetVectorParameterValue(FName(*FString::Printf(TEXT("FX_Target%dShape"), Index)), bUsed ? Shape[Index] : FLinearColor(0, 0, 0, 0));
		Material->SetVectorParameterValue(FName(*FString::Printf(TEXT("FX_Target%dPlace"), Index)), bUsed ? Place[Index] : FLinearColor(0, 0, 0, 0));
		Material->SetVectorParameterValue(FName(*FString::Printf(TEXT("FX_Target%dColor"), Index)), bUsed ? Slots[Index].Colour : FLinearColor::Black);
	}
}

void UHALHoldOutlineSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	Returning.RemoveAll([](const FLease& Lease) { return Restore(Lease); });
	UpdateRendering();
}

int32 UHALHoldOutlineSubsystem::GetActiveCount() const
{
	int32 Count = 0;
	for (const FSlot& Slot : Slots) { Count += !Slot.Meshes.IsEmpty(); }
	return Count;
}

int32 UHALHoldOutlineSubsystem::GetLeasedMeshCount() const
{
	int32 Count = 0;
	for (const FSlot& Slot : Slots) { Count += Slot.Meshes.Num(); }
	return Count;
}
