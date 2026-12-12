#include "HALMapLoadingTextWidget.h"

#include "HALGameFlowWidgets.h"
#include "Animation/MovieScene2DTransformSection.h"
#include "Animation/MovieScene2DTransformTrack.h"
#include "Animation/WidgetAnimation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MovieScene.h"
#include "HAL/PlatformTime.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Tracks/MovieSceneFloatTrack.h"

namespace
{
	constexpr int32 LoadingFramesPerSecond=1000;
	float LoadingFinite(float Value,float Default,float Min,float Max)
	{ return FMath::Clamp(FMath::IsFinite(Value)?Value:Default,Min,Max); }
}

void UHALMapLoadingTextWidget::NativeConstruct()
{
	Super::NativeConstruct();
	OnNativeVisibilityChanged.RemoveAll(this);
	OnNativeVisibilityChanged.AddUObject(this,&ThisClass::HandleVisibility);
	// Embedded instances follow the parent's Loading panel events. A standalone preview/travel instance can play itself.
	if (!GetTypedOuter<UHALGameFlowScreenWidget>()) { SetMapLoadingActive(IsVisible()); }
}

bool UHALMapLoadingTextWidget::PreparePresentation()
{
	if (bPrepared) { return true; }
	MapImage=Cast<UImage>(GetWidgetFromName(TEXT("IMG_MAP")));
	MapReference=Cast<UTextBlock>(GetWidgetFromName(TEXT("TXT_MAPReference")));
	LoadingText=Cast<UTextBlock>(GetWidgetFromName(TEXT("TXT_LOADING")));
	auto* Clip=LoadingText?Cast<UCanvasPanel>(LoadingText->GetParent()):nullptr;
	auto* Root=Cast<USizeBox>(GetRootWidget());
	auto* MapSlot=MapImage?Cast<UCanvasPanelSlot>(MapImage->Slot):nullptr;
	auto* ClipSlot=Clip?Cast<UCanvasPanelSlot>(Clip->Slot):nullptr;
	if (!Root || Root->GetFName()!=TEXT("SB_Root") || !MapImage || !MapReference || !LoadingText
		|| !Clip || Clip->GetClipping()!=EWidgetClipping::ClipToBounds || !MapSlot || !ClipSlot
		|| MapReference->GetVisibility()!=ESlateVisibility::Collapsed || !RevealMaterial
		|| MapSlot->GetSize().X<=0 || MapSlot->GetSize().Y<=0 || ClipSlot->GetSize().X<=0 || ClipSlot->GetSize().Y<=0)
	{
		UE_LOG(LogTemp,Warning,TEXT("Map loading text %s is not ready: check its saved layout and Reveal Material."),*GetName());
		return false;
	}
	TArray<FMaterialParameterInfo> Parameters; TArray<FGuid> Ids;
	RevealMaterial->GetAllScalarParameterInfo(Parameters,Ids);
	if (!Parameters.ContainsByPredicate([](const FMaterialParameterInfo& P){return P.Name==TEXT("Progress");}))
	{
		UE_LOG(LogTemp,Warning,TEXT("Map loading text material has no Progress scalar: %s"),*RevealMaterial->GetPathName());
		return false;
	}
	OriginalMapBrush=MapImage->GetBrush(); OriginalMapOpacity=MapImage->GetRenderOpacity();
	OriginalRenderOpacity=GetRenderOpacity();
	LoadingFinalTransform=LoadingText->GetRenderTransform();
	MapFinalTransform=MapImage->GetRenderTransform();
	RevealInstance=UMaterialInstanceDynamic::Create(RevealMaterial,this);
	RevealInstance->SetVectorParameterValue(TEXT("TextColor"),MapReference->GetColorAndOpacity().GetSpecifiedColor());
	MapImage->SetBrushFromMaterial(RevealInstance); MapImage->SetRenderOpacity(1.f);
	// Include the final local X offset so the whole text begins to the left of the fixed clipping boundary.
	ForceLayoutPrepass();
	// The loading page centers SB_Root. Use its Designer logical units so DPI and
	// resolution scale the initial MAP center together with the unchanged final layout.
	const FVector2D RootSize(Root->IsWidthOverride()?Root->GetWidthOverride():Root->GetDesiredSize().X,
		Root->IsHeightOverride()?Root->GetHeightOverride():Root->GetDesiredSize().Y);
	const FVector2D FinalCenter=MapSlot->GetAnchors().Minimum*RootSize+MapSlot->GetPosition()
		+MapSlot->GetSize()*(FVector2D(.5,.5)-MapSlot->GetAlignment())+MapFinalTransform.Translation;
	MapStartTransform=MapFinalTransform;
	MapStartTransform.Translation+=RootSize*.5-FinalCenter;
	const auto* TextSlot=Cast<UCanvasPanelSlot>(LoadingText->Slot);
	const double Width=FMath::Max(LoadingText->GetDesiredSize().X,ClipSlot->GetSize().X);
	const double Left=TextSlot?TextSlot->GetPosition().X:0.;
	BuildPlayback(Width+FMath::Max(0.,Left+LoadingFinalTransform.Translation.X)+1.);
	bPrepared=true;
	SetRevealProgress(0.f);
	return true;
}

