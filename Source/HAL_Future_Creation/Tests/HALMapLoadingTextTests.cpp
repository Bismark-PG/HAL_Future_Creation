#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "../HALMapLoadingTextWidget.h"
#include "../HALGameFlowWidgets.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALRoomComponent.h"
#include "../HALVehicleCatalog.h"
#include "HALWidgetExtensionTestAccess.h"
#include "AssetCompilingManager.h"
#include "Animation/MovieScene2DTransformSection.h"
#include "Animation/MovieScene2DTransformTrack.h"
#include "Animation/WidgetAnimation.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MoviePlayer.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "RHICommandList.h"
#include "Slate/SlateViewportProvider.h"
#include "MaterialShared.h"
#include "MovieScene.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ShaderCompiler.h"
#include "Slate/WidgetRenderer.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Styling/CoreStyle.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include <limits>
#include <atomic>

struct FHALMapLoadingTextTestAccess
{
	static void Layout(UHALMapLoadingTextWidget* W,UMaterial* Material)
	{
		W->RevealMaterial=Material;
		W->WidgetTree=NewObject<UWidgetTree>(W);
		auto* Tree=W->WidgetTree.Get();
		auto* Root=Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),TEXT("SB_Root"));
		Root->SetWidthOverride(610.25f); Root->SetHeightOverride(154.71f); Tree->RootWidget=Root;
		auto* Canvas=Tree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(),TEXT("CP_Root")); Root->SetContent(Canvas);
		auto* Ref=Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(),TEXT("TXT_MAPReference"));
		Ref->SetText(FText::FromString(TEXT("MAP"))); Ref->SetFont(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"),96));
		Ref->SetColorAndOpacity(FSlateColor(FLinearColor(1,0,.246201f,1))); Ref->SetVisibility(ESlateVisibility::Collapsed);
		Canvas->AddChildToCanvas(Ref)->SetSize(FVector2D(204,154.71));
		auto* Image=Tree->ConstructWidget<UImage>(UImage::StaticClass(),TEXT("IMG_MAP")); Image->SetRenderOpacity(0);
		Canvas->AddChildToCanvas(Image)->SetSize(FVector2D(204,154.71));
		auto* Clip=Tree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(),TEXT("CP_LoadingClip"));
		Clip->SetClipping(EWidgetClipping::ClipToBounds);
		auto* ClipSlot=Canvas->AddChildToCanvas(Clip); ClipSlot->SetPosition(FVector2D(205,0)); ClipSlot->SetSize(FVector2D(400,154.71));
		auto* Text=Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(),TEXT("TXT_LOADING"));
		Text->SetText(FText::FromString(TEXT("LOADING"))); Text->SetFont(Ref->GetFont());
		Text->SetColorAndOpacity(Ref->GetColorAndOpacity()); Clip->AddChildToCanvas(Text)->SetAutoSize(true);
	}
	static bool Prepare(UHALMapLoadingTextWidget* W) { return W->PreparePresentation(); }
	static UWidgetAnimation* Animation(UHALMapLoadingTextWidget* W) { return W->PlaybackAnimation; }
	static UMaterialInstanceDynamic* Material(UHALMapLoadingTextWidget* W) { return W->RevealInstance; }
	static FWidgetTransform FinalTransform(UHALMapLoadingTextWidget* W) { return W->LoadingFinalTransform; }
	static void FadeTiming(UHALMapLoadingTextWidget* W,float Hold,float Fade)
	{ W->CompletedHoldSeconds=Hold; W->FadeOutSeconds=Fade; }
	static float Hold(UHALMapLoadingTextWidget* W) { return W->CompletedHoldSeconds; }
	static void Hold(UHALMapLoadingTextWidget* W,float Seconds) { W->CompletedHoldSeconds=Seconds; }
	static void Progress(UHALMapLoadingTextWidget* W,float Value) { W->SetRevealProgress(Value); }
	static void Finish(UHALMapLoadingTextWidget* W)
	{ W->bRequestedActive=true; W->OnAnimationFinished_Implementation(W->PlaybackAnimation); }
	static void Restore(UHALMapLoadingTextWidget* W) { W->RestorePresentation(); }
};

