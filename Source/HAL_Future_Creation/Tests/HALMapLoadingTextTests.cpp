#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "../HALMapLoadingTextWidget.h"
#include "../HALArcadeEntryWidget.h"
#include "../HALPracticeRoomWidget.h"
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
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/WidgetSwitcher.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MoviePlayer.h"
#include "HAL/PlatformProcess.h"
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
#include "Widgets/SOverlay.h"
#include "UnrealClient.h"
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
	static int32 Cycles(UHALMapLoadingTextWidget* W) { return W->CompletedLoadingCycles; }
	static void Boundary(UHALMapLoadingTextWidget* W)
	{ FTSTicker::GetCoreTicker().RemoveTicker(W->LoadingBoundaryTicker); W->LoadingBoundaryTicker.Reset(); W->HandleLoadingBoundary(); }
	static void Resume(UHALMapLoadingTextWidget* W)
	{ FTSTicker::GetCoreTicker().RemoveTicker(W->LoadingResumeTicker); W->LoadingResumeTicker.Reset(); W->ResumeLoadingRound(); }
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
	UMovieScene2DTransformSection* MapSlideSection(UHALMapLoadingTextWidget* Widget,FName WidgetName=TEXT("TXT_LOADING"))
	{
		const auto* Animation=FHALMapLoadingTextTestAccess::Animation(Widget);
		const auto* Target=Animation->AnimationBindings.FindByPredicate([WidgetName](const FWidgetAnimationBinding& Binding){ return Binding.WidgetName==WidgetName; });
		if (!Target) { return nullptr; }
		const UMovieScene* Scene=Animation->MovieScene;
		for (const auto& Binding:Scene->GetBindings())
		{ if (Binding.GetObjectGuid()==Target->AnimationGuid) { for (auto* Track:Binding.GetTracks()) if (auto* Slide=Cast<UMovieScene2DTransformTrack>(Track)) { return Cast<UMovieScene2DTransformSection>(Slide->GetAllSections()[0]); } } }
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
	Slide->Translation[0].Evaluate(FFrameTime(1399),Before);
	Slide->Translation[0].Evaluate(FFrameTime(1625),Middle);
	Slide->Translation[0].Evaluate(FFrameTime(1850),End);
	TestTrue(TEXT("The entire word starts outside the left clipping edge"),Start<=-400.f);
	TestEqual(TEXT("LOADING waits until A is complete"),Before,Start);
	TestTrue(TEXT("The cubic entrance decelerates toward its destination"),Middle>FMath::Lerp(Start,0.f,.5f) && Middle<0.f);
	TestEqual(TEXT("The final X matches the Designer"),End,float(Transform.Translation.X));
	auto* MapMove=MapSlideSection(Widget.Get(),TEXT("IMG_MAP"));
	if (!TestNotNull(TEXT("MAP has its own translation track in the same sequence"),MapMove)) { return false; }
	TestEqual(TEXT("MAP animates translation only"),MapMove->GetMask().GetChannels(),EMovieScene2DTransformChannel::TranslationX|EMovieScene2DTransformChannel::TranslationY);
	MapMove->Translation[0].Evaluate(FFrameTime(0),Start);
	MapMove->Translation[0].Evaluate(FFrameTime(700),Middle);
	MapMove->Translation[0].Evaluate(FFrameTime(1400),End);
	TestTrue(TEXT("MAP starts at the centered root's midpoint"),FMath::IsNearlyEqual(Start,203.125f));
	TestTrue(TEXT("MAP moves smoothly while its strokes are drawn"),FMath::IsNearlyEqual(Middle,101.5625f));
	TestEqual(TEXT("MAP reaches its original position when A completes"),End,0.f);
	auto* Opacity=MapOpacitySection(Widget.Get());
	if (!TestNotNull(TEXT("The whole text widget has one opacity section"),Opacity)) { return false; }
	float BeforeFade=0,HalfFade=0,Faded=1;
	Opacity->GetChannel().Evaluate(FFrameTime(1850),BeforeFade);
	Opacity->GetChannel().Evaluate(FFrameTime(2100),HalfFade);
	Opacity->GetChannel().Evaluate(FFrameTime(2350),Faded);
	TestEqual(TEXT("All text remains opaque until the entrance completes"),BeforeFade,1.f);
	TestTrue(TEXT("The default fade takes half a second"),FMath::IsNearlyEqual(HalfFade,.5f));
	TestEqual(TEXT("The opacity section ends fully transparent"),Faded,0.f);
	const UMovieScene* Scene=FHALMapLoadingTextTestAccess::Animation(Widget.Get())->MovieScene;
	TestTrue(TEXT("MAP, LOADING and root opacity share one UMG sequence"),Scene->GetBindings().Num()==3);
	FHALMapLoadingTextTestAccess::Restore(Widget.Get());
	TestTrue(TEXT("Cleanup restores the Designer transform"),OriginalText->GetRenderTransform()==Transform);
	TestEqual(TEXT("Cleanup restores the placeholder's opacity"),CastChecked<UImage>(Widget->GetWidgetFromName(TEXT("IMG_MAP")))->GetRenderOpacity(),0.f);
	TStrongObjectPtr<UHALMapLoadingTextWidget> Held(NewObject<UHALMapLoadingTextWidget>());
	FHALMapLoadingTextTestAccess::Layout(Held.Get(),Material.Get()); Held->SetRenderOpacity(.8f);
	FHALMapLoadingTextTestAccess::FadeTiming(Held.Get(),.25f,.75f);
	if (!TestTrue(TEXT("Custom hold/fade timing can prepare"),FHALMapLoadingTextTestAccess::Prepare(Held.Get()))) { return false; }
	auto* HeldOpacity=MapOpacitySection(Held.Get());
	if (!TestNotNull(TEXT("Custom timing keeps the opacity section"),HeldOpacity)) { return false; }
	HeldOpacity->GetChannel().Evaluate(FFrameTime(2100),BeforeFade);
	HeldOpacity->GetChannel().Evaluate(FFrameTime(2475),HalfFade);
	HeldOpacity->GetChannel().Evaluate(FFrameTime(2850),Faded);
	TestEqual(TEXT("Configured hold preserves the original widget opacity"),BeforeFade,.8f);
	TestTrue(TEXT("Configured fade duration preserves the original opacity scale"),FMath::IsNearlyEqual(HalfFade,.4f));
	TestEqual(TEXT("Configured fade still ends fully transparent"),Faded,0.f);
	FHALMapLoadingTextTestAccess::Restore(Held.Get());
	TestEqual(TEXT("Cleanup preserves a non-default Designer opacity"),Held->GetRenderOpacity(),.8f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMapLoadingLoopTest,"HAL.FutureCreation.GameFlow.MapLoadingText.CompleteLoopAndCancellation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMapLoadingLoopTest::RunTest(const FString&)
{
	TStrongObjectPtr<UGameInstance> GI(NewObject<UGameInstance>(GEngine)); GI->InitializeStandalone();
	auto* World=GI->GetWorld();
	{
		TStrongObjectPtr<UMaterial> Material(MapTestMaterial());
		TStrongObjectPtr<UHALMapLoadingTextWidget> W(CreateWidget<UHALMapLoadingTextWidget>(GI.Get(),UHALMapLoadingTextWidget::StaticClass()));
		FHALMapLoadingTextTestAccess::Layout(W.Get(),Material.Get());
		auto Slate=W->TakeWidget(); W->BeginLoadingLoop();
		int32 Notifications=0; W->OnLoadingFinished.AddLambda([&Notifications](){ ++Notifications; });
		TestFalse(TEXT("Even an immediately ready load waits for its first whole round"),W->RequestLoadingFinish());
		TestFalse(TEXT("Repeated ready requests do not release a partial round"),W->RequestLoadingFinish());
		FHALMapLoadingTextTestAccess::Finish(W.Get());
		TestEqual(TEXT("A full fade completes one round"),FHALMapLoadingTextTestAccess::Cycles(W.Get()),1);
		TestEqual(TEXT("The boundary is completely transparent"),W->GetRenderOpacity(),0.f);
		FHALMapLoadingTextTestAccess::Boundary(W.Get());
		TestTrue(TEXT("The pending exit is released at the faded boundary"),W->HasLoadingFinished());
		TestEqual(TEXT("One ready request produces one notification"),Notifications,1);
		W->SetMapLoadingActive(false); W->BeginLoadingLoop();
		FHALMapLoadingTextTestAccess::Finish(W.Get());
		FHALMapLoadingTextTestAccess::Boundary(W.Get());
		TestEqual(TEXT("An unfinished load starts another round at zero progress"),W->GetRevealProgress(),0.f);
		TestEqual(TEXT("An unfinished load restores opacity for the next round"),W->GetRenderOpacity(),1.f);
		TestFalse(TEXT("Readiness during the second round still waits for its fade"),W->RequestLoadingFinish());
		FHALMapLoadingTextTestAccess::Finish(W.Get()); FHALMapLoadingTextTestAccess::Boundary(W.Get());
		TestEqual(TEXT("Both complete rounds are counted"),FHALMapLoadingTextTestAccess::Cycles(W.Get()),2);
		TestTrue(TEXT("The second round releases the exit"),W->HasLoadingFinished());
		W->SetMapLoadingActive(false); W->BeginLoadingLoop();
		FHALMapLoadingTextTestAccess::Finish(W.Get());
		TestTrue(TEXT("Readiness during the blank interval can leave immediately"),W->RequestLoadingFinish());
		W->SetMapLoadingActive(false); W->BeginLoadingLoop();
		auto* Animation=FHALMapLoadingTextTestAccess::Animation(W.Get());
		W->PlayAnimation(Animation,.9f,1,EUMGSequencePlayMode::Forward,1.f,false); W->FlushAnimations();
		W->SetLoadingPlaybackSuspended(true);
		TestTrue(TEXT("Blocking playback preserves its animation cursor"),FMath::IsNearlyEqual(W->GetAnimationCurrentTime(Animation),.9f,.005f));
		W->SetLoadingPlaybackSuspended(false); FHALMapLoadingTextTestAccess::Resume(W.Get());
		TestTrue(TEXT("Unblocking resumes from the same cursor rather than wall-clock time"),FMath::IsNearlyEqual(W->GetAnimationCurrentTime(Animation),.9f,.005f));
		TestFalse(TEXT("Unblocking is not considered a completed round"),W->RequestLoadingFinish());
		W->SetMapLoadingActive(false); W->BeginLoadingLoop();
		W->PlayAnimation(Animation,.9f,1,EUMGSequencePlayMode::Forward,1.f,false); W->FlushAnimations();
		W->SetLoadingPlaybackSuspended(true);
		W->SetLoadingPlaybackSuspended(false,W->GetLoadingLoopSeconds()+.4);
		TestEqual(TEXT("Loading-thread playback credits the complete displayed round"),FHALMapLoadingTextTestAccess::Cycles(W.Get()),1);
		TestTrue(TEXT("Live UMG takes over at the loading-thread cursor"),FMath::IsNearlyEqual(W->GetAnimationCurrentTime(Animation),1.3f,.005f));
		TestFalse(TEXT("Readiness still protects the partial round after thread handoff"),W->RequestLoadingFinish());
		W->SetLoadingPlaybackSuspended(true); W->SetLoadingPlaybackSuspended(false,20.);
		TestEqual(TEXT("A pending ready request stops at the current fade even during a long block"),FHALMapLoadingTextTestAccess::Cycles(W.Get()),2);
		TestEqual(TEXT("The loading-thread boundary is invisible on handoff"),W->GetRenderOpacity(),0.f);
		FHALMapLoadingTextTestAccess::Boundary(W.Get());
		TestTrue(TEXT("The completed loading-thread round releases the finish gate"),W->HasLoadingFinished());
		W->SetMapLoadingActive(false);
		const int32 Before=Notifications;
		FHALMapLoadingTextTestAccess::Boundary(W.Get()); FHALMapLoadingTextTestAccess::Resume(W.Get());
		TestEqual(TEXT("Cancellation prevents a stale boundary callback"),Notifications,Before);
		W->OnLoadingFinished.Clear(); FHALMapLoadingTextTestAccess::Restore(W.Get());
	}
	GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMapLoadingReadyGateTest,"HAL.FutureCreation.GameFlow.MapLoadingText.ReadyGateRejectsMissingResources",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMapLoadingReadyGateTest::RunTest(const FString&)
{
	TStrongObjectPtr<UHALNetworkGameInstance> GI(NewObject<UHALNetworkGameInstance>(GEngine)); GI->InitializeStandalone();
	auto* World=GI->GetWorld(); auto* Context=GI->GetWorldContext();
	TStrongObjectPtr<UGameViewportClient> Viewport(NewObject<UGameViewportClient>(GEngine));
	Context->GameViewport=Viewport.Get();
	FHALWidgetExtensionTestAccess::ConfigureTravel(GI.Get(),UHALGameFlowScreenWidget::StaticClass(),{});
	AddExpectedError(TEXT("missing MAP loading text"),EAutomationExpectedErrorFlags::Contains,1);
	TestFalse(TEXT("A configured page with missing resources never becomes ready"),FHALWidgetExtensionTestAccess::EnsureLoadingReady(GI.Get()));
	TestFalse(TEXT("A failed loading page cannot admit a host into the room"),GI->HostMatch());
	TestFalse(TEXT("Failure leaves the UI readiness barrier closed"),FHALWidgetExtensionTestAccess::LoadingReady(GI.Get()));
	TestFalse(TEXT("Resource failure has a visible connection message"),GI->GetConnectionMessage().IsEmpty());
	GI->Shutdown(); Context->GameViewport=nullptr; World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMapLoadingHandoffTest,"HAL.FutureCreation.GameFlow.MapLoadingText.PanelAndTravelHandoff",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMapLoadingHandoffTest::RunTest(const FString&)
{
	TStrongObjectPtr<UHALNetworkGameInstance> GI(NewObject<UHALNetworkGameInstance>(GEngine)); GI->InitializeStandalone();
	auto* World=GI->GetWorld(); auto* Context=GI->GetWorldContext();
	TStrongObjectPtr<UGameViewportClient> Viewport(NewObject<UGameViewportClient>(GEngine));
	auto Overlay=SNew(SOverlay);
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Viewport->SetViewportOverlayWidget(nullptr,Overlay);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	Context->GameViewport=Viewport.Get();
	auto* Class=LoadClass<UHALGameFlowScreenWidget>(nullptr,TEXT("/Game/UI/GameFlow/Screens/MatchFlow/WBP_GF_Loading.WBP_GF_Loading_C"));
	if (!TestNotNull(TEXT("The saved loading page loads"),Class)) { GI->Shutdown(); Context->GameViewport=nullptr; World->DestroyWorld(false); GEngine->DestroyWorldContext(World); return false; }
	{
		TStrongObjectPtr<UHALGameFlowScreenWidget> Screen(CreateWidget<UHALGameFlowScreenWidget>(GI.Get(),Class));
		TSharedPtr<SWidget> Slate=Screen->TakeWidget(); Screen->UpdateActive(true);
		auto* Text=CastChecked<UHALMapLoadingTextWidget>(Screen->GetWidgetFromName(TEXT("WBP_MapLoadingText")));
		int32 WarmupNotifications=0;
		const auto WarmupHandle=Text->OnLoadingFinished.AddLambda([&](){ ++WarmupNotifications; });
		TStrongObjectPtr<UTextureRenderTarget2D> WarmupTarget{nullptr};
		TestTrue(TEXT("The saved loading page supports a hidden UI-only warmup"),Screen->WarmupLoadingPresentation([&]()
		{
			TestEqual(TEXT("Warmup draws the complete MAP material"),Text->GetRevealProgress(),1.f);
			auto* Loading=CastChecked<UTextBlock>(Text->GetWidgetFromName(TEXT("TXT_LOADING")));
			TestTrue(TEXT("Warmup exposes the LOADING glyphs inside their clip"),Loading->GetRenderTransform()==FHALMapLoadingTextTestAccess::FinalTransform(Text));
			FWidgetRenderer Renderer(true,true);
			WarmupTarget.Reset(Renderer.DrawWidget(Slate.ToSharedRef(),FVector2D(1920,1080)));
			FlushRenderingCommands();
		}));
		TestNotNull(TEXT("Warmup submits a real UI render target"),WarmupTarget.Get());
		TestEqual(TEXT("Warmup is not counted as a displayed loading round"),FHALMapLoadingTextTestAccess::Cycles(Text),0);
		TestEqual(TEXT("Warmup does not release a pending loading gate"),WarmupNotifications,0);
		TestEqual(TEXT("The visible entrance is restored before the page is mounted"),Text->GetRevealProgress(),0.f);
		TestFalse(TEXT("The first complete visible round is still required"),Text->HasLoadingFinished());
		TestTrue(TEXT("MAP returns to the centered entrance after warmup"),CastChecked<UImage>(Text->GetWidgetFromName(TEXT("IMG_MAP")))->GetRenderTransform().Translation.X>180.);
		Text->OnLoadingFinished.Remove(WarmupHandle);
		FHALRoomView View; View.bRoomAvailable=true; View.Phase=EHALRoomPhase::Loading;
		Screen->PresentView(View);
		TestEqual(TEXT("Room availability cannot hide an unfinished MAP round"),Screen->GetWidgetFromName(TEXT("MapLoadingPanel"))->GetVisibility(),ESlateVisibility::SelfHitTestInvisible);
		TestEqual(TEXT("Player counts wait behind the unfinished round"),Screen->GetWidgetFromName(TEXT("PlayersLoadingPanel"))->GetVisibility(),ESlateVisibility::Collapsed);
		FHALMapLoadingTextTestAccess::Finish(Text); FHALMapLoadingTextTestAccess::Boundary(Text);
		TestEqual(TEXT("Player counts appear after the round's fade"),Screen->GetWidgetFromName(TEXT("PlayersLoadingPanel"))->GetVisibility(),ESlateVisibility::SelfHitTestInvisible);
		TStrongObjectPtr<UHALGameFlowScreenWidget> Container(CreateWidget<UHALGameFlowScreenWidget>(GI.Get(),UHALGameFlowScreenWidget::StaticClass()));
		Container->bMatchFlowContainer=true;
		auto* Pages=Container->WidgetTree->ConstructWidget<UWidgetSwitcher>(); Container->WidgetTree->RootWidget=Pages;
		Pages->AddChild(Screen.Get());
		auto* Countdown=CreateWidget<UHALGameFlowScreenWidget>(Container.Get(),UHALGameFlowScreenWidget::StaticClass()); Countdown->Panel=EHALGameFlowPanel::Countdown; Pages->AddChild(Countdown);
		TSharedPtr<SWidget> ContainerSlate=Container->TakeWidget(); Container->UpdateActive(true); Container->ShowFlowScreen(Screen.Get());
		Container->ShowFlowScreen(Countdown); Container->ShowFlowScreen(Countdown);
		TestEqual(TEXT("Switcher stays on Loading until the current round ends"),Pages->GetActiveWidget(),static_cast<UWidget*>(Screen.Get()));
		FHALMapLoadingTextTestAccess::Finish(Text); FHALMapLoadingTextTestAccess::Boundary(Text);
		TestEqual(TEXT("Switcher commits the latest requested page at the boundary"),Pages->GetActiveWidget(),static_cast<UWidget*>(Countdown));
		Container->UpdateActive(false); ContainerSlate.Reset(); Screen->UpdateActive(false); Slate.Reset();
		FHALWidgetExtensionTestAccess::ConfigureTravel(GI.Get(),Class,TEXT("/Game/Maps/FixturePractice"));
		GI->BeginTravelPresentation(true);
		auto* Travel=CastChecked<UHALGameFlowScreenWidget>(FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()));
		auto* TravelText=CastChecked<UHALMapLoadingTextWidget>(Travel->GetWidgetFromName(TEXT("WBP_MapLoadingText")));
		FHALWidgetExtensionTestAccess::SetResourcesReady(GI.Get());
		TestFalse(TEXT("Physical resource readiness alone does not acknowledge the round"),GI->UpdateMatchResources(nullptr));
		TestTrue(TEXT("Physical readiness remains truthful while the animation finishes"),FHALWidgetExtensionTestAccess::ResourcesReady(GI.Get()));
		TestEqual(TEXT("The transfer layer remains mounted during the round"),FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()),static_cast<UUserWidget*>(Travel));
		FHALMapLoadingTextTestAccess::Finish(TravelText); FHALMapLoadingTextTestAccess::Boundary(TravelText);
		TestNull(TEXT("Only the faded boundary removes the transfer layer"),FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()));
		TestTrue(TEXT("The local ready poll is released after both gates"),GI->UpdateMatchResources(nullptr));
		GI->BeginTravelPresentation(true);
		Travel=CastChecked<UHALGameFlowScreenWidget>(FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()));
		TravelText=CastChecked<UHALMapLoadingTextWidget>(Travel->GetWidgetFromName(TEXT("WBP_MapLoadingText")));
		TestFalse(TEXT("A new trip starts a new minimum round"),FHALWidgetExtensionTestAccess::FinishTravel(GI.Get()));
		FHALWidgetExtensionTestAccess::EndTravel(GI.Get());
		FHALMapLoadingTextTestAccess::Boundary(TravelText);
		TestNull(TEXT("Forced cleanup cannot be undone by a stale callback"),FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()));
		TestEqual(TEXT("All transfer layers were released"),Overlay->GetChildren()->Num(),0);
		FHALWidgetExtensionTestAccess::ResetResources(GI.Get());
		FHALWidgetExtensionTestAccess::ConfigureTravel(GI.Get(),UHALTravelLoadingWidget::StaticClass(),TEXT("/Game/Maps/FixturePractice"));
		GI->BeginTravelPresentation(true);
		auto* Progress=CastChecked<UHALTravelLoadingWidget>(FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()));
		TestFalse(TEXT("The cloud progress screen retains its finish hold"),FHALWidgetExtensionTestAccess::FinishTravel(GI.Get()));
		TestFalse(TEXT("Repeated finish requests do not bypass the progress hold"),FHALWidgetExtensionTestAccess::FinishTravel(GI.Get()));
		TestEqual(TEXT("The progress screen remains mounted until its own completion"),FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()),static_cast<UUserWidget*>(Progress));
		// A zero-duration instance exercises its real synchronous completion callback without changing any saved defaults.
		Progress->ExtraHoldMinSeconds=Progress->ExtraHoldMaxSeconds=Progress->CompletionFlashSeconds=0.f;
		Progress->StartPresentation();
		TestTrue(TEXT("The existing progress completion callback still releases the overlay"),FHALWidgetExtensionTestAccess::FinishTravel(GI.Get()));
		TestNull(TEXT("The progress completion clears its transient instance"),FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()));
		TestEqual(TEXT("Progress cleanup also releases the viewport layer"),Overlay->GetChildren()->Num(),0);
	}
	GI->Shutdown(); Context->GameViewport=nullptr; World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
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
			auto* Image=CastChecked<UImage>(Widget->GetWidgetFromName(TEXT("IMG_MAP")));
			Evaluate(0.f);
			TestTrue(TEXT("The real MAP track starts centered"),FMath::IsNearlyEqual(Image->GetRenderTransform().Translation.X,203.125,.01));
			Evaluate(.9f);
			TestTrue(TEXT("The real MAP track moves during drawing"),Image->GetRenderTransform().Translation.X>0. && Image->GetRenderTransform().Translation.X<203.125);
			TestTrue(TEXT("UMG evaluates the root Progress track"),FMath::IsNearlyEqual(Widget->GetRevealProgress(),.5f,.01f));
			float Amount=0;
			FHALMapLoadingTextTestAccess::Material(Widget.Get())->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Progress")),Amount);
			TestTrue(TEXT("The evaluated property invokes the material setter"),FMath::IsNearlyEqual(Amount,.5f,.01f));
			auto* Text=CastChecked<UTextBlock>(Widget->GetWidgetFromName(TEXT("TXT_LOADING")));
			TestTrue(TEXT("LOADING is still behind the clipping edge halfway through MAP"),Text->GetRenderTransform().Translation.X<-399.);
			Evaluate(1.4f);
			TestTrue(TEXT("The real MAP track reaches the original layout after A"),FMath::IsNearlyZero(Image->GetRenderTransform().Translation.X,.01));
			TestTrue(TEXT("LOADING is still at its initial position exactly when A completes"),Text->GetRenderTransform().Translation.X<-399.);
			Evaluate(1.625f);
			TestTrue(TEXT("UMG evaluates the real horizontal entrance"),Text->GetRenderTransform().Translation.X>-200. && Text->GetRenderTransform().Translation.X<0.);
			TestEqual(TEXT("The entrance keeps the whole text opaque"),Widget->GetRenderOpacity(),1.f);
			Evaluate(2.1f);
			TestTrue(TEXT("UMG fades the whole text widget halfway"),FMath::IsNearlyEqual(Widget->GetRenderOpacity(),.5f,.01f));
			TestEqual(TEXT("The reveal remains complete while fading"),Widget->GetRevealProgress(),1.f);
			Evaluate(2.35f);
			TestTrue(TEXT("UMG reaches fully transparent text"),Widget->GetRenderOpacity()<.001f);
			Widget->SetMapLoadingActive(true);
			TestTrue(TEXT("A repeated active request preserves the faded result"),Widget->GetRenderOpacity()<.001f);
			Widget->SetMapLoadingActive(false); Widget->FlushAnimations();
			TestEqual(TEXT("Stopping the sequence resets widget opacity"),Widget->GetRenderOpacity(),1.f);
			TestTrue(TEXT("Stopping restores MAP's Designer position"),FMath::IsNearlyZero(Image->GetRenderTransform().Translation.X,.01));
			Widget->SetMapLoadingActive(true); Widget->FlushAnimations();
			TestTrue(TEXT("A second entrance starts with an empty MAP"),Widget->GetRevealProgress()<.01f);
			TestEqual(TEXT("A second entrance restores full opacity"),Widget->GetRenderOpacity(),1.f);
			TestTrue(TEXT("A second entrance restores the centered MAP start without drift"),FMath::IsNearlyEqual(Image->GetRenderTransform().Translation.X,203.125,.01));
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
				const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/MapLoadingMove_20261210/SavedWidgetPlayback");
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
				for (const int32 Milliseconds:{0,200,400,600,800,1000,1200,1400,1600,1800,1850})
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
					if (Milliseconds<1400) { TestTrue(TEXT("LOADING waits outside its saved clipping boundary"),Transform.Translation.X<=-400.f); }
					if (Milliseconds==1850) { TestTrue(TEXT("LOADING reaches its saved final position"),FMath::IsNearlyEqual(Transform.Translation.X,FinalTransform.Translation.X,.01)); }
					const int32 Ink=Render({1920,1080},FString::Printf(TEXT("Frame_%04d.png"),Milliseconds));
					if (Milliseconds==0) { EmptyPixels=LastPixels; }
					if (Milliseconds==0)
					{
						for (const FIntPoint Size:{FIntPoint(1280,720),FIntPoint(1920,1080),FIntPoint(2560,1080)})
						{
							Render(Size,FString::Printf(TEXT("Centered_%dx%d.png"),Size.X,Size.Y));
							const auto Geometry=Image->GetCachedGeometry();
							TestTrue(TEXT("MAP's initial center matches the viewport at every tested resolution"),Geometry.LocalToAbsolute(Geometry.GetLocalSize()*.5).Equals(FVector2D(Size)*.5,1.));
						}
					}
					if (Milliseconds==1850) { FullPixels=LastPixels; }
					if (Milliseconds==0) { TestEqual(TEXT("The initial MAP frame is empty"),Ink,0); }
					else { TestTrue(TEXT("Visible MAP coverage grows continuously"),Ink>=PreviousInk && Ink>0); }
					if (Milliseconds==1850) { TestTrue(TEXT("The completed MAP is visible in the GPU frame"),Ink>3000); }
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
				Child->PlayAnimation(Animation,2.1f,1,EUMGSequencePlayMode::Forward,1.f,false); Child->FlushAnimations();
				Render({1920,1080},TEXT("Fade_Half.png"));
				const uint64 HalfContrast=Contrast(LastPixels);
				TestTrue(TEXT("MAP material and LOADING text both fade in the GPU frame"),HalfContrast>FullContrast/4 && HalfContrast<FullContrast*3/4);
				TestTrue(TEXT("The saved child reaches half opacity"),FMath::IsNearlyEqual(Child->GetRenderOpacity(),.5f,.01f));
				Child->PlayAnimation(Animation,2.35f,1,EUMGSequencePlayMode::Forward,1.f,false); Child->FlushAnimations();
				Render({1920,1080},TEXT("Fade_End.png"));
					TestEqual(TEXT("Fading removes all text while preserving the independent background"),Contrast(LastPixels),uint64(0));
				TestTrue(TEXT("The saved child ends fully transparent"),Child->GetRenderOpacity()<.001f);
				TestEqual(TEXT("The loading page keeps its original opacity"),Screen->GetRenderOpacity(),1.f);
				Screen->PresentView(View);
				TestEqual(TEXT("A repeated parent view keeps the completed word"),Child->GetRevealProgress(),1.f);
				TestTrue(TEXT("A repeated parent view keeps the text faded"),Child->GetRenderOpacity()<.001f);
				View.bRoomAvailable=true; Screen->PresentView(View);
				TestEqual(TEXT("The saved screen holds its map panel until a completion event"),Screen->GetWidgetFromName(TEXT("MapLoadingPanel"))->GetVisibility(),ESlateVisibility::SelfHitTestInvisible);
				FHALMapLoadingTextTestAccess::Finish(Child); FHALMapLoadingTextTestAccess::Boundary(Child);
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
	auto* Parent=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/UI/Materials/MI_UI_Loading_TriangleGrid.MI_UI_Loading_TriangleGrid"));
	if (!TestNotNull(TEXT("The authored instance loads"),Parent)) { return false; }
	FAssetCompilingManager::Get().FinishAllCompilation();
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	// A synchronous sample also needs on-demand UI shader jobs submitted before its first draw.
	if (auto* Resource=Parent->GetMaterialResource(GMaxRHIShaderPlatform)) { Resource->FinishCompilation(); }
	Parent->EnsureIsComplete();
	TStrongObjectPtr<UMaterialInstanceDynamic> Material(UMaterialInstanceDynamic::Create(Parent,GetTransientPackage()));
	Material->SetScalarParameterValue(TEXT("UsePreviewTime"),1);
	FSlateBrush Brush; Brush.SetResourceObject(Material.Get()); Brush.DrawAs=ESlateBrushDrawType::Image;
	FWidgetRenderer Renderer(true,true);
	const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/TriangleGridMask_20261213/RenderAndLoop");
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALTriangleGridMaskTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.MaskAndEquilateralGeometry",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALTriangleGridMaskTest::RunTest(const FString&)
{
	if (!FSlateApplication::IsInitialized() || GUsingNullRHI) { AddError(TEXT("An initialized RHI is required")); return false; }
	auto* Parent=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/UI/Materials/M_UI_Loading_TriangleGrid.M_UI_Loading_TriangleGrid"));
	if (!TestNotNull(TEXT("The relocated parent material loads"),Parent)) { return false; }
	TestEqual(TEXT("Opacity is enabled on the UI material"),Parent->GetBlendMode(),BLEND_Translucent);
	TestFalse(TEXT("The connected opacity is not bypassed by an inline constant"),Parent->GetMaterial()->GetEditorOnlyData()->Opacity.UseConstant!=0);
	bool bMaskDefault=true; FGuid ParameterGuid;
	TestTrue(TEXT("UseMask is a static bool parameter"),Parent->GetStaticSwitchParameterValue(FMaterialParameterInfo(TEXT("UseMask")),bMaskDefault,ParameterGuid));
	TestFalse(TEXT("Masking defaults off"),bMaskDefault);
	UTexture* DefaultMask=nullptr;
	TestTrue(TEXT("The default mask parameter exists"),Parent->GetTextureParameterValue(FMaterialParameterInfo(TEXT("MaskTexture")),DefaultMask));
	TestNotNull(TEXT("The default mask is a white texture"),DefaultMask);
	TStrongObjectPtr<UMaterialInstanceConstant> Enabled(NewObject<UMaterialInstanceConstant>());
	Enabled->SetParentEditorOnly(Parent);
	Enabled->SetStaticSwitchParameterValueEditorOnly(FMaterialParameterInfo(TEXT("UseMask")),true);
	Enabled->UpdateStaticPermutation(); Enabled->PostEditChange();
	FAssetCompilingManager::Get().FinishAllCompilation();
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	for (auto* Source:{Parent,static_cast<UMaterialInterface*>(Enabled.Get())})
	{
		if (auto* Resource=Source->GetMaterialResource(GMaxRHIShaderPlatform)) { Resource->FinishCompilation(); }
		Source->EnsureIsComplete();
	}
	TStrongObjectPtr<UMaterialInstanceDynamic> Off(UMaterialInstanceDynamic::Create(Parent,GetTransientPackage()));
	TStrongObjectPtr<UMaterialInstanceDynamic> On(UMaterialInstanceDynamic::Create(Enabled.Get(),GetTransientPackage()));
	for (auto* Instance:{Off.Get(),On.Get()})
	{
		Instance->SetScalarParameterValue(TEXT("UsePreviewTime"),1);
		Instance->SetScalarParameterValue(TEXT("PreviewTime"),.375f);
		Instance->SetScalarParameterValue(TEXT("TriangleSize"),.35f);
		Instance->SetScalarParameterValue(TEXT("BrightnessIntensity"),1);
	}
	FWidgetRenderer Renderer(true,true);
	const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/TriangleGridMask_20261213/Render");
	IFileManager::Get().MakeDirectory(*Directory,true);
	FGeometry LastGeometry;
	const auto Render=[&](UMaterialInterface* Source,FIntPoint Size,const TCHAR* Name,const FSlateRenderTransform& Transform=FSlateRenderTransform())
	{
		FSlateBrush Brush; Brush.SetResourceObject(Source); Brush.DrawAs=ESlateBrushDrawType::Image;
		auto Image=SNew(SImage).Image(&Brush).RenderTransform(Transform).RenderTransformPivot(FVector2D(.5,.5));
		TStrongObjectPtr<UTextureRenderTarget2D> Target(Renderer.DrawWidget(Image,FVector2D(Size)));
		FlushRenderingCommands(); LastGeometry=Image->GetCachedGeometry();
		TArray<FColor> Pixels; FReadSurfaceDataFlags Flags; Flags.SetLinearToGamma(false);
		TestTrue(TEXT("Mask geometry GPU readback succeeds"),Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags));
		if (Name)
		{ TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG); FFileHelper::SaveArrayToFile(PNG,*(Directory/Name)); }
		return Pixels;
	};
	const FIntPoint MaskSize(600,360);
	const auto Full=Render(Off.Get(),MaskSize,TEXT("Default_Full.png"));
	const auto White=Render(On.Get(),MaskSize,TEXT("UseMask_White.png"));
	TestTrue(TEXT("Enabling the default white mask keeps the exact full image"),Full==White);
	TArray<FColor> MaskPixels; MaskPixels.SetNumUninitialized(64*64);
	for (int32 Y=0;Y<64;++Y) for (int32 X=0;X<64;++X)
	{
		const bool bInside=X>=FMath::CeilToInt(16.f*(1.f-(Y+.5f)/64.f));
		// A white cutout exercises alpha; an opaque black strip independently exercises red.
		MaskPixels[Y*64+X]=X>=60?FColor(0,0,0,255):FColor(255,255,255,bInside?255:0);
	}
	TStrongObjectPtr<UTexture2D> Mask(UTexture2D::CreateTransient(64,64,PF_B8G8R8A8));
	Mask->SRGB=true; Mask->Filter=TF_Nearest; Mask->AddressX=TA_Clamp; Mask->AddressY=TA_Clamp;
	void* MaskData=Mask->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(MaskData,MaskPixels.GetData(),MaskPixels.Num()*sizeof(FColor));
	Mask->GetPlatformData()->Mips[0].BulkData.Unlock(); Mask->UpdateResource();
	On->SetTextureParameterValue(TEXT("MaskTexture"),Mask.Get());
	const auto Cutout=Render(On.Get(),MaskSize,TEXT("Trapezoid_Mask.png"));
	bool bTransparent=true,bUnchanged=true; int32 HiddenSamples=0,ShownSamples=0;
	for (int32 Y=5;Y<MaskSize.Y-5;Y+=7) for (int32 X=5;X<MaskSize.X-5;X+=7)
	{
		const float U=(X+.5f)/MaskSize.X*64, V=(Y+.5f)/MaskSize.Y*64;
		// A sample exactly between nearest-filtered texels can round to either side on the GPU.
		if (FMath::Abs(U-FMath::RoundToFloat(U))<1.e-4f || FMath::Abs(V-FMath::RoundToFloat(V))<1.e-4f) { continue; }
		const auto& Texel=MaskPixels[FMath::FloorToInt(V)*64+FMath::FloorToInt(U)];
		const int32 Index=Y*MaskSize.X+X;
		if (Texel.A==0 || Texel.R==0) { ++HiddenSamples; bTransparent&=Cutout[Index].A==0; }
		else { ++ShownSamples; bUnchanged&=Cutout[Index]==Full[Index]; }
	}
	TestTrue(TEXT("Both black and transparent mask regions become transparent"),bTransparent && HiddenSamples>100);
	TestTrue(TEXT("Visible mask regions retain the original triangle colours and positions"),bUnchanged && ShownSamples>100);
	Off->SetTextureParameterValue(TEXT("MaskTexture"),Mask.Get());
	TestTrue(TEXT("UseMask=false ignores a nonwhite mask"),Full==Render(Off.Get(),MaskSize,nullptr));

	const auto CheckGeometry=[&](FIntPoint Size,const FSlateRenderTransform& Transform,const TCHAR* Name)
	{
		const auto Pixels=Render(Off.Get(),Size,Name,Transform);
		const auto LocalSize=LastGeometry.GetLocalSize();
		const FVector2D Origin=LastGeometry.LocalToAbsolute(FVector2D::ZeroVector);
		const FVector2D PixelU=FVector2D(LastGeometry.LocalToAbsolute(FVector2D(LocalSize.X,0)))-Origin;
		const FVector2D PixelV=FVector2D(LastGeometry.LocalToAbsolute(FVector2D(0,LocalSize.Y)))-Origin;
		const FVector2D Right=PixelU.GetSafeNormal(); FVector2D Down(-Right.Y,Right.X);
		if (FVector2D::DotProduct(Down,PixelV)<0.) { Down=-Down; }
		const FVector2D Center=LastGeometry.LocalToAbsolute(FVector2D(LocalSize)*.5);
		const double Side=PixelV.Size()*.35;
		TMap<FIntVector,FColor> Facets; TSet<uint32> Colors; int32 Samples=0; bool bConsistent=true;
		for (int32 Y=4;Y<Size.Y;Y+=7) for (int32 X=4;X<Size.X;X+=7)
		{
			const FVector2D Point(X+.5,Y+.5); const FVector2D Local=LastGeometry.AbsoluteToLocal(Point);
			if (Local.X<LocalSize.X*.03 || Local.X>LocalSize.X*.97 || Local.Y<LocalSize.Y*.03 || Local.Y>LocalSize.Y*.97) { continue; }
			const FVector2D Delta=Point-Center;
			const double PX=FVector2D::DotProduct(Delta,Right)/Side, PY=FVector2D::DotProduct(Delta,Down)/Side;
			const double LX=PX-PY/FMath::Sqrt(3.), LY=PY/(FMath::Sqrt(3.)*.5);
			const int32 CellX=FMath::FloorToInt(LX), CellY=FMath::FloorToInt(LY);
			const double U=LX-CellX,V=LY-CellY;
			if (FMath::Min(FMath::Min(U,1.-U),FMath::Min(V,1.-V))<.075 || FMath::Abs(U+V-1.)<.075) { continue; }
			const FIntVector Key(CellX,CellY,U+V>1.?1:0); const FColor Pixel=Pixels[Y*Size.X+X];
			if (const auto* Reference=Facets.Find(Key)) { bConsistent&=Pixel==*Reference; }
			else { Facets.Add(Key,Pixel); Colors.Add(Pixel.ToPackedARGB()); }
			++Samples;
		}
		TestTrue(*FString::Printf(TEXT("%s matches equilateral triangle interiors"),Name),bConsistent && Samples>100 && Facets.Num()>4 && Colors.Num()>3);
	};
	CheckGeometry({600,360},FSlateRenderTransform(),TEXT("Geometry_Wide.png"));
	CheckGeometry({360,600},FSlateRenderTransform(),TEXT("Geometry_Tall.png"));
	CheckGeometry({800,180},FSlateRenderTransform(),TEXT("Geometry_UltraWide.png"));
	const float Angle=FMath::DegreesToRadians(27.f), C=FMath::Cos(Angle), S=FMath::Sin(Angle);
	CheckGeometry({600,360},FSlateRenderTransform(FMatrix2x2(C,S,-S,C)),TEXT("Geometry_Rotated.png"));
	CheckGeometry({600,360},FSlateRenderTransform(FMatrix2x2(.8f,.45f,.1f,1.1f)),TEXT("Geometry_Sheared.png"));
	return true;
}

