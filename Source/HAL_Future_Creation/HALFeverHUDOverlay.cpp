#include "HALFeverHUDOverlay.h"
#include "HALFeverStageLighting.h"
#include "HALMatchHUDWidget.h"
#include "Blueprint/WidgetTree.h"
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
	const FColor Orange(255, 77, 7);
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

	// Swept, tapered strips share a hot root. Advect the curl from root to tip
	// continuously so a beat adds lift without restarting the animation.
	void DrawClock(FAccentMesh& Mesh, const FGeometry& Geo, const FGeometry& HUD, const FHALFeverBeat& Beat, double Elapsed)
	{
		const FVector2f Size(Geo.GetLocalSize());
		const float Room = -Geo.AbsoluteToLocal(HUD.LocalToAbsolute(FVector2D::ZeroVector)).Y - 2.f;
		if (Room < 3.f) { return; }
		const float Rim = FMath::Min(Size.Y*.045f, 4.f);
		const float Height = FMath::Min(Size.Y*.72f, Room + Rim);
		const float Time = float(FMath::Max(0., Elapsed));
		const float Lift = .76f + .24f*Beat.Weight;
		const float W = Size.X;
		const FColor Gold(255,164,12), Hot(255,245,142), Scarlet(253,22,37);
		struct FPlume { float X, HalfWidth, Height, Lean; };
		static constexpr FPlume Plumes[] = {
			{.099f,.099f,.46f,-.067f}, {.212f,.121f,.74f,.039f}, {.343f,.125f,.45f,.058f},
			{.49f,.166f,.99f,.069f}, {.636f,.105f,.50f,.071f}, {.754f,.138f,.79f,.086f}, {.893f,.107f,.42f,.069f}
		};
		// Draw the whole outer layer before the cores, leaving no internal outlines at the seams.
		for (int32 Pass=0; Pass<3; ++Pass)
		{
			for (int32 I=0; I<UE_ARRAY_COUNT(Plumes); ++I)
			{
				const FPlume& P=Plumes[I];
				const float Phase = Time*(6.6f + .37f*(I%3)) + I*2.39f;
				const float MaxH = Height * Lift * P.Height * (.92f + .08f*FMath::Sin(Phase));
				const float Length = Pass==0 ? 1.f : Pass==1 ? .72f : .38f;
				const float Width = Pass==0 ? 1.f : Pass==1 ? .81f : .64f;
				const FColor Root = Pass==0 ? Orange : Pass==1 ? Gold : Hot;
				const FColor Tip = Pass==0 ? Scarlet : Pass==1 ? FColor(255,100,4) : Gold;
				constexpr int32 Steps = 12;
				for (int32 J=0; J<=Steps; ++J)
				{
					const float T = float(J)/Steps, V=T*Length;
					const float Curl = FMath::Sin(Phase - 5.4f*V) * V * .24f + .16f*FMath::Sin(6.28f*V);
					const float X = W*(P.X + P.Lean*V*V + P.HalfWidth*Curl);
					const float R = W*P.HalfWidth*Width*(1.f-T)*(.99f + .22f*FMath::Sin(T*5.5f));
					const float Y = Rim-MaxH*V;
					const auto Channel = [T](uint8 A,uint8 B){ return uint8(FMath::Lerp(float(A),float(B),T)); };
					const FColor Tint(Channel(Root.R,Tip.R),Channel(Root.G,Tip.G),Channel(Root.B,Tip.B));
					const SlateIndex First = Mesh.Vertex(Geo,{X-R,Y},Tint);
					Mesh.Vertex(Geo,{X+R,Y},Tint);
					if (J) { Mesh.Join(First-2); }
				}
			}
		}
		// Return the luminous rim down the two outer corners of the plate.
		for (int32 Side=0; Side<2; ++Side)
		{
			const float X = Side ? W : 0.f, In = Side ? -1.f : 1.f;
			const auto Start = Mesh.Vertex(Geo,{X,Rim},Gold);
			Mesh.Vertex(Geo,{X+In*Rim*2.8f,Rim},Hot);
			Mesh.Vertex(Geo,{X,Size.Y*.40f},FColor(250,32,25,0));
			Mesh.Vertex(Geo,{X+In*Rim*.55f,Size.Y*.16f},Orange);
			Mesh.Join(Start);
		}
		Mesh.Band(Geo, 0.f, W, Rim*.52f, Rim*.48f, 0.f, Gold, Hot);
		// Small detached, wind-swept cinders. Each has its own lifespan and clears the digits.
		for (int32 I=0; I<7; ++I)
		{
			const float T = FMath::Frac(Time*(1.13f+.12f*(I%4)) + I*.618f);
			const float R = FMath::Min(Height*.066f,W*.012f)*FMath::Sin(PI*T);
			const float X = W*(.028f + .143f*I + .055f*T*T);
			const float Y = Rim-Height*(.33f+.58f*T);
			const FColor Tint = I%2 ? Gold : Hot;
			const auto Start = Mesh.Vertex(Geo,{X+R,Y-1.72f*R},Tint);
			Mesh.Vertex(Geo,{X-.85f*R,Y},Tint);
			Mesh.Vertex(Geo,{X+.85f*R,Y},Tint);
			Mesh.Vertex(Geo,{X-R,Y+1.72f*R},Tint);
			Mesh.Join(Start);
		}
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
	Mesh.Vertices.Reserve(720);
	Mesh.Indices.Reserve(1800);
	const auto Parent = GetParentWidget();
	const float Opacity = Style.GetColorAndOpacityTint().A;
	const TSharedPtr<SWidget> Clock = ClockPlate.IsValid() ? ClockPlate->GetCachedWidget() : FallbackPlate.Pin();
	if (const auto* Geo = VisibleGeometry(Clock, Parent.Get(), Opacity, Mesh)) { DrawClock(Mesh, *Geo, HUD, Beat, State->GetServerWorldTimeSeconds()-StartedAt); }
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
