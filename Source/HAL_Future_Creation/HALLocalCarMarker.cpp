#include "HALIncomingBallWidget.h"
#include "HALBatarang.h"
#include "HALBatarangAbility.h"
#include "HALMatchGameState.h"
#include "HALPlayerController.h"
#include "HALRoomComponent.h"
#include "HALVehiclePresentationComponent.h"
#include "TestVehiclePawn.h"
#include "VehicleHealthComponent.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "SceneView.h"
#include "Styling/CoreStyle.h"

void UHALIncomingBallHUDSubsystem::TrackPin(const AHALBatarang& Shot)
{
	if (Widget && Widget->GetWorld()==Shot.GetWorld() && Widget->GetOwningPlayerPawn()==Shot.GetState().Target)
	{
		Widget->Pins.AddUnique(&Shot);
	}
}

const AHALBatarang* UHALIncomingBallWidget::GetLocalPin() const
{
	// A second attacker must not hide a shorter fuse or stack two plates on the car.
	const AHALBatarang* First=nullptr;
	double Earliest=UE_BIG_NUMBER;
	for (const auto& Weak : Pins)
	{
		const auto* Dart=Weak.Get();
		if (!Dart || Dart->IsActorBeingDestroyed()) { continue; }
		const auto& Pin=Dart->GetState();
		if (Pin.Phase!=EHALDartPhase::Pinned || !Pin.Config || !IsValid(Pin.Target) || Pin.Target!=GetOwningPlayerPawn()) { continue; }
		const double End=Pin.PhaseStart+Pin.Config->FuseSeconds;
		if (End<Earliest) { Earliest=End; First=Dart; }
	}
	return First;
}

void UHALIncomingBallWidget::UpdateLocalCarMarker(const FSceneViewProjectionData& View)
{
	Pins.RemoveAllSwap([this](const auto& Weak)
	{
		const auto* Shot=Weak.Get();
		return !Shot || Shot->GetState().Phase!=EHALDartPhase::Pinned || Shot->GetState().Target!=GetOwningPlayerPawn();
	});
	const auto* PC = GetOwningPlayer<AHALPlayerController>();
	const auto* Car = PC ? PC->GetPawn<ATestVehiclePawn>() : nullptr;
	if (!IsValid(Car) || Car->IsHidden() || !Car->IsLocallyControlled() || PC->IsLocalDrivingMenuOpen()) { return; }
	// The locally possessed target may be pinned even in a direct match without room readiness.
	if (!Car->IsLocalInputAvatarLinked() && !GetLocalPin()) { return; }
	const auto* Match = GetWorld()->GetGameState<AHALMatchGameState>();
	if (Match && Match->GetRoom()->IsEnabled())
	{
		const auto& Room = Match->GetRoom()->GetData();
		if ((Room.Phase != EHALRoomPhase::Open && Room.Phase != EHALRoomPhase::Countdown && Room.Phase != EHALRoomPhase::Playing)
			|| PC->WantsRoomMenu() || Room.Match.bComplete || PC->IsRoundSpectating() || PC->IsWatchingElimination()) { return; }
	}
	const auto* Health = Car->FindComponentByClass<UVehicleHealthComponent>();
	if (Health && Health->IsHealthReady() && Health->GetCurrentHP() <= 0.f) { return; }
	const auto* Body = Car->FindComponentByClass<UHALVehiclePresentationComponent>();
	const FBox Bounds = Body ? Body->GetVisibleVehicleBounds() : FBox(ForceInit);
	if (!Bounds.IsValid) { return; }

	// Use the visible body, including network smoothing and different body sizes. The tip stays upright in screen space.
	const FIntRect Rect = View.GetConstrainedViewRect();
	const FMatrix Projection = View.ComputeViewProjectionMatrix();
	FVector2D Center;
	if (!FSceneView::ProjectWorldToScreen(Bounds.GetCenter(), Rect, Projection, Center) || !Rect.Contains(Center.IntPoint())) { return; }
	double Top = Center.Y;
	double HalfWidth=0.;
	for (int32 I = 0; I < 8; ++I)
	{
		const FVector Corner(I & 1 ? Bounds.Max.X : Bounds.Min.X, I & 2 ? Bounds.Max.Y : Bounds.Min.Y, I & 4 ? Bounds.Max.Z : Bounds.Min.Z);
		FVector2D Screen;
		if (!FSceneView::ProjectWorldToScreen(Corner, Rect, Projection, Screen)) { return; }
		Top = FMath::Min(Top, Screen.Y);
		HalfWidth=FMath::Max(HalfWidth,FMath::Abs(Screen.X-Center.X));
	}
	const FIntRect PlayerRect = View.GetViewRect();
	LocalCarMarker = (FVector2D(Center.X, Top) - FVector2D(PlayerRect.Min)) / FVector2D(PlayerRect.Size());
	LocalBodyHalfSize=FVector2D(HalfWidth,Center.Y-Top)/FVector2D(PlayerRect.Size());
}

