#include "HALSlipperyTrail.h"
#include "HALMatchAudio.h"

#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"

bool FHALSlipperyTrailPresentation::HasUsableMaterial() const
{
	const UMaterial* BaseMaterial = GroundMaterial ? GroundMaterial->GetMaterial() : nullptr;
	return BaseMaterial && BaseMaterial->MaterialDomain == MD_Surface
		&& GroundLift >= .1f && GroundLift <= 20.f && TextureTileSize >= 20.f && TextureTileSize <= 2000.f
		&& DissolveSeconds >= 0 && DissolveSeconds <= 5
		&& Deformation.IsValid() && PaintEdge.IsValid();
}

float FHALSlipperyTrailPresentation::DissolveProgress(float Age, float GameplayLifetime) const
{
	if (Age < GameplayLifetime) { return 0; }
	return DissolveSeconds > 0 ? FMath::Clamp((Age - GameplayLifetime) / DissolveSeconds, 0.f, 1.f) : 1.f;
}

UE::Geometry::FDynamicMesh3 AHALSlipperyTrail::BuildGroundMesh(TConstArrayView<FHALSlipperyTrailPoint> Path,
	const FHALSlipperyTrailShape& Shape, const FHALSlipperyTrailPresentation& Look, float Age, float HeadAge)
{
	if (Path.IsEmpty() || Age < 0 || Age >= Shape.LifetimeSeconds + Look.DissolveSeconds) { return {}; }
	Age = FMath::Min(Age, Shape.LifetimeSeconds);
	HeadAge = FMath::Min(Age, HeadAge);
	TArray<FHALGroundSurfacePoint> SurfacePoints;
	SurfacePoints.Reserve(Path.Num());
	for (int32 Index = 0; Index < Path.Num(); ++Index)
	{
		const auto& Point = Path[Index];
		if (Point.EmissionAge > HeadAge)
		{
			if (Index > 0 && Point.bLinked && HeadAge > Path[Index - 1].EmissionAge)
			{
				const auto& Previous = Path[Index - 1];
				const float Alpha = (HeadAge - Previous.EmissionAge) / (Point.EmissionAge - Previous.EmissionAge);
				auto& Tip = SurfacePoints.AddDefaulted_GetRef();
				Tip.Ground = FMath::Lerp(FVector(Previous.Ground), FVector(Point.Ground), Alpha);
				Tip.Normal = FMath::Lerp(FVector(Previous.GroundNormal), FVector(Point.GroundNormal), Alpha).GetSafeNormal();
				Tip.HalfWidth = Shape.HalfWidthAt(Age - HeadAge);
				Tip.bLinked = true;
			}
			break;
		}
		auto& Surface = SurfacePoints.AddDefaulted_GetRef();
		Surface.Ground = Point.Ground;
		Surface.Normal = Point.GroundNormal;
		Surface.HalfWidth = Shape.HalfWidthAt(Age - Point.EmissionAge);
		Surface.bLinked = Point.bLinked;
	}
	return HALGroundSurface::BuildRibbon(SurfacePoints, Path[0].Ground, Look.GroundLift, Look.TextureTileSize, Look.Deformation, Look.PaintEdge);
}

bool FHALSlipperyTrailClientPath::Merge(int32 FirstIndex, TConstArrayView<FHALSlipperyTrailPoint> Confirmed)
{
	if (Confirmed.IsEmpty() || FirstIndex < 0 || FirstIndex > FHALSlipperyTrailEmission::PointLimit - Confirmed.Num()) { return false; }
	const int32 EndIndex = FirstIndex + Confirmed.Num();
	if (Samples.Num() < EndIndex) { Samples.SetNum(EndIndex); }
	bool bNewPoints = false;
	for (int32 Index = FirstIndex; Index < EndIndex; ++Index)
	{
		if (!Samples[Index].IsSet())
		{
			Samples[Index] = Confirmed[Index - FirstIndex];
			bNewPoints = true;
		}
	}
	if (!bNewPoints || !Samples[0].IsSet()) { return false; }
	// Preserve new strokes across packet loss. A late snapshot can fill a gap, but
	// only the original two adjacent samples can authorize a connection across it.
	Points.Reset(Samples.Num());
	bool bPreviousKnown = false;
	for (const auto& Sample : Samples)
	{
		if (Sample.IsSet())
		{
			auto& Point = Points.Add_GetRef(Sample.GetValue());
			Point.bLinked &= bPreviousKnown;
		}
		bPreviousKnown = Sample.IsSet();
	}
	return true;
}

void AHALSlipperyTrail::ReceiveTrailPoints(int32 FirstIndex, const TArray<FHALSlipperyTrailPoint>& Confirmed)
{
	if (!HasAuthority() && ClientPath.Merge(FirstIndex, Confirmed)) { bGroundMeshDirty = true; }
}

