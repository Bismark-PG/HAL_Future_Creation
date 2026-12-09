#include "HALFeverHUDOverlay.h"
#include "HALFeverStageLighting.h"
#include "HALMatchHUDWidget.h"
#include "Blueprint/WidgetTree.h"
#include "CompGeom/PolygonTriangulation.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameStateBase.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// Colours in the same sRGB space as the HUD artwork.
	const FColor Ember(225, 67, 57), Orange(252, 122, 49), Apricot(255, 179, 86);
	const FColor Rail(79, 58, 117), Lilac(225, 210, 255);

	struct FAccentMesh
	{
		TArray<FSlateVertex> Vertices;
		TArray<SlateIndex> Indices;
		float Opacity = 1.f;

		SlateIndex Vertex(const FGeometry& Geo, FVector2f P, FColor Color)
		{
			Color.A = FMath::RoundToInt(Color.A * Opacity);
			return Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Geo.GetAccumulatedRenderTransform(), P, FVector2f(.5f), Color));
		}
		void Join(SlateIndex First)
		{
			Indices.Append({First, SlateIndex(First+1), SlateIndex(First+2), SlateIndex(First+2), SlateIndex(First+1), SlateIndex(First+3)});
		}
		void Band(const FGeometry& Geo, float X0, float X1, float Y, float Height, float Slant, FColor Left, FColor Right)
		{
			const SlateIndex First = Vertex(Geo, {X0 + Slant, Y}, Left);
			Vertex(Geo, {X0, Y + Height}, Left);
			Vertex(Geo, {X1 + Slant, Y}, Right);
			Vertex(Geo, {X1, Y + Height}, Right);
			Join(First);
		}
	};

	// One continuous silhouette so that the flame still reads at small HUD scales.
	struct FFlameSilhouette
	{
		TArray<FVector2f> Points;
		TArray<UE::Geometry::FIndex3i> Faces;

		FFlameSilhouette()
		{
			Points.Add({0,0});
			const auto Curve = [this](FVector2f B, FVector2f C, FVector2f End)
			{
				const FVector2f Start = Points.Last();
				for (int32 I=1; I<=7; ++I)
				{
					const float T = I/7.f, S = 1.f-T;
					Points.Add(Start*(S*S*S) + B*(3.f*S*S*T) + C*(3.f*S*T*T) + End*(T*T*T));
				}
			};
			Curve({.03f,.23f}, {.12f,.51f}, {.27f,.52f});
			Curve({.19f,.44f}, {.20f,.32f}, {.25f,.33f});
			Curve({.37f,.34f}, {.47f,.98f}, {.70f,1.f});
			Curve({.76f,1.01f}, {.80f,.99f}, {.84f,.94f});
			Curve({.73f,.92f}, {.68f,.80f}, {.67f,.62f});
			Curve({.80f,.54f}, {.91f,.73f}, {.97f,.89f});
			Curve({.96f,.69f}, {.90f,.36f}, {.82f,.24f});
			Curve({.87f,.16f}, {.94f,.23f}, {1.f,.43f});
			Curve({.98f,.26f}, {.96f,.10f}, {.92f,0});
			PolygonTriangulation::TriangulateSimplePolygon(Points, Faces, false);
		}

		void Draw(FAccentMesh& Mesh, const FGeometry& Geo, float X, float W, float H, float Lean, FColor Base, FColor Tip) const
		{
			const SlateIndex First = Mesh.Vertices.Num();
			const FLinearColor Low(Base), High(Tip);
			for (const FVector2f& P : Points)
			{
				const FColor Tint = FMath::Lerp(Low, High, FMath::Clamp(P.Y,0.f,1.f)).ToFColorSRGB();
				Mesh.Vertex(Geo, {X + W*(P.X + Lean*P.Y*P.Y), 1.f - H*P.Y}, Tint);
			}
			for (const auto& Face : Faces)
			{
				Mesh.Indices.Append({SlateIndex(First+Face.A), SlateIndex(First+Face.B), SlateIndex(First+Face.C)});
			}
		}
	};

	void DrawClock(FAccentMesh& Mesh, const FGeometry& Geo, const FGeometry& HUD, const FHALFeverBeat& Beat)
	{
		static const FFlameSilhouette Flame;
		const FVector2f Size(Geo.GetLocalSize());
		const float TopOfHUD = Geo.AbsoluteToLocal(HUD.LocalToAbsolute(FVector2D::ZeroVector)).Y;
		const float RoomAbove = FMath::Max(0.f, -TopOfHUD - 6.f);
		const float H = FMath::Min(Size.Y*.44f, RoomAbove) * FMath::Lerp(.30f, 1.f, Beat.Weight);
		const float Lean = Beat.Weight*.025f*FMath::Sin(float(Beat.SecondsFromPeak)*10.f);
		Mesh.Band(Geo, 0, Size.X, -1.f, 2.f, 0, Ember, Orange);
		Flame.Draw(Mesh, Geo, 0, Size.X, H, Lean, Orange, Apricot);
		Flame.Draw(Mesh, Geo, Size.X*.07f, Size.X*.84f, H*.55f, -Lean, Ember, Orange);
	}

	void DrawSlats(FAccentMesh& Mesh, const FGeometry& Geo, float Right, float Top, float H, const FHALFeverBeat& Beat, double Arrival)
	{
		const float Step = H*.95f;
		for (int32 I=0; I<3; ++I)
		{
			const double Start = Arrival + I*.032;
			const float Light = Beat.Weight * float(FMath::SmoothStep(Start, Start+.065, Beat.SecondsFromPeak));
			const FColor Tint = FMath::Lerp(FLinearColor(Rail), FLinearColor(Lilac), Light).ToFColorSRGB();
			const float X = Right - (3-I)*Step;
			if (Light > 0.f)
			{
				const FColor Halo(175, 128, 255, FMath::RoundToInt(68.f*Light));
				Mesh.Band(Geo, X-H*.16f, X+H*.69f, Top-H*.16f, H*1.32f, H*.53f, Halo, Halo);
			}
			Mesh.Band(Geo, X, X+H*.55f, Top, H, H*.43f, Tint, Tint);
		}
	}

	void DrawEnergy(FAccentMesh& Mesh, const FGeometry& Geo, const FHALFeverBeat& Beat)
	{
		const FVector2f Size(Geo.GetLocalSize());
		const float H = FMath::Clamp(Size.Y*.18f, 1.6f, 3.5f);
		const float Y = Size.Y + H*.7f, End = Size.X - H*8.f;
		if (End < 1.f) { return; }
		Mesh.Band(Geo, 0, End, Y, H, H*.45f, Rail, Rail);
		// Clip the highlight at the rail ends; the amount of energy in the actual gauge is independent.
		const float Travel = float(FMath::SmoothStep(-.08, .25, Beat.SecondsFromPeak));
		if (Travel > 0.f && Travel < 1.f)
		{
			const float Head = End * FMath::Lerp(-.04f, 1.21f, Travel);
			const float Stops[] = {Head-End*.21f, Head, Head+End*.04f};
			const FLinearColor Colors[] = {FLinearColor(Rail), FLinearColor(Lilac), FLinearColor(Rail)};
			for (int32 I=0; I<2; ++I)
			{
				const float Left = FMath::Max(0.f, Stops[I]), Right = FMath::Min(End, Stops[I+1]);
				if (Right <= Left) { continue; }
				const auto ColorAt = [&](float X) { return FMath::Lerp(Colors[I], Colors[I+1], (X-Stops[I])/(Stops[I+1]-Stops[I])).ToFColorSRGB(); };
				Mesh.Band(Geo, Left, Right, Y, H, H*.45f, ColorAt(Left), ColorAt(Right));
			}
		}
		DrawSlats(Mesh, Geo, Size.X, Y-H*.6f, H*2.15f, Beat, .15);
	}

	// Anchors are painted first by the Designer tree in this same overlay. A hidden ancestor may still have old geometry.
	const FGeometry* VisibleGeometry(TSharedPtr<SWidget> Anchor, const SWidget* CommonParent, float HUDOpacity, FAccentMesh& Mesh)
	{
		if (!Anchor) { return nullptr; }
		const FGeometry& Geo = Anchor->GetPaintSpaceGeometry();
		Mesh.Opacity = HUDOpacity;
		for (auto Node = Anchor; Node.Get() != CommonParent; Node = Node->GetParentWidget())
		{
			if (!Node || !Node->GetVisibility().IsVisible()) { return nullptr; }
			Mesh.Opacity *= Node->GetRenderOpacity();
		}
		return Mesh.Opacity > 0.f && Geo.GetLocalSize().GetMin() > 0. ? &Geo : nullptr;
	}
}

