#include "SHALDriveTuner.h"
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "HALDriveTuningSession.h"
#include "../HALDrivingControls.h"
#include "../HALPlayerController.h"
#include "../VehicleDefinition.h"
#include "Brushes/SlateColorBrush.h"
#include "GameFramework/Pawn.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	using K = EHALDriveKnob;
	const FLinearColor Mint(.42f,.94f,.81f);
	const FLinearColor Night(.025f,.047f,.075f,.82f);
	const FLinearColor Ink(.014f,.045f,.054f);
	const FLinearColor ButtonSurface(.062f,.091f,.12f);
	FText Text(const FString& S) { return FText::FromString(S); }
	const FButtonStyle& ButtonStyle()
	{
		static const FButtonStyle Style = FButtonStyle()
			.SetNormal(FSlateColorBrush(FLinearColor::White))
			.SetHovered(FSlateColorBrush(FLinearColor(.85f,.95f,1.f)))
			.SetPressed(FSlateColorBrush(FLinearColor(.68f,.82f,.83f)))
			.SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
		return Style;
	}

	class SDriveTuner : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDriveTuner) {} SLATE_END_ARGS()
		void Construct(const FArguments&, AHALPlayerController* PC, TSharedRef<FHALDriveTuningSession> InSession)
		{
			Controller=PC; Session=InSession;
			auto Basic = SNew(SVerticalBox);
			Basic->AddSlot().AutoHeight().Padding(0,0,0,4)
			[SNew(SButton).Tag(TEXT("Drive.InputMode")).HAlign(HAlign_Center)
				.IsEnabled_Lambda([this]
				{
					const auto* Driving = UHALDrivingControls::For(Controller.Get());
					return Driving && Driving->CanChangeMode();
				})
				.Text_Lambda([this]
				{
					auto* Driving=UHALDrivingControls::For(Controller.Get());
					const FString Mode = Driving && Driving->UsesScreenDriving() ? TEXT("手柄驾驶　屏幕方向") : TEXT("手柄驾驶　方向盘");
					return FText::FromString(Driving && !Driving->CanChangeMode() ? Mode + TEXT("（比赛锁定）") : Mode);
				})
				.OnClicked_Lambda([this]
				{
					if (auto* Driving=UHALDrivingControls::For(Controller.Get())) { Driving->Toggle(); }
					return FReply::Handled();
				})];
			AddHeading(Basic,TEXT("直线"));
			for (K Knob : {K::Acceleration,K::Speed,K::Brake}) { AddKnob(Basic,Knob); }
			AddHeading(Basic,TEXT("过弯"));
			for (K Knob : {K::Steering,K::Grip,K::Drift}) { AddKnob(Basic,Knob); }
			auto Advanced = SNew(SVerticalBox);
			AddGroup(Advanced,TEXT("高速转向"),TEXT("HighSpeed"),{K::FadeStart,K::FastSteering},true);
			AddGroup(Advanced,TEXT("车头收稳"),TEXT("Settle"),{K::YawDamping,K::DriftDamping},true);
			AddGroup(Advanced,TEXT("滑行阻力"),TEXT("Coast"),{K::Coast},true);
			AddGroup(Advanced,TEXT("低速掉头"),TEXT("Pivot"),{K::FullSteering,K::Pivot},false);
			AddGroup(Advanced,TEXT("大侧滑抓地上限"),TEXT("GripCap"),{K::GripCap},false);
			auto Body = SNew(SVerticalBox);
			Body->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Text(Text(TEXT("驾驶手感"))).Font(FCoreStyle::GetDefaultFontStyle("Bold",15))]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Text(Text(Session->Source()->GetName())).Font(FCoreStyle::GetDefaultFontStyle("Regular",9))]];
			auto Compare = SNew(SHorizontalBox);
			AddButton(Compare,TEXT("A 原车 DA"),TEXT("Drive.A"),[this]{ Controller->SelectDrivingTrial(false); },[this]{ return !Session->IsTrial(); });
			AddButton(Compare,TEXT("B 试调"),TEXT("Drive.B"),[this]{ Controller->SelectDrivingTrial(true); },[this]{ return Session->IsTrial(); });
			Body->AddSlot().AutoHeight().Padding(0,5)[Compare];
			auto Tabs = SNew(SHorizontalBox);
			AddButton(Tabs,TEXT("基础"),TEXT("Drive.Basic"),[this]{ bAdvanced=false; },[this]{ return !bAdvanced; });
			AddButton(Tabs,TEXT("进阶"),TEXT("Drive.Advanced"),[this]{ bAdvanced=true; },[this]{ return bAdvanced; });
			Body->AddSlot().AutoHeight()[Tabs];
			Body->AddSlot().FillHeight(1).Padding(0,4)[SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]{ return bAdvanced ? 1 : 0; })
				+SWidgetSwitcher::Slot()[SNew(SScrollBox)+SScrollBox::Slot()[Basic]]
				+SWidgetSwitcher::Slot()[SNew(SScrollBox)+SScrollBox::Slot()[Advanced]]];
			Body->AddSlot().AutoHeight()[SNew(STextBlock).Tag(TEXT("Drive.Status")).AutoWrapText(true).ColorAndOpacity(Mint)
				.Text_Lambda([this]{ return Text(Controller->GetDrivingTunerMessage().IsEmpty() ? FString(TEXT("基础页 100% 为当前车型原值")) : Controller->GetDrivingTunerMessage()); })];
			auto Footer=SNew(SHorizontalBox);
			Footer->AddSlot().FillWidth(1).Padding(0,0,2,0)[SNew(SButton).Tag(TEXT("Drive.Save")).HAlign(HAlign_Center)
				.Text(Text(TEXT("写回车型 DA")))
#if WITH_EDITOR
				.IsEnabled_Lambda([this]{ return Session->IsTrial() && Session->HasEdits(); })
#else
				.IsEnabled(false).ToolTipText(Text(TEXT("在 PIE 或本地 Editor -game 窗口写回 DA")))
#endif
				.OnClicked_Lambda([this]{ Controller->SaveDrivingTrial(); return FReply::Handled(); })];
			AddButton(Footer,TEXT("F6 试车"),TEXT("Drive.Fold"),[this]{ Controller->HALDriveTuner(); });
			Body->AddSlot().AutoHeight().Padding(0,4,0,0)[Footer];

			auto Compact = SNew(SVerticalBox);
			auto Shortcuts = SNew(SHorizontalBox);
			Shortcuts->AddSlot().AutoWidth()[SNew(SButton).Tag(TEXT("Drive.QuickAB"))
				.Text_Lambda([this]{ return Text(Session->IsTrial()?TEXT("F5   B 试调"):TEXT("F5   A 原车")); })
				.OnClicked_Lambda([this]{ Controller->HALDriveCompare(); return FReply::Handled(); })];
			AddButton(Shortcuts,TEXT("F6 调参"),TEXT("Drive.Open"),[this]{ Controller->HALDriveTuner(); });
			Compact->AddSlot().AutoHeight()[Shortcuts];
			Compact->AddSlot().AutoHeight().Padding(2,2)[SNew(STextBlock).Text(this,&SDriveTuner::Telemetry)];
			SetVisibility(TAttribute<EVisibility>::CreateLambda([this]{ return Editing() ? EVisibility::Visible : EVisibility::SelfHitTestInvisible; }));
			ChildSlot[SNew(SConstraintCanvas)
				+SConstraintCanvas::Slot().Anchors(FAnchors(.65f,.12f,.986f,.87f)).Offset(FMargin(0))
				[SNew(SBorder).Tag(TEXT("Drive.Panel")).Padding(14).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Night)
				 .Visibility_Lambda([this]{ return Editing()?EVisibility::Visible:EVisibility::Collapsed; })[SNew(SDPIScaler).DPIScale(1.42f)[Body]]]
				+SConstraintCanvas::Slot().Anchors(FAnchors(.986f,.62f)).Alignment(FVector2D(1,.5)).AutoSize(true).Offset(FMargin(0))
				[SNew(SBorder).Tag(TEXT("Drive.Compact")).Padding(4).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Night)
				 .Visibility_Lambda([this]{ return Editing()?EVisibility::Collapsed:EVisibility::Visible; })[SNew(SDPIScaler).DPIScale(1.28f)[Compact]]]];
		}
		bool SupportsKeyboardFocus() const override { return true; }
		FReply OnPreviewKeyDown(const FGeometry& G,const FKeyEvent& E) override
		{
			if (E.GetKey()==EKeys::F6 || E.GetKey()==EKeys::F5 || (Editing() && E.GetKey()==EKeys::Escape))
			{
				if (!E.IsRepeat() && Controller.IsValid())
				{
					if (E.GetKey()==EKeys::F5) { Controller->HALDriveCompare(); } else { Controller->HALDriveTuner(); }
				}
				return FReply::Handled();
			}
			return SCompoundWidget::OnPreviewKeyDown(G,E);
		}
		FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E) override
		{
			return Editing() ? FReply::Handled().SetUserFocus(SharedThis(this)) : SCompoundWidget::OnMouseButtonDown(G,E);
		}
	private:
		bool Editing() const { return Controller.IsValid() && Controller->IsDriveTunerEditing(); }
		FText Telemetry() const
		{
			const APawn* Pawn=Controller.IsValid()?Controller->GetPawn():nullptr;
			if (!Pawn) { return FText::GetEmpty(); }
			const FVector V = Pawn->GetVelocity();
			const float Speed=V.Size2D();
			const FVector Forward=Pawn->GetActorForwardVector().GetSafeNormal2D();
			const FVector Right=FVector::CrossProduct(FVector::UpVector,Forward);
			const FString Slip=Speed<50.f || Forward.IsNearlyZero() ? TEXT("—") : FString::Printf(TEXT("%.0f°"),
				FMath::RadiansToDegrees(FMath::Atan2(V.Dot(Right),FMath::Abs(V.Dot(Forward)))));
			return Text(FString::Printf(TEXT("%.0f km/h   ·   侧滑 %s"),Speed*.036f,*Slip));
		}
		void AddButton(const TSharedRef<SHorizontalBox>& Row,const TCHAR* Label,const TCHAR* ControlTag,TFunction<void()> Click,TFunction<bool()> Selected={})
		{
			Row->AddSlot().FillWidth(1).Padding(1,0)[SNew(SButton).Tag(FName(ControlTag)).HAlign(HAlign_Center)
				.ButtonStyle(&ButtonStyle()).ContentPadding(FMargin(4,3)).Text(Text(Label))
				.ForegroundColor_Lambda([Selected]{ return FSlateColor(Selected && Selected() ? Ink : FLinearColor::White); })
				.ButtonColorAndOpacity_Lambda([Selected]{ return Selected && Selected() ? Mint : ButtonSurface; })
				.OnClicked_Lambda([Click]{ Click(); return FReply::Handled(); })];
		}
		void AddHeading(const TSharedRef<SVerticalBox>& Box,const TCHAR* Label)
		{
			Box->AddSlot().AutoHeight().Padding(1,3)[SNew(STextBlock).ColorAndOpacity(Mint).Text(Text(Label))];
		}
		void AddGroup(const TSharedRef<SVerticalBox>& Box,const TCHAR* Label,const TCHAR* GroupTag,std::initializer_list<K> Knobs,bool bExpanded)
		{
			auto Children=SNew(SVerticalBox);
			for (K Knob : Knobs) { AddKnob(Children,Knob); }
			Box->AddSlot().AutoHeight().Padding(0,1)[SNew(SExpandableArea).Tag(FName(*FString::Printf(TEXT("Drive.Group.%s"),GroupTag)))
				.InitiallyCollapsed(!bExpanded).AreaTitle(Text(Label)).Padding(FMargin(4,1)).HeaderPadding(FMargin(3))
				.BorderBackgroundColor(FLinearColor(.06f,.09f,.12f,.8f)).BodyContent()[Children]];
		}
		void AddKnob(const TSharedRef<SVerticalBox>& Box,K Knob)
		{
			const auto& S=FHALDriveTuningSession::Spec(Knob);
			const auto Edit = [this,Knob](float Value)
			{
				if (Controller.IsValid() && Session->Edit(Knob,Value)) { Controller->QueueDrivingTrial(false); }
			};
			auto Row = SNew(SHorizontalBox);
			Row->AddSlot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text_Lambda([this,Knob]{
					const auto& Spec=FHALDriveTuningSession::Spec(Knob);
					if (Knob==K::Speed) { return Text(FString::Printf(TEXT("%s · %.0f km/h"),Spec.Label,Session->Active().Get(Spec.Field,0)*.036f)); }
					return Text(Spec.Label);
				})];
			Row->AddSlot().AutoWidth()[SNew(SBox).WidthOverride(57)[SNew(SSpinBox<float>)
					.Tag(FName(*FString::Printf(TEXT("Drive.Knob.%d"),int32(Knob)))).Delta(S.Step).MinValue(S.Min)
					.MaxValue_Lambda([this,Knob]{ return TOptional<float>(Session->Maximum(Knob)); })
					.MaxFractionalDigits(Knob==K::FullSteering ? 3 : 2)
					.Value_Lambda([this,Knob]{ return Session->Read(Knob); })
					.IsEnabled_Lambda([this]{ return Session->IsTrial(); })
					.OnValueChanged_Lambda(Edit)]];
			Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3,0)[SNew(STextBlock).Text(Text(S.Unit))];
			Box->AddSlot().AutoHeight().Padding(0,3,0,0)[Row];
			Box->AddSlot().AutoHeight().Padding(0,1,0,3)[SNew(SSlider)
				.IsFocusable(false).IndentHandle(true).SliderHandleColor(Mint)
				.IsEnabled_Lambda([this]{ return Session->IsTrial(); })
				.Value_Lambda([this,Knob]{
					const float Min=Session->Spec(Knob).Min;
					return (Session->Read(Knob)-Min)/(Session->Maximum(Knob)-Min);
				})
				.OnValueChanged_Lambda([this,Knob,Edit](float Fraction){
					const auto& Spec=Session->Spec(Knob);
					Edit(FMath::GridSnap(FMath::Lerp(Spec.Min,Session->Maximum(Knob),Fraction),Spec.Step));
				})];
		}
		TWeakObjectPtr<AHALPlayerController> Controller;
		TSharedPtr<FHALDriveTuningSession> Session;
		bool bAdvanced=false;
	};
}

TSharedRef<SWidget> HALDrivingTuning::MakePanel(AHALPlayerController& Controller,TSharedRef<FHALDriveTuningSession> Session)
{
	return SNew(SDriveTuner,&Controller,Session);
}
#endif
