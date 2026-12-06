#include "HALGroundSurfacePresentation.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInstanceDynamic.h"

bool FHALGroundSurfaceDeformation::IsValid() const
{
	return WidthSubdivisions >= 2 && WidthSubdivisions <= 16 && WidthSubdivisions % 2 == 0
		&& VertexSpacing >= 20 && VertexSpacing <= 200 && BulgeHeight >= 0 && BulgeHeight <= 60
		&& WaveAmplitude >= 0 && WaveAmplitude <= 20 && WaveAmplitude <= BulgeHeight
		&& WavePeriod >= .5f && WavePeriod <= 20 && WaveLength >= 40 && WaveLength <= 2000
		&& WaveDirection >= -180 && WaveDirection <= 180;
}

bool FHALGroundSurfacePaintEdge::IsValid() const
{
	return MaximumOutset >= 0 && MaximumOutset <= 30
		&& MaximumHalfWidthFraction >= 0 && MaximumHalfWidthFraction <= .2f;
}

float FHALGroundSurfacePaintEdge::Padding(float HalfWidth) const
{
	return bEnabled && IsValid() && FMath::IsFinite(HalfWidth) && HalfWidth > 0
		? FMath::Min(MaximumOutset, HalfWidth * MaximumHalfWidthFraction) : 0.f;
}

namespace
{
	constexpr int32 MaximumSourcePoints = 256;
	constexpr int32 MaximumRows = 512;
	constexpr int32 CapSegments = 12;
	struct FSurfaceRow
	{
		FHALGroundSurfacePoint Point;
		FVector Direction = FVector::ForwardVector;
		double PathDistance = 0;
		int32 FirstVertex = INDEX_NONE;
		int32 OuterLeft = INDEX_NONE;
		int32 OuterRight = INDEX_NONE;
	};
}