void SHALFeverHUDOverlay::Construct(const FArguments&, UHALMatchHUDWidget* HUD, TSharedPtr<SBorder> NativePlate, TSharedPtr<STextBlock> NativeDigits)
{
	World = HUD->GetWorld();
	FallbackPlate = NativePlate;
	FallbackDigits = NativeDigits;
	ClockPlate = Cast<UBorder>(HUD->GetWidgetFromName(TEXT("TimeBorder")));
	if (ClockPlate.IsValid()) { ClockDigits = Cast<UTextBlock>(ClockPlate->GetContent()); }
	if (HUD->WidgetTree)
	{
		// The three named anchors belong to the existing production layout. Other Designer HUDs can omit any of them.
		HUD->WidgetTree->ForEachWidget([this](UWidget* Child)
		{
			if (const auto* Panel = Cast<UUserWidget>(Child))
			{
				if (auto* Health = Panel->GetWidgetFromName(TEXT("ProgressBar_Health"))) { HealthTracks.Add(Health); }
				if (auto* Energy = Panel->GetWidgetFromName(TEXT("OV_EnergyBar"))) { EnergyTrack = Energy; }
			}
		});
	}
	SetCanTick(false);
	ForceVolatile(true);
	SetVisibility(EVisibility::Collapsed);
}

