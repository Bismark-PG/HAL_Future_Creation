#include "HALSkillReadyPulseExtension.h"

#include "Blueprint/UserWidget.h"
#include "Components/Image.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "TimerManager.h"

namespace
{
	const FName FlashAmountName(TEXT("FlashAmount"));

	float FiniteClamp(float Value, float Fallback, float Min, float Max)
	{
		return FMath::Clamp(FMath::IsFinite(Value) ? Value : Fallback, Min, Max);
	}

	bool IsValidContour(const TArray<FVector2D>& Points)
	{
		// The shared plate has five clockwise edges; reject reversed, concave, degenerate or non-UV input.
		if (Points.Num() != 5) { return false; }
		for (const FVector2D& P : Points)
		{
			if (!FMath::IsFinite(P.X) || !FMath::IsFinite(P.Y) || P.X < 0 || P.X > 1 || P.Y < 0 || P.Y > 1) { return false; }
		}
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			const FVector2D A = Points[(I + 1) % 5] - Points[I];
			const FVector2D B = Points[(I + 2) % 5] - Points[(I + 1) % 5];
			if (FVector2D::CrossProduct(A, B) <= UE_KINDA_SMALL_NUMBER) { return false; }
		}
		return true;
	}

	FHALSkillReadyPulseSettings Sanitize(const FHALSkillReadyPulseSettings& Input)
	{
		FHALSkillReadyPulseSettings Result;
		Result.PeriodSeconds = FiniteClamp(Input.PeriodSeconds, Result.PeriodSeconds, 0.1f, 10.f);
		Result.UpdateIntervalSeconds = FiniteClamp(Input.UpdateIntervalSeconds, Result.UpdateIntervalSeconds, 0.01f, 0.1f);
		const float A = FiniteClamp(Input.OutlineMinOpacity, Result.OutlineMinOpacity, 0.f, 1.f);
		const float B = FiniteClamp(Input.OutlineMaxOpacity, Result.OutlineMaxOpacity, 0.f, 1.f);
		Result.OutlineMinOpacity = FMath::Min(A, B);
		Result.OutlineMaxOpacity = FMath::Max(A, B);
		Result.EnergyFlashStrength = FiniteClamp(Input.EnergyFlashStrength, Result.EnergyFlashStrength, 0.f, 1.f);
		Result.Spikes.bEnabled = Input.Spikes.bEnabled;
		Result.Spikes.Count = (FMath::Clamp(Input.Spikes.Count, 8, 64) + 1) & ~1;
		Result.Spikes.MaxLength = FiniteClamp(Input.Spikes.MaxLength, Result.Spikes.MaxLength, 0.f, 64.f);
		Result.Spikes.MinLength = FiniteClamp(Input.Spikes.MinLength, Result.Spikes.MinLength, 0.f, Result.Spikes.MaxLength);
		Result.Spikes.RetractedScale = FiniteClamp(Input.Spikes.RetractedScale, Result.Spikes.RetractedScale, 0.f, 1.f);
		Result.Spikes.ContourOutsetPixels = FiniteClamp(Input.Spikes.ContourOutsetPixels, Result.Spikes.ContourOutsetPixels, 0.f, 32.f);
		Result.Spikes.BaseWidth = FiniteClamp(Input.Spikes.BaseWidth, Result.Spikes.BaseWidth, 1.f, 32.f);
		Result.Spikes.ValleyRoundness = FiniteClamp(Input.Spikes.ValleyRoundness, Result.Spikes.ValleyRoundness, .1f, .9f);
		Result.Spikes.PulsesPerLap = FiniteClamp(Input.Spikes.PulsesPerLap, Result.Spikes.PulsesPerLap, 1.f, 16.f);
		Result.Spikes.MaxOpacity = FiniteClamp(Input.Spikes.MaxOpacity, Result.Spikes.MaxOpacity, 0.f, 1.f);
		Result.Spikes.PulseExponent = FiniteClamp(Input.Spikes.PulseExponent, Result.Spikes.PulseExponent, 1.f, 8.f);
		if (IsValidContour(Input.Spikes.ContourUV)) { Result.Spikes.ContourUV = Input.Spikes.ContourUV; }
		return Result;
	}

	bool SameSettings(const FHALSkillReadyPulseSettings& A, const FHALSkillReadyPulseSettings& B)
	{
		return A.PeriodSeconds == B.PeriodSeconds && A.UpdateIntervalSeconds == B.UpdateIntervalSeconds
			&& A.OutlineMinOpacity == B.OutlineMinOpacity && A.OutlineMaxOpacity == B.OutlineMaxOpacity
			&& A.EnergyFlashStrength == B.EnergyFlashStrength && A.Spikes.bEnabled == B.Spikes.bEnabled
			&& A.Spikes.Count == B.Spikes.Count && A.Spikes.MinLength == B.Spikes.MinLength
			&& A.Spikes.RetractedScale == B.Spikes.RetractedScale && A.Spikes.ContourOutsetPixels == B.Spikes.ContourOutsetPixels
			&& A.Spikes.MaxLength == B.Spikes.MaxLength && A.Spikes.BaseWidth == B.Spikes.BaseWidth
			&& A.Spikes.ValleyRoundness == B.Spikes.ValleyRoundness && A.Spikes.PulsesPerLap == B.Spikes.PulsesPerLap
			&& A.Spikes.MaxOpacity == B.Spikes.MaxOpacity && A.Spikes.PulseExponent == B.Spikes.PulseExponent
			&& A.Spikes.ContourUV == B.Spikes.ContourUV;
	}

	bool HasFlashAmount(const UMaterialInstanceDynamic* Material)
	{
		if (!Material) { return false; }
		TArray<FMaterialParameterInfo> Parameters;
		TArray<FGuid> Ids;
		Material->GetAllScalarParameterInfo(Parameters, Ids);
		return Parameters.ContainsByPredicate([](const FMaterialParameterInfo& P) { return P.Name == FlashAmountName; });
	}

	/** An outward offset of the convex plate: straight edges joined by circular corner arcs, with exact arc lengths. */
	struct FRoundedPlatePath
	{
		FVector2D Corners[5], Tangents[5], Normals[5];
		double EdgeLengths[5], CornerAngles[5];
		double Radius, Perimeter = 0;

		FRoundedPlatePath(const TArray<FVector2D>& UV, FVector2D Size, double AdditionalOutsetPixels)
		{
			// The original path is 3 reference pixels outside the stroke centre. Extra outset follows expanded artwork.
			Radius = FMath::Min(Size.X, Size.Y) * ((3.0 + AdditionalOutsetPixels) / 512.0);
			for (int32 I = 0; I < 5; ++I) { Corners[I] = UV[I] * Size; }
			for (int32 I = 0; I < 5; ++I)
			{
				const FVector2D Edge = Corners[(I + 1) % 5] - Corners[I];
				EdgeLengths[I] = Edge.Length();
				Tangents[I] = Edge.GetSafeNormal();
				Normals[I] = FVector2D(Tangents[I].Y, -Tangents[I].X);
				Perimeter += EdgeLengths[I];
			}
			for (int32 I = 0; I < 5; ++I)
			{
				const auto& Previous = Normals[(I + 4) % 5];
				CornerAngles[I] = FMath::Atan2(FVector2D::CrossProduct(Previous, Normals[I]), FVector2D::DotProduct(Previous, Normals[I]));
				Perimeter += Radius * CornerAngles[I];
			}
		}

		void Sample(double Distance, FVector2D& Position, FVector2D& Normal) const
		{
			Distance = FMath::Fmod(Distance, Perimeter);
			if (Distance < 0) { Distance += Perimeter; }
			for (int32 I = 0; I < 5; ++I)
			{
				const double ArcLength = Radius * CornerAngles[I];
				if (Distance < ArcLength)
				{
					const auto& Previous = Normals[(I + 4) % 5];
					const double Angle = FMath::Atan2(Previous.Y, Previous.X) + Distance / Radius;
					Normal = FVector2D(FMath::Cos(Angle), FMath::Sin(Angle));
					Position = Corners[I] + Normal * Radius;
					return;
				}
				Distance -= ArcLength;
				if (Distance < EdgeLengths[I] || I == 4)
				{
					Normal = Normals[I];
					Position = Corners[I] + Normal * Radius + Tangents[I] * Distance;
					return;
				}
				Distance -= EdgeLengths[I];
			}
		}
	};

	double SmoothRange(double A, double B, double Value)
	{
		const double T = FMath::Clamp((Value - A) / (B - A), 0.0, 1.0);
		return T * T * (3 - 2 * T);
	}
}