UE::Geometry::FDynamicMesh3 HALGroundSurface::BuildRibbon(TConstArrayView<FHALGroundSurfacePoint> Points,
	const FVector& Origin, float GroundLift, float TextureTileSize, const FHALGroundSurfaceDeformation& Deformation,
	const FHALGroundSurfacePaintEdge& PaintEdge)
{
	using namespace UE::Geometry;
	FDynamicMesh3 Mesh;
	if (Points.IsEmpty() || Points.Num() > MaximumSourcePoints || !Deformation.IsValid() || !PaintEdge.IsValid()
		|| !FMath::IsFinite(GroundLift) || !FMath::IsFinite(TextureTileSize) || TextureTileSize <= 0 || Origin.ContainsNaN()) { return Mesh; }
	double TotalLength = 0;
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		const auto& Point = Points[Index];
		if (Point.Ground.ContainsNaN() || Point.Normal.ContainsNaN() || Point.Normal.Z < .09
			|| !FMath::IsFinite(Point.HalfWidth) || Point.HalfWidth <= 0) { return Mesh; }
		if (Index > 0 && Point.bLinked) { TotalLength += FVector::Dist2D(Points[Index - 1].Ground, Point.Ground); }
	}
	const double Spacing = FMath::Max(double(Deformation.VertexSpacing), TotalLength / (MaximumRows - Points.Num()));
	TArray<FSurfaceRow> Rows;
	Rows.Reserve(MaximumRows);
	Rows.AddDefaulted_GetRef().Point = Points[0];
	Rows[0].Point.bLinked = false;
	for (int32 Index = 1; Index < Points.Num(); ++Index)
	{
		const auto& A = Points[Index - 1];
		const auto& B = Points[Index];
		const double Distance = FVector::Dist2D(A.Ground, B.Ground);
		const int32 Desired = Deformation.bEnabled && B.bLinked ? FMath::CeilToInt(Distance / Spacing) : 1;
		const int32 Steps = FMath::Clamp(Desired, 1, MaximumRows - Rows.Num() - (Points.Num() - Index - 1));
		for (int32 Step = 1; Step <= Steps; ++Step)
		{
			const float Alpha = float(Step) / Steps;
			auto& Row = Rows.AddDefaulted_GetRef();
			Row.Point.Ground = FMath::Lerp(A.Ground, B.Ground, Alpha);
			Row.Point.Normal = FMath::Lerp(A.Normal, B.Normal, Alpha).GetSafeNormal();
			Row.Point.HalfWidth = FMath::Lerp(A.HalfWidth, B.HalfWidth, Alpha);
			Row.Point.bLinked = B.bLinked;
		}
	}

	Mesh.EnableAttributes();
	Mesh.Attributes()->SetNumUVLayers(4);
	Mesh.Attributes()->EnablePrimaryColors();
	auto* UVs = Mesh.Attributes()->PrimaryUV();
	auto* Gradients = Mesh.Attributes()->GetUVLayer(1);
	auto* Edges = Mesh.Attributes()->GetUVLayer(2);
	auto* PathUVs = Mesh.Attributes()->GetUVLayer(3);
	auto* Normals = Mesh.Attributes()->PrimaryNormals();
	auto* Colors = Mesh.Attributes()->PrimaryColors();
	const int32 Across = Deformation.bEnabled ? Deformation.WidthSubdivisions : 2;
	const auto AddTriangle = [&](int32 A, int32 B, int32 C)
	{
		const double CrossZ = FVector::CrossProduct(Mesh.GetVertex(B) - Mesh.GetVertex(A), Mesh.GetVertex(C) - Mesh.GetVertex(A)).Z;
		if (FMath::Abs(CrossZ) <= UE_SMALL_NUMBER) { return; }
		if (CrossZ > 0) { Swap(B, C); }
		const FIndex3i Vertices(A, B, C);
		const int32 Triangle = Mesh.AppendTriangle(Vertices);
		if (Triangle >= 0)
		{
			UVs->SetTriangle(Triangle, Vertices);
			Gradients->SetTriangle(Triangle, Vertices);
			Edges->SetTriangle(Triangle, Vertices);
			PathUVs->SetTriangle(Triangle, Vertices);
			Normals->SetTriangle(Triangle, Vertices);
			Colors->SetTriangle(Triangle, Vertices);
		}
	};
	const auto AddVertex = [&](const FSurfaceRow& Row, FVector Offset, float Weight, FVector2f Gradient, float EdgeDistance)
	{
		const auto& Point = Row.Point;
		const FVector Side(-Row.Direction.Y, Row.Direction.X, 0);
		PathUVs->AppendElement(FVector2f((Row.PathDistance + FVector::DotProduct(Offset, Row.Direction)) / TextureTileSize,
			FVector::DotProduct(Offset, Side) / Point.HalfWidth));
		const FVector Normal = Point.Normal.GetSafeNormal();
		Offset.Z = -(Normal.X * Offset.X + Normal.Y * Offset.Y) / Normal.Z + GroundLift;
		const FVector Position = Point.Ground - Origin + Offset;
		const int32 Vertex = Mesh.AppendVertex(Position);
		UVs->AppendElement(FVector2f(Position.X / TextureTileSize, Position.Y / TextureTileSize));
		// Smooth analytic d(weight)/d(world XY), in inverse centimeters, for stylized volume normals.
		Gradients->AppendElement(Gradient);
		// UV2: signed distance to the original boundary and the allowed visual margin, in cm.
		Edges->AppendElement(FVector2f(EdgeDistance, PaintEdge.Padding(Point.HalfWidth)));
		Normals->AppendElement(FVector3f(Normal));
		Colors->AppendElement(FVector4f(Weight, 0, 0, 1));
		return Vertex;
	};
	const auto LinkDirection = [&](int32 Index) -> FVector
	{
		return Index > 0 && Index < Rows.Num() && Rows[Index].Point.bLinked
			? (Rows[Index].Point.Ground - Rows[Index - 1].Point.Ground).GetSafeNormal2D() : FVector::ZeroVector;
	};
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		auto& Row = Rows[Index];
		const FVector Incoming = LinkDirection(Index), Outgoing = LinkDirection(Index + 1);
		const FVector Fallback = !Outgoing.IsZero() ? Outgoing : !Incoming.IsZero() ? Incoming : FVector::ForwardVector;
		Row.Direction = (Incoming + Outgoing).GetSafeNormal(UE_SMALL_NUMBER, Fallback);
		if (Index > 0 && Row.Point.bLinked)
		{
			Row.PathDistance = Rows[Index - 1].PathDistance + FVector::Dist2D(Rows[Index - 1].Point.Ground, Row.Point.Ground);
		}
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Row.Direction);
		for (int32 Column = 0; Column <= Across; ++Column)
		{
			const float Coordinate = 2.f * Column / Across - 1.f;
			const int32 Vertex = AddVertex(Row, Side * (Coordinate * Row.Point.HalfWidth), 1.f - Coordinate * Coordinate,
				FVector2f(Side.X, Side.Y) * (-2.f * Coordinate / Row.Point.HalfWidth),
				(FMath::Abs(Coordinate) - 1.f) * Row.Point.HalfWidth);
			if (Column == 0) { Row.FirstVertex = Vertex; }
		}
		const float Padding = PaintEdge.Padding(Row.Point.HalfWidth);
		if (Padding > 0)
		{
			Row.OuterLeft = AddVertex(Row, -Side * (Row.Point.HalfWidth + Padding), 0, FVector2f(0, 0), Padding);
			Row.OuterRight = AddVertex(Row, Side * (Row.Point.HalfWidth + Padding), 0, FVector2f(0, 0), Padding);
		}
	}
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const auto& Row = Rows[Index];
		const bool bIncoming = !LinkDirection(Index).IsZero();
		const bool bOutgoing = !LinkDirection(Index + 1).IsZero();
		if (bIncoming)
		{
			const int32 Previous = Rows[Index - 1].FirstVertex;
			for (int32 Column = 0; Column < Across; ++Column)
			{
				AddTriangle(Previous + Column, Previous + Column + 1, Row.FirstVertex + Column + 1);
				AddTriangle(Previous + Column, Row.FirstVertex + Column + 1, Row.FirstVertex + Column);
			}
			const auto& PreviousRow = Rows[Index - 1];
			if (Row.OuterLeft != INDEX_NONE && PreviousRow.OuterLeft != INDEX_NONE)
			{
				AddTriangle(PreviousRow.OuterLeft, Previous, Row.FirstVertex);
				AddTriangle(PreviousRow.OuterLeft, Row.FirstVertex, Row.OuterLeft);
				AddTriangle(Previous + Across, PreviousRow.OuterRight, Row.OuterRight);
				AddTriangle(Previous + Across, Row.OuterRight, Row.FirstVertex + Across);
			}
		}
		const auto AddCap = [&](float Sign)
		{
			const FVector Along = Row.Direction * Sign;
			const FVector Side = FVector::CrossProduct(FVector::UpVector, Row.Direction) * -Sign;
			const int32 Center = Row.FirstVertex + Across / 2;
			const float Padding = PaintEdge.Padding(Row.Point.HalfWidth);
			// Bound angular detail as transverse rings increase, retaining the 65536-vertex budget.
			const int32 Steps = Padding > 0 && Across <= 8 ? 24 : CapSegments;
			TArray<int32, TInlineAllocator<25>> Inner;
			for (int32 Ring = 1; Ring <= Across / 2; ++Ring)
			{
				const float Radius = float(Ring) / (Across / 2);
				TArray<int32, TInlineAllocator<25>> Outer;
				Outer.Add(Center - int32(Sign) * Ring);
				for (int32 Segment = 1; Segment < Steps; ++Segment)
				{
					const double Angle = UE_DOUBLE_PI * Segment / Steps;
					const FVector Radial = Side * FMath::Cos(Angle) + Along * FMath::Sin(Angle);
					Outer.Add(AddVertex(Row, Radial * (Row.Point.HalfWidth * Radius), 1.f - Radius * Radius,
						FVector2f(Radial.X, Radial.Y) * (-2.f * Radius / Row.Point.HalfWidth),
						(Radius - 1.f) * Row.Point.HalfWidth));
				}
				Outer.Add(Center + int32(Sign) * Ring);
				for (int32 Segment = 0; Segment < Steps; ++Segment)
				{
					if (Inner.IsEmpty()) { AddTriangle(Center, Outer[Segment], Outer[Segment + 1]); }
					else
					{
						AddTriangle(Inner[Segment], Outer[Segment], Outer[Segment + 1]);
						AddTriangle(Inner[Segment], Outer[Segment + 1], Inner[Segment + 1]);
					}
				}
				Inner = MoveTemp(Outer);
			}
			if (Padding > 0)
			{
				TArray<int32, TInlineAllocator<25>> Outer;
				Outer.Add(Sign > 0 ? Row.OuterLeft : Row.OuterRight);
				for (int32 Segment = 1; Segment < Steps; ++Segment)
				{
					const double Angle = UE_DOUBLE_PI * Segment / Steps;
					const FVector Radial = Side * FMath::Cos(Angle) + Along * FMath::Sin(Angle);
					Outer.Add(AddVertex(Row, Radial * (Row.Point.HalfWidth + Padding), 0, FVector2f(0, 0), Padding));
				}
				Outer.Add(Sign > 0 ? Row.OuterRight : Row.OuterLeft);
				for (int32 Segment = 0; Segment < Steps; ++Segment)
				{
					AddTriangle(Inner[Segment], Outer[Segment], Outer[Segment + 1]);
					AddTriangle(Inner[Segment], Outer[Segment + 1], Inner[Segment + 1]);
				}
			}
		};
		if (!bIncoming) { AddCap(-1); }
		if (!bOutgoing) { AddCap(1); }
	}
	return Mesh;
}