void SHALFeverHUDOverlay::SetFever(double RoundStart, bool bDriving)
{
	bShowEnergy = bDriving;
	if (RoundStart == StartedAt) { return; }
	const bool WasActive = StartedAt >= 0., Active = RoundStart >= 0.;
	StartedAt = RoundStart;
	Stage.Reset();
	if (Active && World.IsValid())
	{
		TActorIterator<AHALFeverStageLighting> It(World.Get());
		if (It) { Stage = *It; }
	}
	if (Active != WasActive)
	{
		const FLinearColor FeverPlateTint(FColor(43, 34, 65));
		const FLinearColor FeverDigitTint(FColor(255, 246, 226));
		if (ClockPlate.IsValid() && ClockDigits.IsValid())
		{
			if (Active) { NormalPlateTint = ClockPlate->GetBrushColor(); NormalDigitTint = ClockDigits->GetColorAndOpacity(); }
			ClockPlate->SetBrushColor(Active ? FeverPlateTint : NormalPlateTint);
			ClockDigits->SetColorAndOpacity(Active ? FSlateColor(FeverDigitTint) : NormalDigitTint);
		}
		if (auto Border = FallbackPlate.Pin()) { Border->SetBorderBackgroundColor(Active ? FeverPlateTint : FLinearColor(1,1,1,.5f)); }
		if (auto Text = FallbackDigits.Pin()) { Text->SetColorAndOpacity(Active ? FeverDigitTint : FLinearColor::Black); }
		SetVisibility(Active ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
	}
}

int32 SHALFeverHUDOverlay::OnPaint(const FPaintArgs&, const FGeometry& HUD, const FSlateRect&, FSlateWindowElementList& Elements,
	int32 Layer, const FWidgetStyle& Style, bool) const
{
	const auto* State = World.IsValid() ? World->GetGameState() : nullptr;
	if (StartedAt < 0. || !State) { return Layer; }
	const auto* Rig = Stage.IsValid() ? Stage.Get() : GetDefault<AHALFeverStageLighting>();
	const FHALFeverBeat Beat = Rig->SampleBeat(State->GetServerWorldTimeSeconds(), StartedAt);
	FAccentMesh Mesh;
	Mesh.Vertices.Reserve(272);
	Mesh.Indices.Reserve(620);
	const auto Parent = GetParentWidget();
	const float Opacity = Style.GetColorAndOpacityTint().A;
	const TSharedPtr<SWidget> Clock = ClockPlate.IsValid() ? ClockPlate->GetCachedWidget() : FallbackPlate.Pin();
	if (const auto* Geo = VisibleGeometry(Clock, Parent.Get(), Opacity, Mesh)) { DrawClock(Mesh, *Geo, HUD, Beat); }
	for (const auto& Track : HealthTracks)
	{
		if (const auto* Geo = VisibleGeometry(Track.IsValid() ? Track->GetCachedWidget() : nullptr, Parent.Get(), Opacity, Mesh))
		{
			const FVector2f Size(Geo->GetLocalSize());
			const float H = FMath::Clamp(Size.Y*1.4f, 7.f, 13.f);
			DrawSlats(Mesh, *Geo, Size.X, -H*1.7f, H, Beat, -.08);
		}
	}
	if (bShowEnergy && EnergyTrack.IsValid())
	{
		if (const auto* Geo = VisibleGeometry(EnergyTrack->GetCachedWidget(), Parent.Get(), Opacity, Mesh)) { DrawEnergy(Mesh, *Geo, Beat); }
	}
	if (!Mesh.Indices.IsEmpty())
	{
		const auto Resource = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush"));
		FSlateDrawElement::MakeCustomVerts(Elements, Layer, Resource, Mesh.Vertices, Mesh.Indices, nullptr, 0, 0);
	}
	return Layer;
}