void UHALMapLoadingTextWidget::BuildPlayback(double SlideDistance)
{
	const double Draw=LoadingFinite(MapDrawSeconds,1.8f,.1f,20.f);
	LoadingStartFraction=ACompletionFraction; // Also normalizes older serialized start values for previews.
	const double Start=Draw*LoadingStartFraction;
	const double Slide=LoadingFinite(LoadingSlideSeconds,.45f,.1f,5.f);
	const double Hold=LoadingFinite(CompletedHoldSeconds,0.f,0.f,20.f);
	const double Fade=LoadingFinite(FadeOutSeconds,.5f,.1f,5.f);
	const int32 DrawFrame=FMath::RoundToInt(Draw*LoadingFramesPerSecond);
	const int32 StartFrame=FMath::RoundToInt(Start*LoadingFramesPerSecond);
	const int32 SlideFrames=FMath::Max(1,FMath::RoundToInt(Slide*LoadingFramesPerSecond));
	const int32 FadeStartFrame=FMath::Max(DrawFrame,StartFrame+SlideFrames)+FMath::RoundToInt(Hold*LoadingFramesPerSecond);
	const int32 FadeEndFrame=FadeStartFrame+FMath::Max(1,FMath::RoundToInt(Fade*LoadingFramesPerSecond));
	const int32 EndFrame=FadeEndFrame+1;
	PlaybackAnimation=NewObject<UWidgetAnimation>(this,NAME_None,RF_Transient);
	auto* Scene=NewObject<UMovieScene>(PlaybackAnimation,NAME_None,RF_Transient);
	PlaybackAnimation->MovieScene=Scene;
	Scene->SetTickResolutionDirectly(FFrameRate(LoadingFramesPerSecond,1));
	Scene->SetDisplayRate(FFrameRate(60,1)); Scene->SetPlaybackRange(0,EndFrame,false);
	const TRange<FFrameNumber> Range(FFrameNumber(0),FFrameNumber(EndFrame));

	const FGuid OwnerId=Scene->AddPossessable(GetName(),GetClass());
	FWidgetAnimationBinding OwnerBinding; OwnerBinding.AnimationGuid=OwnerId; OwnerBinding.bIsRootWidget=true;
	PlaybackAnimation->AnimationBindings.Add(OwnerBinding);
	auto* ProgressTrack=Scene->AddTrack<UMovieSceneFloatTrack>(OwnerId);
	ProgressTrack->SetPropertyNameAndPath(TEXT("RevealProgress"),TEXT("RevealProgress"));
	auto* ProgressSection=CastChecked<UMovieSceneFloatSection>(ProgressTrack->CreateNewSection());
	ProgressSection->SetRange(Range); ProgressSection->SetCompletionMode(EMovieSceneCompletionMode::KeepState);
	ProgressSection->GetChannel().AddLinearKey(0,0.f);
	ProgressSection->GetChannel().AddLinearKey(DrawFrame,1.f);
	ProgressTrack->AddSection(*ProgressSection);

	// Fade the independent text widget so the font material and LOADING share the same alpha.
	// The loading page's background is outside this widget and keeps its original opacity.
	auto* OpacityTrack=Scene->AddTrack<UMovieSceneFloatTrack>(OwnerId);
	OpacityTrack->SetPropertyNameAndPath(TEXT("RenderOpacity"),TEXT("RenderOpacity"));
	auto* OpacitySection=CastChecked<UMovieSceneFloatSection>(OpacityTrack->CreateNewSection());
	OpacitySection->SetRange(Range); OpacitySection->SetCompletionMode(EMovieSceneCompletionMode::KeepState);
	OpacitySection->GetChannel().AddLinearKey(0,OriginalRenderOpacity);
	OpacitySection->GetChannel().AddLinearKey(FadeStartFrame,OriginalRenderOpacity);
	OpacitySection->GetChannel().AddLinearKey(FadeEndFrame,0.f);
	OpacityTrack->AddSection(*OpacitySection);

	const FGuid MapId=Scene->AddPossessable(MapImage->GetName(),UImage::StaticClass());
	FWidgetAnimationBinding MapBinding; MapBinding.AnimationGuid=MapId; MapBinding.WidgetName=MapImage->GetFName();
	PlaybackAnimation->AnimationBindings.Add(MapBinding);
	auto* MapMoveTrack=Scene->AddTrack<UMovieScene2DTransformTrack>(MapId);
	MapMoveTrack->SetPropertyNameAndPath(TEXT("RenderTransform"),TEXT("RenderTransform"));
	auto* MapMove=CastChecked<UMovieScene2DTransformSection>(MapMoveTrack->CreateNewSection());
	MapMove->SetMask(FMovieScene2DTransformMask(EMovieScene2DTransformChannel::TranslationX|EMovieScene2DTransformChannel::TranslationY));
	MapMove->SetRange(Range); MapMove->SetCompletionMode(EMovieSceneCompletionMode::KeepState);
	for (int32 Axis=0;Axis<2;++Axis)
	{
		MapMove->Translation[Axis].AddCubicKey(0,float(MapStartTransform.Translation[Axis]),RCTM_Break,FMovieSceneTangentData());
		MapMove->Translation[Axis].AddCubicKey(StartFrame,float(MapFinalTransform.Translation[Axis]),RCTM_Break,FMovieSceneTangentData());
	}
	MapMoveTrack->AddSection(*MapMove);

	const FGuid TextId=Scene->AddPossessable(LoadingText->GetName(),UTextBlock::StaticClass());
	FWidgetAnimationBinding TextBinding; TextBinding.AnimationGuid=TextId; TextBinding.WidgetName=LoadingText->GetFName();
	PlaybackAnimation->AnimationBindings.Add(TextBinding);
	auto* SlideTrack=Scene->AddTrack<UMovieScene2DTransformTrack>(TextId);
	SlideTrack->SetPropertyNameAndPath(TEXT("RenderTransform"),TEXT("RenderTransform"));
	auto* SlideSection=CastChecked<UMovieScene2DTransformSection>(SlideTrack->CreateNewSection());
	SlideSection->SetMask(FMovieScene2DTransformMask(EMovieScene2DTransformChannel::TranslationX));
	SlideSection->SetRange(Range); SlideSection->SetCompletionMode(EMovieSceneCompletionMode::KeepState);
	const float FinalX=LoadingFinalTransform.Translation.X;
	const float InitialX=FinalX-float(SlideDistance);
	auto& X=SlideSection->Translation[0]; X.SetDefault(InitialX);
	if (StartFrame>0) { X.AddLinearKey(0,InitialX); }
	FMovieSceneTangentData StartTangent; StartTangent.LeaveTangent=float(3.*SlideDistance/SlideFrames);
	X.AddCubicKey(StartFrame,InitialX,RCTM_Break,StartTangent);
	X.AddCubicKey(StartFrame+SlideFrames,FinalX,RCTM_Break,FMovieSceneTangentData());
	SlideTrack->AddSection(*SlideSection);
}