void UHALIncomingBallWidget::DrawLocalCarMarker(const FGeometry& Geometry, FSlateWindowElementList& Elements,
	int32 Layer, const FSlateResourceHandle& Resource) const
{
	const FVector2D Size = Geometry.GetLocalSize();
	const double Height = FMath::Clamp(Size.GetMin() * .021, 14., 26.);
	const FVector2D Tip = LocalCarMarker.GetValue() * Size - FVector2D(0., Height * .14);
	if (const auto* Shot=GetLocalPin())
	{
		// Occupy the YOU marker's slot while pinned. No text, second nameplate or
		// positional information about the attacker is exposed to the victim.
		const auto& Pin=Shot->GetState();
		const float Age=FMath::Max(0.f,float(Shot->ServerTime()-Pin.PhaseStart));
		const float Left=FMath::Max(0.f,Pin.Config->FuseSeconds-Age);
		const float Pulse=Pin.Config->FusePulse(Left);
		const float Pop=1.f-FMath::SmoothStep(.04f,.29f,Age);
		const double R=Height*(1.53+.24*Pop+.08*Pulse);
		const FVector2D Center=Tip-FVector2D(0,R*.67);
		const FLinearColor Red(1.f,.035f+.18f*Pulse,.025f,.86f+.14f*Pulse);
		const FLinearColor Dark(.012f,.006f,.023f,.96f);
		const FLinearColor Edge(1.f,.71f+.2f*Pulse,.30f);
		auto Stroke=[&](TArray<FVector2D> Points,FLinearColor Color,float Width)
		{
			FSlateDrawElement::MakeLines(Elements,Layer,Geometry.ToPaintGeometry(),Points,ESlateDrawEffect::None,Dark,true,Width+2.5f);
			FSlateDrawElement::MakeLines(Elements,Layer+1,Geometry.ToPaintGeometry(),Points,ESlateDrawEffect::None,Color,true,Width);
		};
		const FVector2D Half=LocalBodyHalfSize*Size;
		for (double Sign : {-1.,1.})
		{
			const FVector2D Corner=Tip+FVector2D(Sign*(Half.X+5.),Half.Y*2.+5.);
			Stroke({Corner-FVector2D(Sign*R*.46,0),Corner,Corner-FVector2D(0,R*.46)},Red,Height*.14f);
			Stroke({Center+FVector2D(0,-.18)*R,Center+FVector2D(.17*Sign,-.025)*R,
				Center+FVector2D(.79*Sign,-.27)*R,Center+FVector2D(.47*Sign,.13)*R,
				Center+FVector2D(.38*Sign,.12)*R,Center+FVector2D(.33*Sign,.26)*R,
				Center+FVector2D(.18*Sign,.22)*R,Center+FVector2D(0,.46)*R},Edge,Height*.112f);
		}
		Stroke({Center+FVector2D(0,.04)*R,Center+FVector2D(0,.23)*R},Red,Height*.35f);
		constexpr int32 Segments=12;
		const int32 Lit=FMath::CeilToInt(Left/Pin.Config->FuseSeconds*Segments);
		for(int32 I=0; I<Segments; ++I)
		{
			auto At=[&](double K)
			{
				const double A=(K/Segments-.5)*2.20;
				return Center+FVector2D(FMath::Sin(A),.24-FMath::Cos(A))*R*1.29;
			};
			Stroke({At(I+.17),At(I+.83)},I<Lit?Red:FLinearColor(.15f,.12f,.17f),Height*.29f);
		}
		return;
	}
	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", FMath::RoundToInt(Height * .60));
	static const FString Label(TEXT("YOU"));
	const FVector2D TextSize = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Label, Font);
	const FVector2D PlateSize(TextSize.X + Height * .70, FMath::Max(Height, TextSize.Y));
	const FVector2D Origin = Tip - FVector2D(PlateSize.X * .5, PlateSize.Y + Height * .40);
	if (Origin.X < 0. || Origin.Y < 0. || Origin.X + PlateSize.X > Size.X) { return; }

	static const FLinearColor Ink(.014f, .020f, .035f, .92f);
	static const FLinearColor Ivory(1.f, .96f, .82f);
	TArray<FSlateVertex> Arrow;
	for (const FVector2D P : {FVector2D(-.32, -.46), FVector2D(.32, -.46), FVector2D::ZeroVector})
	{
		Arrow.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Geometry.GetAccumulatedRenderTransform(),
			FVector2f(Tip + P * Height), FVector2f(.5f), Ivory.ToFColor(true)));
	}
	static const TArray<SlateIndex> Indices{0, 1, 2};
	FSlateDrawElement::MakeCustomVerts(Elements, Layer, Resource, Arrow, Indices, nullptr, 0, 0);
	static const FSlateRoundedBoxBrush Plate(FLinearColor::White, 3.f, Ivory.CopyWithNewOpacity(.7f), 1.f);
	FSlateDrawElement::MakeBox(Elements, Layer+1, Geometry.ToPaintGeometry(PlateSize, FSlateLayoutTransform(Origin)),
		&Plate, ESlateDrawEffect::None, Ink);
	FSlateDrawElement::MakeText(Elements, Layer+2, Geometry.ToPaintGeometry(TextSize,
		FSlateLayoutTransform(Origin + (PlateSize - TextSize) * .5)), Label, Font, ESlateDrawEffect::None, FLinearColor::White);
}