void AHALSlipperyTrail::OnRep_PresentationInput()
{
	// The first replicated point survives a dropped spawn-time multicast. Phase deduplicates path updates.
	if (!Points.IsEmpty()) { HALSound::Phase(this, EHALMatchSound::OilOpen, StartTime, Points[0].Ground); }
	if (!HasAuthority()) { ReceiveTrailPoints(0, Points); }
	bGroundMeshDirty = true;
	if (!PrimaryActorTick.bCanEverTick || IsNetMode(NM_DedicatedServer)) { return; }
	const bool bDrawOutline = ENABLE_DRAW_DEBUG && Shape.bDrawOutline;
	const bool bDrawGround = Presentation.HasUsableMaterial();
	if (!bDrawGround) { HideGroundMesh(); }
	SetActorTickEnabled(bDrawOutline || bDrawGround);
}

void AHALSlipperyTrail::UpdateGroundMesh(TConstArrayView<FHALSlipperyTrailPoint> Path, float Age, float DeltaSeconds)
{
	if (!Presentation.HasUsableMaterial()) { return; }
	if (GroundMesh)
	{
		GroundMesh->ConfigureSurface(Presentation.GroundMaterial, Presentation.TextureTileSize, Presentation.Deformation, Presentation.PaintEdge);
		GroundMesh->SetSurfaceAge(Age);
		if (Presentation.DissolveSeconds > 0) { GroundMesh->SetDissolveProgress(Presentation.DissolveProgress(Age, Shape.LifetimeSeconds)); }
	}
	const float ShapeAge = FMath::Min(Age, Shape.LifetimeSeconds);
	const float Latest = Path.Last().EmissionAge;
	float HeadAge = Latest;
	bool bAnimatingHead = false;
	if (!HasAuthority())
	{
		if (ClientHeadAge < 0.f || Age >= Shape.LifetimeSeconds) { ClientHeadAge = Latest; }
		const float Remaining = Latest - ClientHeadAge;
		bAnimatingHead = Remaining > 0.f;
		// Spread packet arrivals over rendered frames using only the confirmed polyline.
		constexpr float FollowSeconds = .075f;
		ClientHeadAge = Remaining <= .001f ? Latest : Latest - Remaining * FMath::Exp(-DeltaSeconds / FollowSeconds);
		HeadAge = ClientHeadAge;
	}
	const float ExpansionEnd = FMath::Min(Latest + Shape.ExpansionSeconds, Shape.LifetimeSeconds);
	const bool bClockRewound = ShapeAge < LastMeshAge;
	if (bAnimatingHead)
	{
		// A new point may be ahead of the client's server-clock estimate. Age can then
		// stay constant between packets even while the local presentation advances.
		const int64 Frame = FMath::FloorToInt64(GetWorld()->GetTimeSeconds() * 60.);
		if (Frame == LastMovingMeshFrame) { return; }
		LastMovingMeshFrame = Frame;
	}
	else if (!bGroundMeshDirty && !bClockRewound)
	{
		if (LastMeshAge >= ExpansionEnd) { return; }
		const bool bFinalWidthDue = ShapeAge >= ExpansionEnd && LastMeshAge < ExpansionEnd;
		if (!bFinalWidthDue && FMath::FloorToInt(ShapeAge * 30.f) == FMath::FloorToInt(LastMeshAge * 30.f)) { return; }
	}

	auto Mesh = BuildGroundMesh(Path, Shape, Presentation, Age, HeadAge);
	if (Mesh.TriangleCount() == 0)
	{
		HideGroundMesh();
		return;
	}
	const bool bNewComponent = !GroundMesh;
	if (bNewComponent)
	{
		GroundMesh = NewObject<UHALGroundSurfaceComponent>(this);
		SetRootComponent(GroundMesh);
		GroundMesh->SetWorldLocation(Path[0].Ground);
	}
	GroundMesh->ConfigureSurface(Presentation.GroundMaterial, Presentation.TextureTileSize, Presentation.Deformation, Presentation.PaintEdge);
	GroundMesh->SetSurfaceAge(Age);
	if (Presentation.DissolveSeconds > 0) { GroundMesh->SetDissolveProgress(Presentation.DissolveProgress(Age, Shape.LifetimeSeconds)); }
	GroundMesh->SetMesh(MoveTemp(Mesh));
	if (bNewComponent) { GroundMesh->RegisterComponent(); }
	GroundMesh->SetVisibility(true);
	LastMeshAge = ShapeAge;
	bGroundMeshDirty = false;
}

void AHALSlipperyTrail::HideGroundMesh()
{
	if (GroundMesh) { GroundMesh->SetVisibility(false); }
}