namespace
{
	struct FHALLoadingTravelSamples
	{
		std::atomic<bool> bPlaying{false};
		std::atomic<int32> Starts{0};
		std::atomic<double> BlockStarted{0.};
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
			if ((!bMovie && ReferenceTextBlue!=INDEX_NONE) || Now-LastSample<.1 || Frames.Num()>=12) { return; }
			// Short bounded PostLoad scopes intentionally contain fewer than two frames. Sample genuine long blocks.
			if (bMovie && Now-BlockStarted.load()<.1) { return; }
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
				StartHandle=GetMoviePlayer()->OnMoviePlaybackStarted().AddLambda([Shared](){ ++Shared->Starts; Shared->BlockStarted=FPlatformTime::Seconds(); Shared->bPlaying=true; });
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
			bool Changed=false; int32 SnapshotTextPixels=0,MaxTextBlueDifference=0,ChangingSections=0,ChangingTextPairs=0,PreviousCoverage=0;
			const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/LoadingTriangleGrid_20261210/RealTravel");
			IFileManager::Get().MakeDirectory(*Directory,true);
			for (int32 I=0;I<Samples->Frames.Num();++I)
			{
				const auto& Frame=Samples->Frames[I];
				int32 TextCoverage=0;
				for (const auto& Pixel:Frame)
				{
					if (Pixel.R==255 && Pixel.G==0) { ++SnapshotTextPixels; MaxTextBlueDifference=FMath::Max(MaxTextBlueDifference,FMath::Abs(int32(Pixel.B)-Samples->ReferenceTextBlue)); }
					if (Pixel.R>120 && Pixel.R>Pixel.G*3 && Pixel.R>Pixel.B*1.5) { ++TextCoverage; }
				}
				if (I && Frame.Num()==Samples->Frames[0].Num())
				{ for (int32 P=0;P<Samples->Size.X*Samples->Size.Y/4;P+=13) { Changed|=Frame[P]!=Samples->Frames[0][P]; } }
				if (I && Samples->Sections[I]==Samples->Sections[I-1])
				{
					bool ChangedInsideSection=false;
					for (int32 P=0;P<Samples->Size.X*Samples->Size.Y/4;P+=13) { ChangedInsideSection|=Frame[P]!=Samples->Frames[I-1][P]; }
					if (ChangedInsideSection) { ++ChangingSections; }
					if (FMath::Abs(TextCoverage-PreviousCoverage)>20) { ++ChangingTextPairs; }
				}
				PreviousCoverage=TextCoverage;
				TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Samples->Size.X,Samples->Size.Y,Frame,PNG);
				FFileHelper::SaveArrayToFile(PNG,*(Directory/FString::Printf(TEXT("Loading_%02d.png"),I)));
			}
			Test->TestTrue(TEXT("Background pixels change between frames inside the same blocking section"),Changed && ChangingSections>0);
			Test->TestTrue(TEXT("Text continues drawing or fading inside a game-thread blocking section"),ChangingTextPairs>0);
			Test->AddInfo(FString::Printf(TEXT("ChangingFramePairsInsideSameBlock=%d"),ChangingSections));
			Test->TestTrue(TEXT("Cached text retains the original live window color"),Samples->ReferenceTextBlue!=INDEX_NONE && SnapshotTextPixels>100 && MaxTextBlueDifference<=2);
			Test->AddInfo(FString::Printf(TEXT("TextReferenceBlue=%d SnapshotTextPixels=%d MaxBlueDifference=%d"),Samples->ReferenceTextBlue,SnapshotTextPixels,MaxTextBlueDifference));
			Test->AddInfo(FString::Printf(TEXT("Target=%s BlockingSections=%d PresentedSamples=%d Span=%.3fs Changed=%d"),*World->GetOutermost()->GetName(),Samples->Starts.load(),Samples->Frames.Num(),Samples->Times.Num()>1?Samples->Times.Last()-Samples->Times[0]:0.,Changed));
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLoadingRealTravelTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.RealMapTravel",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALLoadingRealTravelTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingRealTravelProbe>(this)); return true; }

namespace
{
	struct FReturnTitleMovieFrames
	{
		std::atomic<double> MovieStarted{0.};
		FIntPoint Size = FIntPoint::ZeroValue;
		TArray<TArray<FColor>> Pixels;
		double LastCapture = 0.;