UE::Geometry::FDynamicMesh3 HALGroundSurface::BuildDisc(const FHALGroundSurfacePoint& Center, const FVector& Origin,
	float GroundLift, float TextureTileSize, const FHALGroundSurfaceDeformation& Deformation,
	const FHALGroundSurfacePaintEdge& PaintEdge)
{
	using namespace UE::Geometry;
	FDynamicMesh3 Mesh;
	const float Radius = Center.HalfWidth;
	if (!Deformation.IsValid() || !PaintEdge.IsValid() || !FMath::IsFinite(GroundLift) || !FMath::IsFinite(TextureTileSize)
		|| TextureTileSize <= 0 || Origin.ContainsNaN() || Center.Ground.ContainsNaN() || Center.Normal.ContainsNaN()
		|| Center.Normal.Z < .09 || !FMath::IsFinite(Radius) || Radius <= 0) { return Mesh; }
	// Chord stays near 35 cm at the largest default radius; small seeds keep a round silhouette.
	const int32 Segments = FMath::Clamp(FMath::CeilToInt(2. * UE_DOUBLE_PI * Radius / 35.), 24, 128);
	const int32 Rings = Deformation.bEnabled ? FMath::Max(Deformation.WidthSubdivisions / 2,
		FMath::Min(16, FMath::CeilToInt(Radius / Deformation.VertexSpacing))) : 1;
	Mesh.EnableAttributes();
	Mesh.Attributes()->SetNumUVLayers(3);
	Mesh.Attributes()->EnablePrimaryColors();
	auto* UVs = Mesh.Attributes()->PrimaryUV();
	auto* Gradients = Mesh.Attributes()->GetUVLayer(1);
	auto* Edges = Mesh.Attributes()->GetUVLayer(2);
	auto* Normals = Mesh.Attributes()->PrimaryNormals();
	auto* Colors = Mesh.Attributes()->PrimaryColors();
	const FVector Normal = Center.Normal.GetSafeNormal();
	const float Padding = PaintEdge.Padding(Radius);
	const auto AddVertex = [&](const FVector& Radial, float Fraction, bool bMargin)
	{
		FVector Offset = Radial * (bMargin ? Radius + Padding : Radius * Fraction);
		Offset.Z = -(Normal.X * Offset.X + Normal.Y * Offset.Y) / Normal.Z + GroundLift;
		const FVector Position = Center.Ground - Origin + Offset;
		const int32 Vertex = Mesh.AppendVertex(Position);
		UVs->AppendElement(FVector2f(Position.X / TextureTileSize, Position.Y / TextureTileSize));
		Gradients->AppendElement(bMargin ? FVector2f(0, 0) : FVector2f(Radial.X, Radial.Y) * (-2.f * Fraction / Radius));
		Edges->AppendElement(FVector2f(bMargin ? Padding : (Fraction - 1.f) * Radius, Padding));
		Normals->AppendElement(FVector3f(Normal));
		Colors->AppendElement(FVector4f(bMargin ? 0.f : 1.f - Fraction * Fraction, 0, 0, 1));
		return Vertex;
	};
	const auto AddTriangle = [&](int32 A, int32 B, int32 C)
	{
		// Same orientation rule as BuildRibbon so both shapes face the camera identically.
		const double CrossZ = FVector::CrossProduct(Mesh.GetVertex(B) - Mesh.GetVertex(A), Mesh.GetVertex(C) - Mesh.GetVertex(A)).Z;
		if (FMath::Abs(CrossZ) <= UE_SMALL_NUMBER) { return; }
		if (CrossZ > 0) { Swap(B, C); }
		const FIndex3i Vertices(A, B, C);
		const int32 Triangle = Mesh.AppendTriangle(Vertices);
		if (Triangle >= 0)
		{
			UVs->SetTriangle(Triangle, Vertices);
			Gradients->SetTriangle(Triangle, Vertices);
			Edges->SetTriangle(Triangle, Vertices);
			Normals->SetTriangle(Triangle, Vertices);
			Colors->SetTriangle(Triangle, Vertices);
		}
	};
	TArray<FVector> Radials;
	Radials.Reserve(Segments);
	for (int32 Segment = 0; Segment < Segments; ++Segment)
	{
		const double Angle = 2. * UE_DOUBLE_PI * Segment / Segments;
		Radials.Add(FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0));
	}
	const int32 Hub = AddVertex(FVector::ZeroVector, 0, false);
	int32 Inner = INDEX_NONE;
	const auto AddRing = [&](float Fraction, bool bMargin)
	{
		const int32 First = Mesh.MaxVertexID();
		for (const FVector& Radial : Radials) { AddVertex(Radial, Fraction, bMargin); }
		for (int32 Segment = 0; Segment < Segments; ++Segment)
		{
			const int32 Next = (Segment + 1) % Segments;
			if (Inner == INDEX_NONE) { AddTriangle(Hub, First + Segment, First + Next); continue; }
			AddTriangle(Inner + Segment, First + Segment, First + Next);
			AddTriangle(Inner + Segment, First + Next, Inner + Next);
		}
		Inner = First;
	};
	for (int32 Ring = 1; Ring <= Rings; ++Ring) { AddRing(float(Ring) / Rings, false); }
	if (Padding > 0) { AddRing(1, true); }
	return Mesh;
}

