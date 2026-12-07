#include "HALHookDirectionPromptWidget.h"
#include "HALInputHintSubsystem.h"
#include "TestVehiclePawn.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedActionKeyMapping.h"
#include "EnhancedPlayerInput.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputModifiers.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SSpacer.h"

namespace
{
	struct FSteeringGlyphs
	{
		FKey Left, Right, Stick;
		int8 StickSign=1;
	};

	// The steering action is one-dimensional. Include mapping and action inversions
	// so a remapped key or inverted stick still acknowledges the physical input.
	float SteeringScale(const TArray<TObjectPtr<UInputModifier>>& Modifiers)
	{
		float Scale=1.f;
		for (const UInputModifier* Modifier : Modifiers)
		{
			if (const auto* Negate=Cast<UInputModifierNegate>(Modifier); Negate && Negate->bX) { Scale=-Scale; }
			if (const auto* Scalar=Cast<UInputModifierScalar>(Modifier)) { Scale*=Scalar->Scalar.X; }
		}
		return Scale;
	}

	FSteeringGlyphs MappedSteering(const UEnhancedPlayerInput& Input, const UInputAction& Action, bool bGamepad)
	{
		FSteeringGlyphs Glyphs;
		const float ActionScale=SteeringScale(Action.Modifiers);
		for (const FEnhancedActionKeyMapping& Mapping : Input.GetEnhancedActionMappingsView())
		{
			const FKey Key=Mapping.Key;
			if (Mapping.Action!=&Action || !Key.IsValid() || Key.IsGamepadKey()!=bGamepad) { continue; }
			const float Scale=SteeringScale(Mapping.Modifiers)*ActionScale;
			if (FMath::IsNearlyZero(Scale)) { continue; }
			if (Key==EKeys::Gamepad_LeftX || Key==EKeys::Gamepad_RightX)
			{
				Glyphs.Stick=Key;
				Glyphs.StickSign=Scale<0 ? -1 : 1;
				break;
			}
			if (!Key.IsAnalog())
			{
				FKey& Side=Scale<0 ? Glyphs.Left : Glyphs.Right;
				if (!Side.IsValid()) { Side=Key; }
			}
		}
		return Glyphs;
	}

	FText KeyLabel(FKey Key)
	{
		if (Key==EKeys::Left || Key==EKeys::Gamepad_DPad_Left) { return FText::FromString(TEXT("←")); }
		if (Key==EKeys::Right || Key==EKeys::Gamepad_DPad_Right) { return FText::FromString(TEXT("→")); }
		return Key.GetDisplayName(false);
	}

	bool PromptCenter(APlayerController& PC, const UPrimitiveComponent& Body, FVector2D Size, FVector2D& Out)
	{
		FVector2D Center;
		if (!UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(&PC,Body.Bounds.Origin,Center,true) ||
			Center.X<0 || Center.Y<0 || Center.X>Size.X || Center.Y>Size.Y) { return false; }
		const FBox Box=Body.GetLocalBounds().GetBox();
		double Top=Center.Y, Bottom=Center.Y;
		for (int32 I=0; I<8; ++I)
		{
			const FVector Corner(I&1 ? Box.Max.X : Box.Min.X,I&2 ? Box.Max.Y : Box.Min.Y,I&4 ? Box.Max.Z : Box.Min.Z);
			FVector2D Point;
			if (UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(&PC,Body.GetComponentTransform().TransformPosition(Corner),Point,true))
			{
				Top=FMath::Min(Top,Point.Y);
				Bottom=FMath::Max(Bottom,Point.Y);
			}
		}
		Out=FVector2D(FMath::Clamp(Center.X,43.,Size.X-43.),
			FMath::Clamp(Bottom+24.<Size.Y-16. ? Bottom+24. : Top-24.,16.,Size.Y-16.));
		return true;
	}
}

bool UHALHookDirectionPromptWidget::ShowAcceptedSide(int8 Side, double LocalTime)
{
	if (!AcceptedSide) { AcceptedSide=Side; ConfirmedAt=LocalTime; }
	return LocalTime-ConfirmedAt<.15;
}

TSharedRef<SWidget> UHALHookDirectionPromptWidget::RebuildWidget() { return SNew(SSpacer); }