bool UHALSkillReadyPulseExtension::ConfigureReadyPulse(UImage* InReadyOutline, UImage* InEnergyFill,
	const FHALSkillReadyPulseSettings& InSettings)
{
	if (GetUserWidget()->IsDesignTime()) { return false; }
	auto* Material = IsValid(InEnergyFill) ? InEnergyFill->GetDynamicMaterial() : nullptr;
	const auto NewSettings = Sanitize(InSettings);
	if (ReadyOutline.Get() == InReadyOutline && EnergyFill.Get() == InEnergyFill
		&& EnergyMaterial.Get() == Material && SameSettings(Settings, NewSettings) && HasValidTargets())
	{
		TryStartPulse();
		return true;
	}

	// Clear the previous images/material before binding a rebuilt tree or a different configuration.
	StopPulse();
	ReadyOutline = InReadyOutline;
	EnergyFill = InEnergyFill;
	EnergyMaterial = HasFlashAmount(Material) ? Material : nullptr;
	Settings = NewSettings;
	RebuildSpikePattern();
	StopPulse();
	TryStartPulse();
	return HasValidTargets();
}

bool UHALSkillReadyPulseExtension::HasValidTargets() const
{
	return ReadyOutline.IsValid() && EnergyFill.IsValid() && EnergyMaterial.IsValid()
		&& EnergyFill->GetBrush().GetResourceObject() == EnergyMaterial.Get();
}