void UHALMapLoadingTextWidget::SetRevealProgress(float InProgress)
{
	RevealProgress=LoadingFinite(InProgress,0.f,0.f,1.f);
	if (RevealInstance) { RevealInstance->SetScalarParameterValue(TEXT("Progress"),RevealProgress); }
}

void UHALMapLoadingTextWidget::SetMapLoadingActive(bool bActive)
{
	if (IsDesignTime() || bRequestedActive==bActive) { return; }
	if (!bActive)
	{
		FTSTicker::GetCoreTicker().RemoveTicker(LoadingBoundaryTicker); LoadingBoundaryTicker.Reset();
		FTSTicker::GetCoreTicker().RemoveTicker(LoadingResumeTicker); LoadingResumeTicker.Reset();
		bLoadingLoop=bFinishRequested=bAtLoadingBoundary=bLoadingFinished=bPlaybackSuspended=false;
		bRequestedActive=false; bResetting=true;
		if (PlaybackAnimation) { StopAnimation(PlaybackAnimation); FlushAnimations(); }
		SetRevealProgress(0.f);
		if (bPrepared && MapImage) { MapImage->SetRenderTransform(MapFinalTransform); }
		if (LoadingText) { LoadingText->SetRenderTransform(LoadingFinalTransform); LoadingText->SetRenderOpacity(0.f); }
		if (bPrepared) { SetRenderOpacity(OriginalRenderOpacity); }
		bResetting=false;
		return;
	}
	if (!PreparePresentation()) { return; }
	CompletedLoadingCycles=0;
	bRequestedActive=true;
	StartLoadingRound();
}