namespace
{
	UMaterial* MapTestMaterial()
	{
		auto* Material=NewObject<UMaterial>(); Material->MaterialDomain=MD_UI; Material->BlendMode=BLEND_Translucent;
		auto* Parameter=NewObject<UMaterialExpressionScalarParameter>(Material); Parameter->ParameterName=TEXT("Progress");
		Material->GetExpressionCollection().AddExpression(Parameter); Material->GetEditorOnlyData()->Opacity.Connect(0,Parameter); Material->PostEditChange();
		return Material;
	}
	UMovieScene2DTransformSection* MapSlideSection(UHALMapLoadingTextWidget* Widget)
	{
		const UMovieScene* Scene=FHALMapLoadingTextTestAccess::Animation(Widget)->MovieScene;
		for (const auto& Binding:Scene->GetBindings())
		{ for (auto* Track:Binding.GetTracks()) if (auto* Slide=Cast<UMovieScene2DTransformTrack>(Track)) { return Cast<UMovieScene2DTransformSection>(Slide->GetAllSections()[0]); } }
		return nullptr;
	}
	UMovieSceneFloatSection* MapOpacitySection(UHALMapLoadingTextWidget* Widget)
	{
		const UMovieScene* Scene=FHALMapLoadingTextTestAccess::Animation(Widget)->MovieScene;
		for (const auto& Binding:Scene->GetBindings())
		{ for (auto* Track:Binding.GetTracks()) if (auto* Opacity=Cast<UMovieSceneFloatTrack>(Track))
			{ if (Opacity->GetPropertyName()==TEXT("RenderOpacity")) { return Cast<UMovieSceneFloatSection>(Opacity->GetAllSections()[0]); } } }
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMapLoadingCurvesTest,"HAL.FutureCreation.GameFlow.MapLoadingText.CurvesAndStyle",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMapLoadingCurvesTest::RunTest(const FString&)
{
	TStrongObjectPtr<UMaterial> Material(MapTestMaterial());
	TStrongObjectPtr<UHALMapLoadingTextWidget> Widget(NewObject<UHALMapLoadingTextWidget>());
	FHALMapLoadingTextTestAccess::Layout(Widget.Get(),Material.Get());
	const auto* OriginalText=CastChecked<UTextBlock>(Widget->GetWidgetFromName(TEXT("TXT_LOADING")));
	const FSlateFontInfo Font=OriginalText->GetFont(); const FWidgetTransform Transform=OriginalText->GetRenderTransform();
	if (!TestTrue(TEXT("Saved naming and clipping contract can prepare"),FHALMapLoadingTextTestAccess::Prepare(Widget.Get()))) { return false; }
	TestTrue(TEXT("LOADING keeps its font and size"),OriginalText->GetFont()==Font);
	auto* Slide=MapSlideSection(Widget.Get());
	if (!TestNotNull(TEXT("A real UMG horizontal transform section exists"),Slide)) { return false; }
	TestEqual(TEXT("Only horizontal translation is animated"),Slide->GetMask().GetChannels(),EMovieScene2DTransformChannel::TranslationX);
	float Start=0,Before=0,Middle=0,End=0;
	Slide->Translation[0].Evaluate(FFrameTime(0),Start);
	Slide->Translation[0].Evaluate(FFrameTime(1500),Before);
	Slide->Translation[0].Evaluate(FFrameTime(1755),Middle);
	Slide->Translation[0].Evaluate(FFrameTime(1980),End);
	TestTrue(TEXT("The entire word starts outside the left clipping edge"),Start<=-400.f);
	TestEqual(TEXT("LOADING waits until MAP is near completion"),Before,Start);
	TestTrue(TEXT("The cubic entrance decelerates toward its destination"),Middle>FMath::Lerp(Start,0.f,.5f) && Middle<0.f);
	TestEqual(TEXT("The final X matches the Designer"),End,float(Transform.Translation.X));
	auto* Opacity=MapOpacitySection(Widget.Get());
	if (!TestNotNull(TEXT("The whole text widget has one opacity section"),Opacity)) { return false; }
	float BeforeFade=0,HalfFade=0,Faded=1;
	Opacity->GetChannel().Evaluate(FFrameTime(1980),BeforeFade);
	Opacity->GetChannel().Evaluate(FFrameTime(2230),HalfFade);
	Opacity->GetChannel().Evaluate(FFrameTime(2480),Faded);
	TestEqual(TEXT("All text remains opaque until the entrance completes"),BeforeFade,1.f);
	TestTrue(TEXT("The default fade takes half a second"),FMath::IsNearlyEqual(HalfFade,.5f));
	TestEqual(TEXT("The opacity section ends fully transparent"),Faded,0.f);
	const UMovieScene* Scene=FHALMapLoadingTextTestAccess::Animation(Widget.Get())->MovieScene;
	TestTrue(TEXT("MAP and LOADING share one UMG sequence"),Scene->GetBindings().Num()==2);
	FHALMapLoadingTextTestAccess::Restore(Widget.Get());
	TestTrue(TEXT("Cleanup restores the Designer transform"),OriginalText->GetRenderTransform()==Transform);
	TestEqual(TEXT("Cleanup restores the placeholder's opacity"),CastChecked<UImage>(Widget->GetWidgetFromName(TEXT("IMG_MAP")))->GetRenderOpacity(),0.f);
	TStrongObjectPtr<UHALMapLoadingTextWidget> Held(NewObject<UHALMapLoadingTextWidget>());
	FHALMapLoadingTextTestAccess::Layout(Held.Get(),Material.Get()); Held->SetRenderOpacity(.8f);
	FHALMapLoadingTextTestAccess::FadeTiming(Held.Get(),.25f,.75f);
	if (!TestTrue(TEXT("Custom hold/fade timing can prepare"),FHALMapLoadingTextTestAccess::Prepare(Held.Get()))) { return false; }
	auto* HeldOpacity=MapOpacitySection(Held.Get());
	if (!TestNotNull(TEXT("Custom timing keeps the opacity section"),HeldOpacity)) { return false; }
	HeldOpacity->GetChannel().Evaluate(FFrameTime(2200),BeforeFade);
	HeldOpacity->GetChannel().Evaluate(FFrameTime(2605),HalfFade);
	HeldOpacity->GetChannel().Evaluate(FFrameTime(2980),Faded);
	TestEqual(TEXT("Configured hold preserves the original widget opacity"),BeforeFade,.8f);
	TestTrue(TEXT("Configured fade duration preserves the original opacity scale"),FMath::IsNearlyEqual(HalfFade,.4f));
	TestEqual(TEXT("Configured fade still ends fully transparent"),Faded,0.f);
	FHALMapLoadingTextTestAccess::Restore(Held.Get());
	TestEqual(TEXT("Cleanup preserves a non-default Designer opacity"),Held->GetRenderOpacity(),.8f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMapLoadingIsolationTest,"HAL.FutureCreation.GameFlow.MapLoadingText.IsolationAndReset",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMapLoadingIsolationTest::RunTest(const FString&)
{
	TStrongObjectPtr<UMaterial> Material(MapTestMaterial());
	TStrongObjectPtr<UHALMapLoadingTextWidget> A(NewObject<UHALMapLoadingTextWidget>()),B(NewObject<UHALMapLoadingTextWidget>());
	FHALMapLoadingTextTestAccess::Layout(A.Get(),Material.Get()); FHALMapLoadingTextTestAccess::Layout(B.Get(),Material.Get());
	A->SetRenderOpacity(.65f);
	if (!FHALMapLoadingTextTestAccess::Prepare(A.Get()) || !FHALMapLoadingTextTestAccess::Prepare(B.Get())) { return false; }
	TestNotEqual(TEXT("Each instance owns its material"),FHALMapLoadingTextTestAccess::Material(A.Get()),FHALMapLoadingTextTestAccess::Material(B.Get()));
	TestNotEqual(TEXT("Each instance owns its UMG animation"),FHALMapLoadingTextTestAccess::Animation(A.Get()),FHALMapLoadingTextTestAccess::Animation(B.Get()));
	FHALMapLoadingTextTestAccess::Progress(A.Get(),.5f);
	TestEqual(TEXT("Another loading instance keeps its own progress"),B->GetRevealProgress(),0.f);
	float Amount=0;
	FHALMapLoadingTextTestAccess::Material(A.Get())->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Progress")),Amount);
	TestEqual(TEXT("The animation setter updates the material"),Amount,.5f);
	FHALMapLoadingTextTestAccess::Finish(A.Get());
	TestEqual(TEXT("Natural completion retains the complete MAP"),A->GetRevealProgress(),1.f);
	TestEqual(TEXT("Natural completion keeps the entire text transparent"),A->GetRenderOpacity(),0.f);
	TestEqual(TEXT("Another loading instance keeps its opacity"),B->GetRenderOpacity(),1.f);
	A->SetMapLoadingActive(true);
	TestEqual(TEXT("Repeated active views do not restart a completed entrance"),A->GetRevealProgress(),1.f);
	TestEqual(TEXT("Repeated active views do not reveal faded text again"),A->GetRenderOpacity(),0.f);
	A->SetMapLoadingActive(false);
	TestEqual(TEXT("Leaving loading resets its reveal"),A->GetRevealProgress(),0.f);
	TestEqual(TEXT("Leaving loading restores the original widget opacity"),A->GetRenderOpacity(),.65f);
	FHALMapLoadingTextTestAccess::Progress(B.Get(),std::numeric_limits<float>::quiet_NaN());
	TestEqual(TEXT("Non-finite progress cannot corrupt material parameters"),B->GetRevealProgress(),0.f);
	FHALMapLoadingTextTestAccess::Restore(A.Get()); FHALMapLoadingTextTestAccess::Restore(B.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMapLoadingPlaybackTest,"HAL.FutureCreation.GameFlow.MapLoadingText.UMGPlayback",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMapLoadingPlaybackTest::RunTest(const FString&)
{
	TStrongObjectPtr<UGameInstance> GI(NewObject<UGameInstance>(GEngine)); GI->InitializeStandalone();
	auto* World=GI->GetWorld();
	{
		TStrongObjectPtr<UMaterial> Material(MapTestMaterial());
		TStrongObjectPtr<UHALMapLoadingTextWidget> Widget(CreateWidget<UHALMapLoadingTextWidget>(GI.Get(),UHALMapLoadingTextWidget::StaticClass()));
		FHALMapLoadingTextTestAccess::Layout(Widget.Get(),Material.Get());
		TSharedPtr<SWidget> Slate=Widget->TakeWidget();
		auto* Animation=FHALMapLoadingTextTestAccess::Animation(Widget.Get());
		if (TestNotNull(TEXT("Construct starts a standalone UMG animation"),Animation))
		{
			const auto Evaluate=[&](float Seconds)
			{
				Widget->PlayAnimation(Animation,Seconds,1,EUMGSequencePlayMode::Forward,1.f,false);
				Widget->FlushAnimations();
			};
			Evaluate(.9f);
			TestTrue(TEXT("UMG evaluates the root Progress track"),FMath::IsNearlyEqual(Widget->GetRevealProgress(),.5f,.01f));
			float Amount=0;
			FHALMapLoadingTextTestAccess::Material(Widget.Get())->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Progress")),Amount);
			TestTrue(TEXT("The evaluated property invokes the material setter"),FMath::IsNearlyEqual(Amount,.5f,.01f));
			auto* Text=CastChecked<UTextBlock>(Widget->GetWidgetFromName(TEXT("TXT_LOADING")));
			TestTrue(TEXT("LOADING is still behind the clipping edge halfway through MAP"),Text->GetRenderTransform().Translation.X<-399.);
			Evaluate(1.755f);
			TestTrue(TEXT("UMG evaluates the real horizontal entrance"),Text->GetRenderTransform().Translation.X>-200. && Text->GetRenderTransform().Translation.X<0.);
			TestEqual(TEXT("The entrance keeps the whole text opaque"),Widget->GetRenderOpacity(),1.f);
			Evaluate(2.23f);
			TestTrue(TEXT("UMG fades the whole text widget halfway"),FMath::IsNearlyEqual(Widget->GetRenderOpacity(),.5f,.01f));
			TestEqual(TEXT("The reveal remains complete while fading"),Widget->GetRevealProgress(),1.f);
			Evaluate(2.48f);
			TestTrue(TEXT("UMG reaches fully transparent text"),Widget->GetRenderOpacity()<.001f);
			Widget->SetMapLoadingActive(true);
			TestTrue(TEXT("A repeated active request preserves the faded result"),Widget->GetRenderOpacity()<.001f);
			Widget->SetMapLoadingActive(false); Widget->FlushAnimations();
			TestEqual(TEXT("Stopping the sequence resets widget opacity"),Widget->GetRenderOpacity(),1.f);
			Widget->SetMapLoadingActive(true); Widget->FlushAnimations();
			TestTrue(TEXT("A second entrance starts with an empty MAP"),Widget->GetRevealProgress()<.01f);
			TestEqual(TEXT("A second entrance restores full opacity"),Widget->GetRenderOpacity(),1.f);
		}
		Widget->StopAllAnimations(); Widget->FlushAnimations();
		FHALMapLoadingTextTestAccess::Restore(Widget.Get()); Slate.Reset();
	}
	GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMapLoadingSavedWidgetTest,"HAL.FutureCreation.GameFlow.MapLoadingText.SavedWidgetIntegration",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMapLoadingSavedWidgetTest::RunTest(const FString&)
{
	if (!FSlateApplication::IsInitialized() || !FApp::CanEverRender() || GUsingNullRHI)
	{ AddError(TEXT("SavedWidgetIntegration requires an initialized Editor with an RHI.")); return false; }
	auto* Class=LoadClass<UHALGameFlowScreenWidget>(nullptr,TEXT("/Game/UI/GameFlow/Screens/MatchFlow/WBP_GF_Loading.WBP_GF_Loading_C"));
	if (!TestNotNull(TEXT("The saved loading screen loads"),Class)) { return false; }
	FAssetCompilingManager::Get().FinishAllCompilation();
	TStrongObjectPtr<UGameInstance> GI(NewObject<UGameInstance>(GEngine)); GI->InitializeStandalone();
	auto* World=GI->GetWorld();
	{
		TStrongObjectPtr<UHALGameFlowScreenWidget> Screen(CreateWidget<UHALGameFlowScreenWidget>(GI.Get(),Class));
		TSharedPtr<SWidget> Slate=Screen->TakeWidget();
		// This test measures text coverage. Hold the independently animated background at one frame.
		if (auto* Background=Cast<UImage>(Screen->GetWidgetFromName(TEXT("IMG_Background"))))
		{ if (auto* MID=Background->GetDynamicMaterial()) { MID->SetScalarParameterValue(TEXT("UsePreviewTime"),1); MID->SetScalarParameterValue(TEXT("PreviewTime"),0); } }
		auto* Child=Cast<UHALMapLoadingTextWidget>(Screen->GetWidgetFromName(TEXT("WBP_MapLoadingText")));
		auto* Legacy=Screen->GetWidgetFromName(TEXT("MapLoadingText"));
		if (TestNotNull(TEXT("The saved screen contains the native loading child"),Child)
			&& TestNotNull(TEXT("The previous static label is present"),Legacy))
		{
			TestEqual(TEXT("The previous label is collapsed"),Legacy->GetVisibility(),ESlateVisibility::Collapsed);
			auto* Text=CastChecked<UTextBlock>(Child->GetWidgetFromName(TEXT("TXT_LOADING")));
			Child->SetMapLoadingActive(false); Child->FlushAnimations();
			const auto Font=Text->GetFont(); const auto FinalTransform=FHALMapLoadingTextTestAccess::FinalTransform(Child);
			FHALRoomView View; Screen->UpdateActive(true); Screen->PresentView(View);
			auto* Animation=FHALMapLoadingTextTestAccess::Animation(Child);
			if (TestNotNull(TEXT("The parent starts the embedded UMG animation"),Animation))
			{
				// Shader work requested while the WBP initializes must finish before synchronous GPU samples.
				FAssetCompilingManager::Get().FinishAllCompilation();
				if (auto* Resource=FHALMapLoadingTextTestAccess::Material(Child)->GetMaterial()->GetMaterialResource(GMaxRHIShaderPlatform))
				{ Resource->FinishCompilation(); }
				if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
				const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/MapLoadingText_20261210/SavedWidgetPlayback");
				IFileManager::Get().MakeDirectory(*Directory,true);
				FWidgetRenderer Renderer(true,false);
				TArray<FColor> LastPixels,EmptyPixels,FullPixels;
				const auto Render=[&](FIntPoint Size,const FString& Name)
				{
					TStrongObjectPtr<UTextureRenderTarget2D> Target(Renderer.DrawWidget(Slate.ToSharedRef(),FVector2D(Size)));
					FlushRenderingCommands(); TArray<FColor> Pixels;
					FReadSurfaceDataFlags Flags; Flags.SetLinearToGamma(false);
					if (!TestTrue(TEXT("The real saved WBP renders a full frame"),Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags) && Pixels.Num()==Size.X*Size.Y)) { return 0; }
					TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
					TestTrue(TEXT("The local review frame is saved"),FFileHelper::SaveArrayToFile(PNG,*(Directory/Name)));
					LastPixels=Pixels;
					const auto Geometry=Child->GetWidgetFromName(TEXT("IMG_MAP"))->GetCachedGeometry();
					const auto Min=Geometry.LocalToAbsolute(FVector2D::ZeroVector),Max=Geometry.LocalToAbsolute(Geometry.GetLocalSize());
					int32 Ink=0;
					for (int32 Y=FMath::Max(0,FMath::CeilToInt(Min.Y)); Y<FMath::Min(Size.Y,FMath::FloorToInt(Max.Y)); ++Y)
					{ for (int32 X=FMath::Max(0,FMath::CeilToInt(Min.X)); X<FMath::Min(Size.X,FMath::FloorToInt(Max.X)); ++X)
						{ const FColor Pixel=Pixels[Y*Size.X+X]; if (Pixel.R>200 && Pixel.G<50 && Pixel.B>80) { ++Ink; } } }
					AddInfo(FString::Printf(TEXT("%s: %d visible MAP pixels, geometry %s -> %s"),*Name,Ink,*Min.ToString(),*Max.ToString()));
					return Ink;
				};
				int32 PreviousInk=0;
				for (const int32 Milliseconds:{0,200,400,600,800,1000,1200,1400,1600,1755,1980})
				{
					const float Seconds=Milliseconds/1000.f;
					Child->PlayAnimation(Animation,Seconds,1,EUMGSequencePlayMode::Forward,1.f,false); Child->FlushAnimations();
					TestTrue(TEXT("The saved material receives the continuous MAP progress"),FMath::IsNearlyEqual(Child->GetRevealProgress(),FMath::Min(Seconds/1.8f,1.f),.01f));
					TestTrue(TEXT("The original LOADING font and size remain unchanged"),Text->GetFont()==Font);
					const auto Transform=Text->GetRenderTransform();
					auto* Image=CastChecked<UImage>(Child->GetWidgetFromName(TEXT("IMG_MAP")));
					float MaterialProgress=-1; FLinearColor MaterialColor;
					auto* MID=FHALMapLoadingTextTestAccess::Material(Child);
					MID->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Progress")),MaterialProgress);
					MID->GetVectorParameterValue(FMaterialParameterInfo(TEXT("TextColor")),MaterialColor);
					AddInfo(FString::Printf(TEXT("Sample %d: progress %.3f/%.3f, image opacity %.2f, visibility %d, brush %s, color %s, LOADING X %.3f -> %.3f"),Milliseconds,Child->GetRevealProgress(),MaterialProgress,Image->GetRenderOpacity(),int32(Image->GetVisibility()),*GetNameSafe(Image->GetBrush().GetResourceObject()),*MaterialColor.ToString(),Transform.Translation.X,FinalTransform.Translation.X));
					TestTrue(TEXT("Only LOADING's horizontal translation changes"),Transform.Scale==FinalTransform.Scale && Transform.Shear==FinalTransform.Shear && Transform.Angle==FinalTransform.Angle && Transform.Translation.Y==FinalTransform.Translation.Y);
					if (Milliseconds<1530) { TestTrue(TEXT("LOADING waits outside its saved clipping boundary"),Transform.Translation.X<=-400.f); }
					if (Milliseconds==1980) { TestTrue(TEXT("LOADING reaches its saved final position"),FMath::IsNearlyEqual(Transform.Translation.X,FinalTransform.Translation.X,.01)); }
					const int32 Ink=Render({1920,1080},FString::Printf(TEXT("Frame_%04d.png"),Milliseconds));
					if (Milliseconds==0) { EmptyPixels=LastPixels; }
					if (Milliseconds==1980) { FullPixels=LastPixels; }
					if (Milliseconds==0) { TestEqual(TEXT("The initial MAP frame is empty"),Ink,0); }
					else { TestTrue(TEXT("Visible MAP coverage grows continuously"),Ink>=PreviousInk && Ink>0); }
					if (Milliseconds==1980) { TestTrue(TEXT("The completed MAP is visible in the GPU frame"),Ink>3000); }
					PreviousInk=Ink;
				}
				if (PreviousInk==0)
				{
					auto* Image=CastChecked<UImage>(Child->GetWidgetFromName(TEXT("IMG_MAP")));
					AddInfo(FString::Printf(TEXT("Slate image opacity %.2f; desired size %s; image tint %s; brush tint %s; draw type %d"),Image->GetCachedWidget()->GetRenderOpacity(),*Image->GetDesiredSize().ToString(),*Image->GetColorAndOpacity().ToString(),*Image->GetBrush().TintColor.GetSpecifiedColor().ToString(),int32(Image->GetBrush().DrawAs)));
					const auto Probe=[&](const FSlateBrush& Brush,const TCHAR* Name)
					{
						TStrongObjectPtr<UTextureRenderTarget2D> Target(Renderer.DrawWidget(SNew(SImage).Image(&Brush),FVector2D(204,155)));
						FlushRenderingCommands(); TArray<FColor> Pixels; Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels);
						TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(204,155,Pixels,PNG);
						FFileHelper::SaveArrayToFile(PNG,*(Directory/Name));
					};
					Probe(Image->GetBrush(),TEXT("ProbeMaterial.png"));
					auto* MID=FHALMapLoadingTextTestAccess::Material(Child);
					MID->SetScalarParameterValue(TEXT("Progress"),10.f); Probe(Image->GetBrush(),TEXT("ProbeProgress10.png"));
					MID->SetScalarParameterValue(TEXT("Progress"),1.f);
					AddInfo(FString::Printf(TEXT("Material complete before recompile: %d"),MID->GetMaterial()->IsComplete()));
					MID->GetMaterial()->PostEditChange();
					if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
					Probe(Image->GetBrush(),TEXT("ProbeRecompiled.png"));
					auto* Shape=LoadObject<UTexture2D>(nullptr,TEXT("/Game/UI/Materials/MapLoadingText/T_UI_MAP_Shape.T_UI_MAP_Shape"));
					FSlateBrush Brush=Image->GetBrush(); Brush.SetResourceObject(Shape); Probe(Brush,TEXT("ProbeShape.png"));
					Image->SetBrush(Brush); Render({1920,1080},TEXT("ProbeShapeInLayout.png"));
				}
				Render({1280,720},TEXT("Final_1280x720.png")); Render({2560,1080},TEXT("Final_2560x1080.png"));
				const auto Contrast=[&](const TArray<FColor>& Frame)
				{
					if (Frame.Num()!=EmptyPixels.Num()) { return MAX_uint64; }
					uint64 Total=0;
					for (int32 I=0;I<Frame.Num();++I)
					{ Total+=FMath::Abs(int32(Frame[I].R)-EmptyPixels[I].R)+FMath::Abs(int32(Frame[I].G)-EmptyPixels[I].G)+FMath::Abs(int32(Frame[I].B)-EmptyPixels[I].B); }
					return Total;
				};
				const uint64 FullContrast=Contrast(FullPixels);
				Child->PlayAnimation(Animation,2.23f,1,EUMGSequencePlayMode::Forward,1.f,false); Child->FlushAnimations();
				Render({1920,1080},TEXT("Fade_Half.png"));
				const uint64 HalfContrast=Contrast(LastPixels);
				TestTrue(TEXT("MAP material and LOADING text both fade in the GPU frame"),HalfContrast>FullContrast/4 && HalfContrast<FullContrast*3/4);
				TestTrue(TEXT("The saved child reaches half opacity"),FMath::IsNearlyEqual(Child->GetRenderOpacity(),.5f,.01f));
				Child->PlayAnimation(Animation,2.48f,1,EUMGSequencePlayMode::Forward,1.f,false); Child->FlushAnimations();
				Render({1920,1080},TEXT("Fade_End.png"));
					TestEqual(TEXT("Fading removes all text while preserving the independent background"),Contrast(LastPixels),uint64(0));
				TestTrue(TEXT("The saved child ends fully transparent"),Child->GetRenderOpacity()<.001f);
				TestEqual(TEXT("The loading page keeps its original opacity"),Screen->GetRenderOpacity(),1.f);
				Screen->PresentView(View);
				TestEqual(TEXT("A repeated parent view keeps the completed word"),Child->GetRevealProgress(),1.f);
				TestTrue(TEXT("A repeated parent view keeps the text faded"),Child->GetRenderOpacity()<.001f);
				View.bRoomAvailable=true; Screen->PresentView(View);
				TestEqual(TEXT("The player loading view resets MAP"),Child->GetRevealProgress(),0.f);
				TestEqual(TEXT("The map panel is hidden during player loading"),Screen->GetWidgetFromName(TEXT("MapLoadingPanel"))->GetVisibility(),ESlateVisibility::Collapsed);
				View.bShowResults=true; Screen->PresentView(View);
				TestEqual(TEXT("The result loading panel still works"),Screen->GetWidgetFromName(TEXT("ResultLoadingPanel"))->GetVisibility(),ESlateVisibility::SelfHitTestInvisible);
				View=FHALRoomView(); Screen->PresentView(View); Child->FlushAnimations();
				TestTrue(TEXT("Returning to map loading starts a new entrance"),Child->GetRevealProgress()<.01f);
				TestEqual(TEXT("Returning to map loading restores text opacity"),Child->GetRenderOpacity(),1.f);
				Screen->UpdateActive(false); Child->FlushAnimations();
				TestEqual(TEXT("Deactivating the parent resets the child"),Child->GetRevealProgress(),0.f);
				TestEqual(TEXT("Deactivating the parent hides LOADING"),Text->GetRenderOpacity(),0.f);
			}
		}
		Screen->UpdateActive(false); Slate.Reset();
	}
	GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLoadingTriangleRenderTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.RenderAndLoop",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALLoadingTriangleRenderTest::RunTest(const FString&)
{
	if (!FSlateApplication::IsInitialized() || GUsingNullRHI) { AddError(TEXT("An initialized RHI is required")); return false; }
	auto* Parent=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/UI/Materials/LoadingTriangleGrid/MI_UI_Loading_TriangleGrid.MI_UI_Loading_TriangleGrid"));
	if (!TestNotNull(TEXT("The authored instance loads"),Parent)) { return false; }
	FAssetCompilingManager::Get().FinishAllCompilation();
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	TStrongObjectPtr<UMaterialInstanceDynamic> Material(UMaterialInstanceDynamic::Create(Parent,GetTransientPackage()));
	Material->SetScalarParameterValue(TEXT("UsePreviewTime"),1);
	FSlateBrush Brush; Brush.SetResourceObject(Material.Get()); Brush.DrawAs=ESlateBrushDrawType::Image;
	FWidgetRenderer Renderer(true,true);
	const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/LoadingTriangleGrid_20261210/Render");
	IFileManager::Get().MakeDirectory(*Directory,true);
	const auto Render=[&](FIntPoint Size,float Time,const TCHAR* Name)
	{
		Material->SetScalarParameterValue(TEXT("PreviewTime"),Time);
		TStrongObjectPtr<UTextureRenderTarget2D> Target(Renderer.DrawWidget(SNew(SImage).Image(&Brush),FVector2D(Size)));
		FlushRenderingCommands(); TArray<FColor> Pixels; FReadSurfaceDataFlags Flags; Flags.SetLinearToGamma(false);
		TestTrue(TEXT("GPU readback succeeds"),Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags));
		if (Name)
		{ TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG); FFileHelper::SaveArrayToFile(PNG,*(Directory/Name)); }
		return Pixels;
	};
	const auto A=Render({1920,1080},.375f,TEXT("TriangleGrid_1920x1080.png"));
	const auto Loop=Render({1920,1080},60.375f,nullptr);
	const auto B=Render({1920,1080},3.375f,nullptr);
	TestTrue(TEXT("60 seconds reproduces the exact GPU frame"),A==Loop);
	TestTrue(TEXT("Triangle brightness changes over time"),A!=B);
	bool Opaque=true; for (const auto& Pixel:A) { Opaque&=Pixel.A==255; }
	TestTrue(TEXT("The material covers every pixel opaquely"),Opaque);
	const auto Wide=Render({2560,1080},.375f,TEXT("TriangleGrid_2560x1080.png"));
	bool SameScale=true;
	// Sample known triangle interiors, avoiding rasterization differences along a shared edge.
	for (int32 J=-2;J<=1;++J) for (int32 I=-3;I<=2;++I) for (int32 Facing=0;Facing<2;++Facing)
	{
		const double Offset=Facing?2./3.:1./3.,LatticeX=I+Offset,LatticeY=J+Offset;
		const int32 X=FMath::RoundToInt(960.+600.*(LatticeX+.5*LatticeY));
		const int32 Y=FMath::RoundToInt(540.+600.*.8660254037844386*LatticeY);
		if (X>=0 && X<1920 && Y>=0 && Y<1080) { SameScale&=A[Y*1920+X]==Wide[Y*2560+X+320]; }
	}
	TestTrue(TEXT("A wider viewport adds triangles without stretching existing geometry"),SameScale);
	Render({1280,720},.375f,TEXT("TriangleGrid_1280x720.png"));
	Material->SetScalarParameterValue(TEXT("BrightnessIntensity"),0);
	const auto Base=Render({320,180},12,TEXT("BaseColor.png"));
	FLinearColor AuthoredBase; Parent->GetVectorParameterValue(FMaterialParameterInfo(TEXT("BaseColor")),AuthoredBase);
	const FLinearColor Original=FLinearColor::FromSRGBColor(FColor(65,29,135));
	TestTrue(TEXT("The material stores the exact original sRGB background in linear space"),AuthoredBase.Equals(Original,.00001f));
	// Render the previous solid Image through the identical offscreen color pipeline.
	// Render-target readback gamma is not the same as a standalone window's backbuffer.
	FSlateBrush Solid; Solid.SetResourceObject(nullptr); Solid.DrawAs=ESlateBrushDrawType::Image;
	TStrongObjectPtr<UTextureRenderTarget2D> Reference(Renderer.DrawWidget(SNew(SImage).Image(&Solid).ColorAndOpacity(Original),FVector2D(320,180)));
	FlushRenderingCommands(); TArray<FColor> ReferencePixels; FReadSurfaceDataFlags ReferenceFlags; ReferenceFlags.SetLinearToGamma(false);
	Reference->GameThread_GetRenderTargetResource()->ReadPixels(ReferencePixels,ReferenceFlags);
	TestTrue(TEXT("Zero intensity reproduces the original solid Image"),Base==ReferencePixels);
	bool BrightensOnly=true; const auto ReferencePixel=Base[0];
	for (const auto& Pixel:A) { BrightensOnly&=Pixel.R>=ReferencePixel.R && Pixel.G>=ReferencePixel.G && Pixel.B>=ReferencePixel.B; }
	TestTrue(TEXT("Screen blending never darkens the original background"),BrightensOnly);
	return true;
}

namespace
{
	struct FHALLoadingTravelSamples
	{
		std::atomic<bool> bPlaying{false};
		std::atomic<int32> Starts{0};
		// Written and read only on the render thread, or after a rendering flush.
		double LastSample=0;
		TArray<TArray<FColor>> Frames;
		TArray<double> Times;
		TArray<int32> Sections;
		FIntPoint Size=FIntPoint::ZeroValue;
		int32 ReferenceTextBlue=INDEX_NONE;
		void Capture(SWindow&,ISlateViewportProvider& Provider)
		{
			const double Now=FPlatformTime::Seconds();
			const bool bMovie=bPlaying.load();
			if ((!bMovie && ReferenceTextBlue!=INDEX_NONE) || Now-LastSample<.25 || Frames.Num()>=12) { return; }
			auto* Buffer=Provider.GetBackBufferResource(); if (!Buffer) { return; }
			const auto Extent=Buffer->GetSizeXY(); if (Extent.X<64 || Extent.Y<64) { return; }
			LastSample=Now; Size=Extent;
			FReadSurfaceDataFlags Flags; Flags.SetLinearToGamma(false);
			TArray<FColor> Pixels;
			FRHICommandListExecutor::GetImmediateCommandList().ReadSurfaceData(Buffer,FIntRect(0,0,Extent.X,Extent.Y),Pixels,Flags);
			if (Pixels.Num()==Extent.X*Extent.Y)
			{
				if (bMovie) { Frames.Add(MoveTemp(Pixels)); Times.Add(Now); Sections.Add(Starts.load()); }
				else
				{ for (const auto& Pixel:Pixels) { if (Pixel.R==255 && Pixel.G==0) { ReferenceTextBlue=Pixel.B; break; } } }
			}
		}
	};

	class FHALLoadingRealTravelProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		TSharedRef<FHALLoadingTravelSamples,ESPMode::ThreadSafe> Samples=MakeShared<FHALLoadingTravelSamples,ESPMode::ThreadSafe>();
		TWeakObjectPtr<UHALNetworkGameInstance> GI;
		TWeakObjectPtr<UHALMapLoadingTextWidget> TextTemplate;
		float OriginalHold=0;
		FDelegateHandle CaptureHandle,StartHandle,FinishHandle;
		double Started=FPlatformTime::Seconds(),TravelAt=0;
		bool bTravelling=false;
	public:
		explicit FHALLoadingRealTravelProbe(FAutomationTestBase* InTest):Test(InTest) {}
		~FHALLoadingRealTravelProbe()
		{
			if (CaptureHandle.IsValid()) { FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(CaptureHandle); }
			if (GetMoviePlayer()) { GetMoviePlayer()->OnMoviePlaybackStarted().Remove(StartHandle); GetMoviePlayer()->OnMoviePlaybackFinished().Remove(FinishHandle); }
			FlushRenderingCommands();
			if (GI.IsValid()) { FHALWidgetExtensionTestAccess::EndTravel(GI.Get()); }
			if (TextTemplate.IsValid()) { FHALMapLoadingTextTestAccess::Hold(TextTemplate.Get(),OriginalHold); }
		}
		bool Update() override
		{
			if (FPlatformTime::Seconds()-Started>120) { Test->AddError(TEXT("Real map travel timed out")); return true; }
			if (!GI.IsValid())
			{
				for (const auto& Context:GEngine->GetWorldContexts())
				{ if (Context.WorldType==EWorldType::Game && Context.World()) { GI=Context.World()->GetGameInstance<UHALNetworkGameInstance>(); break; } }
				if (!GI.IsValid() || !IsMoviePlayerEnabled()) { Test->AddError(TEXT("Run in standalone -game with the project GameInstance")); return true; }
				auto* Class=LoadClass<UUserWidget>(nullptr,TEXT("/Game/UI/GameFlow/Screens/MatchFlow/WBP_GF_Loading.WBP_GF_Loading_C"));
				auto* WidgetClass=Cast<UWidgetBlueprintGeneratedClass>(Class);
				TextTemplate=WidgetClass?Cast<UHALMapLoadingTextWidget>(WidgetClass->GetWidgetTreeArchetype()->FindWidget(TEXT("WBP_MapLoadingText"))):nullptr;
				if (!TextTemplate.IsValid()) { Test->AddError(TEXT("The saved loading text template is missing")); return true; }
				OriginalHold=FHALMapLoadingTextTestAccess::Hold(TextTemplate.Get());
				// Only this in-memory fixture holds the text for a reliable opaque-color comparison.
				// The saved WBP and its normal immediate fade are never changed.
				FHALMapLoadingTextTestAccess::Hold(TextTemplate.Get(),20.f);
				FAssetCompilingManager::Get().FinishAllCompilation();
				if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
				auto* State=GI->GetWorld()->GetGameState<AHALMatchGameState>();
				auto* Room=State?State->GetRoom():nullptr;
				auto* Controller=Cast<AHALPlayerController>(GI->GetWorld()->GetFirstPlayerController());
				auto* Player=Controller?Controller->GetPlayerState<AHALPlayerState>():nullptr;
				auto* Catalog=Room?Room->GetData().Catalog.LoadSynchronous():nullptr;
				if (!Room || !Player || !Catalog || Catalog->Vehicles.IsEmpty())
				{ Test->AddError(TEXT("The real practice map must provide a player and a vehicle catalog")); return true; }
				if (!Test->TestEqual(TEXT("A real vehicle is selected before the preload/travel"),
					Room->Request(Controller,EHALRoomAction::SelectVehicle,Catalog->Vehicles[0].VehicleId,Player->GetRoomData().SelectionRevision),EHALRoomResult::Accepted)) { return true; }
				FHALWidgetExtensionTestAccess::ConfigureTravel(GI.Get(),Class,UWorld::RemovePIEPrefix(GI->GetWorld()->GetOutermost()->GetName()));
				GI->BeginTravelPresentation(true);
				Samples->LastSample=FPlatformTime::Seconds()+.05;
				const auto Shared=Samples;
				CaptureHandle=FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddLambda([Shared](SWindow& W,ISlateViewportProvider& P){ Shared->Capture(W,P); });
				StartHandle=GetMoviePlayer()->OnMoviePlaybackStarted().AddLambda([Shared](){ ++Shared->Starts; Shared->bPlaying=true; });
				FinishHandle=GetMoviePlayer()->OnMoviePlaybackFinished().AddLambda([Shared](){ Shared->bPlaying=false; });
				TravelAt=FPlatformTime::Seconds()+1.; return false;
			}
			if (!bTravelling)
			{
				if (FPlatformTime::Seconds()<TravelAt) { return false; }
				bTravelling=true;
				Test->AddInfo(TEXT("Starting actual seamless ServerTravel to the production MVPB_Match map"));
				GI->GetWorld()->ServerTravel(TEXT("/Game/Maps/MVPB_Match"),true); return false;
			}
			auto* World=GI->GetWorld();
			if (!World || UWorld::RemovePIEPrefix(World->GetOutermost()->GetName())!=TEXT("/Game/Maps/MVPB_Match") || World->IsInSeamlessTravel()) { return false; }
			FHALWidgetExtensionTestAccess::EndTravel(GI.Get()); FlushRenderingCommands();
			Test->TestTrue(TEXT("MoviePlayer rendered during actual map loading"),Samples->Starts.load()>0);
			Test->TestTrue(TEXT("Multiple backbuffers were presented while the game thread was loading"),Samples->Frames.Num()>=2);
			bool Changed=false; int32 SnapshotTextPixels=0,MaxTextBlueDifference=0,ChangingSections=0;
			const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/LoadingTriangleGrid_20261210/RealTravel");
			IFileManager::Get().MakeDirectory(*Directory,true);
			for (int32 I=0;I<Samples->Frames.Num();++I)
			{
				const auto& Frame=Samples->Frames[I];
				for (const auto& Pixel:Frame)
				{ if (Pixel.R==255 && Pixel.G==0) { ++SnapshotTextPixels; MaxTextBlueDifference=FMath::Max(MaxTextBlueDifference,FMath::Abs(int32(Pixel.B)-Samples->ReferenceTextBlue)); } }
				if (I && Frame.Num()==Samples->Frames[0].Num())
				{ for (int32 P=0;P<Samples->Size.X*Samples->Size.Y/4;P+=13) { Changed|=Frame[P]!=Samples->Frames[0][P]; } }
				if (I && Samples->Sections[I]==Samples->Sections[I-1])
				{
					bool ChangedInsideSection=false;
					for (int32 P=0;P<Samples->Size.X*Samples->Size.Y/4;P+=13) { ChangedInsideSection|=Frame[P]!=Samples->Frames[I-1][P]; }
					if (ChangedInsideSection) { ++ChangingSections; }
				}
				TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Samples->Size.X,Samples->Size.Y,Frame,PNG);
				FFileHelper::SaveArrayToFile(PNG,*(Directory/FString::Printf(TEXT("Loading_%02d.png"),I)));
			}
			Test->TestTrue(TEXT("Background pixels change between frames inside the same blocking section"),Changed && ChangingSections>0);
			Test->AddInfo(FString::Printf(TEXT("ChangingFramePairsInsideSameBlock=%d"),ChangingSections));
			Test->TestTrue(TEXT("The foreground snapshot retains visible text and its original window color"),Samples->ReferenceTextBlue!=INDEX_NONE && SnapshotTextPixels>100 && MaxTextBlueDifference<=2);
			Test->AddInfo(FString::Printf(TEXT("TextReferenceBlue=%d SnapshotTextPixels=%d MaxBlueDifference=%d"),Samples->ReferenceTextBlue,SnapshotTextPixels,MaxTextBlueDifference));
			Test->AddInfo(FString::Printf(TEXT("Target=%s BlockingSections=%d PresentedSamples=%d Span=%.3fs Changed=%d"),*World->GetOutermost()->GetName(),Samples->Starts.load(),Samples->Frames.Num(),Samples->Times.Num()>1?Samples->Times.Last()-Samples->Times[0]:0.,Changed));
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLoadingRealTravelTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.RealMapTravel",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALLoadingRealTravelTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingRealTravelProbe>(this)); return true; }
#endif