void UHALSkillReadyPulseExtension::SetReady(bool bReady)
{
	bRequestedReady = bReady;
	if (bReady) { TryStartPulse(); }
	else { StopPulse(); }
}

void UHALSkillReadyPulseExtension::TryStartPulse()
{
	if (!bRequestedReady) { return; }
	if (!HasValidTargets()) { StopPulse(); return; }
	auto* Owner = GetUserWidget();
	auto* World = Owner->GetWorld();
	if (!World || !World->IsGameWorld() || Owner->IsDesignTime()) { StopPulse(); return; }
	if (bRunning && TimerWorld.Get() == World && World->GetTimerManager().IsTimerActive(PulseTimer)) { return; }

	StopPulse();
	TimerWorld = World;
	StartRealTimeSeconds = World->GetRealTimeSeconds();
	bRunning = true;
	ApplyPulseAt(StartRealTimeSeconds);
	FTimerManagerTimerParameters TimerParameters;
	TimerParameters.bLoop = true;
	TimerParameters.bMaxOncePerFrame = true;
	World->GetTimerManager().SetTimer(PulseTimer, FTimerDelegate::CreateUObject(this, &ThisClass::UpdatePulse),
		Settings.UpdateIntervalSeconds, TimerParameters);
}

void UHALSkillReadyPulseExtension::UpdatePulse()
{
	auto* World = TimerWorld.Get();
	if (!bRequestedReady || !HasValidTargets() || !World || GetUserWidget()->GetWorld() != World)
	{
		StopPulse();
		return;
	}
	ApplyPulseAt(World->GetRealTimeSeconds());
}