void UHALMapLoadingTextWidget::StartLoadingRound()
{
	bAtLoadingBoundary=false;
	SetRenderOpacity(OriginalRenderOpacity);
	LoadingText->SetRenderOpacity(1.f);
	MapImage->SetRenderTransform(MapStartTransform);
	SetRevealProgress(0.f);
	PlayAnimation(PlaybackAnimation,0.f,1,EUMGSequencePlayMode::Forward,1.f,false);
	FlushAnimations();
}

void UHALMapLoadingTextWidget::BeginLoadingLoop()
{
	if (bLoadingFinished) { SetMapLoadingActive(false); }
	bLoadingLoop=true; bFinishRequested=false; bLoadingFinished=false;
	SetMapLoadingActive(true);
	if (bAtLoadingBoundary && !LoadingBoundaryTicker.IsValid() && !bPlaybackSuspended)
	{ ScheduleLoadingBoundary(LoadingFinite(LoopGapSeconds,.6f,0.f,5.f)); }
}

bool UHALMapLoadingTextWidget::WarmupPresentation(TFunctionRef<void()> Draw)
{
	if (!bRequestedActive || !bPrepared || bPlaybackSuspended || bAtLoadingBoundary) { return false; }
	// Only the first, still-hidden presentation is warmed. Keep UMG's stop callback out of the loop barrier.
	TGuardValue<bool> ResetGuard(bResetting,true);
	StopAnimation(PlaybackAnimation); FlushAnimations();
	MapImage->SetRenderTransform(MapFinalTransform);
	LoadingText->SetRenderTransform(LoadingFinalTransform); LoadingText->SetRenderOpacity(1.f);
	SetRevealProgress(1.f); SetRenderOpacity(OriginalRenderOpacity);
	Draw();
	StartLoadingRound(); FlushAnimations();
	return true;
}

bool UHALMapLoadingTextWidget::RequestLoadingFinish()
{
	if (!bRequestedActive || !bLoadingLoop) { return true; }
	bFinishRequested=true;
	if (bAtLoadingBoundary && CompletedLoadingCycles>0)
	{
		bLoadingFinished=true;
		FTSTicker::GetCoreTicker().RemoveTicker(LoadingBoundaryTicker); LoadingBoundaryTicker.Reset();
	}
	return bLoadingFinished;
}