		void Capture(ISlateViewportProvider& Provider)
		{
			const double Started = MovieStarted.load();
			const double Now = FPlatformTime::Seconds();
			// Compare frames after the entrance, while the game thread is still blocked.
			if (Started <= 0. || Now - Started < .45 || Now - LastCapture < .15 || Pixels.Num() >= 5) { return; }
			auto* Buffer = Provider.GetBackBufferResource();
			if (!Buffer) { return; }
			const FIntPoint Extent = Buffer->GetSizeXY();
			if (Extent.X < 64 || Extent.Y < 64 || (Pixels.Num() && Size != Extent)) { return; }
			FReadSurfaceDataFlags Flags;
			Flags.SetLinearToGamma(false);
			TArray<FColor> Frame;
			FRHICommandListExecutor::GetImmediateCommandList().ReadSurfaceData(
				Buffer, FIntRect(FIntPoint::ZeroValue, Extent), Frame, Flags);
			if (Frame.Num() == Extent.X * Extent.Y)
			{
				Size = Extent;
				Pixels.Add(MoveTemp(Frame));
				LastCapture = Now;
			}
		}
	};

	class FReturnTitleMovieProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase& Test;
		TWeakObjectPtr<UHALNetworkGameInstance> GI;
		TSharedRef<FReturnTitleMovieFrames, ESPMode::ThreadSafe> Frames =
			MakeShared<FReturnTitleMovieFrames, ESPMode::ThreadSafe>();
		FDelegateHandle StartHandle, FinishHandle, DelayHandle, CaptureHandle;
		double Deadline = FPlatformTime::Seconds() + 90.;
		double RequestedAt = 0.;
		float FrozenProgress = -1.f;
		bool bReturnedFromMovie = false;
		bool bCheckedViewport = false;
		bool bRequested = false;