void UHALSkillReadyPulseExtension::ApplyPulseAt(double RealTimeSeconds)
{
	const double Elapsed = FMath::Max(0.0, RealTimeSeconds - StartRealTimeSeconds);
	const double Phase = FMath::Fmod(Elapsed, double(Settings.PeriodSeconds)) / double(Settings.PeriodSeconds);
	const float Pulse = float(0.5 + 0.5 * FMath::Cos(2.0 * UE_DOUBLE_PI * Phase));
	CurrentPulse = Pulse;
	const double LapSeconds = double(Settings.PeriodSeconds) * Settings.Spikes.PulsesPerLap;
	SpikesTravelPhase = FMath::Fmod(Elapsed, LapSeconds) / LapSeconds;
	ReadyOutline->SetVisibility(ESlateVisibility::HitTestInvisible);
	ReadyOutline->SetRenderOpacity(FMath::Lerp(Settings.OutlineMinOpacity, Settings.OutlineMaxOpacity, Pulse));
	EnergyMaterial->SetScalarParameterValue(FlashAmountName, Settings.EnergyFlashStrength * Pulse);
	InvalidateSpikesPaint();
}

void UHALSkillReadyPulseExtension::SetReadySpikesPaintWidget(UUserWidget* InPaintWidget)
{
	// Invalidating both hosts removes cached triangles when a tree is rebuilt or the optional paint bridge is unbound.
	InvalidateSpikesPaint();
	SpikesPaintWidget = IsValid(InPaintWidget) && !InPaintWidget->IsDesignTime()
		&& InPaintWidget->GetWorld() == GetUserWidget()->GetWorld() ? InPaintWidget : nullptr;
	InvalidateSpikesPaint();
}

void UHALSkillReadyPulseExtension::InvalidateSpikesPaint() const
{
	if (const auto* Host = SpikesPaintWidget.Get())
	{
		if (const auto SlateWidget = Host->GetCachedWidget()) { SlateWidget->Invalidate(EInvalidateWidgetReason::Paint); }
	}
}

bool UHALSkillReadyPulseExtension::CanDrawReadySpikes() const
{
	return bRunning && bRequestedReady && HasValidTargets() && SpikesPaintWidget.IsValid() && Settings.Spikes.bEnabled
		&& Settings.Spikes.MaxLength > 0.f && Settings.Spikes.MaxOpacity > 0.f;
}

float UHALSkillReadyPulseExtension::GetSpikeEnvelope(int32 SpikeIndex) const
{
	const float PhasePulse = (SpikeIndex & 1) ? 1.f - CurrentPulse : CurrentPulse;
	return FMath::Pow(FMath::Clamp(PhasePulse, 0.f, 1.f), Settings.Spikes.PulseExponent);
}

void UHALSkillReadyPulseExtension::RebuildSpikePattern()
{
	// Stable cosmetic randomness: neither OnPaint nor repeated ready views draw new random lengths.
	FRandomStream Random(0x51A17);
	SpikeHeightFractions.Reset(Settings.Spikes.Count);
	for (int32 I = 0; I < Settings.Spikes.Count; ++I) { SpikeHeightFractions.Add(Random.FRand()); }
}

FVector2D UHALSkillReadyPulseExtension::SampleSpikeProfile(int32 SpikeIndex, bool bFalling, double T, double HalfSpacing) const
{
	const double FullPeak = FMath::Lerp(double(Settings.Spikes.MinLength), double(Settings.Spikes.MaxLength), double(SpikeHeightFractions[SpikeIndex]));
	const double Valley = FMath::Min(1.5, double(Settings.Spikes.MinLength) * .25);
	const double ShortPeak = FMath::Max(Valley, FullPeak * Settings.Spikes.RetractedScale);
	const double Peak = FMath::Lerp(ShortPeak, FullPeak, double(GetSpikeEnvelope(SpikeIndex)));
	const double ValleyHandle = HalfSpacing * Settings.Spikes.ValleyRoundness;
	const double PeakHandle = FMath::Clamp(double(Settings.Spikes.BaseWidth) * .15, HalfSpacing * .05, HalfSpacing * .45);
	const FVector2D P0(0, bFalling ? Peak : Valley), P3(HalfSpacing, bFalling ? Valley : Peak);
	const FVector2D P1(bFalling ? PeakHandle : ValleyHandle, P0.Y);
	const FVector2D P2(bFalling ? HalfSpacing - ValleyHandle : HalfSpacing - PeakHandle, P3.Y);
	const double U = 1 - T;
	return P0 * (U * U * U) + P1 * (3 * U * U * T) + P2 * (3 * U * T * T) + P3 * (T * T * T);
}

