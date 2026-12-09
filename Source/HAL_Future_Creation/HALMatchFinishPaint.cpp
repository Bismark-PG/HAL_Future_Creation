#include "HALMatchFinishWidget.h"
#include "Components/Button.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
	const FColor Cream(255,247,227), Gold(255,198,68), Violet(197,143,255), Ink(24,17,42), Muted(195,188,215);
	struct FArt
	{
		const FGeometry& G;
		FSlateWindowElementList& Out;
		int32 Layer;
		float Alpha=1.f;
		void Quad(FVector2f A,FVector2f B,FVector2f C,FVector2f D,FColor Left,FColor Right)
		{
			Left.A=FMath::RoundToInt(Left.A*Alpha); Right.A=FMath::RoundToInt(Right.A*Alpha);
			const auto Vertex=[this](FVector2f P,FColor Color)
			{ return FSlateVertex::Make<ESlateVertexRounding::Disabled>(G.GetAccumulatedRenderTransform(),P,FVector2f(.5f),Color); };
			TArray<FSlateVertex> V={Vertex(A,Left),Vertex(B,Right),Vertex(C,Right),Vertex(D,Left)};
			static const TArray<SlateIndex> Tri={0,1,2,0,2,3};
			const auto Resource=FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush"));
			FSlateDrawElement::MakeCustomVerts(Out,++Layer,Resource,V,Tri,nullptr,0,0);
		}
		void Band(float X,float Y,float W,float H,float Skew,FColor Left,FColor Right)
		{ Quad({X+Skew,Y},{X+W+Skew,Y},{X+W,Y+H},{X,Y+H},Left,Right); }
		void Text(FString Value,UFont* Font,int32 Size,float X,float Y,float Limit,FColor Color,bool Center=false)
		{
			if (Value.IsEmpty() || Limit<=0) { return; }
			auto Info=Font?FSlateFontInfo(Font,Size):FCoreStyle::GetDefaultFontStyle("Bold",Size);
			const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			auto Width=Measure->Measure(Value,Info).X;
			if (Width>Limit)
			{
				Info.Size=FMath::Max(Size*.73f,Size*Limit/Width);
				Width=Measure->Measure(Value,Info).X;
				if (Width>Limit)
				{
					const FString Ellipsis=TEXT("…");
					const int32 Cut=Measure->FindLastWholeCharacterIndexBeforeOffset(Value,Info,Limit-Measure->Measure(Ellipsis,Info).X);
					Value=Value.Left(FMath::Max(0,Cut+1))+Ellipsis;
					Width=Measure->Measure(Value,Info).X;
				}
			}
			auto Tint=FLinearColor(Color); Tint.A*=Alpha;
			const FVector2f Pos(X+(Center?(Limit-Width)*.5f:0.f),Y);
			FSlateDrawElement::MakeText(Out,++Layer,G.ToPaintGeometry(FVector2f(Limit,Size*2.f),FSlateLayoutTransform(Pos)),
				Value,Info,ESlateDrawEffect::None,Tint);
		}
		void Image(UObject* Object,float X,float Y,float W,float H)
		{
			if (!Object) { return; }
			FSlateBrush Brush; Brush.SetResourceObject(Object); Brush.ImageSize=FVector2f(W,H);
			if (const auto* Texture=Cast<UTexture2D>(Object))
			{
				const float Fit=FMath::Min(W/FMath::Max(1,Texture->GetSizeX()),H/FMath::Max(1,Texture->GetSizeY()));
				const float Width=Texture->GetSizeX()*Fit,Height=Texture->GetSizeY()*Fit;
				X+=(W-Width)*.5f; Y+=(H-Height)*.5f; W=Width; H=Height;
			}
			FSlateDrawElement::MakeBox(Out,++Layer,G.ToPaintGeometry(FVector2f(W,H),FSlateLayoutTransform(FVector2f(X,Y))),
				&Brush,ESlateDrawEffect::None,FLinearColor(1,1,1,Alpha));
		}
		// A softly lit patch under the turntable grounds the tyres against the arena floor.
		void Pool(FVector2f Center,FVector2f Radius,FColor Color)
		{
			const auto Vertex=[this](FVector2f P,FColor C)
			{ C.A=FMath::RoundToInt(C.A*Alpha); return FSlateVertex::Make<ESlateVertexRounding::Disabled>(G.GetAccumulatedRenderTransform(),P,FVector2f(.5f),C); };
			TArray<FSlateVertex> V; TArray<SlateIndex> Tri; V.Add(Vertex(Center,Color));
			Color.A=0;
			for (int32 I=0; I<=40; ++I)
			{
				const float T=I*2.f*UE_PI/40.f;
				V.Add(Vertex(Center+Radius*FVector2f(FMath::Cos(T),FMath::Sin(T)),Color));
				if (I) { Tri.Append({0,SlateIndex(I),SlateIndex(I+1)}); }
			}
			FSlateDrawElement::MakeCustomVerts(Out,++Layer,FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush")),V,Tri,nullptr,0,0);
		}
	};
	FString CarName(FName Id) { return Id.ToString().ToUpper().Replace(TEXT("_"),TEXT(" ")); }
}