UHALGroundSurfaceComponent::UHALGroundSurfaceComponent()
{
	SetMobility(EComponentMobility::Movable);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	SetDeferredCollisionUpdatesEnabled(true, false);
	SetCastShadow(false);
}

void UHALGroundSurfaceComponent::ConfigureSurface(UMaterialInterface* Material, float TextureTileSize,
	const FHALGroundSurfaceDeformation& Deformation, const FHALGroundSurfacePaintEdge& PaintEdge)
{
	if (SourceMaterial == Material && TileSize == TextureTileSize && Settings == Deformation && EdgeSettings == PaintEdge) { return; }
	Settings = Deformation;
	EdgeSettings = PaintEdge;
	TileSize = TextureTileSize;
	SourceMaterial = Material;
	RuntimeMaterial = nullptr;
	SetCastShadow(Material && Settings.bEnabled && Settings.IsValid() && Settings.bCastShadow);
	if (Material && Settings.IsValid() && EdgeSettings.IsValid() && (Settings.bEnabled || EdgeSettings.bEnabled))
	{
		RuntimeMaterial = UMaterialInstanceDynamic::Create(Material, this);
		RuntimeMaterial->SetScalarParameterValue(TEXT("HAL_GroundInvTileSize"), 1.f / TileSize);
		RuntimeMaterial->SetScalarParameterValue(TEXT("HAL_GroundPaintEdgeEnabled"), EdgeSettings.bEnabled ? 1.f : 0.f);
		if (Settings.bEnabled)
		{
			RuntimeMaterial->SetScalarParameterValue(TEXT("HAL_GroundBulgeHeight"), Settings.BulgeHeight);
			RuntimeMaterial->SetScalarParameterValue(TEXT("HAL_GroundWaveAmplitude"), Settings.WaveAmplitude);
			const float Angle = FMath::DegreesToRadians(Settings.WaveDirection);
			const float Scale = TileSize / Settings.WaveLength;
			RuntimeMaterial->SetVectorParameterValue(TEXT("HAL_GroundWaveUV"), FLinearColor(FMath::Cos(Angle) * Scale, FMath::Sin(Angle) * Scale, 0, 0));
		}
	}
	SetMaterial(0, RuntimeMaterial ? RuntimeMaterial.Get() : Material);
	UpdateBounds();
	MarkRenderTransformDirty();
}