void UHALSkillReadyPulseExtension::BuildSpikeStrip(FVector2D ImageSize, TArray<FVector2D>& OutPoints, TArray<float>& OutOpacities) const
{
	OutPoints.Reset();
	OutOpacities.Reset();
	if (!CanDrawReadySpikes()
		|| !FMath::IsFinite(ImageSize.X) || !FMath::IsFinite(ImageSize.Y) || ImageSize.X <= 0 || ImageSize.Y <= 0
		|| SpikeHeightFractions.Num() != Settings.Spikes.Count) { return; }

	const FRoundedPlatePath Path(Settings.Spikes.ContourUV, ImageSize, Settings.Spikes.ContourOutsetPixels);
	const double HalfSpacing = Path.Perimeter / (2 * Settings.Spikes.Count);
	const double Offset = Path.Perimeter * SpikesTravelPhase;
	const float ValleyOpacity = (Settings.OutlineMinOpacity + Settings.OutlineMaxOpacity) * .5f;
	constexpr int32 CurveSteps = 8;
	OutPoints.Reserve((Settings.Spikes.Count * 2 * CurveSteps + 1) * 2);
	OutOpacities.Reserve((Settings.Spikes.Count * 2 * CurveSteps + 1) * 2);
	for (int32 I = 0; I < Settings.Spikes.Count; ++I)
	{
		const float PeakOpacity = FMath::Lerp(Settings.OutlineMinOpacity, Settings.OutlineMaxOpacity, GetSpikeEnvelope(I));
		for (int32 Half = 0; Half < 2; ++Half)
		{
			for (int32 Step = 0; Step < CurveSteps; ++Step)
			{
				const double T = double(Step) / CurveSteps;
				const FVector2D Profile = SampleSpikeProfile(I, Half != 0, T, HalfSpacing);
				FVector2D Position, Normal;
				Path.Sample(Offset + (I * 2 + Half) * HalfSpacing + Profile.X, Position, Normal);
				// The exclusion stays over the key while the pattern moves through it. Feather both ends to avoid popping.
				const double AwayFromKey = SmoothRange(ImageSize.X * .16, ImageSize.X * .24, FMath::Abs(Position.X - ImageSize.X * .5));
				const double KeyWeight = FMath::Lerp(1.0, AwayFromKey, SmoothRange(.5, .9, Normal.Y));
				const double Blend = SmoothRange(0, 1, T);
				// Neighbours share a fixed valley opacity, so opposite group phases never create a visible seam.
				const float Opacity = float(FMath::Lerp(double(ValleyOpacity), double(PeakOpacity), Half ? 1 - Blend : Blend));
				OutPoints.Add(Position);
				OutPoints.Add(Position + Normal * (Profile.Y * KeyWeight));
				OutOpacities.Add(Opacity);
				OutOpacities.Add(Opacity);
			}
		}
	}
	const FVector2D FirstInner = OutPoints[0], FirstOuter = OutPoints[1];
	OutPoints.Add(FirstInner);
	OutPoints.Add(FirstOuter);
	const float FirstOpacity = OutOpacities[0];
	OutOpacities.Add(FirstOpacity);
	OutOpacities.Add(FirstOpacity);
}