void UHALMapLoadingTextWidget::ScheduleLoadingBoundary(float Delay)
{
	LoadingBoundaryDeadline=FPlatformTime::Seconds()+Delay;
	FTSTicker::GetCoreTicker().RemoveTicker(LoadingBoundaryTicker);
	LoadingBoundaryTicker=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,[this](float)
	{
		LoadingBoundaryTicker.Reset(); HandleLoadingBoundary(); return false;
	}),Delay);
}

void UHALMapLoadingTextWidget::HandleLoadingBoundary()
{
	if (!bRequestedActive || !bLoadingLoop || bPlaybackSuspended) { return; }
	if (bFinishRequested)
	{ bLoadingFinished=true; OnLoadingFinished.Broadcast(); }
	else { StartLoadingRound(); }
}

float UHALMapLoadingTextWidget::GetLoadingBodySeconds() const
{ return PlaybackAnimation?PlaybackAnimation->GetEndTime():0.f; }

float UHALMapLoadingTextWidget::GetLoadingLoopSeconds() const
{ return GetLoadingBodySeconds()+LoadingFinite(LoopGapSeconds,.6f,0.f,5.f); }

double UHALMapLoadingTextWidget::GetLoadingLoopPhase() const
{
	if (bPlaybackSuspended) { return SuspendedLoopPhase; }
	if (bAtLoadingBoundary)
	{ return GetLoadingLoopSeconds()-FMath::Clamp(LoadingBoundaryDeadline-FPlatformTime::Seconds(),0.,double(GetLoadingLoopSeconds()-GetLoadingBodySeconds())); }
	return PlaybackAnimation?GetAnimationCurrentTime(PlaybackAnimation):0.;
}

bool UHALMapLoadingTextWidget::CachePlaybackFrames(TFunctionRef<void(int32,float)> DrawFrame,float FramesPerSecond)
{
	if (!bPrepared || !bRequestedActive || bPlaybackSuspended || FramesPerSecond<=0.f) { return false; }
	TGuardValue<bool> ResetGuard(bResetting,true);
	const float Duration=GetLoadingBodySeconds();
	const int32 Count=FMath::CeilToInt(Duration*FramesPerSecond)+1;
	for (int32 Frame=0;Frame<Count;++Frame)
	{
		StopAnimation(PlaybackAnimation); FlushAnimations();
		const float Time=FMath::Min(Frame/FramesPerSecond,Duration-.0001f);
		PlayAnimation(PlaybackAnimation,Time,1,EUMGSequencePlayMode::Forward,1.f,false); FlushAnimations();
		PauseAnimation(PlaybackAnimation); FlushAnimations();
		DrawFrame(Frame,Time);
	}
	StopAnimation(PlaybackAnimation); FlushAnimations();
	StartLoadingRound();
	return true;
}

void UHALMapLoadingTextWidget::AdvanceExternalLoadingPlayback(double PresentedSeconds)
{
	const double Body=GetLoadingBodySeconds(),Period=GetLoadingLoopSeconds(),Gap=Period-Body;
	if (!bRequestedActive || !bLoadingLoop || PresentedSeconds<=0. || Period<=0.) { return; }
	double End=SuspendedLoopPhase+PresentedSeconds;
	if (bFinishRequested) { End=FMath::Min(End,SuspendedLoopPhase>=Body?SuspendedLoopPhase:Body); }
	CompletedLoadingCycles+=FMath::FloorToInt((End+Gap)/Period+1.e-7)-FMath::FloorToInt((SuspendedLoopPhase+Gap)/Period+1.e-7);
	SuspendedLoopPhase=FMath::Fmod(End,Period);
	bAtLoadingBoundary=SuspendedLoopPhase>=Body-1.e-6;
	SuspendedAnimationTime=float(FMath::Min(SuspendedLoopPhase,Body-.0001));
}

