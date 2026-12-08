#include "HALEnergyPulse.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerController.h"
#include "HALMatchAudio.h"

void AHALEnergyPulse::ConfigureArt(const FHALEnergyPulseTuning& T)
{
	Ring->SetStaticMesh(RingAsset);
	const FQuat Upright = FQuat::FindBetweenNormals(FVector::UpVector, FVector::ForwardVector);
	const FVector Hub(0, 0, T.Height * .5f);
	if (RingAsset)
	{
		const FBoxSphereBounds Bounds = RingAsset->GetBounds();
		const double Scale = RingDiameter / FMath::Max(1., 2. * FMath::Max(Bounds.BoxExtent.X, Bounds.BoxExtent.Y));
		Ring->SetRelativeTransform(FTransform(Upright, Hub - Upright.RotateVector(Bounds.Origin * Scale), FVector(Scale)));
		const int32 LightSlot = Ring->GetMaterialIndex(TEXT("Slot_02"));
		if (LightSlot != INDEX_NONE && Ring->GetMaterial(LightSlot) == RingLightMaterial)
		{
			// Older placed components used this material as the emission slot override.
			Ring->SetMaterial(LightSlot, nullptr);
		}
	}
	Ring->SetOverlayMaterial(RingLightMaterial);
	Lane->SetStaticMesh(PlaneAsset);
	Lane->SetMaterial(0, LaneMaterial);
	Lane->SetRelativeLocation(FVector(T.Range * .5f, 0, 3.));
	Lane->SetRelativeScale3D(FVector(T.Range * .01f, T.Width * .01f, 1.));
	Field->SetStaticMesh(PlaneAsset);
	Field->SetMaterial(0, FieldMaterial);
	PositionField(T, VisiblePhase == EHALPulsePhase::Dissolving);
	// The raised translucent shoulders overlap the front cap in oblique race-camera views.
	Packet->bSortTriangles = true;
	Packet->SetStaticMesh(PacketAsset);
	Packet->SetMaterial(0, PacketMaterial);
	Sparks->SetMaterial(0, SparkMaterial);
	const bool bEditorPreview = GetWorld() && !GetWorld()->IsGameWorld();
	Lane->SetVisibility(bEditorPreview);
	Lane->SetCustomPrimitiveDataFloat(2, bEditorPreview ? .65f : 1.f);
	Field->SetVisibility(true);
	// A negative charge selects the circulating aperture, including before the client has a schedule.
	Field->SetCustomPrimitiveDataFloat(0, -1.f);
	Field->SetCustomPrimitiveDataFloat(1, -1.f);
	Field->SetCustomPrimitiveDataFloat(2, -1.f);
	Packet->SetVisibility(false);
	Sparks->SetVisibility(false);
	Ring->SetCustomPrimitiveDataFloat(0, 0.f);
}

void AHALEnergyPulse::PositionField(const FHALEnergyPulseTuning& T, bool bAtEnd)
{
	const FQuat Upright = FQuat::FindBetweenNormals(FVector::UpVector, FVector::ForwardVector);
	const FVector Center(bAtEnd ? T.Range : RingDiameter * .086f, 0, T.Height * .5f);
	const FVector Scale = bAtEnd ? FVector(T.Height * .0125f, T.Width * .0125f, 1.) : FVector(RingDiameter * .014f);
	Field->SetRelativeTransform(FTransform(Upright, Center, Scale));
}

void AHALEnergyPulse::Present(EHALPulsePhase Phase, float Alpha, double Start)
{
	const auto& T = Cycle.Tuning;
	const bool bCharge = Phase == EHALPulsePhase::Charging;
	const bool bFiring = Phase == EHALPulsePhase::Firing;
	const bool bFade = Phase == EHALPulsePhase::Dissolving;
	Lane->SetVisibility(Phase != EHALPulsePhase::Idle);
	Packet->SetVisibility(bFiring);
	Sparks->SetVisibility(Phase != EHALPulsePhase::Idle);
	const float Glow = bCharge ? .22f + .78f * Alpha : bFiring ? 1.f - Alpha : 0.f;
	Ring->SetCustomPrimitiveDataFloat(0, Glow);
	if (Phase == EHALPulsePhase::Idle || Phase != VisiblePhase)
	{
		const float ClockOffset = float(UHALMatchAudio::Clock(GetWorld()) - GetWorld()->GetTimeSeconds());
		Ring->SetCustomPrimitiveDataFloat(1, ClockOffset);
		Field->SetCustomPrimitiveDataFloat(3, ClockOffset);
	}
	if (Phase != VisiblePhase) { PositionField(T, bFade); }
	Field->SetCustomPrimitiveDataFloat(0, bCharge ? Alpha : bFiring ? 1.f : -1.f);
	Field->SetCustomPrimitiveDataFloat(1, bFiring ? Alpha : -1.f);
	Field->SetCustomPrimitiveDataFloat(2, bFade ? Alpha : -1.f);
	// Material time animates the cooling ring and aperture while the actor sleeps.
	if (Phase == EHALPulsePhase::Idle) { return; }

	const float Front = bFiring ? Alpha * T.Range : 0.f;
	const float Back = FMath::Max(0.f, Front - T.PacketDepth);
	Lane->SetCustomPrimitiveDataFloat(0, bCharge ? Alpha : 1.f);
	Lane->SetCustomPrimitiveDataFloat(1, bFade ? 1.f : Back / T.Range);
	Lane->SetCustomPrimitiveDataFloat(2, bFade ? 1.f - Alpha : 1.f);
	if (bFiring)
	{
		const float Depth = FMath::Max(.01f, Front - Back);
		Packet->SetRelativeLocation(FVector(Front - Depth * .5f, 0, T.Height * .5f));
		Packet->SetRelativeScale3D(FVector(Depth * .01f, T.Width * .01f, T.Height * .01f));
		Packet->SetCustomPrimitiveDataFloat(0, Alpha);
	}
	if (Phase != VisiblePhase)
	{
		if (bCharge) { HALSound::Phase(this, EHALMatchSound::PunchWindup, Start, Ring->GetComponentLocation()); }
		if (bFiring) { HALSound::Phase(this, EHALMatchSound::PunchExtend, Start + T.ChargeSeconds, Ring->GetComponentLocation()); }
	}
	DrawSparks(Phase, Alpha);
}