void UHALSkillReadyPulseExtension::DrawReadySpikes(FPaintContext& Context) const
{
	const auto* Outline = ReadyOutline.Get();
	const auto* Host = SpikesPaintWidget.Get();
	if (!Outline || !Host || !Host->IsVisible() || !Outline->IsVisible() || !FSlateApplication::IsInitialized()) { return; }
	const FGeometry& Geometry = Outline->GetPaintSpaceGeometry();
	TArray<FVector2D> Points;
	TArray<float> Opacities;
	BuildSpikeStrip(Geometry.GetLocalSize(), Points, Opacities);
	if (Points.IsEmpty()) { return; }

	// Inherit the source tint and ancestor opacity, but not the Image's global pulse alpha: group B peaks at its trough.
	FLinearColor Tint = Context.WidgetStyle.GetColorAndOpacityTint() * Outline->GetColorAndOpacity()
		* Outline->GetBrush().GetTint(Context.WidgetStyle);
	Tint.A *= Settings.Spikes.MaxOpacity;
	if (Tint.A <= 0.f) { return; }
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	// Reuse one solid texel from the existing top stroke, so an off-white/coloured source outline matches too.
	// The curved strip supplies the silhouette; no new flash texture or material is required.
	const FSlateBrush& OutlineBrush = Outline->GetBrush();
	const bool bHasOutlineResource = OutlineBrush.GetResourceObject() != nullptr;
	const FSlateBrush& GlintBrush = bHasOutlineResource ? OutlineBrush : *FCoreStyle::Get().GetBrush("WhiteBrush");
	FVector2D StrokeUV = bHasOutlineResource ? (Settings.Spikes.ContourUV[0] + Settings.Spikes.ContourUV[1]) * .5 : FVector2D(.5);
	if (const FBox2f& Region = GlintBrush.GetUVRegion(); Region.bIsValid)
	{
		StrokeUV = FVector2D(Region.Min) + StrokeUV * FVector2D(Region.GetSize());
	}
	Vertices.Reserve(Points.Num());
	Indices.Reserve((Points.Num() - 2) * 3);
	for (int32 I = 0; I < Points.Num(); ++I)
	{
		FLinearColor VertexTint = Tint;
		VertexTint.A *= Opacities[I];
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Geometry.GetAccumulatedRenderTransform(),
			FVector2f(Points[I]), FVector2f(StrokeUV), VertexTint.ToFColorSRGB()));
	}
	for (int32 I = 0; I + 3 < Points.Num(); I += 2)
	{
		if (Points[I].Equals(Points[I + 1], .0001) && Points[I + 2].Equals(Points[I + 3], .0001)) { continue; }
		Indices.Append({SlateIndex(I), SlateIndex(I + 1), SlateIndex(I + 2), SlateIndex(I + 1), SlateIndex(I + 3), SlateIndex(I + 2)});
	}
	const auto Resource = FSlateApplication::Get().GetRenderer()->GetResourceHandle(GlintBrush);
	const auto Effects = Context.bParentEnabled && Outline->GetIsEnabled() ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	FSlateDrawElement::MakeCustomVerts(Context.OutDrawElements, ++Context.MaxLayer, Resource, Vertices, Indices, nullptr, 0, 0, Effects);
}

void UHALSkillReadyPulseExtension::ClearPulseTimer()
{
	if (auto* World = TimerWorld.Get()) { World->GetTimerManager().ClearTimer(PulseTimer); }
	PulseTimer.Invalidate();
	TimerWorld.Reset();
}

void UHALSkillReadyPulseExtension::StopPulse()
{
	ClearPulseTimer();
	bRunning = false;
	CurrentPulse = 0.f;
	SpikesTravelPhase = 0;
	if (auto* Outline = ReadyOutline.Get())
	{
		Outline->SetRenderOpacity(0.f);
		Outline->SetVisibility(ESlateVisibility::Hidden);
	}
	if (auto* Material = EnergyMaterial.Get()) { Material->SetScalarParameterValue(FlashAmountName, 0.f); }
	InvalidateSpikesPaint();
}

void UHALSkillReadyPulseExtension::ResetReadyPulse()
{
	bRequestedReady = false;
	StopPulse();
}

void UHALSkillReadyPulseExtension::Destruct()
{
	ResetReadyPulse();
	ReadyOutline.Reset();
	EnergyFill.Reset();
	EnergyMaterial.Reset();
	SpikesPaintWidget.Reset();
	SpikeHeightFractions.Reset();
	Super::Destruct();
}

void UHALSkillReadyPulseExtension::BeginDestroy()
{
	// Destruct normally clears the visuals. GC fallback only releases the timer, without touching other dying UObjects.
	ClearPulseTimer();
	Super::BeginDestroy();
}