	public:
		explicit FReturnTitleMovieProbe(FAutomationTestBase& InTest) : Test(InTest) {}

		~FReturnTitleMovieProbe()
		{
			FCoreUObjectDelegates::PreLoadMapWithContext.Remove(DelayHandle);
			if (auto* Player = GetMoviePlayer())
			{
				Player->OnMoviePlaybackStarted().Remove(StartHandle);
				Player->OnMoviePlaybackFinished().Remove(FinishHandle);
			}
			if (CaptureHandle.IsValid())
			{
				FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(CaptureHandle);
				FlushRenderingCommands();
			}
		}

		bool Update() override
		{
			if (!bRequested)
			{
				for (const auto& Context : GEngine->GetWorldContexts())
				{
					if (Context.WorldType == EWorldType::Game && Context.World())
					{
						GI = Context.World()->GetGameInstance<UHALNetworkGameInstance>();
						break;
					}
				}
				if (!GI.IsValid() || FHALWidgetExtensionTestAccess::IsEntryWorld(GI->GetWorld()) || !IsMoviePlayerEnabled())
				{
					Test.AddError(TEXT("Run in a standalone practice map with MoviePlayer enabled"));
					return true;
				}
				FAssetCompilingManager::Get().FinishAllCompilation();
				if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
				StartHandle = GetMoviePlayer()->OnMoviePlaybackStarted().AddLambda([this]()
				{
					if (const auto* Widget = Cast<UHALTravelLoadingWidget>(FHALWidgetExtensionTestAccess::TravelWidget(GI.Get())))
					{
						FrozenProgress = Widget->GetDisplayedProgress();
						const auto* Bar = Widget->GetWidgetFromName(TEXT("CP_LoadingProgress"));
						const double Handoff = FPlatformTime::Seconds() - RequestedAt;
						Test.TestTrue(TEXT("Travel hands off before the viewport introduction has finished"),
							Bar && Bar->GetRenderOpacity() < 1.f && Handoff < .40);
						Test.AddInfo(FString::Printf(TEXT("Return title movie handoff in %.3fs"), Handoff));
						Frames->MovieStarted.store(FPlatformTime::Seconds());
					}
				});
				FinishHandle = GetMoviePlayer()->OnMoviePlaybackFinished().AddLambda([this]()
				{
					if (Frames->MovieStarted.exchange(0.) <= 0.) { return; }
					if (const auto* Widget = Cast<UHALTravelLoadingWidget>(FHALWidgetExtensionTestAccess::TravelWidget(GI.Get())))
					{
						Test.TestEqual(TEXT("The progress curve was frozen during the blocked handoff"),
							Widget->GetDisplayedProgress(), FrozenProgress);
						bReturnedFromMovie = true;
					}
				});
				DelayHandle = FCoreUObjectDelegates::PreLoadMapWithContext.AddLambda(
					[this](const FWorldContext& Context, const FString&)
					{
						if (Context.OwningGameInstance == GI.Get() && Frames->MovieStarted.load() > 0.)
						{
							// Hold only this test's game thread long enough for independent movie presents.
							FPlatformProcess::SleepNoStats(1.25f);
						}
					});
				CaptureHandle = FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddLambda(
					[Samples = Frames](SWindow&, ISlateViewportProvider& Provider) { Samples->Capture(Provider); });
				bRequested = true;
				RequestedAt = FPlatformTime::Seconds();
				GI->ReturnToEntry(FText::GetEmpty());
				return false;
			}

			if (FPlatformTime::Seconds() > Deadline)
			{
				Test.AddError(TEXT("The return-to-title presentation did not finish"));
				return true;
			}
			if (bReturnedFromMovie && !bCheckedViewport && GI.IsValid())
			{
				const auto* Widget = FHALWidgetExtensionTestAccess::TravelWidget(GI.Get());
				const auto* Bar = Widget ? Widget->GetWidgetFromName(TEXT("CP_LoadingProgress")) : nullptr;
				if (Bar)
				{
					Test.TestTrue(TEXT("The viewport returns at the shared clock's completed introduction"),
						FMath::IsNearlyEqual(Bar->GetRenderOpacity(), 1.f));
					bCheckedViewport = true;
				}
			}
			if (!GI.IsValid() || !GI->GetWorld() || !FHALWidgetExtensionTestAccess::IsEntryWorld(GI->GetWorld())
				|| FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()))
			{
				return false;
			}