void AHALEnergyPulse::DrawSparks(EHALPulsePhase Phase, float Alpha)
{
	using namespace UE::Geometry;
	FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	auto* Colors = Mesh.Attributes()->PrimaryColors();
	const auto& T = Cycle.Tuning;
	const float Radius = RingDiameter * .5f;
	const FVector Hub(.086f * RingDiameter, 0, T.Height * .5f);
	const auto* PC = GetWorld()->GetFirstPlayerController();
	const FVector Eye = PC && PC->PlayerCameraManager
		? Mount->GetComponentTransform().InverseTransformPositionNoScale(PC->PlayerCameraManager->GetCameraLocation())
		: FVector(700, 0, 2000);

	// The same seeded trajectories are sampled analytically on each viewer's server clock.
	// The initial distribution is already in flight at charge time zero.
	FRandomStream Random(62041);
	const int32 Count = Phase == EHALPulsePhase::Charging ? 100 : 68;
	for (int32 I = 0; I < Count; ++I)
	{
		const float Seed = Random.FRand();
		const float Angle = Random.FRandRange(0.f, UE_TWO_PI);
		const float Variation = Random.FRandRange(.72f, 1.25f);
		float Width = Random.FRandRange(2.6f, 5.3f);
		float Opacity = 1.f;
		FVector Head, Tail;
		if (Phase == EHALPulsePhase::Charging)
		{
			const float Time = FMath::Frac(Seed + Variation * (.65f * Alpha + 1.35f * Alpha * Alpha));
			auto Inward = [&](float Progress)
			{
				const float R = (1.f - Progress) * Radius * (1.1f + .78f * Variation);
				const float A = Angle + Progress * (2.f + Variation);
				return Hub + FVector((1.f - Progress) * Radius * Variation, R * FMath::Cos(A), R * FMath::Sin(A) * .76f);
			};
			Head = Inward(Time);
			Tail = Inward(FMath::Max(0.f, Time - .10f - .055f * Alpha));
			Opacity = (.50f + .50f * Alpha) * FMath::Min(1.f, (1.f - Time) * 12.f);
		}
		else if (Phase == EHALPulsePhase::Firing && I < 8)
		{
			const float Back = FMath::Max(0.f, Alpha * T.Range - T.PacketDepth);
			const float TailLength = FMath::Min(Back, T.PacketDepth * (.24f + .38f * Seed));
			if (TailLength <= .25f) { continue; }
			const float Around = UE_TWO_PI * (I + .35f * Seed) / 8.f;
			Head = FVector(Back, FMath::Cos(Around) * .34f * T.Width,
				(.5f + .31f * FMath::Sin(Around)) * T.Height);
			Tail = Head - FVector(TailLength, .08 * Head.Y, 0.);
			Width = T.Width * .009f;
			Opacity = .58f * FMath::Min(1.f, Back / T.PacketDepth);
		}
		else
		{
			const bool bEnd = Phase == EHALPulsePhase::Dissolving;
			const float Age = FMath::Max(0.f, Alpha - Seed * .16f);
			if (Age <= 0.f) { continue; }
			const float Side = FMath::Cos(Angle);
			const float Up = FMath::Sin(Angle);
			const FVector Origin = bEnd
				? FVector(T.Range - .09f * T.PacketDepth, Side * T.Width * .42f, T.Height * (.5f + .40f * Up))
				: Hub + FVector(0, Side * Radius * .68f, Up * Radius * .68f);
			const FVector Drift(bEnd ? Variation * 96.f : Variation * 115.f, Side * Variation * (bEnd ? 174.f : 123.f), Up * 64.f + 35.f);
			auto Outward = [&](float Time) { return Origin + Time * Drift + FVector(0, 0, -46.f * Time * Time); };
			Head = Outward(Age);
			Tail = Outward(FMath::Max(0.f, Age - .23f * Variation));
			Opacity = bEnd ? 1.f - FMath::Pow(Alpha, 1.6f) : FMath::Square(1.f - Alpha);
			Width *= bEnd ? 1.7f : 1.3f;
		}
		if (Head.Z < 2.f || Head.Equals(Tail, .25f)) { continue; }
		const FVector Across = FVector::CrossProduct(Head - Tail, Eye - Head).GetSafeNormal() * Width;
		const int32 A = Mesh.AppendVertex(Head + Across), B = Mesh.AppendVertex(Head - Across);
		const int32 C = Mesh.AppendVertex(Tail - Across * .32), D = Mesh.AppendVertex(Tail + Across * .32);
		const FVector4f Tip(1.f, .46f + Seed * .34f, .12f, Opacity);
		const FVector4f End(1.f, .19f, .018f, Opacity * .30f);
		const int32 CA = Colors->AppendElement(Tip), CB = Colors->AppendElement(Tip);
		const int32 CC = Colors->AppendElement(End), CD = Colors->AppendElement(End);
		Colors->SetTriangle(Mesh.AppendTriangle(A,B,C), FIndex3i(CA,CB,CC));
		Colors->SetTriangle(Mesh.AppendTriangle(A,C,D), FIndex3i(CA,CC,CD));
	}
	Sparks->SetMesh(MoveTemp(Mesh));
}