void UHALMapLoadingTextWidget::SetLoadingPlaybackSuspended(bool bSuspended,double PresentedSeconds)
{
	if (!bRequestedActive || !bLoadingLoop || bPlaybackSuspended==bSuspended) { return; }
	if (bSuspended) { SuspendedLoopPhase=GetLoadingLoopPhase(); }
	bPlaybackSuspended=bSuspended;
	FTSTicker::GetCoreTicker().RemoveTicker(LoadingBoundaryTicker); LoadingBoundaryTicker.Reset();
	FTSTicker::GetCoreTicker().RemoveTicker(LoadingResumeTicker); LoadingResumeTicker.Reset();
	if (bSuspended)
	{
		if (!bAtLoadingBoundary) { SuspendedAnimationTime=PauseAnimation(PlaybackAnimation); }
	}
	else
	{
		const double Period=GetLoadingLoopSeconds();
		if (PresentedSeconds>0. && Period>0.)
		{
			AdvanceExternalLoadingPlayback(PresentedSeconds);
			// Evaluate the handoff pose now, then leave the stale loading delta behind before resuming UMG.
			TGuardValue<bool> ResetGuard(bResetting,true);
			StopAnimation(PlaybackAnimation); FlushAnimations();
			PlayAnimation(PlaybackAnimation,SuspendedAnimationTime,1,EUMGSequencePlayMode::Forward,1.f,false); FlushAnimations();
			PauseAnimation(PlaybackAnimation); FlushAnimations();
		}
		if (bAtLoadingBoundary)
		{ SetRenderOpacity(0.f); ScheduleLoadingBoundary(bFinishRequested?0.f:float(Period-SuspendedLoopPhase)); return; }
		// Resume on the next game-thread tick, after the loading frame's stale delta has passed.
		LoadingResumeTicker=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,[this](float)
		{
			LoadingResumeTicker.Reset(); ResumeLoadingRound();
			return false;
		}));
	}
}

void UHALMapLoadingTextWidget::ResumeLoadingRound()
{
	if (bRequestedActive && !bPlaybackSuspended)
	{ PlayAnimation(PlaybackAnimation,SuspendedAnimationTime,1,EUMGSequencePlayMode::Forward,1.f,false); FlushAnimations(); }
}

void UHALMapLoadingTextWidget::HandleVisibility(ESlateVisibility InVisibility)
{
	if (InVisibility==ESlateVisibility::Collapsed || InVisibility==ESlateVisibility::Hidden) { SetMapLoadingActive(false); }
	else if (!GetTypedOuter<UHALGameFlowScreenWidget>()) { SetMapLoadingActive(true); }
}

void UHALMapLoadingTextWidget::OnAnimationFinished_Implementation(const UWidgetAnimation* Animation)
{
	Super::OnAnimationFinished_Implementation(Animation);
	if (Animation==PlaybackAnimation && bRequestedActive && !bResetting)
	{
		SetRevealProgress(1.f); MapImage->SetRenderTransform(MapFinalTransform); LoadingText->SetRenderTransform(LoadingFinalTransform); SetRenderOpacity(0.f);
		if (bLoadingLoop)
		{
			++CompletedLoadingCycles; bAtLoadingBoundary=true;
			// Leave UMG's completion callback before replaying or allowing an owner to remove this widget.
			ScheduleLoadingBoundary(bFinishRequested?0.f:LoadingFinite(LoopGapSeconds,.6f,0.f,5.f));
		}
	}
}

void UHALMapLoadingTextWidget::RestorePresentation()
{
	SetMapLoadingActive(false);
	if (bPrepared && MapImage) { MapImage->SetBrush(OriginalMapBrush); MapImage->SetRenderOpacity(OriginalMapOpacity); MapImage->SetRenderTransform(MapFinalTransform); }
	if (bPrepared && LoadingText) { LoadingText->SetRenderTransform(LoadingFinalTransform); LoadingText->SetRenderOpacity(1.f); }
	if (bPrepared) { SetRenderOpacity(OriginalRenderOpacity); }
	PlaybackAnimation=nullptr; RevealInstance=nullptr; bPrepared=false;
}

void UHALMapLoadingTextWidget::NativeDestruct()
{
	OnNativeVisibilityChanged.RemoveAll(this); RestorePresentation();
	Super::NativeDestruct();
}