void UHALGroundSurfaceComponent::SetSurfaceAge(float Age)
{
	if (RuntimeMaterial && FMath::IsFinite(Age))
	{
		RuntimeMaterial->SetScalarParameterValue(TEXT("HAL_GroundWavePhase"), FMath::Fmod(FMath::Max(Age, 0.f) / Settings.WavePeriod, 1.f));
	}
}

void UHALGroundSurfaceComponent::SetDissolveProgress(float Progress)
{
	if (!SourceMaterial || !FMath::IsFinite(Progress) || !FMath::IsFinite(TileSize) || TileSize <= 0) { return; }
	if (!RuntimeMaterial)
	{
		RuntimeMaterial = UMaterialInstanceDynamic::Create(SourceMaterial, this);
		RuntimeMaterial->SetScalarParameterValue(TEXT("HAL_GroundInvTileSize"), 1.f / TileSize);
		SetMaterial(0, RuntimeMaterial);
	}
	RuntimeMaterial->SetScalarParameterValue(TEXT("HAL_GroundDissolveProgress"), FMath::Clamp(Progress, 0.f, 1.f));
}

FBoxSphereBounds UHALGroundSurfaceComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	const auto Base = Super::CalcBounds(LocalToWorld);
	const double Height = Settings.IsValid() ? Settings.MaximumDisplacement() : 0;
	const FVector HalfDisplacement = FVector::UpVector * (Height * .5);
	const FVector Extent = Base.BoxExtent + HalfDisplacement;
	return FBoxSphereBounds(Base.Origin + HalfDisplacement, Extent, Extent.Size());
}