int32 UHALHookDirectionPromptWidget::NativePaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Cull,
	FSlateWindowElementList& E, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
{
	const int32 Base=Super::NativePaint(Args,G,Cull,E,Layer,Style,bEnabled);
	auto* PC=GetOwningPlayer();
	const auto* Car=GetOwningPlayerPawn<ATestVehiclePawn>();
	const auto* Body=Car ? Cast<UPrimitiveComponent>(Car->GetRootComponent()) : nullptr;
	const auto* Input=PC ? Cast<UEnhancedPlayerInput>(PC->PlayerInput) : nullptr;
	if (!PC || !PC->GetLocalPlayer() || !Body || !Input || !Car->GetSteeringAction() || G.GetLocalSize().GetMin()<100) { return Base; }
	const auto* Hints=PC->GetLocalPlayer()->GetSubsystem<UHALInputHintSubsystem>();
	const bool Gamepad=Hints && Hints->GetCurrentInputDevice()==EHALInputHintDevice::Gamepad;
	FVector2D SideAxis(1,0);
	auto Glyphs=MappedSteering(*Input,*Car->GetSteeringAction(),Gamepad);
	FVector2D StickAxis;
	if (Gamepad && Car->GetScreenHookAxis(StickAxis))
	{
		Glyphs.Stick=EKeys::Gamepad_LeftX;
		Glyphs.StickSign=1;
		SideAxis=FVector2D(StickAxis.X,-StickAxis.Y);
	}
	if (!Glyphs.Stick.IsValid() && !Glyphs.Left.IsValid() && !Glyphs.Right.IsValid()) { return Base; }
	FVector2D Center;
	if (!PromptCenter(*PC,*Body,G.GetLocalSize(),Center)) { return Base; }

	static const FLinearColor Ivory(.99f,.91f,.75f), Amber(1.f,.49f,.10f), Ink(.015f,.022f,.038f,.72f);
	static const FSlateRoundedBoxBrush Keycap(Ink,5.f,Ivory,1.5f), ActiveKeycap(Ink,5.f,Amber,1.5f);
	static const FSlateRoundedBoxBrush StickCap(Ink,14.f,Ivory,1.5f);
	auto Box=[&](FVector2D C,FVector2D Extent,const FSlateBrush& Brush)
	{
		FSlateDrawElement::MakeBox(E,Base+1,G.ToPaintGeometry(Extent*2,FSlateLayoutTransform(C-Extent)),&Brush,
			ESlateDrawEffect::None,Brush.GetTint(Style));
	};
	auto Label=[&](FVector2D C,const FText& Text,FLinearColor Color)
	{
		FSlateFontInfo Font=FCoreStyle::GetDefaultFontStyle("Bold",13);
		const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		FVector2D Bounds=Measure->Measure(Text,Font);
		if (Bounds.X>22.) { Font.Size=FMath::Max(6,FMath::FloorToInt(Font.Size*22./Bounds.X)); Bounds=Measure->Measure(Text,Font); }
		FSlateDrawElement::MakeText(E,Base+2,G.ToPaintGeometry(FVector2D(1),FSlateLayoutTransform(C-Bounds*.5)),Text,Font,ESlateDrawEffect::None,Color);
	};
	if (Glyphs.Stick.IsValid())
	{
		// Lower rim and raised thumb cap form the silhouette of the physical stick.
		TArray<FVector2f> Rim;
		for (int32 I=0; I<=24; ++I)
		{
			const float A=UE_TWO_PI*I/24.f;
			Rim.Emplace(Center.X+19.*FMath::Cos(A),Center.Y+4.+9.*FMath::Sin(A));
		}
		FSlateDrawElement::MakeLines(E,Base,G.ToPaintGeometry(),Rim,ESlateDrawEffect::None,Ivory,true,1.4f);
		const FVector2D Cap=Center+SideAxis*(AcceptedSide*Glyphs.StickSign*2.)+FVector2D(0,-3.);
		Box(Cap,FVector2D(13,12),StickCap);
		Label(Cap,FText::FromString(Glyphs.Stick==EKeys::Gamepad_LeftX ? TEXT("L") : TEXT("R")),Ivory);
		for (int8 Side : {-1,1})
		{
			const FVector2f Direction(SideAxis*Side);
			const FVector2f Across(-Direction.Y,Direction.X);
			const FVector2f Tip=FVector2f(Center)+Direction*27.f;
			TArray<FVector2f> Chevron{Tip-Direction*4.f-Across*4.f,Tip,Tip-Direction*4.f+Across*4.f};
			FSlateDrawElement::MakeLines(E,Base+2,G.ToPaintGeometry(),Chevron,ESlateDrawEffect::None,
				AcceptedSide==Side*Glyphs.StickSign ? Amber : Ivory,true,2.f);
		}
	}
	else
	{
		for (int8 Side : {-1,1})
		{
			const FKey Key=Side<0 ? Glyphs.Left : Glyphs.Right;
			if (!Key.IsValid()) { continue; }
			const bool Active=AcceptedSide==Side;
			const FVector2D C=Center+FVector2D(Side*20,0);
			Box(C,FVector2D(14,13),Active ? ActiveKeycap : Keycap);
			Label(C,KeyLabel(Key),Active ? Amber : Ivory);
		}
	}
	return Base+2;
}