			FlushRenderingCommands();
			Test.TestTrue(TEXT("Actual return travel used MoviePlayer and resumed the viewport"), bReturnedFromMovie);
			Test.TestTrue(TEXT("The visible viewport was sampled after the movie handoff"), bCheckedViewport);
			if (!Test.TestTrue(TEXT("Multiple movie frames presented after the introduction"), Frames->Pixels.Num() >= 2))
			{
				return true;
			}
			const auto& First = Frames->Pixels[0];
			const auto& Last = Frames->Pixels.Last();
			const int32 Width = Frames->Size.X;
			const int32 Height = Frames->Size.Y;
			const FString Output = FPaths::ProjectSavedDir() / TEXT("Diagnostics/TitleLoadingProgressMigration_20261214");
			for (const int32 Index : {0, Frames->Pixels.Num() - 1})
			{
				TArray64<uint8> PNG;
				FImageUtils::PNGCompressImageArray(Width, Height, Frames->Pixels[Index], PNG);
				FFileHelper::SaveArrayToFile(PNG, *(Output / FString::Printf(TEXT("ReturnMovie_Frame_%d.png"), Index)));
			}
			int32 BackgroundChanges = 0;
			int32 CenterChanges = 0;
			int32 FillPixelsFirst = 0;
			int32 FillPixelsLast = 0;
			const auto IsFill = [](FColor Pixel) { return Pixel.R > 150 && Pixel.G < 60 && Pixel.B > 70; };
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; ++X)
				{
					const int32 Index = Y * Width + X;
					const bool bChanged = First[Index] != Last[Index];
					if (X < Width / 6 && Y < Height / 5) { BackgroundChanges += bChanged; }
					if (X > Width / 3 && X < Width * 3 / 5 && Y > Height / 4 && Y < Height * 2 / 3)
					{
						const auto IsDarkRing = [](FColor Pixel) { return Pixel.R < 150 && Pixel.B > Pixel.R + 10; };
						CenterChanges += bChanged && (IsDarkRing(First[Index]) || IsDarkRing(Last[Index]));
					}
					FillPixelsFirst += IsFill(First[Index]);
					FillPixelsLast += IsFill(Last[Index]);
				}
			}
			Test.AddInfo(FString::Printf(TEXT("Stable movie frames %d, background changes %d, ring changes %d, fixed fill pixels %d/%d"),
				Frames->Pixels.Num(), BackgroundChanges, CenterChanges, FillPixelsFirst, FillPixelsLast));
			Test.TestTrue(TEXT("The triangle grid animates while the game thread is blocked"), BackgroundChanges > 0);
			Test.TestTrue(TEXT("Dark radial arcs rotate while the game thread is blocked"), CenterChanges > 20);
			Test.TestTrue(TEXT("The frozen loading-bar fill renders identically in the movie frames"),
				FillPixelsFirst > 0 && FillPixelsFirst == FillPixelsLast);
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALReturnTitleMovieTest, "HAL.FutureCreation.GameFlow.ReturnTitleMovie",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALReturnTitleMovieTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FReturnTitleMovieProbe>(*this));
	return true;
}