int32 UHALMatchFinishWidget::NativePaint(const FPaintArgs& Args,const FGeometry& Geometry,const FSlateRect& Cull,
	FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle& Style,bool bEnabled) const
{
	Layer=Super::NativePaint(Args,Geometry,Cull,Out,Layer,Style,bEnabled);
	const auto& View=GetCachedRoomView();
	if (!View.Match.bComplete) { return Layer; }
	const float Age=Elapsed();
	const FVector2f Extent(Geometry.GetLocalSize());
	const float Scale=FMath::Min(Extent.X/1600.f,Extent.Y/900.f);
	if (Scale<=0.f) { return Layer; }
	const FVector2f Offset=(Extent-FVector2f(1600,900)*Scale)*.5f;
	const FGeometry Design=Geometry.MakeChild(FVector2f(1600,900),FSlateLayoutTransform(Scale,Offset));
	FArt Art{Design,Out,Layer};
	const auto& Rows=View.Match.RankedPlayers;
	const bool Timed=View.Match.Reason==EHALMatchEndReason::TimeExpired;
	const bool Aborted=View.Match.Reason==EHALMatchEndReason::Aborted;
	const float Reveal=FMath::SmoothStep(ChampionAt,ChampionAt+.35f,Age);
	const float Enter=FMath::SmoothStep(BannerAt,BannerAt+.16f,Age);
	Art.Alpha=FMath::SmoothStep(.15f,.65f,Age);
	const float MarginX=Offset.X/Scale, MarginY=Offset.Y/Scale;
	Art.Band(-MarginX,-MarginY,1600+2*MarginX,900+2*MarginY,0,{10,12,30,uint8(42+138*Reveal)},{14,13,32,uint8(55+182*Reveal)});
	if (Enter>0 && Reveal<1)
	{
		Art.Alpha=Enter*(1.f-Reveal);
		const float X=302-250*(1-Enter),Y=348;
		Art.Quad({X+65,Y+33},{X+1000,Y-15},{X+927,Y+126},{X,Y+172},{48,20,91,242},{94,41,144,245});
		Art.Quad({X+28,Y+31},{X+1038,Y-20},{X+935,Y-5},{X+10,Y+44},Gold,{255,162,52,38});
		Art.Quad({X-28,Y+170},{X+955,Y+119},{X+927,Y+127},{X-75,Y+180},{190,91,250,100},Violet);
		Art.Text(Timed?TEXT("TIME UP!"):Aborted?TEXT("NO CONTEST"):TEXT("FINISH!"),HeadlineFont,96,X+142,Y+1,710,Cream,true);
	}
	if (Reveal<=0) { return Art.Layer; }
	Art.Alpha=Reveal;
	Art.Band(-161,-10,178,270,164,{79,45,133,150},{123,75,175,154});
	Art.Band(-19,-4,22,130,79,{103,58,160,138},{103,58,160,138});
	Art.Pool({367,672},{499,183},{163,86,216,90});
	Art.Pool({399,718},{338,49},{246,162,66,118});
	Art.Pool({397,707},{289,29},{9,8,22,205});
	for (int32 I=0; I<14; ++I)
	{
		const float X=(I*431+43)%1540+15.f;
		const float Y=FMath::Fmod(I*137.f+Age*(I%3+1)*8.f,887.f);
		if (X>80 && X<1515 && Y>55 && Y<810) { continue; }
		const FColor Color=I%3?Violet:Gold; Art.Band(X,Y,10.f+(I%4)*2.f,6,5,Color,Color);
	}
	TArray<int32,TInlineAllocator<4>> Winners;
	for (int32 I=0; I<Rows.Num(); ++I) { if (Rows[I].bWinner) { Winners.Add(I); } }
	Art.Text(Winners.IsEmpty()?TEXT("NO CONTEST"):Winners.Num()>1?TEXT("JOINT WINNERS"):TEXT("WINNER"),HeadlineFont,
		Winners.Num()>1?85:116,64,22,734,Cream);
	Art.Quad({74,184},{727,169},{546,183},{58,205},Gold,{255,168,59,185});
	if (Winners.Num()==1)
	{
		const auto& P=Rows[Winners[0]];
		Art.Text(DriverLabel(P),HeadlineFont,69,90,207,520,Cream);
		Art.Band(602,237,154,40,14,Gold,Gold);
		Art.Text(CarName(P.VehicleId),LabelFont,24,609,235,146,Ink,true);
	}
	else if (!Winners.IsEmpty())
	{
		FString Names;
		for (int32 I:Winners) { if (!Names.IsEmpty()) { Names+=TEXT("  /  "); } Names+=DriverLabel(Rows[I]); }
		Art.Text(Names,HeadlineFont,45,68,225,710,Cream,true);
	}
	if (Portrait)
	{
		// The first use can request the UI shader permutation. Submit it during warm-up as well.
		if (!bPortraitReady) { Art.Alpha=.001f; }
		Art.Image(Portrait,6,269,840,525);
		Art.Alpha=Reveal;
	}
	if (!bPortraitReady) for (int32 J=0; J<Winners.Num(); ++J)
	{
		const int32 Columns=FMath::Min(2,Winners.Num()), NRows=FMath::DivideAndRoundUp(Winners.Num(),Columns);
		const int32 Count=FMath::Min(Columns,Winners.Num()-J/Columns*Columns);
		const float W=704.f/Columns,H=370.f/NRows;
		Art.Image(Icons.IsValidIndex(Winners[J])?Icons[Winners[J]].Get():nullptr,420-Count*W*.5f+(J%Columns)*W,346+(J/Columns)*H,W,H);
	}
	const float Board=FMath::SmoothStep(StandingsAt,ControlsAt,Age);
	if (!Board) { return Art.Layer; }
	Art.Alpha=Board;
	const float X=868+58*(1-Board);
	Art.Band(X+8,87,284,69,22,{93,52,136},{59,34,96});
	Art.Text(TEXT("最終順位"),JapaneseFont,36,X+38,88,246,Cream);
	Art.Band(X+308,107,12,36,13,Violet,Violet); Art.Band(X+329,107,10,36,13,Violet,Violet);
	Art.Band(X+353,140,310,3,2,{175,113,223},{105,68,147});
	const float Start=192+(4-Rows.Num())*28;
	for (int32 I=0; I<Rows.Num(); ++I)
	{
		const auto& P=Rows[I]; const bool Mine=P.Number==View.LocalNumber;
		const float Y=Start+I*125,H=106,W=652;
		const FColor Edge=P.bWinner?Gold:Mine?Violet:FColor(92,79,117);
		Art.Band(X,Y,W,H,25,Edge,Edge);
		Art.Band(X+2,Y+2,W-4,H-4,24,P.bWinner?FColor(51,38,47):FColor(43,32,67),FColor(23,22,43));
		Art.Band(X+1,Y+1,90,H-2,24,Edge,P.bWinner?FColor(255,215,96):Edge);
		Art.Text(FString::FromInt(P.FinalRank),HeadlineFont,62,X+12,Y+0,87,P.bWinner || Mine?Ink:Cream,true);
		if (Icons.IsValidIndex(I)) { Art.Image(Icons[I],X+107,Y+9,132,87); }
		Art.Band(X+250,Y+18,2,70,0,{207,193,217,140},{207,193,217,140});
		Art.Text(DriverLabel(P),HeadlineFont,39,X+271,Y+7,285,Cream);
		FString Sub=CarName(P.VehicleId);
		if (Timed && P.Life==EHALRoundLife::Alive) { Sub+=FString::Printf(TEXT("   /   %.0f HP"),P.HP); }
		if (P.Life==EHALRoundLife::Forfeited) { Sub+=TEXT("   /   DNF"); }
		Art.Text(Sub,LabelFont,20,X+273,Y+62,307,Muted);
		if (Mine)
		{
			Art.Band(X+552,Y+35,80,35,9,Violet,Violet);
			Art.Text(TEXT("YOU"),HeadlineFont,22,X+558,Y+34,67,Ink,true);
		}
		else if (P.bWinner)
		{
			Art.Quad({X+573,Y+55},{X+579,Y+49},{X+591,Y+60},{X+585,Y+67},Gold,Gold);
			Art.Quad({X+585,Y+67},{X+610,Y+38},{X+616,Y+44},{X+592,Y+73},Gold,Gold);
		}
	}
	if (Age>=ControlsAt && View.bHost)
	{
		const bool Hot=ReturnControl && (ReturnControl->IsHovered() || ReturnControl->HasAnyUserFocus());
		Art.Band(1150,777,358,72,22,Hot?Cream:Violet,Violet);
		Art.Band(1154,780,350,66,21,Hot?FColor(88,56,122):FColor(51,35,79),FColor(36,27,60));
		Art.Text(OnExitPreview.IsBound()?TEXT("テストに戻る"):TEXT("車両選択へ"),JapaneseFont,27,1170,788,321,Cream,true);
	}
	else if (!View.bHost) { Art.Text(TEXT("ホストの操作を待っています"),JapaneseFont,19,1052,803,464,Muted,true); }
	return Art.Layer;
}
