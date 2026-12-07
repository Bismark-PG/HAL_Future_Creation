#include "SHALCameraTuner.h"
#if WITH_EDITOR
#include "HALCameraPreviewScene.h"
#include "HALCameraTuningSession.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "RHI.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	const FLinearColor Aqua(.20f, .85f, .76f);
	const FLinearColor Amber(1.f, .68f, .25f);
	FText Txt(const TCHAR* Text) { return FText::FromString(Text); }

	class SCameraFrames : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCameraFrames) {} SLATE_END_ARGS()
		void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
		const FHALCameraFrame* Frame = nullptr;
		bool bShow = true;
		FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
		int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out,
			int32 Layer, const FWidgetStyle&, bool) const override
		{
			if (!bShow || !Frame || !Frame->bValid) { return Layer; }
			const FVector2D Size = G.GetLocalSize();
			auto Rect = [&](FVector2D Fraction, FLinearColor Color)
			{
				const FVector2D A = Size * (.5 * (FVector2D(1,1) - Fraction)), B = Size - A;
				TArray<FVector2f> Lines{FVector2f(A), FVector2f(B.X, A.Y), FVector2f(B), FVector2f(A.X, B.Y), FVector2f(A)};
				FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), Lines, ESlateDrawEffect::None, Color, true, 1.5f);
			};
			Rect(Frame->SoftSize, Aqua.CopyWithNewOpacity(.72f));
			Rect(Frame->HardSize, Amber.CopyWithNewOpacity(.75f));
			return Layer + 1;
		}
	};

	class SCameraTuner : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCameraTuner) {} SLATE_END_ARGS()
		void Construct(const FArguments&, UHALCameraConfig* Source, const UVehicleDefinition* OwnVehicle,
			TAttribute<FVector2D> Size, FSimpleDelegate OnClose)
		{
			GameSize = MoveTemp(Size);
			Close = MoveTemp(OnClose);
			if (!Source)
			{
				ChildSlot[SNew(SBorder)[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(Txt(TEXT("当前车辆没有配置相机 DA。")))]
					+ SVerticalBox::Slot().AutoHeight()[Button(TEXT("关闭"), [this]{ Close.ExecuteIfBound(); })]]];
				return;
			}
			Session = MakeUnique<FHALCameraTuningSession>(Source);
			if (!GUsingNullRHI) { Preview = MakeUnique<FHALCameraPreviewScene>(OwnVehicle); }
			SAssignNew(Guides, SCameraFrames);
			Guides->Frame = &Replay.View();
			auto Left = SNew(SVerticalBox);
			Left->AddSlot().AutoHeight().Padding(0,0,0,8)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,12,0)
				[SNew(STextBlock).Text(Txt(TEXT("相机调试"))).Font(FCoreStyle::GetDefaultFontStyle("Bold", 15))]
				+ SHorizontalBox::Slot().FillWidth(1)
				[SAssignNew(Presets, SComboButton).Tag(TEXT("CameraTuner.Presets")).Method(EPopupMethod::UseCurrentWindow).OnGetMenuContent(this, &SCameraTuner::PresetMenu)
					.ButtonContent()[SNew(STextBlock).Text_Lambda([this]{ return Txt(FHALCameraRehearsal::Name(Preset)); })]]];
			Left->AddSlot().FillHeight(1)
			[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.012f,.019f,.03f)).Padding(0)
				[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SBox)
					.WidthOverride(1000.f).HeightOverride_Lambda([this]{ return FOptionalSize(1000.f / DisplayAspect()); })
					[SNew(SOverlay)
						+ SOverlay::Slot()[SNew(SImage).Tag(TEXT("CameraTuner.Scene")).Image(Preview ? Preview->Image() : nullptr)]
						+ SOverlay::Slot()[Guides.ToSharedRef()]]]]];
			Left->AddSlot().AutoHeight().Padding(0,7,0,2)[SNew(STextBlock)
				.Text_Lambda([this]{ return Txt(FHALCameraRehearsal::Cue(Preset)); }).AutoWrapText(true)];
			Left->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0,0,8,0)
				[SNew(SSlider).Value_Lambda([this]{ return float(Position) / FHALCameraRehearsal::LastFrame; })
					.OnMouseCaptureBegin_Lambda([this]{ bPlaying = false; })
					.OnValueChanged_Lambda([this](float T){ bPlaying = false; FractionalFrames = 0; Position = FMath::RoundToInt(T * FHALCameraRehearsal::LastFrame); Refresh(); })]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(STextBlock).Tag(TEXT("CameraTuner.Time")).Text_Lambda([this]{
					return FText::FromString(FString::Printf(TEXT("%.2f / 8 s"), float(Position) / FHALCameraRehearsal::FramesPerSecond)); })]];
			Left->AddSlot().AutoHeight().Padding(0,5,0,0)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Tag(TEXT("CameraTuner.Play")).Text_Lambda([this]{ return Txt(bPlaying ? TEXT("定格") : TEXT("循环播放")); })
					.OnClicked_Lambda([this]{ bPlaying = !bPlaying; return FReply::Handled(); })]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4,0)[Button(TEXT("回到起点"), [this]{ Position = 0; FractionalFrames = 0; Refresh(true); })]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Tag(TEXT("CameraTuner.Compare")).ButtonColorAndOpacity_Lambda([this]{ return bCurrent ? Amber : Aqua; })
					.Text_Lambda([this]{ return Txt(bCurrent ? TEXT("A 当前 DA → 看试调") : TEXT("B 试调 → 看当前 DA")); })
					.OnClicked_Lambda([this]{ bCurrent = !bCurrent; Refresh(true); return FReply::Handled(); })]];
			Left->AddSlot().AutoHeight().Padding(0,6,0,0)[SNew(SCheckBox).IsChecked(ECheckBoxState::Checked)
				.OnCheckStateChanged_Lambda([this](ECheckBoxState V){ Guides->bShow = V == ECheckBoxState::Checked; Guides->Invalidate(EInvalidateWidgetReason::Paint); })
				[SNew(STextBlock).Text(Txt(TEXT("本车构图框 · 青色软框 / 琥珀色硬框")))]];

			auto Right = SNew(SVerticalBox);
			Right->AddSlot().AutoHeight()[SNew(STextBlock).Text_Lambda([this]{ return Txt(bCurrent ? TEXT("当前 DA 参数") : TEXT("试调参数")); })
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))];
			Right->AddSlot().AutoHeight().Padding(0,2,0,6)[SNew(STextBlock).Text(FText::FromString(Source->GetName()))
				.ToolTipText(FText::FromString(Source->GetPathName())).ColorAndOpacity(FLinearColor(.6f,.72f,.8f))];
			auto Scroll = SNew(SScrollBox);
			Right->AddSlot().FillHeight(1)[Scroll];
			for (const TCHAR* Group : {TEXT("构图"), TEXT("驾驶前视"), TEXT("目标"), TEXT("跟随"), TEXT("观察")})
			{
				auto Rows = SNew(SVerticalBox);
				for (const auto& Field : FHALCameraTuningSession::Fields())
				{
					if (FCString::Strcmp(Group, Field.Group) != 0) { continue; }
					AddRow(Rows, Field);
				}
				Scroll->AddSlot().Padding(0,1)[SNew(SExpandableArea).InitiallyCollapsed(FCString::Strcmp(Group,TEXT("构图")) != 0)
					.HeaderContent()[SNew(STextBlock).Text(Txt(Group)).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))]
					.BodyContent()[Rows]];
			}
			Right->AddSlot().AutoHeight().Padding(0,5)[SNew(STextBlock).Tag(TEXT("CameraTuner.Status")).AutoWrapText(true).ColorAndOpacity(Amber)
				.Text_Lambda([this]{ return FText::FromString(Message.IsEmpty() ? (Session->HasEdits() ? TEXT("试调尚未写回") : TEXT("试调值与 DA 一致")) : Message); })];
			auto SaveButton = Button(TEXT("写回 DA"), [this]{ Session->Save(Message); Refresh(true); });
			SaveButton->SetEnabled(TAttribute<bool>::CreateLambda([this]{ return bValidTrial && Session->HasEdits(); }));
			Right->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[SaveButton]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4,0)[Button(TEXT("放弃试调"), [this]{ Session->Discard(); bCurrent = false; Message.Reset(); Refresh(true); })]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("关闭"), [this]{ Close.ExecuteIfBound(); })]];
			ChildSlot[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.026f,.035f,.055f))
				.Padding(12)[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1).Padding(0,0,12,0)[Left]
					+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(258)[Right]]]];
			Refresh(true);
		}

		bool SupportsKeyboardFocus() const override { return true; }
		FReply OnPreviewKeyDown(const FGeometry& G, const FKeyEvent& E) override
		{
			if (E.GetKey() == EKeys::F7 && Close.IsBound())
			{
				if (!E.IsRepeat()) { Close.Execute(); }
				return FReply::Handled();
			}
			return SCompoundWidget::OnPreviewKeyDown(G, E);
		}
		void Tick(const FGeometry& G, double Now, float Dt) override
		{
			SCompoundWidget::Tick(G, Now, Dt);
			if (!Session) { return; }
			const bool bResized = ViewSize() != LastSize;
			if (bPlaying)
			{
				FractionalFrames += double(Dt) * FHALCameraRehearsal::FramesPerSecond;
				const int32 Advance = FMath::FloorToInt(FractionalFrames);
				FractionalFrames -= Advance;
				if (Advance > 0)
				{
					Position = (Position + Advance) % (FHALCameraRehearsal::LastFrame + 1);
					Refresh(); return;
				}
			}
			if (bResized) { Refresh(); }
		}

	private:
		TSharedRef<SButton> Button(const TCHAR* Label, TFunction<void()> Action)
		{
			return SNew(SButton).Tag(FName(Label)).Text(Txt(Label)).OnClicked_Lambda([Action = MoveTemp(Action)]{ Action(); return FReply::Handled(); });
		}
		TSharedRef<SWidget> PresetMenu()
		{
			auto List = SNew(SVerticalBox);
			for (int32 I = 0; I < int32(EHALCameraPreset::Count); ++I)
			{
				const auto Choice = EHALCameraPreset(I);
				List->AddSlot().AutoHeight()[Button(FHALCameraRehearsal::Name(Choice), [this, Choice]{
					Presets->SetIsOpen(false);
					Preset = Choice;
					const int32 KeyFrames[] = {150, 192, 252, 180, 250};
					Position = bPlaying ? 0 : KeyFrames[int32(Choice)];
					FractionalFrames = 0;
					Refresh(true);
				})];
			}
			return List;
		}
		void AddRow(const TSharedRef<SVerticalBox>& Rows, const FHALCameraField& Field)
		{
			const FHALCameraField* F = &Field;
			Rows->AddSlot().AutoHeight().Padding(0,1)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(Txt(F->Label))]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(78)
					[SNew(SSpinBox<double>).Tag(FName(F->Label)).MinValue(F->Min).MaxValue(F->Max).Delta(F->Step).MaxFractionalDigits(3)
						.IsEnabled_Lambda([this]{ return !bCurrent; })
						.Value_Lambda([this,F]{ return F->Read(bCurrent ? Session->Source() : Session->Trial()); })
						.OnValueChanged_Lambda([this,F](double Value){
							if (F->Read(Session->Trial()) == Value) { return; }
							F->Write(Session->Trial(), Value);
							bCurrent = false; Message.Reset(); Refresh(true);
						})]]];
		}
		FVector2D ViewSize() const
		{
			const FVector2D V = GameSize.Get(FVector2D(1920,1080));
			return V.GetMin() >= 1 ? V : FVector2D(1920,1080);
		}
		float DisplayAspect() const { return Replay.View().bValid ? Replay.View().View.AspectRatio : 16.f/9.f; }
		void Refresh(bool bRebuild = false)
		{
			LastSize = ViewSize();
			FString Error;
			bValidTrial = Session->Trial().Validate(Error);
			const auto& Settings = bCurrent ? Session->Source() : Session->Trial();
			if (!Settings.Validate(Error))
			{
				Message = TEXT("参数无效，预览停在上次有效构图。请检查前视全量车速是否高于起始车速，以及距离与软硬框的大小关系。");
				bPlaying = false;
				return;
			}
			Replay.Seek(Settings, Preset, Position, LastSize, bRebuild);
			if (Preview) { Preview->Draw(Replay); }
			Guides->Invalidate(EInvalidateWidgetReason::Paint);
		}
		TUniquePtr<FHALCameraTuningSession> Session;
		TUniquePtr<FHALCameraPreviewScene> Preview;
		FHALCameraRehearsal Replay;
		TSharedPtr<SCameraFrames> Guides;
		TSharedPtr<SComboButton> Presets;
		EHALCameraPreset Preset = EHALCameraPreset::EdgeTurn;
		TAttribute<FVector2D> GameSize;
		FVector2D LastSize = FVector2D::ZeroVector;
		FSimpleDelegate Close;
		FString Message;
		int32 Position = 150;
		double FractionalFrames = 0;
		bool bPlaying = false, bCurrent = false, bValidTrial = false;
	};
}

TSharedRef<SWidget> HALCameraTuning::MakePanel(UHALCameraConfig* Profile, const UVehicleDefinition* OwnVehicle,
	TAttribute<FVector2D> GameViewSize, FSimpleDelegate Close)
{
	return SNew(SCameraTuner, Profile, OwnVehicle, MoveTemp(GameViewSize), MoveTemp(Close));
}
UHALCameraConfig* HALCameraTuning::DefaultProfile() { return FHALCameraTuningSession::ProfileFor(nullptr); }
#endif