namespace
{
	/** Start from the saved main menu with normal DDC, then use the actual Create Room action. */
	class FHALLoadingEntryHostProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		double Started=FPlatformTime::Seconds(); bool bRequested=false;
	public:
		explicit FHALLoadingEntryHostProbe(FAutomationTestBase* InTest):Test(InTest) {}
		bool Update() override
		{
			if (FPlatformTime::Seconds()-Started>90.) { Test->AddError(TEXT("Main menu Create Room did not reach a visible practice room")); return true; }
			UWorld* World=nullptr;
			for (const auto& Context:GEngine->GetWorldContexts()) { if (Context.WorldType==EWorldType::Game) { World=Context.World(); break; } }
			auto* GI=World?World->GetGameInstance<UHALNetworkGameInstance>():nullptr;
			if (!GI || !GI->GetFirstLocalPlayerController()) { return false; }
			if (!bRequested)
			{
				if (!Test->TestTrue(TEXT("Start this probe on the configured production entry map"),FHALWidgetExtensionTestAccess::IsEntryWorld(World))) { return true; }
				if (!Test->TestTrue(TEXT("Normal-cache startup prepares all loading resources before Create Room"),FHALWidgetExtensionTestAccess::LoadingReady(GI))) { return true; }
				TArray<UUserWidget*> Widgets; UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World,Widgets,UHALArcadeEntryWidget::StaticClass(),true);
				for (auto* Widget:Widgets)
				{
					if (Widget->GetGameInstance()!=GI) { continue; }
					auto* Entry=CastChecked<UHALArcadeEntryWidget>(Widget); Entry->OpenConnections();
					bRequested=Entry->HostRoom();
					if (!Test->TestTrue(TEXT("The saved main menu Create Room action is accepted"),bRequested)) { return true; }
					return false;
				}
				return false;
			}
			if (FHALWidgetExtensionTestAccess::IsEntryWorld(World) || GI->IsConnecting()) { return false; }
			auto* State=World->GetGameState<AHALMatchGameState>();
			if (!State || !State->GetRoom() || State->GetRoom()->GetData().Phase!=EHALRoomPhase::Open) { return false; }
			TArray<UUserWidget*> Widgets; UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World,Widgets,UHALPracticeRoomWidget::StaticClass(),true);
			if (Widgets.IsEmpty() || FHALWidgetExtensionTestAccess::TravelWidget(GI)) { return false; }
			Test->TestEqual(TEXT("Create Room still opens the original Listen Server"),World->GetNetMode(),NM_ListenServer);
			Test->TestTrue(TEXT("Loading resources remain ready after room entry"),FHALWidgetExtensionTestAccess::LoadingReady(GI));
			Test->AddInfo(FString::Printf(TEXT("Production entry Create Room reached visible room %s in %.2fs"),*World->GetOutermost()->GetName(),FPlatformTime::Seconds()-Started));
			return true;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLoadingEntryHostTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.EntryHostTravel",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALLoadingEntryHostTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingEntryHostProbe>(this)); return true; }

namespace
{
	// Real viewport playback and the normal authority Start action, without seeking or injecting finish events.
	class FHALLoadingLoopTravelProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		TWeakObjectPtr<UHALNetworkGameInstance> GI;
		TStrongObjectPtr<UHALGameFlowScreenWidget> Preview{nullptr};
		TStrongObjectPtr<UHALMapLoadingTextWidget> Text{nullptr};
		FDelegateHandle Completion,MovieStart,MovieFinish;
		TArray<FTSTicker::FDelegateHandle> HandoffChecks;
		double Started=FPlatformTime::Seconds(),RoundStarted=0,FinishRequested=0,NextRequest=0;
		int32 Step=0,Notifications=0,BlockingSections=0,ResumedSections=0;
		double PausedPhase=0.,BlockedAt=0.;
		int32 PausedCycles=0;
		bool bSawResources=false,bSawReadyHeld=false,bPreviewFirst=true,bCheckedStartup=false,bCheckFrameTimes=false;
		double NativeFastStarted=0.; bool bNativeFastDone=false;
		TArray<TPair<IConsoleVariable*,FString>> OriginalStreaming;
		FDelegateHandle SceneSnapshotHandle;
		FDelegateHandle ScenePixelsHandle;
		bool bReadScene=false,bSceneSnapshotQueued=false;
		TArray<FColor> ScenePixels;
		FIntPoint SceneSize=FIntPoint::ZeroValue;
		void CheckStreamingRestored()
		{ for (const auto& Value:OriginalStreaming) { Test->TestEqual(TEXT("MAP loading restores every temporary streaming control"),Value.Key->GetString(),Value.Value); } }
		void ClearPreview()
		{
			if (Preview) { Preview->OnLoadingFinished.Remove(Completion); Preview->UpdateActive(false); Preview->RemoveFromParent(); Preview.Reset(); }
			Text.Reset();
		}
		bool CreatePreview(AHALPlayerController* PC)
		{
			auto* Class=LoadClass<UHALGameFlowScreenWidget>(nullptr,TEXT("/Game/UI/GameFlow/Screens/MatchFlow/WBP_GF_Loading.WBP_GF_Loading_C"));
			Preview.Reset(CreateWidget<UHALGameFlowScreenWidget>(PC,Class));
			if (!Preview) { Test->AddError(TEXT("The saved loading screen is unavailable")); return false; }
			Preview->AddToViewport(5000); Preview->UpdateActive(false); Preview->PresentView(FHALRoomView()); Preview->UpdateActive(true);
			Text.Reset(Cast<UHALMapLoadingTextWidget>(Preview->GetWidgetFromName(TEXT("WBP_MapLoadingText"))));
			if (!Text) { Test->AddError(TEXT("The saved loading text is unavailable")); return false; }
			Completion=Preview->OnLoadingFinished.AddLambda([this](){ ++Notifications; });
			RoundStarted=FPlatformTime::Seconds(); return true;
		}
	public:
		explicit FHALLoadingLoopTravelProbe(FAutomationTestBase* InTest,bool bColdUI=false,bool bMeasure=false,bool bScene=false):Test(InTest),bPreviewFirst(!bColdUI),bCheckFrameTimes(bMeasure),bReadScene(bScene)
		{
			if (bColdUI) { Step=4; }
			for (const TCHAR* Name:{TEXT("s.UseUnifiedTimeBudgetForStreaming"),TEXT("s.AsyncLoadingTimeLimit"),TEXT("s.PriorityAsyncLoadingExtraTime"),
				TEXT("s.LevelStreamingActorsUpdateTimeLimit"),TEXT("s.PriorityLevelStreamingActorsUpdateExtraTime"),TEXT("s.LevelStreamingComponentsRegistrationGranularity"),
				TEXT("r.Streaming.AmortizeCPUToGPUCopy"),TEXT("r.Streaming.MaxNumTexturesToStreamPerFrame")})
			{ if (auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name)) { OriginalStreaming.Emplace(Variable,Variable->GetString()); } }
		}
		~FHALLoadingLoopTravelProbe()
		{
			UGameViewportClient::OnViewportRendered().Remove(SceneSnapshotHandle); FlushRenderingCommands();
			UGameViewportClient::OnScreenshotCaptured().Remove(ScenePixelsHandle);
			ClearPreview();
			for (auto Handle:HandoffChecks) { FTSTicker::GetCoreTicker().RemoveTicker(Handle); }
			if (GetMoviePlayer()) { GetMoviePlayer()->OnMoviePlaybackStarted().Remove(MovieStart); GetMoviePlayer()->OnMoviePlaybackFinished().Remove(MovieFinish); }
		}
		bool Update() override
		{
			const double Now=FPlatformTime::Seconds();
			if (Now-Started>150) { Test->AddError(FString::Printf(TEXT("Loading loop travel timeout: Step=%d Resources=%d HeldReady=%d"),Step,bSawResources,bSawReadyHeld)); return true; }
			if (!GI.IsValid())
			{
				for (const auto& C:GEngine->GetWorldContexts())
				{ if (C.WorldType==EWorldType::Game && C.World()) { GI=C.World()->GetGameInstance<UHALNetworkGameInstance>(); break; } }
				if (!GI.IsValid()) { Test->AddError(TEXT("Run in standalone -game on the development practice room")); return true; }
			}
			auto* World=GI->GetWorld(); auto* PC=World?Cast<AHALPlayerController>(World->GetFirstPlayerController()):nullptr;
			if (!PC) { return false; }
			if (Step==0)
			{
				if (!CreatePreview(PC)) { return true; }
				Test->TestFalse(TEXT("A naturally playing first round holds immediate readiness"),Preview->RequestLoadingFinish());
				Step=1; return false;
			}
			if (Step==1)
			{
				if (!Notifications) { return false; }
				Test->TestEqual(TEXT("Immediate readiness releases after exactly one natural fade"),FHALMapLoadingTextTestAccess::Cycles(Text.Get()),1);
				Test->TestTrue(TEXT("The first round was displayed for its full duration"),Now-RoundStarted>=2.3);
				ClearPreview(); Notifications=0; if (!CreatePreview(PC)) { return true; }
				Step=2; return false;
			}
			if (Step==2)
			{
				const float Cursor=Text->GetAnimationCurrentTime(FHALMapLoadingTextTestAccess::Animation(Text.Get()));
				if (FHALMapLoadingTextTestAccess::Cycles(Text.Get())<2 || Cursor<.2f || Cursor>1.5f) { return false; }
				Test->TestFalse(TEXT("Readiness in the third natural round waits for that round"),Preview->RequestLoadingFinish());
				FinishRequested=Now; Step=3; return false;
			}
			if (Step==3)
			{
				if (!Notifications) { return false; }
				Test->TestEqual(TEXT("A slow load completes three full natural rounds"),FHALMapLoadingTextTestAccess::Cycles(Text.Get()),3);
				Test->TestTrue(TEXT("The third round is not cut at readiness"),Now-FinishRequested>.7);
				ClearPreview(); Step=4;
			}
			if (Step>=4 && !MovieStart.IsValid())
			{
				if (bReadScene && !SceneSnapshotHandle.IsValid())
				{
					ScenePixelsHandle=UGameViewportClient::OnScreenshotCaptured().AddLambda([this](int32 Width,int32 Height,const TArray<FColor>& Pixels)
					{ SceneSize=FIntPoint(Width,Height); ScenePixels=Pixels; });
					SceneSnapshotHandle=UGameViewportClient::OnViewportRendered().AddLambda([this](FViewport* Viewport)
					{
						if (bSceneSnapshotQueued || !GI.IsValid() || !FHALWidgetExtensionTestAccess::TravelWidget(GI.Get())
							|| !FHALWidgetExtensionTestAccess::ResourcesReady(GI.Get()) || GI->GetGameViewportClient()->bDisableWorldRendering
							|| !FHALWidgetExtensionTestAccess::LoadingFrameTiming(GI.Get()).bSceneRenderedBeforeExit
							|| GI->GetGameViewportClient()->Viewport!=Viewport) { return; }
						bSceneSnapshotQueued=true;
						FScreenshotRequest::RequestScreenshot(TEXT("HALMatchBeforeLoadingExit"),false,false);
					});
				}
				if (!bCheckedStartup)
				{
					bCheckedStartup=true;
					Test->TestTrue(TEXT("The room is entered only after loading UI preparation and its GPU fence complete"),FHALWidgetExtensionTestAccess::LoadingReady(GI.Get()));
					auto* Cached=Cast<UHALGameFlowScreenWidget>(FHALWidgetExtensionTestAccess::PreparedLoadingWidget(GI.Get()));
					auto* Atlas=FHALWidgetExtensionTestAccess::LoadingAtlas(GI.Get());
					if (!Test->TestNotNull(TEXT("Startup prepared the configured loading page before map travel"),Cached)
						|| !Test->TestNotNull(TEXT("Startup cached the original text animation for the loading thread"),Atlas)) { return true; }
					Test->TestNull(TEXT("Startup never shows a separate loading overlay"),FHALWidgetExtensionTestAccess::TravelWidget(GI.Get()));
					Test->TestEqual(TEXT("Startup cache is not a displayed loading round"),FHALMapLoadingTextTestAccess::Cycles(Cached->FindLoadingText()),0);
					auto* Root=Cast<USizeBox>(Cached->FindLoadingText()->GetRootWidget());
					const FIntPoint Size(FMath::CeilToInt(Root->IsWidthOverride()?Root->GetWidthOverride():Root->GetDesiredSize().X),
						FMath::CeilToInt(Root->IsHeightOverride()?Root->GetHeightOverride():Root->GetDesiredSize().Y));
					const int32 Columns=Atlas->SizeX/(Size.X+2);
					int32 FirstCoverage=0,MiddleCoverage=0,FinalCoverage=0;
					for (int32 Frame:{0,60,108,142})
					{
						const FIntPoint Origin((Frame%Columns)*(Size.X+2)+1,(Frame/Columns)*(Size.Y+2)+1);
						TArray<FColor> Pixels; FReadSurfaceDataFlags Flags; Flags.SetLinearToGamma(false);
						Test->TestTrue(TEXT("Cached animation frame reads back from the GPU"),Atlas->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags,FIntRect(Origin,Origin+Size)));
						int32 Coverage=0; for (const auto& Pixel:Pixels) { Coverage+=Pixel.A>4?1:0; }
						if (Frame==0) { FirstCoverage=Coverage; } if (Frame==60) { MiddleCoverage=Coverage; } if (Frame==108) { FinalCoverage=Coverage; }
						if (Frame==142) { Test->TestEqual(TEXT("The cached fade ends fully transparent"),Coverage,0); }
						const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/LoadingStartup_20261211/Frames");
						IFileManager::Get().MakeDirectory(*Directory,true);
						TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
						FFileHelper::SaveArrayToFile(PNG,*(Directory/FString::Printf(TEXT("Frame_%03d.png"),Frame)));
					}
					Test->TestTrue(TEXT("Cached frames retain the original MAP drawing and LOADING entrance"),FirstCoverage<MiddleCoverage && MiddleCoverage<FinalCoverage);
				}
				MovieStart=GetMoviePlayer()->OnMoviePlaybackStarted().AddLambda([this]()
				{
					if (auto* S=Cast<UHALGameFlowScreenWidget>(FHALWidgetExtensionTestAccess::TravelWidget(GI.Get())))
					{
						Test->TestTrue(TEXT("Real travel reuses the startup-prepared loading instance"),S==FHALWidgetExtensionTestAccess::PreparedLoadingWidget(GI.Get()));
						Test->TestNull(TEXT("MAP blocking playback uses cached animation without a foreground capture"),FHALWidgetExtensionTestAccess::TravelForeground(GI.Get()));
						Test->TestTrue(TEXT("A single cached playback covers viewport and blocking frames"),FHALWidgetExtensionTestAccess::ContinuousLoading(GI.Get()));
						Text.Reset(Cast<UHALMapLoadingTextWidget>(S->GetWidgetFromName(TEXT("WBP_MapLoadingText"))));
						if (Text)
						{
							PausedPhase=FHALWidgetExtensionTestAccess::LoadingPhase(GI.Get()); BlockedAt=FPlatformTime::Seconds();
							PausedCycles=FHALMapLoadingTextTestAccess::Cycles(Text.Get()); ++BlockingSections;
						}
					}
				});
				MovieFinish=GetMoviePlayer()->OnMoviePlaybackFinished().AddLambda([this]()
				{
					if (Text)
					{
						const double Expected=FMath::Fmod(PausedPhase+FPlatformTime::Seconds()-BlockedAt,Text->GetLoadingLoopSeconds());
						const double Actual=FHALWidgetExtensionTestAccess::LoadingPhase(GI.Get()),Difference=FMath::Abs(Actual-Expected);
						Test->AddInfo(FString::Printf(TEXT("Continuous clock: Expected=%.3f Actual=%.3f"),Expected,Actual));
						Test->TestTrue(TEXT("Blocking playback shares the viewport clock without a restart or paused section"),FMath::Min(Difference,Text->GetLoadingLoopSeconds()-Difference)<.03);
						++ResumedSections;
					}
				});
			}
			auto* State=World->GetGameState<AHALMatchGameState>(); auto* Room=State?State->GetRoom():nullptr;
			auto* PS=PC->GetPlayerState<AHALPlayerState>(); if (!Room || !PS) { return false; }
			if (Step==4)
			{
				if (bPreviewFirst && !bNativeFastDone)
				{
					if (NativeFastStarted==0.)
					{
						GI->BeginTravelPresentation(true); NativeFastStarted=Now;
						Test->TestTrue(TEXT("The engine keeps a positive bounded async loading budget"),IConsoleManager::Get().FindConsoleVariable(TEXT("s.AsyncLoadingTimeLimit"))->GetFloat()>0.f);
						Test->TestFalse(TEXT("Immediate readiness also protects the first native-cached round"),FHALWidgetExtensionTestAccess::FinishTravel(GI.Get()));
						return false;
					}
					if (FHALWidgetExtensionTestAccess::TravelWidget(GI.Get())) { return false; }
					auto* Cached=Cast<UHALGameFlowScreenWidget>(FHALWidgetExtensionTestAccess::PreparedLoadingWidget(GI.Get()));
					Test->TestEqual(TEXT("The immediately ready native presentation completes exactly one round"),FHALMapLoadingTextTestAccess::Cycles(Cached->FindLoadingText()),1);
					Test->TestTrue(TEXT("The cached first round lasts through its full fade"),Now-NativeFastStarted>=2.35);
					GI->BeginTravelPresentation(true); FHALWidgetExtensionTestAccess::EndTravel(GI.Get());
					Test->TestFalse(TEXT("Forced cancellation removes the native playback"),FHALWidgetExtensionTestAccess::ContinuousLoading(GI.Get()));
					Test->TestFalse(TEXT("Forced cancellation restores world rendering"),GI->GetGameViewportClient()->bDisableWorldRendering);
					CheckStreamingRestored();
					bNativeFastDone=true; Text.Reset();
				}
				if (Now<NextRequest || PC->IsRoomRequestPending()) { return false; } NextRequest=Now+.2;
				auto* Catalog=Room->GetData().Catalog.LoadSynchronous(); if (!Catalog || Catalog->Vehicles.IsEmpty()) { return false; }
				if (PS->GetRoomData().VehicleId.IsNone()) { PC->SelectRoomVehicle(Catalog->Vehicles[0].VehicleId); }
				else if (PS->GetRoomData().Phase==EHALRoomPlayerPhase::Selecting) { PC->ConfirmRoomVehicle(); }
				else if (Room->CheckStart(PC)==EHALRoomResult::Accepted)
				{
					Test->AddInfo(TEXT("Starting the formal resource preload and seamless match travel"));
					RoundStarted=Now; PC->RequestStartMatch(); Step=5;
				}
				return false;
			}
			bSawResources|=FHALWidgetExtensionTestAccess::ResourcesActive(GI.Get());
			auto* Overlay=FHALWidgetExtensionTestAccess::TravelWidget(GI.Get());
			if (Overlay && FHALWidgetExtensionTestAccess::ResourcesReady(GI.Get()))
			{
				bSawReadyHeld=true;
				Test->TestFalse(TEXT("A ready resource set cannot acknowledge before the visible round finishes"),PS->GetRoomData().bClientLoaded);
			}
			if (UWorld::RemovePIEPrefix(World->GetOutermost()->GetName())!=TEXT("/Game/Maps/MVPB_Match") || World->IsInSeamlessTravel()
				|| Overlay || Room->GetData().Phase==EHALRoomPhase::Loading) { return false; }
			Test->TestTrue(TEXT("The formal round reached real resource readiness"),bSawResources && FHALWidgetExtensionTestAccess::ResourcesReady(GI.Get()));
			Test->TestTrue(TEXT("At least one complete text round precedes the real match handoff"),Text && FHALMapLoadingTextTestAccess::Cycles(Text.Get())>=1);
			Test->TestTrue(TEXT("Only a few real blocking sections hand off the same continuous presentation"),BlockingSections>0 && BlockingSections<=8 && ResumedSections==BlockingSections);
			Test->TestTrue(TEXT("The match acknowledges loading after the overlay has finished"),PS->GetRoomData().bClientLoaded);
			Test->TestFalse(TEXT("World rendering is restored after MAP loading"),GI->GetGameViewportClient()->bDisableWorldRendering);
			Test->TestTrue(TEXT("The actual Match camera draw completed on the GPU before the loading page exited"),FHALWidgetExtensionTestAccess::LoadingFrameTiming(GI.Get()).bSceneRenderedBeforeExit);
			if (bReadScene)
			{
				FlushRenderingCommands();
				Test->TestTrue(TEXT("A real scene buffer was captured while Loading still covered the match"),bSceneSnapshotQueued && ScenePixels.Num()==SceneSize.X*SceneSize.Y);
				int32 SceneCoverage=0; for (const auto& Pixel:ScenePixels) { SceneCoverage+=Pixel.G>=Pixel.R && Pixel.G>40?1:0; }
				Test->TestTrue(TEXT("The pre-exit buffer contains the 3D match rather than the purple loading page"),SceneCoverage>ScenePixels.Num()/20);
				if (!ScenePixels.IsEmpty())
				{
					TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(SceneSize.X,SceneSize.Y,ScenePixels,PNG);
					FFileHelper::SaveArrayToFile(PNG,*(FPaths::ProjectSavedDir()/TEXT("Diagnostics/LoadingRender_20261212/MatchBeforeLoadingExit.png")));
				}
			}
			CheckStreamingRestored();
			if (bCheckFrameTimes)
			{
				const auto& T=FHALWidgetExtensionTestAccess::LoadingFrameTiming(GI.Get());
				Test->AddInfo(FString::Printf(TEXT("Full loading frame times: Frames=%d Duration=%.3fs First=%.2f P50=%.2f P95=%.2f P99=%.2f Max=%.2f >33=%d >50=%d >100=%d"),
					T.Frames,T.Seconds,T.FirstPresentMs,T.P50ms,T.P95ms,T.P99ms,T.MaxMs,T.Over33ms,T.Over50ms,T.Over100ms));
				Test->TestTrue(TEXT("Frame timing covers the full real preload, not a few image samples"),T.Frames>=60 && T.Seconds>=2.3);
				Test->TestTrue(TEXT("First MAP frame appears within 100ms"),T.FirstPresentMs<=100.);
				Test->TestTrue(TEXT("95 percent of presented frames stay within 33.34ms"),T.P95ms<=33.34);
				Test->TestTrue(TEXT("99 percent of presented frames stay within 50ms"),T.P99ms<=50.);
				Test->TestTrue(TEXT("No loading presentation gap exceeds 100ms"),T.Over100ms==0);
				Test->TestTrue(TEXT("Actual rendered text frames keep advancing"),T.AnimationFrames>=60 && T.MaxAnimationHoldMs<=50.);
				Test->AddInfo(FString::Printf(TEXT("Visible animation: Changes=%d Repeated=%d MaxHold=%.2fms MovieSections=%d SceneGPUReady=%d"),
					T.AnimationFrames,T.RepeatedFrames,T.MaxAnimationHoldMs,T.MovieSections,int32(T.bSceneRenderedBeforeExit)));
			}
			Test->AddInfo(FString::Printf(TEXT("NaturalRounds=%s RealTravelRounds=%d BlockingSections=%d ReadyHeld=%d TravelSeconds=%.2f"),bPreviewFirst?TEXT("1,3"):TEXT("skipped"),Text?FHALMapLoadingTextTestAccess::Cycles(Text.Get()):0,BlockingSections,bSawReadyHeld,Now-RoundStarted));
			return true;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLoadingLoopTravelTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.CompleteLoopTravel",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALLoadingLoopTravelTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingLoopTravelProbe>(this)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLoadingColdUIWarmupTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.ColdUIWarmupTravel",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALLoadingColdUIWarmupTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingLoopTravelProbe>(this,true)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLoadingFrameTimeTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.FullLoadingFrameTimes",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALLoadingFrameTimeTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingLoopTravelProbe>(this,true,true)); return true; }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALProductionLoadingFlowTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.ProductionLoadingFlow",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALProductionLoadingFlowTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingEntryHostProbe>(this));
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingLoopTravelProbe>(this,true,true));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMatchDrawBeforeLoadingExitTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.MatchDrawBeforeLoadingExit",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALMatchDrawBeforeLoadingExitTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingEntryHostProbe>(this));
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLoadingLoopTravelProbe>(this,true,false,true));
	return true;
}

namespace
{
	class FHALNativeLoadingPreviewProbe : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test; TWeakObjectPtr<UHALNetworkGameInstance> GI;
		double Started=0.;
	public:
		explicit FHALNativeLoadingPreviewProbe(FAutomationTestBase* InTest):Test(InTest) {}
		bool Update() override
		{
			if (!GI.IsValid())
			{
				for (const auto& Context:GEngine->GetWorldContexts())
				{ if (Context.WorldType==EWorldType::Game && Context.World()) { GI=Context.World()->GetGameInstance<UHALNetworkGameInstance>(); break; } }
				if (!GI.IsValid()) { Test->AddError(TEXT("Preview needs a standalone game world")); return true; }
				GI->PreviewLoading(6.f); Started=FPlatformTime::Seconds();
				Test->TestTrue(TEXT("Script preview uses the real continuous cached playback"),FHALWidgetExtensionTestAccess::ContinuousLoading(GI.Get()));
				return false;
			}
			if (FPlatformTime::Seconds()-Started>15.) { Test->AddError(TEXT("Preview did not finish its round")); return true; }
			if (FHALWidgetExtensionTestAccess::TravelWidget(GI.Get())) { return false; }
			const auto& T=FHALWidgetExtensionTestAccess::LoadingFrameTiming(GI.Get());
			Test->TestTrue(TEXT("Pure preview never starts a MoviePlayer or a resource load"),T.MovieSections==0 && !FHALWidgetExtensionTestAccess::ResourcesActive(GI.Get()));
			Test->TestTrue(TEXT("Preview records the actual animation draw progression"),T.AnimationFrames>60);
			Test->AddInfo(FString::Printf(TEXT("Preview frame times: Frames=%d P95=%.2f P99=%.2f Max=%.2f Changes=%d MaxHold=%.2f"),T.Frames,T.P95ms,T.P99ms,T.MaxMs,T.AnimationFrames,T.MaxAnimationHoldMs));
			return true;
		}
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALNativeLoadingPreviewTest,"HAL.FutureCreation.GameFlow.LoadingTriangleGrid.NativeLoadingPreview",EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALNativeLoadingPreviewTest::RunTest(const FString&)
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALNativeLoadingPreviewProbe>(this)); return true; }
#endif
