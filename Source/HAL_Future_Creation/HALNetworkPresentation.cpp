#include "HALNetworkGameInstance.h"
#include "HALFrontEndConfig.h"
#include "HALArcadeStyle.h"
#include "HALGameFlowWidgets.h"
#include "HALMapLoadingTextWidget.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "HALPlayerState.h"
#include "HALPlayerIdentitySettings.h"
#include "HALVehicleCatalog.h"
#include "HALPracticeRoomWidget.h"
#include "HALMatchBallLifecycle.h"
#include "HALPickupPad.h"
#include "HALBallComicFXSettings.h"
#include "HALImpactBurstSettings.h"
#include "HALVehicleDoodleStatusComponent.h"
#include "HALVehicleStatusFXSettings.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/UserWidget.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Engine/LevelStreaming.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Components/ActorComponent.h"
#include "Abilities/GameplayAbility.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "Misc/App.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SOverlay.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/CanvasPanel.h"
#include "Components/Image.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBox.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/ArrangedChildren.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "MoviePlayer.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "UObject/StrongObjectPtr.h"
#include "Slate/WidgetRenderer.h"
#include "Slate/SlateViewportProvider.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "UnrealClient.h"
#include "Camera/PlayerCameraManager.h"
#include "PipelineStateCache.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#include "ShaderCompiler.h"
#endif

static TAutoConsoleVariable<int32> CVarHALLoadingFrameTimes(TEXT("hal.LoadingFrameTimes"),0,
	TEXT("Record every MAP loading presentation interval and save a local CSV. 0 off, 1 on."));

/** Scoped only to an opaque MAP page. Restore the caller's values on every exit path. */
struct FHALLoadingWorkBudget
{
	TArray<TPair<IConsoleVariable*,FString>> Previous;
	template<typename T> static void SetValue(IConsoleVariable* Variable,T Value)
	{
		// UE 5.8 cannot implicitly replace a constructor-only value.
		if ((Variable->GetFlags()&ECVF_SetByMask)==ECVF_SetByConstructor) { Variable->Set(Value,ECVF_SetByConstructor); }
		else { Variable->SetWithCurrentPriority(Value); }
	}
	FHALLoadingWorkBudget()
	{
		if (auto* Unified=IConsoleManager::Get().FindConsoleVariable(TEXT("s.UseUnifiedTimeBudgetForStreaming")))
		{ Previous.Emplace(Unified,Unified->GetString()); SetValue(Unified,0); }
		const auto Limit=[this](const TCHAR* Name,float Max)
		{
			if (auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name); Variable && Variable->GetFloat()>Max)
			{ Previous.Emplace(Variable,Variable->GetString()); SetValue(Variable,Max); }
		};
		// Let the engine advance async packages normally; never start/stop a player for each time slice.
		Limit(TEXT("s.AsyncLoadingTimeLimit"),2.f);
		Limit(TEXT("s.PriorityAsyncLoadingExtraTime"),0.f);
		Limit(TEXT("s.LevelStreamingActorsUpdateTimeLimit"),4.f);
		Limit(TEXT("s.PriorityLevelStreamingActorsUpdateExtraTime"),0.f);
		Limit(TEXT("s.LevelStreamingComponentsRegistrationGranularity"),10.f);
		for (const TCHAR* Name:{TEXT("r.Streaming.AmortizeCPUToGPUCopy"),TEXT("r.Streaming.MaxNumTexturesToStreamPerFrame")})
		{
			if (auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name))
			{ Previous.Emplace(Variable,Variable->GetString()); SetValue(Variable,1); }
		}
	}
	~FHALLoadingWorkBudget()
	{ for (const auto& Value:Previous) { SetValue(Value.Key,*Value.Value); } }
};

static TSharedRef<FHALLoadingWorkBudget> AcquireLoadingWorkBudget()
{
	// Multiple local game instances share engine streaming controls. The final owner restores them.
	static TWeakPtr<FHALLoadingWorkBudget> Shared;
	auto Budget=Shared.Pin();
	if (!Budget) { Budget=MakeShared<FHALLoadingWorkBudget>(); Shared=Budget; }
	return Budget.ToSharedRef();
}

/** A fence submitted after the actual target game viewport draw, while the opaque loading page remains. */
struct FHALMatchSceneDraw
{
	FGPUFenceRHIRef Fence;
	bool bSubmitted=false,bReady=false;
	uint64 Frame=0;
	FDelegateHandle PresentHandle;
	int32 RequestedTicket=0; // Game thread.
	int32 RenderTicket=0; FGPUFenceRHIRef RenderFence; // Render thread.
	TAtomic<int32> IssuedTicket{0};
};

/** Written only by the render-thread present callback; read after it has been detached and flushed. */
struct FHALLoadingFrameCapture
{
	double Started=FPlatformTime::Seconds(),First=0.,Last=0.;
	const SWindow* TargetWindow=nullptr;
	int32 CurrentFrame=-1,PreviousFrame=-1,AnimationFrames=0,RepeatedFrames=0,MovieSections=0;
	double CurrentClock=0.,FrameSince=0.,MaxAnimationHoldMs=0.;
	TArray<double> Intervals;
	TArray<int32> AnimationIds;
	TArray<double> AnimationClocks;
	FHALLoadingFrameCapture() { Intervals.Reserve(16384); }
	void Capture(SWindow& Window,ISlateViewportProvider&)
	{
		if (&Window!=TargetWindow) { return; }
		const double Now=FPlatformTime::Seconds();
		if (First==0.) { First=Now; }
		if (PreviousFrame>=0) { MaxAnimationHoldMs=FMath::Max(MaxAnimationHoldMs,(Now-FrameSince)*1000.); }
		if (CurrentFrame>=0)
		{
			if (CurrentFrame==PreviousFrame) { ++RepeatedFrames; }
			else { ++AnimationFrames; FrameSince=Now; }
			MaxAnimationHoldMs=FMath::Max(MaxAnimationHoldMs,(Now-FrameSince)*1000.);
		}
		PreviousFrame=CurrentFrame;
		if (Last>0.) { Intervals.Add((Now-Last)*1000.); AnimationIds.Add(CurrentFrame); AnimationClocks.Add(CurrentClock); }
		Last=Now;
	}
	FHALLoadingFrameTiming Report() const
	{
		FHALLoadingFrameTiming Result; Result.Frames=Intervals.Num()+int32(First>0.);
		Result.AnimationFrames=AnimationFrames; Result.RepeatedFrames=RepeatedFrames; Result.MovieSections=MovieSections;
		Result.MaxAnimationHoldMs=MaxAnimationHoldMs;
		Result.FirstPresentMs=(First>0.?First-Started:0.)*1000.; Result.Seconds=Last>0.?Last-Started:0.;
		TArray<double> Sorted=Intervals; Sorted.Sort();
		if (!Sorted.IsEmpty())
		{
			Result.P50ms=Sorted[FMath::CeilToInt((Sorted.Num()-1)*.50)];
			Result.P95ms=Sorted[FMath::CeilToInt((Sorted.Num()-1)*.95)];
			Result.P99ms=Sorted[FMath::CeilToInt((Sorted.Num()-1)*.99)]; Result.MaxMs=Sorted.Last();
		}
		for (double Ms:Intervals) { Result.Over33ms+=Ms>1000./30.; Result.Over50ms+=Ms>50.; Result.Over100ms+=Ms>100.; }
		const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/LoadingFrameTimes");
		IFileManager::Get().MakeDirectory(*Directory,true);
		FString CSV=TEXT("frame,present_interval_ms,animation_frame,animation_clock_s\n");
		for (int32 Index=0;Index<Intervals.Num();++Index) { CSV+=FString::Printf(TEXT("%d,%.4f,%d,%.5f\n"),Index+1,Intervals[Index],AnimationIds[Index],AnimationClocks[Index]); }
		FFileHelper::SaveStringToFile(CSV,*(Directory/FString::Printf(TEXT("Loading_%s.csv"),*FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S_%s")))));
		return Result;
	}
};

/** Runtime-only samples of the saved UMG animation. Owned/pinned by the GameInstance. */
struct FHALLoadingTextAtlas
{
	FSlateBrush Brush;
	FIntPoint FrameSize,TextureSize;
	FVector2D Anchor,Alignment,Position,LogicalSize,Scale=FVector2D(1,1);
	int32 Columns=1,Count=0;
	float FramesPerSecond=60.f;
};

/** The viewport and MoviePlayer sample the same wall clock. MoviePlayer only paints prepared Slate resources. */
struct FHALReturnTitlePlayback
{
	enum { Background, Ring, Lines, Title, Progress, LayerCount };
	struct FLayer
	{
		TWeakObjectPtr<UWidget> Widget;
		TStrongObjectPtr<UTextureRenderTarget2D> Snapshot;
		FSlateBrush Brush;
		FVector2D Position = FVector2D::ZeroVector;
		FVector2D Size = FVector2D::ZeroVector;
		FLinearColor Tint = FLinearColor::White;
		float AuthoredOpacity = 1.f;
	};

	FLayer Layers[LayerCount];
	FSlateBrush Backdrop = *FCoreStyle::Get().GetBrush("WhiteBrush");
	FVector2D LayoutSize = FVector2D::ZeroVector;
	FVector2D RingScale = FVector2D::UnitVector;
	FVector2D RingPivot = FVector2D(.5, .5);
	double StartedAt = FPlatformTime::Seconds();
	bool bReady = false;
	static constexpr double IntroSeconds = .40;

	static float Alpha(int32 Index, double Elapsed)
	{
		static constexpr double Start[] = {0., .08, .16, .22, .28};
		static constexpr double End[] = {.15, .28, .30, .34, IntroSeconds};
		return FMath::Clamp(static_cast<float>((Elapsed - Start[Index]) / (End[Index] - Start[Index])), 0.f, 1.f);
	}

	static float IntroRingScale(double Elapsed)
	{
		return FMath::InterpEaseOut(.94f, 1.f, Alpha(Ring, Elapsed), 2.f);
	}

	double Elapsed() const { return FPlatformTime::Seconds() - StartedAt; }

	bool Initialize(UUserWidget& Screen)
	{
		const auto* Root = Cast<UCanvasPanel>(Screen.GetRootWidget());
		static const FName Names[] = {
			TEXT("IMG_TriangleGrid"), TEXT("OV_OrbitSystem"), TEXT("OV_LineAccents"),
			TEXT("VB_TitleContent"), TEXT("CP_LoadingProgress")
		};
		for (int32 Index = 0; Index < LayerCount; ++Index)
		{
			auto* Widget = Screen.GetWidgetFromName(Names[Index]);
			if (!Root || !Widget || Widget->GetParent() != Root) { return false; }
			Layers[Index].Widget = Widget;
			Layers[Index].AuthoredOpacity = Widget->GetRenderOpacity();
		}

		const auto* BackgroundImage = Cast<UImage>(Layers[Background].Widget.Get());
		const auto* RingImage = Cast<UImage>(Screen.GetWidgetFromName(TEXT("IMG_RadialRing")));
		if (!BackgroundImage || !RingImage || RingImage->GetParent() != Layers[Ring].Widget.Get()) { return false; }
		const UImage* Images[] = {BackgroundImage, RingImage};
		for (int32 Index = Background; Index <= Ring; ++Index)
		{
			const auto* Image = Images[Index];
			const auto* Material = Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject());
			if (!Material || !Material->IsUIMaterial()) { return false; }
			Layers[Index].Brush = Image->GetBrush();
			Layers[Index].Tint = Image->GetColorAndOpacity() * Layers[Index].Brush.GetTint(FWidgetStyle());
		}
		Layers[Ring].Tint.A *= RingImage->GetRenderOpacity();
		RingScale = Layers[Ring].Widget->GetRenderTransform().Scale;
		RingPivot = Layers[Ring].Widget->GetRenderTransformPivot();
		Backdrop.TintColor = FSlateColor(HALArcade::Ink());
		StartedAt = FPlatformTime::Seconds();
		ApplyToViewport(0.);
		return true;
	}

	void ApplyToViewport(double Time) const
	{
		check(IsInGameThread());
		for (int32 Index = 0; Index < LayerCount; ++Index)
		{
			if (auto* Widget = Layers[Index].Widget.Get())
			{
				Widget->SetRenderOpacity(Layers[Index].AuthoredOpacity * Alpha(Index, Time));
			}
		}
		if (auto* Widget = Layers[Ring].Widget.Get())
		{
			Widget->SetRenderScale(RingScale * IntroRingScale(Time));
		}
	}

	static void PrimeMaterialDraws(const UUserWidget& Screen)
	{
		const auto* RingImage = Cast<UImage>(Screen.GetWidgetFromName(TEXT("IMG_RadialRing")));
		const auto* ProgressImage = Cast<UImage>(Screen.GetWidgetFromName(TEXT("IMG_LoadingProgress")));
		if (!RingImage || !ProgressImage) { return; }
		const FSlateBrush* Brushes[] = {&RingImage->GetBrush(), &ProgressImage->GetBrush()};
		const FVector2D Size(64, 64);
		FWidgetRenderer Renderer(true, true);
		TStrongObjectPtr<UTextureRenderTarget2D> Target(FWidgetRenderer::CreateTargetFor(Size, TF_Bilinear, true));
		if (!Target.IsValid()) { return; }
		const double Started = FPlatformTime::Seconds();
		for (const auto* Brush : Brushes)
		{
#if WITH_EDITOR
			if (auto* Material = Cast<UMaterialInterface>(Brush->GetResourceObject()))
			{
				auto* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
				if (!Resource && Material->GetMaterial())
				{
					Resource = Material->GetMaterial()->GetMaterialResource(GMaxRHIShaderPlatform);
				}
				if (Resource) { Resource->FinishCompilation(); }
				Material->EnsureIsComplete();
			}
#endif
			// Get both Slate material pipelines ready while starting the game. A short return can
			// reach MoviePlayer before the viewport has drawn either image during its introduction.
			Renderer.DrawWidget(Target.Get(), SNew(SImage).Image(Brush), Size, 0.f);
		}
		FlushRenderingCommands();
		UE_LOG(LogTemp, Verbose, TEXT("Return-to-title materials prepared at startup in %.3fs"),
			FPlatformTime::Seconds() - Started);
	}

	bool Capture(UUserWidget& Screen, FVector2D LogicalSize, FVector2D PixelSize)
	{
		check(IsInGameThread());
		bReady = false;
		if (LogicalSize.X <= 0 || LogicalSize.Y <= 0 || PixelSize.X <= 0 || PixelSize.Y <= 0) { return false; }
		const auto Root = Screen.GetRootWidget()->TakeWidget();
		Root->SlatePrepass(1.f);
		FArrangedChildren Arranged(EVisibility::All);
		Root->ArrangeChildren(FGeometry::MakeRoot(FVector2f(LogicalSize), FSlateLayoutTransform()), Arranged);
		struct FCaptureLayer { UWidget* Widget; TSharedRef<SWidget> Slate; };
		TArray<FCaptureLayer, TInlineAllocator<LayerCount>> CaptureLayers;
		for (FLayer& Layer : Layers)
		{
			auto* Widget = Layer.Widget.Get();
			if (!Widget) { return false; }
			const auto Slate = Widget->TakeWidget();
			const int32 Child = Arranged.IndexOfByPredicate([&Slate](const FArrangedWidget& Item)
			{
				return Item.Widget == Slate;
			});
			if (Child == INDEX_NONE) { return false; }
			const auto& Geometry = Arranged[Child].Geometry;
			const auto Rect = Geometry.GetLayoutBoundingRect();
			Layer.Position = FVector2D(Rect.Left, Rect.Top);
			Layer.Size = FVector2D(Geometry.GetLocalSize());
			if (Layer.Size.X <= 0 || Layer.Size.Y <= 0) { return false; }
			CaptureLayers.Add({Widget, Slate});
		}

		LayoutSize = LogicalSize;
		const float PixelScale = FMath::Min(PixelSize.X / LogicalSize.X, PixelSize.Y / LogicalSize.Y);
		FWidgetRenderer Renderer(true, true);
		ON_SCOPE_EXIT { FlushRenderingCommands(); };
		for (int32 Index = Lines; Index < LayerCount; ++Index)
		{
			auto& Layer = Layers[Index];
			auto* Widget = CaptureLayers[Index].Widget;
			const float PreviousOpacity = Widget->GetRenderOpacity();
			Widget->SetRenderOpacity(Layer.AuthoredOpacity);
			ON_SCOPE_EXIT { Widget->SetRenderOpacity(PreviousOpacity); };
			const FVector2D DrawSize(FMath::CeilToInt(Layer.Size.X * PixelScale),
				FMath::CeilToInt(Layer.Size.Y * PixelScale));
			if (!Layer.Snapshot.IsValid() || Layer.Snapshot->SizeX != DrawSize.X || Layer.Snapshot->SizeY != DrawSize.Y)
			{
				Layer.Snapshot.Reset(FWidgetRenderer::CreateTargetFor(DrawSize, TF_Bilinear, true));
			}
			if (!Layer.Snapshot.IsValid()) { return false; }
			// Capturing the group's own Slate tree preserves the current fill and label at handoff.
			Renderer.DrawWidget(Layer.Snapshot.Get(), CaptureLayers[Index].Slate, PixelScale, DrawSize, 0.f);
			Layer.Brush.SetResourceObject(Layer.Snapshot.Get());
			Layer.Brush.DrawAs = ESlateBrushDrawType::Image;
			Layer.Brush.ImageSize = FVector2f(DrawSize);
		}
		for (FLayer& Layer : Layers)
		{
			FSlateApplication::Get().GetRenderer()->GetResourceHandle(Layer.Brush, FVector2f(Layer.Size), PixelScale);
		}
		bReady = true;
		return true;
	}

	int32 Paint(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 BaseLayer) const
	{
		FSlateDrawElement::MakeBox(Elements, BaseLayer, Geometry.ToPaintGeometry(), &Backdrop,
			ESlateDrawEffect::None, Backdrop.TintColor.GetSpecifiedColor());
		const double Time = Elapsed();
		const FVector2D LayoutScale = FVector2D(Geometry.GetLocalSize()) / LayoutSize;
		for (int32 Index = 0; Index < LayerCount; ++Index)
		{
			const auto& Layer = Layers[Index];
			const float ProgressAlpha = Alpha(Index, Time);
			if (ProgressAlpha <= 0.f) { continue; }
			FVector2D Position = Layer.Position * LayoutScale;
			FVector2D Size = Layer.Size * LayoutScale;
			if (Index == Ring)
			{
				const FVector2D Scaled = Layer.Size * FMath::Min(LayoutScale.X, LayoutScale.Y)
					* RingScale * IntroRingScale(Time);
				Position += (Size - Scaled) * RingPivot;
				Size = Scaled;
			}

			const bool bSnapshot = Index >= Lines;
			FLinearColor Tint = Layer.Tint;
			if (bSnapshot) { Tint *= ProgressAlpha; }
			else { Tint.A *= ProgressAlpha * Layer.AuthoredOpacity; }
			const auto Effects = bSnapshot
				? ESlateDrawEffect::PreMultipliedAlpha | ESlateDrawEffect::NoGamma
				: ESlateDrawEffect::None;
			FSlateDrawElement::MakeBox(Elements, BaseLayer + Index + 1, Geometry.ToPaintGeometry(
				FVector2f(Size), FSlateLayoutTransform(FVector2f(Position))), &Layer.Brush, Effects, Tint);
		}
		return BaseLayer + LayerCount;
	}
};

/** Only immutable brushes cross to the loading thread; no UMG tick, bindings or UObject callbacks. */
struct FHALTravelLoadingSlate : SCompoundWidget
{
	SLATE_BEGIN_ARGS(FHALTravelLoadingSlate) : _Phase(0.),_Body(0.),_Period(0.),_Finish(false) {}
		SLATE_ARGUMENT(double,Phase)
		SLATE_ARGUMENT(double,Body)
		SLATE_ARGUMENT(double,Period)
		SLATE_ARGUMENT(bool,Finish)
		SLATE_ARGUMENT(TSharedPtr<FHALTravelLoadingSlate>,PlaybackClock)
	SLATE_END_ARGS()
	FSlateBrush Background, Foreground;
	TUniquePtr<FHALReturnTitlePlayback> ReturnTitle;
	TSharedPtr<const FHALLoadingTextAtlas> Atlas;
	TSharedPtr<FHALTravelLoadingSlate> PlaybackClock;
	TSharedPtr<FHALLoadingFrameCapture,ESPMode::ThreadSafe> Capture;
	double Started=0.,Phase=0.,Body=0.,Period=0.;
	TAtomic<double> StopElapsed{-1.};
	mutable TAtomic<bool> bPaintedFinish{false};
	bool bSlowFinishReported=false;
	bool bFinish=false;
	void Construct(const FArguments&, TUniquePtr<FHALReturnTitlePlayback> InReturnTitle)
	{
		ReturnTitle = MoveTemp(InReturnTitle);
		ForceVolatile(true);
	}
	void Construct(const FArguments&,const FSlateBrush& InBackground,UTextureRenderTarget2D* InForeground)
	{
		Background=InBackground;
		Foreground.SetResourceObject(InForeground); Foreground.DrawAs=ESlateBrushDrawType::Image;
		Foreground.ImageSize=FVector2D(InForeground->SizeX,InForeground->SizeY);
		ChildSlot[SNew(SImage).Image(&Background)];
	}
	void Construct(const FArguments& Args,const FSlateBrush& InBackground,TSharedRef<const FHALLoadingTextAtlas> InAtlas)
	{
		Background=InBackground; Atlas=InAtlas; Foreground=Atlas->Brush;
		PlaybackClock=Args._PlaybackClock;
		Capture=PlaybackClock?PlaybackClock->Capture:nullptr;
		Phase=PlaybackClock?PlaybackClock->Phase:Args._Phase;
		Body=PlaybackClock?PlaybackClock->Body:Args._Body;
		Period=PlaybackClock?PlaybackClock->Period:Args._Period;
		bFinish=Args._Finish; Started=FPlatformTime::Seconds();
		ForceVolatile(true);
		ChildSlot[SNew(SImage).Image(&Background)];
	}
	double Elapsed() const { return PlaybackClock?PlaybackClock->Elapsed():FMath::Max(0.,FPlatformTime::Seconds()-Started); }
	double StopTime() const { return PlaybackClock?PlaybackClock->StopTime():StopElapsed.Load(); }
	void RequestFinish()
	{
		if (StopElapsed.Load()>=0.) { return; }
		const double Now=Elapsed(),Time=Phase+Now,Cursor=FMath::Fmod(Time,Period);
		StopElapsed.Store(Cursor>=Body?Now:Now+Body-Cursor);
	}
	bool AtFinishBoundary() const { return StopElapsed.Load()>=0. && Elapsed()>=StopElapsed.Load() && bPaintedFinish.Load(); }
	int32 OnPaint(const FPaintArgs& Args,const FGeometry& Geometry,const FSlateRect& Clip,
		FSlateWindowElementList& Elements,int32 Layer,const FWidgetStyle& Style,bool bEnabled) const override
	{
		if (ReturnTitle && ReturnTitle->bReady) { return ReturnTitle->Paint(Geometry, Elements, Layer); }
		const int32 BackgroundLayer=SCompoundWidget::OnPaint(Args,Geometry,Clip,Elements,Layer,Style,bEnabled);
		if (Atlas)
		{
			const double Stop=StopTime();
			const double AnimationTime=Phase+Elapsed(),Cursor=FMath::Fmod(AnimationTime,Period);
			const int32 Frame=(Cursor>=Body || (Stop>=0. && Elapsed()>=Stop))?-1:FMath::Clamp(FMath::RoundToInt(Cursor*Atlas->FramesPerSecond),0,Atlas->Count-1);
			if (Capture)
			{
				const auto Stamp=Capture;
				// FIFO stamp belongs to this draw's render submission, not a later game-thread cursor.
				ENQUEUE_RENDER_COMMAND(HALLoadingFrameStamp)([Stamp,Frame,AnimationTime](FRHICommandListImmediate&)
				{ Stamp->CurrentFrame=Frame; Stamp->CurrentClock=AnimationTime; });
			}
			if (Stop>=0. && Elapsed()>=Stop)
			{ (PlaybackClock?PlaybackClock.Get():this)->bPaintedFinish.Store(true); return BackgroundLayer; }
			if (Frame<0 || (bFinish && (Phase>=Body || AnimationTime>=Body))) { return BackgroundLayer; }
			const FVector2D Origin((Frame%Atlas->Columns)*(Atlas->FrameSize.X+2)+1,(Frame/Atlas->Columns)*(Atlas->FrameSize.Y+2)+1);
			FSlateBrush FrameBrush=Foreground;
			FrameBrush.SetUVRegion(FBox2d(Origin/FVector2D(Atlas->TextureSize),(Origin+FVector2D(Atlas->FrameSize))/FVector2D(Atlas->TextureSize)));
			const FVector2D Offset=Geometry.GetLocalSize()*Atlas->Anchor+Atlas->Position-Atlas->LogicalSize*Atlas->Scale*Atlas->Alignment;
			FSlateDrawElement::MakeBox(Elements,BackgroundLayer+1,Geometry.ToPaintGeometry(FVector2f(FVector2D(Atlas->FrameSize)*Atlas->Scale),FSlateLayoutTransform(FVector2f(Offset))),
				&FrameBrush,ESlateDrawEffect::PreMultipliedAlpha|ESlateDrawEffect::NoGamma);
			return BackgroundLayer+1;
		}
		// Same composition as a Retainer: the snapshot is already gamma encoded and premultiplied.
		FSlateDrawElement::MakeBox(Elements,BackgroundLayer+1,Geometry.ToPaintGeometry(),&Foreground,
			ESlateDrawEffect::PreMultipliedAlpha|ESlateDrawEffect::NoGamma);
		return BackgroundLayer+1;
	}
};

void UHALNetworkGameInstance::RegisterTravelLoadingMovie()
{
	// MoviePlayer owns the standalone window. PIE/commandlets keep the existing viewport presentation.
	if (!IsMoviePlayerEnabled() || !GetMoviePlayer() || !GetMoviePlayer()->IsInitialized()) { return; }
	GetMoviePlayer()->OnPrepareLoadingScreen().AddUObject(this,&UHALNetworkGameInstance::PrepareTravelLoadingMovie);
	GetMoviePlayer()->OnMoviePlaybackStarted().AddUObject(this,&UHALNetworkGameInstance::PauseTravelLoadingPlayback);
	GetMoviePlayer()->OnMoviePlaybackFinished().AddUObject(this,&UHALNetworkGameInstance::ResumeTravelLoadingPlayback);
	FWorldDelegates::OnSeamlessTravelTransition.AddUObject(this,&UHALNetworkGameInstance::StartSeamlessLoadingMovie);
	GetMoviePlayer()->SetIsPlayOnBlockingEnabled(true);
	bRegisteredTravelMovie=true;
}

void UHALNetworkGameInstance::UnregisterTravelLoadingMovie()
{
	if (!bRegisteredTravelMovie || !GetMoviePlayer()) { return; }
	GetMoviePlayer()->OnPrepareLoadingScreen().RemoveAll(this);
	GetMoviePlayer()->OnMoviePlaybackStarted().RemoveAll(this);
	GetMoviePlayer()->OnMoviePlaybackFinished().RemoveAll(this);
	FWorldDelegates::OnSeamlessTravelTransition.RemoveAll(this);
	GetMoviePlayer()->SetIsPlayOnBlockingEnabled(false);
	bRegisteredTravelMovie=false;
}

void UHALNetworkGameInstance::PauseTravelLoadingPlayback()
{
	if (LoadingFrameCapture) { ++LoadingFrameCapture->MovieSections; }
	if (ContinuousLoadingSlate) { return; } // One clock covers viewport frames and blocking frames.
	if (TravelMovieSlate)
	{ if (auto* Screen=Cast<UHALGameFlowScreenWidget>(TravelLoadingWidget)) { Screen->SetLoadingPlaybackSuspended(true); } }
}

void UHALNetworkGameInstance::ResumeTravelLoadingPlayback()
{
	if (ContinuousLoadingSlate) { return; }
	if (TravelMovieSlate && TravelMovieSlate->ReturnTitle)
	{
		TravelMovieSlate->ReturnTitle->ApplyToViewport(TravelMovieSlate->ReturnTitle->Elapsed());
		return;
	}
	if (auto* Screen=Cast<UHALGameFlowScreenWidget>(TravelLoadingWidget))
	{
		if (auto* Text=Screen->FindLoadingText())
		{ Text->SetLoadingPlaybackSuspended(false,TravelMovieSlate && TravelMovieSlate->Atlas?TravelMovieSlate->Elapsed():0.); }
	}
}

void UHALNetworkGameInstance::StartSeamlessLoadingMovie(UWorld* World)
{
	if (World && World->GetGameInstance()==this && TravelOverlay && !GetMoviePlayer()->IsMovieCurrentlyPlaying())
	{
		// Seamless travel's GC/world handoff is outside LoadMap's MoviePlayer proxy scope.
		// Start at that exact handoff; GameEngine's existing BlockingForceFinished ends it this frame.
		GetMoviePlayer()->PlayMovie();
	}
}

void UHALNetworkGameInstance::BeginContinuousLoadingFrame()
{
	if (!ContinuousLoadingSlate) { return; }
	ProcessMatchResourceQueue(.002);
	if (LoadingPreviewFinishAt>0. && FPlatformTime::Seconds()>=LoadingPreviewFinishAt) { RequestFinishTravelPresentation(); }
}

void UHALNetworkGameInstance::PrepareTravelLoadingMovie()
{
	check(IsInGameThread());
	if (!TravelLoadingWidget || !TravelOverlay || !FSlateApplication::IsInitialized()) { return; }
	if (ContinuousLoadingSlate)
	{
		// Each hierarchy owns its widget; only immutable resources and the atomic playback clock are shared.
		if (!TravelMovieSlate || TravelMovieSlate->PlaybackClock!=ContinuousLoadingSlate)
		{ TravelMovieSlate=SNew(FHALTravelLoadingSlate,ContinuousLoadingSlate->Background,LoadingTextAtlas.ToSharedRef()).PlaybackClock(ContinuousLoadingSlate); }
		FLoadingScreenAttributes Attributes; Attributes.WidgetLoadingScreen=TravelMovieSlate;
		Attributes.bMoviesAreSkippable=false; Attributes.bAllowEngineTick=false;
		GetMoviePlayer()->SetupLoadingScreen(Attributes);
		return;
	}
	if (TravelMovieSlate && TravelMovieSlate->ReturnTitle)
	{
		auto& Playback = *TravelMovieSlate->ReturnTitle;
		if (const auto* Viewport = GetGameViewportClient())
		{
			FVector2D PixelSize;
			Viewport->GetViewportSize(PixelSize);
			FVector2D LogicalSize(TravelOverlay->GetTickSpaceGeometry().GetLocalSize());
			if (LogicalSize.X <= 0 || LogicalSize.Y <= 0)
			{
				LogicalSize = PixelSize / FMath::Max(UWidgetLayoutLibrary::GetViewportScale(Viewport), UE_KINDA_SMALL_NUMBER);
			}
			if (Playback.Capture(*TravelLoadingWidget, LogicalSize, PixelSize))
			{
				UE_LOG(LogTemp, Verbose, TEXT("Return-to-title movie prepared: layout %s, viewport %s, intro %.3fs"),
					*LogicalSize.ToString(), *PixelSize.ToString(), Playback.Elapsed());
				FLoadingScreenAttributes Attributes;
				Attributes.WidgetLoadingScreen = TravelMovieSlate;
				Attributes.bMoviesAreSkippable = false;
				Attributes.bAllowEngineTick = false;
				GetMoviePlayer()->SetupLoadingScreen(Attributes);
				return;
			}
		}
		UE_LOG(LogTemp, Warning, TEXT("Return-to-title MoviePlayer could not capture the current layout."));
		return;
	}
	auto* Image=Cast<UImage>(TravelLoadingWidget->GetWidgetFromName(TEXT("IMG_Background")));
	auto* Material=Image?Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject()):nullptr;
	if (!Material || !Material->IsUIMaterial()) { return; }
	FVector2D Size; GetGameViewportClient()->GetViewportSize(Size);
	if (Size.X<=0 || Size.Y<=0) { return; }
	FSlateBrush Brush=Image->GetBrush(); Brush.TintColor=FSlateColor(Image->GetColorAndOpacity());
	auto* Screen=Cast<UHALGameFlowScreenWidget>(TravelLoadingWidget);
	auto* Text=Screen?Screen->FindLoadingText():nullptr;
	if (LoadingTextAtlas && TravelLoadingWidget==PreparedLoadingWidget && Text && !Text->HasLoadingFinished())
	{
		// All resources were drawn/resolved at startup. No render-target allocation, capture or GPU wait here.
		TravelMovieSlate=SNew(FHALTravelLoadingSlate,Brush,LoadingTextAtlas.ToSharedRef()).Phase(Text->GetLoadingLoopPhase())
			.Body(Text->GetLoadingBodySeconds()).Period(Text->GetLoadingLoopSeconds()).Finish(Text->IsLoadingFinishRequested());
	}
	else
	{
	// Other, configurable progress pages retain their foreground snapshot.
	const auto Visibility=Image->GetVisibility(); Image->SetVisibility(ESlateVisibility::Hidden);
	FWidgetRenderer Renderer(true,true);
	if (TravelLoadingForeground && TravelLoadingForeground->SizeX==FMath::RoundToInt(Size.X) && TravelLoadingForeground->SizeY==FMath::RoundToInt(Size.Y))
	{ Renderer.DrawWidget(TravelLoadingForeground.Get(),TravelLoadingWidget->TakeWidget(),Size,0.f); }
	else { TravelLoadingForeground=Renderer.DrawWidget(TravelLoadingWidget->TakeWidget(),Size); }
	Image->SetVisibility(Visibility);
	if (!TravelLoadingForeground) { return; }
	TravelMovieSlate=SNew(FHALTravelLoadingSlate,Brush,TravelLoadingForeground.Get());
	// Cache both resources on the game thread, before the loading thread reads them.
	FSlateApplication::Get().GetRenderer()->GetResourceHandle(TravelMovieSlate->Background,FVector2f(Size),1.f);
	FSlateApplication::Get().GetRenderer()->GetResourceHandle(TravelMovieSlate->Foreground,FVector2f(Size),1.f);
	FlushRenderingCommands();
	}
	FLoadingScreenAttributes Attributes;
	Attributes.WidgetLoadingScreen=TravelMovieSlate;
	Attributes.bMoviesAreSkippable=false;
	Attributes.bAllowEngineTick=false;
	GetMoviePlayer()->SetupLoadingScreen(Attributes);
}

// Diagnostics only: never changes the preload barrier, only reports why it is still closed.
static TAutoConsoleVariable<float> CVarHALMatchPreloadDiag(TEXT("hal.MatchPreloadDiag"),5.f,
	TEXT("Seconds a match preload may wait before logging its blocking stage, repeated at the same interval. 0 disables."),ECVF_Default);

namespace HALMatchLoading
{
	// Texture objects are shared by PIE worlds. Restore the prior flags only after their last local lease.
	TMap<TWeakObjectPtr<UTexture2D>,int32> TextureLeases;
	TMap<TWeakObjectPtr<UTexture2D>,uint8> TextureFlags;
	void Acquire(UTexture2D* Texture)
	{
		int32& Count=TextureLeases.FindOrAdd(Texture);
		if (Count++==0)
		{
			TextureFlags.Add(Texture,uint8(Texture->bForceMiplevelsToBeResident)|(uint8(Texture->bIgnoreStreamingMipBias)<<1));
			Texture->bForceMiplevelsToBeResident=true; Texture->bIgnoreStreamingMipBias=true;
		}
	}
	void Release(UTexture2D* Texture)
	{
		int32* Count=TextureLeases.Find(Texture);
		if (Count && --*Count==0)
		{
			const uint8 Flags=TextureFlags.FindChecked(Texture);
			Texture->bForceMiplevelsToBeResident=(Flags&1)!=0; Texture->bIgnoreStreamingMipBias=(Flags&2)!=0;
			TextureLeases.Remove(Texture); TextureFlags.Remove(Texture);
		}
	}
}

const UHALFrontEndConfig* UHALNetworkGameInstance::GetFrontEndConfig() const
{ return FrontEndConfig?FrontEndConfig.Get():GetDefault<UHALFrontEndConfig>(); }
void UHALNetworkGameInstance::FinishConnection()
{
	bConnecting=false;
	FTSTicker::GetCoreTicker().RemoveTicker(ConnectionTicker); ConnectionTicker.Reset();
}
void UHALNetworkGameInstance::CancelConnection()
{
	if (bConnecting)
	{
		BrowserJoinAttempt.Reset();
		ReturnToEntry(FText::FromString(TEXT("Connection cancelled. Create or join a room to try again.")), EHALRoomNotice::None);
	}
}
bool UHALNetworkGameInstance::IsMatchTravel(const FString& SourceMap,const FString& DestinationURL,bool bSeamless) const
{
	if (!bSeamless || !bPracticeRoomActive || PracticeMapPath.IsEmpty()
		|| UWorld::RemovePIEPrefix(SourceMap)!=PracticeMapPath) { return false; }
	const FURL Destination(nullptr,*DestinationURL,TRAVEL_Absolute);
	const FString Target=UWorld::RemovePIEPrefix(Destination.Map);
	return Destination.Valid && !DestinationURL.IsEmpty() && Target.StartsWith(TEXT("/"))
		&& Target!=PracticeMapPath && Target!=EntryMapPath;
}
void UHALNetworkGameInstance::HideTravelWidgets(const FString& DestinationURL,bool bSeamless)
{
	const FString SourceMap=GetWorld()?GetWorld()->GetOutermost()->GetName():FString();
	const bool bMatchTravel=IsMatchTravel(SourceMap,DestinationURL,bSeamless);
	const FURL Destination(nullptr,*DestinationURL,TRAVEL_Absolute);
	const FString Target=UWorld::RemovePIEPrefix(Destination.Map);
	TSubclassOf<UUserWidget> SelectedClass=EntryToRoomLoadingClass;
	if (bMatchTravel) { SelectedClass=MatchTravelLoadingClass; }
	else if (bSeamless && !PracticeMapPath.IsEmpty() && Target==PracticeMapPath) { SelectedClass=RoomToPracticeLoadingClass; }
	else if (!EntryMapPath.IsEmpty() && Target==EntryMapPath) { SelectedClass=RoomToEntryLoadingClass; }
	const bool bKeepExistingOverlay = !bMatchTravel && SelectedClass && TravelOverlay && TravelLoadingWidget
		&& TravelLoadingWidget->GetClass() == SelectedClass;
	if (!bKeepExistingOverlay && (SelectedClass==RoomToPracticeLoadingClass || SelectedClass==MatchTravelLoadingClass)) { CaptureTravelRoster(); }
	ResetMatchResources();
	if (bKeepExistingOverlay) { ReplaceVisibleWidget(nullptr); }
	else { EndTravelPresentation(); ReplaceVisibleWidget(nullptr); BeginTravelPresentationWithClass(SelectedClass, true); }
	// Prepare the first UI draw before this round's high-priority match request is queued.
	if (bMatchTravel) { BeginMatchResources(DestinationURL); }
}
void UHALNetworkGameInstance::CaptureTravelRoster()
{
	TravelRosterSnapshot.Reset();
	TravelRosterSnapshot.SetNum(4);
	for (int32 Seat=0;Seat<4;++Seat)
	{
		TravelRosterSnapshot[Seat].SeatIndex=Seat;
		TravelRosterSnapshot[Seat].PlayerNumber=Seat+1;
		TravelRosterSnapshot[Seat].SlotColor=UHALPlayerIdentitySettings::SeatColor(Seat);
	}
	const AHALMatchGameState* State=GetWorld()?GetWorld()->GetGameState<AHALMatchGameState>():nullptr;
	const UHALRoomComponent* Room=State?State->GetRoom():nullptr;
	if (!Room || !Room->IsEnabled()) { return; }
	const FHALRoomData& RoomData=Room->GetData();
	const UHALVehicleCatalog* Catalog=RoomData.Catalog.LoadSynchronous();
	for (const AHALPlayerState* MemberPS:RoomData.Members)
	{
		if (!MemberPS) { continue; }
		const FHALRoomPlayerData& PData=MemberPS->GetRoomData();
		const int32 Seat=FMath::Clamp(PData.Seat>=0?PData.Seat:(PData.Number-1),0,3);
		FHALTravelRosterSlot& Slot=TravelRosterSnapshot[Seat];
		Slot.bOccupied=true;
		Slot.bIsHost=(MemberPS==RoomData.Host);
		Slot.PlayerNumber=PData.Number>0?PData.Number:(Seat+1);
		Slot.VehicleId=PData.VehicleId;
		Slot.SlotColor=PData.Color;
		if (!Slot.VehicleId.IsNone()) { Slot.VehicleName=FText::FromName(Slot.VehicleId); }
		if (Catalog && !Slot.VehicleId.IsNone())
		{
			if (const FHALVehicleCatalogEntry* Entry=Catalog->Vehicles.FindByPredicate([&](const FHALVehicleCatalogEntry& E){ return E.VehicleId==Slot.VehicleId; }))
			{
				if (!Entry->DisplayName.IsEmpty()) { Slot.VehicleName=Entry->DisplayName; }
				Slot.VehicleIcon=!Entry->Icon.IsNull()?Entry->Icon.LoadSynchronous():Entry->PreviewImage.LoadSynchronous();
			}
		}
	}
}
void UHALNetworkGameInstance::BeginTravelPresentation(bool bMatchTravel)
{
	BeginTravelPresentationWithClass(bMatchTravel?MatchTravelLoadingClass:TSubclassOf<UUserWidget>(),true);
}
void UHALNetworkGameInstance::PreviewLoading(float Seconds)
{
	if (Seconds<=0.) { if (LoadingPreviewFinishAt>0.) { EndTravelPresentation(); } return; }
	if (TravelOverlay || bMatchResourcesActive || bConnecting || !EnsureLoadingPresentationReady()) { return; }
	BeginTravelPresentation(true);
	if (ContinuousLoadingSlate) { LoadingPreviewFinishAt=FPlatformTime::Seconds()+FMath::Clamp(Seconds,.1f,120.f); }
}
#if !UE_BUILD_SHIPPING
static FAutoConsoleCommandWithWorldAndArgs CVarHALLoadingPreview(TEXT("hal.LoadingPreview"),
	TEXT("Preview the actual MAP loading playback path for N seconds (default 12). 0 stops. Does not travel."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args,UWorld* World)
	{ if (auto* GI=World?World->GetGameInstance<UHALNetworkGameInstance>():nullptr) { GI->PreviewLoading(Args.IsEmpty()?12.f:FCString::Atof(*Args[0])); } }));
#endif
void UHALNetworkGameInstance::BeginTravelPresentationWithClass(TSubclassOf<UUserWidget> LoadingClass,bool bFallbackToLegacy)
{
	if (TravelOverlay || !GetGameViewportClient()) { return; }
	if (LoadingClass && !LoadingClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists))
	{
		// The startup-prepared MAP page belongs to the GameInstance and survives world travel.
		TravelLoadingWidget=PreparedLoadingWidget && PreparedLoadingWidget->GetClass()==LoadingClass?PreparedLoadingWidget.Get():CreateWidget<UUserWidget>(this,LoadingClass);
		if (TravelLoadingWidget)
		{
			UHALTravelLoadingWidget* TravelWidget=Cast<UHALTravelLoadingWidget>(TravelLoadingWidget);
			TravelLoadingWidget->SetPlayerContext(FLocalPlayerContext());
			TravelLoadingWidget->SetVisibility(TravelWidget?ESlateVisibility::Visible:ESlateVisibility::HitTestInvisible);
			TravelLoadingWidget->TakeWidget();
			if (TravelLoadingWidget==PreparedLoadingWidget)
			{ if (auto* Screen=Cast<UHALGameFlowScreenWidget>(TravelLoadingWidget)) { Screen->UpdateActive(true); } }
			TSharedRef<SWidget> Content=TravelLoadingWidget->TakeWidget();
			if (TravelLoadingWidget==PreparedLoadingWidget && bLoadingPresentationReady && LoadingTextAtlas)
			{
				auto* Screen=CastChecked<UHALGameFlowScreenWidget>(TravelLoadingWidget);
				auto* Text=Screen->FindLoadingText();
				auto* Image=Cast<UImage>(Screen->GetWidgetFromName(TEXT("IMG_Background")));
				if (Text && Image)
				{
					FSlateBrush Brush=Image->GetBrush(); Brush.TintColor=FSlateColor(Image->GetColorAndOpacity());
					ContinuousLoadingSlate=SNew(FHALTravelLoadingSlate,Brush,LoadingTextAtlas.ToSharedRef()).Phase(Text->GetLoadingLoopPhase())
						.Body(Text->GetLoadingBodySeconds()).Period(Text->GetLoadingLoopSeconds()).Finish(false);
					Text->SetLoadingPlaybackSuspended(true); ContinuousLoadingSyncTime=0.;
					Content=ContinuousLoadingSlate.ToSharedRef();
					bPreviousWorldRenderingDisabled=GetGameViewportClient()->bDisableWorldRendering;
					GetGameViewportClient()->bDisableWorldRendering=true;
					LoadingWorkBudget=AcquireLoadingWorkBudget();
					LoadingBeginFrameHandle=FCoreDelegates::OnSamplingInput.AddUObject(this,&ThisClass::BeginContinuousLoadingFrame);
					LastLoadingFrameTiming={};
					if (CVarHALLoadingFrameTimes.GetValueOnGameThread()!=0)
					{
						LoadingFrameCapture=MakeShared<FHALLoadingFrameCapture,ESPMode::ThreadSafe>();
						LoadingFrameCapture->TargetWindow=GetGameViewportClient()->GetWindow().Get();
						ContinuousLoadingSlate->Capture=LoadingFrameCapture;
						const auto Capture=LoadingFrameCapture;
						LoadingFrameCaptureHandle=FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddLambda(
							[Capture](SWindow& Window,ISlateViewportProvider& Provider){ Capture->Capture(Window,Provider); });
					}
				}
			}
			TravelOverlay=SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.Padding(0).BorderBackgroundColor(HALArcade::Ink())[Content];
			GetGameViewportClient()->AddViewportWidgetContent(TravelOverlay.ToSharedRef(),1000);
			if (TravelWidget) { TravelWidget->StartPresentation(); }
			if (TravelWidget && LoadingClass == RoomToEntryLoadingClass)
			{
				auto Intro = MakeUnique<FHALReturnTitlePlayback>();
				if (Intro->Initialize(*TravelWidget))
				{
					TravelMovieSlate = SNew(FHALTravelLoadingSlate, MoveTemp(Intro));
					const TWeakPtr<FHALTravelLoadingSlate> WeakMovie = TravelMovieSlate;
					TravelOverlay->RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateLambda(
						[WeakMovie](double, float)
						{
							const auto Movie = WeakMovie.Pin();
							if (!Movie) { return EActiveTimerReturnType::Stop; }
							const double Time = Movie->ReturnTitle->Elapsed();
							Movie->ReturnTitle->ApplyToViewport(Time);
							return Time < FHALReturnTitlePlayback::IntroSeconds
								? EActiveTimerReturnType::Continue : EActiveTimerReturnType::Stop;
						}));
				}
			}
			return;
		}
	}
	if (!bFallbackToLegacy) { return; }
	// Keep the legacy overlay for Create/Join/return and when no placeholder is configured.
	TravelOverlay=SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(HALArcade::Ink()).HAlign(HAlign_Center).VAlign(VAlign_Center)
		[SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(20)[HALArcade::Text(GetFrontEndConfig()->Title,34,GetFrontEndConfig()->Accent)]
		+SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(20)[HALArcade::Text(TEXT("TRAVELLING TO THE ARENA"),24)]
		+SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[HALArcade::Text(TEXT("Your vehicle will be ready shortly."),17,HALArcade::Muted())]];
	GetGameViewportClient()->AddViewportWidgetContent(TravelOverlay.ToSharedRef(),1000);
}
bool UHALNetworkGameInstance::EnsureLoadingPresentationReady()
{
	WarmupTravelLoadingPresentation();
	if (bLoadingPresentationReady) { return true; }
	const FString Message=bLoadingPresentationFailed?TEXT("Loading screen preparation failed. Please restart the game."):TEXT("Preparing the loading screen. Please try again shortly.");
	if (ConnectionMessage.ToString()!=Message) { SetConnectionMessage(Message); }
	return false;
}

void UHALNetworkGameInstance::PrepareLoadingBeforeMap(const FWorldContext& Context,const FString&)
{
	if (Context.OwningGameInstance==this) { WarmupTravelLoadingPresentation(); }
}

void UHALNetworkGameInstance::OnStart()
{
	Super::OnStart();
	if (bRegisteredTravelMovie && FApp::CanEverRender() && RoomToEntryLoadingClass && GetWorld())
	{
		if (const auto* TitlePage = CreateWidget<UUserWidget>(this, RoomToEntryLoadingClass))
		{
			FHALReturnTitlePlayback::PrimeMaterialDraws(*TitlePage);
		}
	}
	if (!WarmupTravelLoadingPresentation())
	{
		// Some startup/PIE paths create the viewport after OnStart. This ticker exists only until that first draw.
		LoadingStartupTicker=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,[this](float)
		{ if (!WarmupTravelLoadingPresentation()) { return true; } LoadingStartupTicker.Reset(); return false; }));
	}
}

bool UHALNetworkGameInstance::WarmupTravelLoadingPresentation()
{
	if (bLoadingPresentationReady || bLoadingPresentationFailed) { return true; }
	if (!FApp::CanEverRender() || IsRunningDedicatedServer() || !MatchTravelLoadingClass
		|| !MatchTravelLoadingClass->IsChildOf(UHALGameFlowScreenWidget::StaticClass())) { bLoadingPresentationReady=true; return true; }
	if (!FSlateApplication::IsInitialized() || !GetGameViewportClient() || !GetWorld()) { return false; }
	FVector2D Size; GetGameViewportClient()->GetViewportSize(Size);
	// The first Browse can precede the first window layout. Cache the authored logical layout independently.
	if (Size.X<=0 || Size.Y<=0) { Size=FVector2D(1920,1080); }
	const double Started=FPlatformTime::Seconds();
	const auto Failed=[this](const TCHAR* Reason)
	{
		bLoadingPresentationFailed=true;
		if (auto* FailedScreen=Cast<UHALGameFlowScreenWidget>(PreparedLoadingWidget)) { FailedScreen->UpdateActive(false); }
		PreparedLoadingSlate.Reset(); PreparedLoadingWidget=nullptr;
		LoadingTextAtlas.Reset(); LoadingTextAtlasTexture=nullptr;
		UE_LOG(LogTemp,Error,TEXT("Loading UI preparation failed: %s. Room entry is blocked."),Reason);
		return true;
	};
	if (MatchTravelLoadingClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists)) { return Failed(TEXT("invalid configured class")); }
	PreparedLoadingWidget=CreateWidget<UUserWidget>(this,MatchTravelLoadingClass);
	if (!PreparedLoadingWidget) { return Failed(TEXT("could not create configured page")); }
	PreparedLoadingWidget->SetPlayerContext(FLocalPlayerContext());
	PreparedLoadingSlate=PreparedLoadingWidget->TakeWidget();
	auto* Screen=CastChecked<UHALGameFlowScreenWidget>(PreparedLoadingWidget);
	auto* Text=Screen->FindLoadingText();
	if (!Text) { PreparedLoadingSlate.Reset(); PreparedLoadingWidget=nullptr; return Failed(TEXT("missing MAP loading text")); }
	auto* BackgroundImage=Cast<UImage>(Screen->GetWidgetFromName(TEXT("IMG_Background")));
	auto* BackgroundMaterial=BackgroundImage?Cast<UMaterialInterface>(BackgroundImage->GetBrush().GetResourceObject()):nullptr;
	if (!BackgroundMaterial || !BackgroundMaterial->IsUIMaterial()) { return Failed(TEXT("missing loading background material")); }
	Screen->UpdateActive(true);
	const bool bWarmDraw=Screen->WarmupLoadingPresentation([&]()
	{
		// Standalone can still be compiling UI shaders. Finish only this page's UI materials, never the map's jobs.
		TSet<UMaterialInterface*> Materials;
		Screen->WidgetTree->ForEachWidgetAndDescendants([&](UWidget* Widget)
		{ if (auto* Image=Cast<UImage>(Widget)) { if (auto* Material=Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject()); Material && Material->IsUIMaterial()) { Materials.Add(Material); } } });
#if WITH_EDITOR
		// Resolve the cached map first, then submit its on-demand jobs. FinishCompilation alone can have
		// no submitted work to wait for. Only these UI materials must be complete before the first draw.
		for (auto* Material:Materials)
		{
			auto* Resource=Material->GetMaterialResource(GMaxRHIShaderPlatform);
			if (!Resource && Material->GetMaterial()) { Resource=Material->GetMaterial()->GetMaterialResource(GMaxRHIShaderPlatform); }
			if (Resource) { Resource->FinishCompilation(); }
			Material->EnsureIsComplete();
		}
#endif
		TArray<UTexture*> Textures;
		for (auto* Material:Materials)
		{
			TArray<UTexture*> Used; Material->GetUsedTextures(Used);
			for (auto* Texture:Used) { Textures.AddUnique(Texture); }
		}
#if WITH_EDITOR
		FTextureCompilingManager::Get().FinishCompilation(Textures);
#endif
		for (auto* Texture:Textures) { if (Texture && !Texture->GetResource()) { Texture->UpdateResource(); } }
		FlushRenderingCommands();
		// Full text is unclipped here, so this draw also prepares the LOADING font glyphs and UI draw state.
		FWidgetRenderer Renderer(true,true);
		TStrongObjectPtr<UTextureRenderTarget2D> Target(Renderer.DrawWidget(PreparedLoadingSlate.ToSharedRef(),Size));
		FlushRenderingCommands();
	});
	if (!bWarmDraw) { return Failed(TEXT("could not prepare the original animation")); }
	auto* Slot=Cast<UCanvasPanelSlot>(Text->Slot);
	auto* Root=Cast<USizeBox>(Text->GetRootWidget());
	if (Root && Text->GetLoadingBodySeconds()>0.)
	{
		LoadingTextAtlas=MakeShared<FHALLoadingTextAtlas>();
		auto& Atlas=*LoadingTextAtlas;
		Atlas.LogicalSize=FVector2D(Root->IsWidthOverride()?Root->GetWidthOverride():Root->GetDesiredSize().X,
			Root->IsHeightOverride()?Root->GetHeightOverride():Root->GetDesiredSize().Y);
		// Use the actual saved layout, including Overlay/SizeBox slots. The current page centers the text.
		const auto& ScreenGeometry=Screen->GetCachedGeometry(); const auto& TextGeometry=Text->GetCachedGeometry();
		const FVector2D Origin=ScreenGeometry.AbsoluteToLocal(TextGeometry.LocalToAbsolute(FVector2D::ZeroVector));
		Atlas.Scale=ScreenGeometry.AbsoluteToLocal(TextGeometry.LocalToAbsolute(FVector2D(1,1)))-Origin;
		Atlas.Alignment=FVector2D(.5,.5); Atlas.Position=FVector2D::ZeroVector;
		Atlas.Anchor=(Origin+Atlas.LogicalSize*Atlas.Scale*.5)/Size;
		if (Slot && Slot->GetAnchors().Minimum==Slot->GetAnchors().Maximum)
		{ Atlas.Anchor=Slot->GetAnchors().Minimum; Atlas.Alignment=Slot->GetAlignment(); Atlas.Position=Slot->GetPosition(); }
		Atlas.FrameSize=FIntPoint(FMath::CeilToInt(Atlas.LogicalSize.X),FMath::CeilToInt(Atlas.LogicalSize.Y));
		Atlas.Count=FMath::CeilToInt(Text->GetLoadingBodySeconds()*Atlas.FramesPerSecond)+1;
		Atlas.Columns=FMath::Max(1,FMath::CeilToInt(FMath::Sqrt(float(Atlas.Count*Atlas.FrameSize.Y)/Atlas.FrameSize.X)));
		Atlas.TextureSize=FIntPoint(Atlas.Columns*(Atlas.FrameSize.X+2),FMath::DivideAndRoundUp(Atlas.Count,Atlas.Columns)*(Atlas.FrameSize.Y+2));
		LoadingTextAtlasTexture=Atlas.TextureSize.GetMax()<=int32(GMaxTextureDimensions)?FWidgetRenderer::CreateTargetFor(FVector2D(Atlas.TextureSize),TF_Bilinear,true):nullptr;
		TStrongObjectPtr<UTextureRenderTarget2D> FrameTarget(FWidgetRenderer::CreateTargetFor(FVector2D(Atlas.FrameSize),TF_Bilinear,true));
		FWidgetRenderer Renderer(true,true);
		if (LoadingTextAtlasTexture && FrameTarget.IsValid())
		{
			auto* Source=FrameTarget->GameThread_GetRenderTargetResource();
			auto* Destination=LoadingTextAtlasTexture->GameThread_GetRenderTargetResource();
			const bool bCached=Text->CachePlaybackFrames([&](int32 Frame,float)
			{
				Renderer.DrawWidget(FrameTarget.Get(),Text->TakeWidget(),Atlas.LogicalSize,0.f);
				FRHICopyTextureInfo Copy;
				Copy.Size=FIntVector(Atlas.FrameSize.X,Atlas.FrameSize.Y,1);
				Copy.DestPosition=FIntVector((Frame%Atlas.Columns)*(Atlas.FrameSize.X+2)+1,(Frame/Atlas.Columns)*(Atlas.FrameSize.Y+2)+1,0);
				ENQUEUE_RENDER_COMMAND(HALCacheLoadingText)([Source,Destination,Copy](FRHICommandListImmediate& Commands)
				{
					FRHITexture* Src=Source->GetRenderTargetTexture(); FRHITexture* Dst=Destination->GetRenderTargetTexture();
					Commands.Transition(FRHITransitionInfo(Src,ERHIAccess::SRVMask,ERHIAccess::CopySrc));
					Commands.Transition(FRHITransitionInfo(Dst,ERHIAccess::SRVMask,ERHIAccess::CopyDest));
					Commands.CopyTexture(Src,Dst,Copy);
					Commands.Transition(FRHITransitionInfo(Src,ERHIAccess::CopySrc,ERHIAccess::SRVMask));
					Commands.Transition(FRHITransitionInfo(Dst,ERHIAccess::CopyDest,ERHIAccess::SRVMask));
				});
			});
			// A GPU fence alone can also complete an empty draw. Validate that both original words actually rendered.
			Text->WarmupPresentation([&]() { Renderer.DrawWidget(FrameTarget.Get(),Text->TakeWidget(),Atlas.LogicalSize,0.f); });
			FlushRenderingCommands();
			TArray<FColor> WordPixels; FReadSurfaceDataFlags ReadFlags; ReadFlags.SetLinearToGamma(false);
			const bool bRead=FrameTarget->GameThread_GetRenderTargetResource()->ReadPixels(WordPixels,ReadFlags);
			bool bMapPixels=false,bLoadingPixels=false;
			for (int32 Index=0;Index<WordPixels.Num();++Index)
			{
				if (WordPixels[Index].A<=4) { continue; }
				const int32 X=Index%Atlas.FrameSize.X;
				bMapPixels|=X<Atlas.FrameSize.X/3; bLoadingPixels|=X>Atlas.FrameSize.X/2;
			}
			Atlas.Brush.SetResourceObject(LoadingTextAtlasTexture); Atlas.Brush.DrawAs=ESlateBrushDrawType::Image;
			Atlas.Brush.ImageSize=FVector2D(Atlas.TextureSize);
			FSlateApplication::Get().GetRenderer()->GetResourceHandle(Atlas.Brush,FVector2f(Atlas.TextureSize),1.f);
			// Exercise the exact premultiplied texture/background pipeline before accepting room entry.
			FSlateBrush Background=BackgroundImage->GetBrush(); Background.TintColor=FSlateColor(BackgroundImage->GetColorAndOpacity());
			auto Native=SNew(FHALTravelLoadingSlate,Background,LoadingTextAtlas.ToSharedRef()).Phase(1.8)
				.Body(Text->GetLoadingBodySeconds()).Period(Text->GetLoadingLoopSeconds()).Finish(false);
			TStrongObjectPtr<UTextureRenderTarget2D> NativeTarget(Renderer.DrawWidget(Native,Size));
			const FGPUFenceRHIRef ReadyFence=RHICreateGPUFence(TEXT("HALLoadingUIReady"));
			ENQUEUE_RENDER_COMMAND(HALLoadingUIReady)([ReadyFence](FRHICommandListImmediate& Commands)
			{ Commands.WriteGPUFence(ReadyFence); Commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread); });
			FlushRenderingCommands();
			const double Deadline=FPlatformTime::Seconds()+10.;
			while (!ReadyFence->Poll() && FPlatformTime::Seconds()<Deadline) { FPlatformProcess::SleepNoStats(.001f); }
			bLoadingPresentationReady=bCached && bRead && bMapPixels && bLoadingPixels && NativeTarget.IsValid() && ReadyFence->Poll();
			if (!bLoadingPresentationReady)
			{
				UE_LOG(LogTemp,Warning,TEXT("Loading UI validation: Cached=%d Read=%d MAP=%d LOADING=%d Native=%d Fence=%d Frame=%dx%d"),
					int32(bCached),int32(bRead),int32(bMapPixels),int32(bLoadingPixels),int32(NativeTarget.IsValid()),int32(ReadyFence->Poll()),Atlas.FrameSize.X,Atlas.FrameSize.Y);
			}
		}
		else
		{
			UE_LOG(LogTemp,Warning,TEXT("Loading text frame cache could not be allocated; using the snapshot fallback."));
			LoadingTextAtlas.Reset(); LoadingTextAtlasTexture=nullptr;
		}
	}
	Screen->UpdateActive(false);
	PreparedLoadingWidget->SetPlayerContext(FLocalPlayerContext());
	if (!bLoadingPresentationReady) { return Failed(TEXT("frame cache or GPU fence was not ready")); }
	UE_LOG(LogTemp,Display,TEXT("Loading UI startup ready: %.1fms Frames=%d Atlas=%dx%d %.1fMiB MatchPreloadActive=%d"),
		(FPlatformTime::Seconds()-Started)*1000.,LoadingTextAtlas?LoadingTextAtlas->Count:0,
		LoadingTextAtlasTexture?LoadingTextAtlasTexture->SizeX:0,LoadingTextAtlasTexture?LoadingTextAtlasTexture->SizeY:0,
		LoadingTextAtlasTexture?double(LoadingTextAtlasTexture->SizeX)*LoadingTextAtlasTexture->SizeY*4./1048576.:0.,int32(bMatchResourcesActive));
	return true;
}

void UHALNetworkGameInstance::BeginReturnToEntryPresentation()
{
	if (!FApp::CanEverRender() || bReturningToEntry || bReturnToEntryLoadingPending || !GetWorld()) { return; }
	const bool bHasReturnLoading = RoomToEntryLoadingClass && !RoomToEntryLoadingClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists);
	if (!bHasReturnLoading) { return; }
	bReturnToEntryLoadingPending = true;
	EndTravelPresentation(); ReplaceVisibleWidget(nullptr); BeginTravelPresentationWithClass(RoomToEntryLoadingClass,false);
}
void UHALNetworkGameInstance::BeginReturnToPracticePresentation()
{
	if (!FApp::CanEverRender() || bReturningToEntry || bReturnToEntryLoadingPending || bMatchResourcesActive || !GetWorld()) { return; }
	const bool bHasPracticeLoading = RoomToPracticeLoadingClass && !RoomToPracticeLoadingClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists);
	if (!bHasPracticeLoading) { return; }
	if (TravelOverlay && TravelLoadingWidget && TravelLoadingWidget->GetClass() == RoomToPracticeLoadingClass) { return; }
	CaptureTravelRoster();
	EndTravelPresentation(); ReplaceVisibleWidget(nullptr); BeginTravelPresentationWithClass(RoomToPracticeLoadingClass,false);
}
void UHALNetworkGameInstance::ShowLocalPracticeTransition()
{
	if (!FApp::CanEverRender() || bReturningToEntry || bReturnToEntryLoadingPending || bMatchResourcesActive || TravelOverlay || !GetWorld()) { return; }
	const bool bHasPracticeLoading = RoomToPracticeLoadingClass && !RoomToPracticeLoadingClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists);
	if (!bHasPracticeLoading) { return; }
	CaptureTravelRoster();
	BeginTravelPresentationWithClass(RoomToPracticeLoadingClass,false);
	RequestFinishTravelPresentation();
}
bool UHALNetworkGameInstance::RequestFinishTravelPresentation()
{
	if (!FApp::CanEverRender() || !TravelOverlay)
	{
		EndTravelPresentation();
		return true;
	}
	if (ContinuousLoadingSlate) { return EnsureMatchSceneRendered() && FinishContinuousLoadingPresentation(); }
	if (auto* Screen=Cast<UHALGameFlowScreenWidget>(TravelLoadingWidget))
	{
		bTravelFinishRequested=true;
		Screen->OnLoadingFinished.RemoveAll(this);
		Screen->OnLoadingFinished.AddUObject(this,&UHALNetworkGameInstance::TravelLoadingFinished);
		if (!Screen->RequestLoadingFinish()) { return false; }
	}
	// Preserve the cloud progress screen's existing match-preload and finish-hold behavior.
	if (bMatchResourcesActive)
	{
		EndTravelPresentation(true);
		return true;
	}
	if (UHALTravelLoadingWidget* TravelWidget=Cast<UHALTravelLoadingWidget>(TravelLoadingWidget))
	{
		TWeakObjectPtr<UHALNetworkGameInstance> WeakThis(this);
		TravelWidget->BeginFinishHold([WeakThis]()
		{
			if (WeakThis.IsValid()) { WeakThis->EndTravelPresentation(true); }
		});
		return !TravelOverlay;
	}
	EndTravelPresentation(true);
	return true;
}

void UHALNetworkGameInstance::TravelLoadingFinished()
{ if (bTravelFinishRequested) { EndTravelPresentation(true); } }

double UHALNetworkGameInstance::GetContinuousLoadingPhase() const
{ return ContinuousLoadingSlate?FMath::Fmod(ContinuousLoadingSlate->Phase+ContinuousLoadingSlate->Elapsed(),ContinuousLoadingSlate->Period):0.; }

bool UHALNetworkGameInstance::EnsureMatchSceneRendered()
{
	if (!bMatchResourcesActive) { return true; } // Pure preview / legacy local presentation.
	if (!bMatchResourcesReady) { return false; }
	auto* World=GetWorld(); auto* Viewport=GetGameViewportClient();
	auto* PC=World?World->GetFirstPlayerController():nullptr;
	if (!World || UWorld::RemovePIEPrefix(World->GetOutermost()->GetName())!=MatchResourceMap || World->IsInSeamlessTravel()
		|| !Viewport || !Viewport->Viewport || Viewport->Viewport->GetSizeXY().GetMin()<=0
		|| !PC || !PC->IsLocalController() || !PC->GetLocalPlayer() || !PC->PlayerCameraManager || !PC->GetViewTarget()) { return false; }
	if (!MatchSceneDraw) { MatchSceneDraw=MakeShared<FHALMatchSceneDraw,ESPMode::ThreadSafe>(); }
	if (!MatchSceneDrawHandle.IsValid())
	{
		// Draw the real Match camera beneath the loading page, before asking the current text round to finish.
		Viewport->bDisableWorldRendering=false;
		const TWeakPtr<FHALMatchSceneDraw,ESPMode::ThreadSafe> WeakDraw=MatchSceneDraw;
		const SWindow* Window=Viewport->GetWindow().Get();
		MatchSceneDraw->PresentHandle=FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddLambda(
			[WeakDraw,Window](SWindow& Presented,ISlateViewportProvider&)
			{
				const auto Draw=WeakDraw.Pin();
				if (&Presented!=Window || !Draw || Draw->RenderTicket<=Draw->IssuedTicket.Load()) { return; }
				// Scene rendering can be submitted after the game-thread viewport callback. Fence only at
				// this window's actual present boundary, after the scene and its opaque UI have been drawn.
				auto& Commands=FRHICommandListExecutor::GetImmediateCommandList();
				// Normal viewport submission flushes this queue. Poll on later game frames instead of
				// forcing the loading renderer to synchronously wait for the RHI thread here.
				Commands.WriteGPUFence(Draw->RenderFence);
				Draw->IssuedTicket.Store(Draw->RenderTicket);
			});
		MatchSceneDrawHandle=UGameViewportClient::OnViewportRendered().AddWeakLambda(this,[this](FViewport* DrawnViewport)
		{
			auto* Current=GetGameViewportClient();
			if (!MatchSceneDraw || MatchSceneDraw->bSubmitted || !Current || Current->Viewport!=DrawnViewport || Current->bDisableWorldRendering) { return; }
			auto* DrawWorld=Current->GetWorld();
			if (!DrawWorld || UWorld::RemovePIEPrefix(DrawWorld->GetOutermost()->GetName())!=MatchResourceMap
				|| !FSlateApplication::Get().GetPlatformApplication()->IsAllowedToRender()) { return; }
			// A proxy skipped for pending PSOs is not a ready scene. Let subsequent real view draws finish them.
			if (PipelineStateCache::GetNumActivePipelinePrecompileTasks()>0) { return; }
			// A new immutable fence for each attempt: D3D12 fences cannot be issued twice without resetting.
			const FGPUFenceRHIRef Fence=RHICreateGPUFence(TEXT("HALMatchSceneDrawn"));
			MatchSceneDraw->Fence=Fence; MatchSceneDraw->bSubmitted=true; MatchSceneDraw->Frame=GFrameCounter;
			const int32 Ticket=++MatchSceneDraw->RequestedTicket; const auto Draw=MatchSceneDraw;
			ENQUEUE_RENDER_COMMAND(HALMatchSceneTicket)([Draw,Fence,Ticket](FRHICommandListImmediate&)
			{ Draw->RenderFence=Fence; Draw->RenderTicket=Ticket; });
		});
	}
	if (!MatchSceneDraw->bSubmitted || MatchSceneDraw->IssuedTicket.Load()!=MatchSceneDraw->RequestedTicket || !MatchSceneDraw->Fence->Poll()) { return false; }
	// First visibility can request shaders/PSOs that the resource-only preload could not know about.
	bool bRenderWorkPending=PipelineStateCache::GetNumActivePipelinePrecompileTasks()>0;
#if WITH_EDITOR
	bRenderWorkPending|=GShaderCompilingManager && GShaderCompilingManager->IsCompiling();
#endif
	if (bRenderWorkPending) { MatchSceneDraw->bSubmitted=false; return false; }
	if (!MatchSceneDraw->bReady)
	{
		MatchSceneDraw->bReady=true;
		LastLoadingFrameTiming.bSceneRenderedBeforeExit=true;
		UE_LOG(LogTemp,Display,TEXT("Match scene drawn under loading: Map=%s Frame=%llu GPUComplete=1"),*MatchResourceMap,MatchSceneDraw->Frame);
	}
	return true;
}

bool UHALNetworkGameInstance::FinishContinuousLoadingPresentation()
{
	auto* Screen=CastChecked<UHALGameFlowScreenWidget>(TravelLoadingWidget);
	auto* Text=Screen->FindLoadingText();
	if (!bTravelFinishRequested)
	{
		if (CVarHALLoadingFrameTimes.GetValueOnGameThread()) { UE_LOG(LogTemp,Display,TEXT("Loading finish: synchronizing native loop barrier.")); }
		// Bring the existing loop barrier to the actually displayed cursor before requesting this round's exit.
		ContinuousLoadingSyncTime=ContinuousLoadingSlate->Elapsed();
		Text->AdvanceExternalLoadingPlayback(ContinuousLoadingSyncTime);
		Screen->RequestLoadingFinish(); bTravelFinishRequested=true;
		ContinuousLoadingSlate->RequestFinish();
		if (CVarHALLoadingFrameTimes.GetValueOnGameThread())
		{ UE_LOG(LogTemp,Display,TEXT("Loading finish: Elapsed=%.3f Stop=%.3f"),ContinuousLoadingSyncTime,ContinuousLoadingSlate->StopTime()); }
	}
	if (!ContinuousLoadingSlate->AtFinishBoundary())
	{
		if (!ContinuousLoadingSlate->bSlowFinishReported && ContinuousLoadingSlate->Elapsed()>ContinuousLoadingSlate->StopTime()+.5)
		{
			ContinuousLoadingSlate->bSlowFinishReported=true;
			if (CVarHALLoadingFrameTimes.GetValueOnGameThread()) { UE_LOG(LogTemp,Display,TEXT("Loading finish waiting for its transparent paint: Painted=%d"),int32(ContinuousLoadingSlate->bPaintedFinish.Load())); }
		}
		if (!LoadingFinishTicker.IsValid())
		{
			LoadingFinishTicker=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,[this](float)
			{
				if (!ContinuousLoadingSlate) { LoadingFinishTicker.Reset(); return false; }
				return !FinishContinuousLoadingPresentation();
			}));
		}
		return false;
	}
	Text->AdvanceExternalLoadingPlayback(FMath::Max(0.,ContinuousLoadingSlate->StopElapsed.Load()-ContinuousLoadingSyncTime)+.00001);
	Screen->RequestLoadingFinish();
	EndTravelPresentation(true); return true;
}

void UHALNetworkGameInstance::EndTravelPresentation(bool bNotifyCompletion)
{
	if (ContinuousLoadingSlate && CVarHALLoadingFrameTimes.GetValueOnGameThread()) { UE_LOG(LogTemp,Display,TEXT("Loading finish: stopping movie before UMG cleanup.")); }
	FCoreDelegates::OnSamplingInput.Remove(LoadingBeginFrameHandle); LoadingBeginFrameHandle.Reset();
	FTSTicker::GetCoreTicker().RemoveTicker(LoadingFinishTicker); LoadingFinishTicker.Reset();
	UGameViewportClient::OnViewportRendered().Remove(MatchSceneDrawHandle); MatchSceneDrawHandle.Reset();
	if (MatchSceneDraw && FSlateApplication::IsInitialized())
	{ FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(MatchSceneDraw->PresentHandle); }
	LoadingPreviewFinishAt=0.;
	bTravelFinishRequested=false;
	if (TravelMovieSlate && GetMoviePlayer() && (!TravelMovieSlate->ReturnTitle || TravelMovieSlate->ReturnTitle->bReady))
	{
		if (GetMoviePlayer()->IsMovieCurrentlyPlaying())
		{ GetMoviePlayer()->StopMovie(); GetMoviePlayer()->WaitForMovieToFinish(false); }
		GetMoviePlayer()->SetupLoadingScreen(FLoadingScreenAttributes());
	}
	if (auto* Screen=Cast<UHALGameFlowScreenWidget>(TravelLoadingWidget))
	{ Screen->OnLoadingFinished.RemoveAll(this); Screen->UpdateActive(false); }
	TravelMovieSlate.Reset(); TravelLoadingForeground=nullptr;
	if (UHALTravelLoadingWidget* TravelWidget=Cast<UHALTravelLoadingWidget>(TravelLoadingWidget))
	{
		TravelWidget->CancelPresentation();
	}
	const bool bHadOverlay=IsTravelLoadingVisible();
	if (TravelOverlay && GetGameViewportClient()) { GetGameViewportClient()->RemoveViewportWidgetContent(TravelOverlay.ToSharedRef()); }
	TravelOverlay.Reset();
	TravelLoadingWidget=nullptr;
	if (ContinuousLoadingSlate && GetGameViewportClient())
	{ GetGameViewportClient()->bDisableWorldRendering=bPreviousWorldRenderingDisabled; }
	ContinuousLoadingSlate.Reset(); LoadingWorkBudget.Reset();
	if (LoadingFrameCaptureHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(LoadingFrameCaptureHandle);
		LoadingFrameCaptureHandle.Reset(); FlushRenderingCommands();
		LastLoadingFrameTiming=LoadingFrameCapture->Report(); const auto& T=LastLoadingFrameTiming;
		UE_LOG(LogTemp,Display,TEXT("Loading frame times: Frames=%d Seconds=%.3f First=%.2fms P50=%.2fms P95=%.2fms P99=%.2fms Max=%.2fms Over33=%d Over50=%d Over100=%d AnimationFrames=%d Repeated=%d MaxHold=%.2fms MovieSections=%d"),
			T.Frames,T.Seconds,T.FirstPresentMs,T.P50ms,T.P95ms,T.P99ms,T.MaxMs,T.Over33ms,T.Over50ms,T.Over100ms,T.AnimationFrames,T.RepeatedFrames,T.MaxAnimationHoldMs,T.MovieSections);
	}
	if (MatchSceneDraw) { LastLoadingFrameTiming.bSceneRenderedBeforeExit=MatchSceneDraw->bReady; }
	LoadingFrameCapture.Reset();
	MatchSceneDraw.Reset();
	if (bNotifyCompletion && bHadOverlay && !IsTravelLoadingVisible())
	{
		OnTravelPresentationEnded.Broadcast();
	}
}

void UHALNetworkGameInstance::AddMatchResourcePath(const FSoftObjectPath& Path)
{
	if (!Path.IsNull() && !MatchResourcePaths.Contains(Path))
	{ MatchResourcePaths.Add(Path); MatchPendingPaths.Add(Path); }
}

void UHALNetworkGameInstance::FailMatchResources(const FString& Reason)
{
	if (!MatchResourceError.IsEmpty()) { return; }
	MatchResourceError=Reason;
	UE_LOG(LogTemp,Error,TEXT("Match preload failed: %s. Keeping Map Loading until travel recovery."),*Reason);
}

bool UHALNetworkGameInstance::ShouldLogMatchPreloadWait()
{
	const float Interval=CVarHALMatchPreloadDiag.GetValueOnGameThread();
	const double Now=FPlatformTime::Seconds();
	if (Interval<=0 || MatchResourceStartTime<=0 || Now<MatchResourceNextDiagTime) { return false; }
	MatchResourceNextDiagTime=Now+Interval; return true;
}

void UHALNetworkGameInstance::BeginMatchResources(const FString& DestinationURL)
{
	const auto* State=GetWorld()?GetWorld()->GetGameState<AHALMatchGameState>():nullptr;
	if (!State || !State->GetRoom()->GetData().bPracticeRoom) { return; } // Native legacy travel keeps its old behavior.
	bMatchResourcesActive=true;
	MatchResourceStartTime=FPlatformTime::Seconds();
	MatchResourceNextDiagTime=MatchResourceStartTime+FMath::Max(0.f,CVarHALMatchPreloadDiag.GetValueOnGameThread());
	MatchResourceMap=UWorld::RemovePIEPrefix(FURL(nullptr,*DestinationURL,TRAVEL_Absolute).Map);
	const auto& Room=State->GetRoom()->GetData(); MatchCatalogPath=Room.Catalog.ToSoftObjectPath();
	AddMatchResourcePath(MatchCatalogPath);
	AddMatchResourcePath(State->GetRecallStylePath());
	for (const auto& Player:Room.Members)
	{
		if (!Player) { continue; }
		MatchVehicleIds.AddUnique(Player->GetRoomData().VehicleId);
		AddMatchResourcePath(FSoftObjectPath(Player->GetClass())); // This round's granted abilities.
	}
	// Read the already configured Room template, but only root its MatchFlow container and children.
	if (const auto* WidgetClass=Cast<UWidgetBlueprintGeneratedClass>(RoomScreenClass.Get()))
	{
		if (auto* Tree=WidgetClass->GetWidgetTreeArchetype())
		{
			Tree->ForEachWidget([this](UWidget* Widget)
			{ if (const auto* Flow=Cast<UHALGameFlowScreenWidget>(Widget); Flow && Flow->bMatchFlowContainer)
				{ AddMatchResourcePath(FSoftObjectPath(Flow->GetClass())); UE_LOG(LogTemp,Display,TEXT("Match preload UI root: %s"),*Flow->GetClass()->GetPathName()); } });
		}
	}
	if (MatchTravelLoadingClass) { AddMatchResourcePath(FSoftObjectPath(MatchTravelLoadingClass.Get())); }
	const auto* Balls=GetDefault<UHALMatchBallSettings>();
	for (const auto& Arena:Balls->Arenas)
	{ if (Arena.MatchMap.GetLongPackageName()==MatchResourceMap) { AddMatchResourcePath(Arena.PrimaryBallClass.ToSoftObjectPath()); } }
	AddMatchResourcePath(Balls->ReturnRingMaterial.ToSoftObjectPath()); AddMatchResourcePath(Balls->ExplosiveBallType.ToSoftObjectPath());
	AddMatchResourcePath(Balls->BlackHoleBallType.ToSoftObjectPath()); AddMatchResourcePath(Balls->MeteorBallType.ToSoftObjectPath());
	AddMatchResourcePath(Balls->TimedBombBallType.ToSoftObjectPath()); AddMatchResourcePath(Balls->SpecialBallSupply.ToSoftObjectPath());
	AddMatchResourcePath(Balls->HomingBallType.ToSoftObjectPath());
	AddMatchResourcePath(GetDefault<UHALPickupSupplySettings>()->Supply.ToSoftObjectPath());
	const auto& Comic=GetDefault<UHALBallComicFXSettings>()->Comic;
	if (Comic.bEnabled)
	{
		if (Comic.bTrail) { AddMatchResourcePath(Comic.TrailSystem.ToSoftObjectPath()); AddMatchResourcePath(Comic.TrailWedgeMaterial.ToSoftObjectPath()); AddMatchResourcePath(Comic.TrailWedgeMesh.ToSoftObjectPath()); }
		if (Comic.bAim) { AddMatchResourcePath(Comic.AimMaterial.ToSoftObjectPath()); AddMatchResourcePath(Comic.AimMesh.ToSoftObjectPath()); }
		if (Comic.bHoldRings) { AddMatchResourcePath(Comic.HoldBallMaterial.ToSoftObjectPath()); AddMatchResourcePath(Comic.HoldRoofMaterial.ToSoftObjectPath()); AddMatchResourcePath(Comic.HoldOutlineMaterial.ToSoftObjectPath()); AddMatchResourcePath(Comic.HoldRoofMesh.ToSoftObjectPath()); }
	}
	const auto& Burst=GetDefault<UHALImpactBurstSettings>()->Burst;
	if (Burst.bEnabled) { AddMatchResourcePath(Burst.Material.ToSoftObjectPath()); if (Burst.bSparks) { AddMatchResourcePath(Burst.SparkSystem.ToSoftObjectPath()); } }
	const auto& Doodle=GetDefault<UHALVehicleDoodleStatusSettings>()->Status;
	if (Doodle.bEnabled) { AddMatchResourcePath(Doodle.StunMaterial.ToSoftObjectPath()); if (Doodle.bLowHealth) { AddMatchResourcePath(Doodle.LowHealthMaterial.ToSoftObjectPath()); } }
	const auto* FX=GetDefault<UHALVehicleStatusFXSettings>();
	AddMatchResourcePath(FX->DefaultCatalog.ToSoftObjectPath()); AddMatchResourcePath(FX->DamageFeedbackConfig.ToSoftObjectPath());
	UE_LOG(LogTemp,Display,TEXT("Match preload started: Map=%s Vehicles=%d Roots=%d"),*MatchResourceMap,MatchVehicleIds.Num(),MatchResourcePaths.Num());
	if (!MatchPendingPaths.IsEmpty())
	{
		MatchLoadingPaths=MoveTemp(MatchPendingPaths); MatchPendingPaths.Reset();
		MatchResourceLoad=UAssetManager::GetStreamableManager().RequestAsyncLoad(MatchLoadingPaths,FStreamableDelegate(),FStreamableManager::AsyncLoadHighPriority);
		if (!MatchResourceLoad) { FailMatchResources(TEXT("Could not start match asset loading")); }
	}
}

void UHALNetworkGameInstance::CollectMatchResources(const TArray<UObject*>& Roots)
{
	for (auto* Root:Roots) { MatchResourceQueue.Add(Root); }
	ProcessMatchResourceQueue(ContinuousLoadingSlate?.002:DBL_MAX);
}
void UHALNetworkGameInstance::ProcessMatchResourceQueue(double BudgetSeconds)
{
	const double Deadline=FPlatformTime::Seconds()+BudgetSeconds;
	auto& Queue=MatchResourceQueue;
	while (!Queue.IsEmpty() && FPlatformTime::Seconds()<Deadline)
	{
		UObject* Object=Queue.Pop(EAllowShrinking::No);
		if (!IsValid(Object) || Object->IsEditorOnly() || MatchResourceVisited.Contains(Object)) { continue; }
		MatchResourceVisited.Add(Object);
		if (auto* Class=Cast<UClass>(Object))
		{
			if (Class->IsChildOf(UGameInstance::StaticClass()) || Class->IsChildOf(UHALPracticeRoomWidget::StaticClass())
				|| Class->IsChildOf(AController::StaticClass()) || Class->IsChildOf(AGameModeBase::StaticClass()) || Class->IsChildOf(AGameStateBase::StaticClass())) { continue; }
			if (Class->HasAnyClassFlags(CLASS_Native) && !Class->IsChildOf(AActor::StaticClass())
				&& !Class->IsChildOf(UActorComponent::StaticClass()) && !Class->IsChildOf(UGameplayAbility::StaticClass())) { continue; }
			Queue.Add(Class->GetDefaultObject());
			if (auto* BlueprintClass=Cast<UBlueprintGeneratedClass>(Class))
			{
				// Blueprint literals can reference art used later by a spawn/brush change.
				for (UObject* Reference:Class->ScriptAndPropertyObjectReferences) { Queue.Add(Reference); }
				for (TFieldIterator<UFunction> It(Class,EFieldIterationFlags::None);It;++It)
				{ for (UObject* Reference:It->ScriptAndPropertyObjectReferences) { Queue.Add(Reference); } }
				Queue.Add(BlueprintClass->SimpleConstructionScript);
				Queue.Add(BlueprintClass->GetInheritableComponentHandler(false));
				for (UActorComponent* Template:BlueprintClass->ComponentTemplates) { Queue.Add(Template); }
				if (Class->GetSuperClass() && !Class->GetSuperClass()->HasAnyClassFlags(CLASS_Native)) { Queue.Add(Class->GetSuperClass()); }
			}
			if (const auto* WidgetClass=Cast<UWidgetBlueprintGeneratedClass>(Class)) { Queue.Add(WidgetClass->GetWidgetTreeArchetype()); }
			MatchResourceAssets.Add(Class); continue;
		}
		if (Object->IsA<UWorld>() || Object->IsA<ULevel>() || Object->IsA<UPackage>() || Object->IsA<UField>() || Object->IsA<UBlueprint>()
			|| Object->IsA<UGameInstance>() || Object->IsA<AController>() || Object->IsA<AGameModeBase>() || Object->IsA<AGameStateBase>()
			|| Object->IsA<UHALVehicleCatalog>() || Object->IsA<UHALPracticeRoomWidget>()) { continue; }
		// Runtime actor instances stay owned by their World; retain only their referenced assets/templates.
		if (const auto* Actor=Cast<AActor>(Object); !Actor || Actor->IsTemplate()) { MatchResourceAssets.AddUnique(Object); }
		if (auto* Texture=Cast<UTexture2D>(Object))
		{
			if (!Texture->IsTemplate()) { MatchResidentTextures.Add(Texture); HALMatchLoading::Acquire(Texture); }
			continue;
		}
		if (Object->IsA<AActor>() || Object->IsA<UActorComponent>()) { Queue.Add(Object->GetClass()); }
		if (auto* Widget=Cast<UUserWidget>(Object)) { Queue.Add(Widget->WidgetTree); Queue.Add(Widget->GetClass()); }
		TArray<UObject*> References;
		FReferenceFinder Finder(References,nullptr,false,true,false,true); Finder.FindReferences(Object);
		Queue.Append(References);
	}
}

bool UHALNetworkGameInstance::UpdateMatchResources(APlayerController* PC)
{
	if (!bMatchResourcesActive) { return true; }
	if (!MatchResourceError.IsEmpty()) { return false; }
	if (bMatchResourcesReady) { return RequestFinishTravelPresentation(); }
	const double Waited=FPlatformTime::Seconds()-MatchResourceStartTime;
	auto Wait=[this,Waited](const FString& Stage)
	{ UE_LOG(LogTemp,Warning,TEXT("Match preload waiting %.1fs: %s"),Waited,*Stage); return false; };
	if (MatchResourceLoad)
	{
		if (!MatchResourceLoad->HasLoadCompleted())
		{
			if (ShouldLogMatchPreloadWait())
			{
				int32 Requested=0,Loaded=0; MatchResourceLoad->GetLoadedCount(Loaded,Requested);
				return Wait(FString::Printf(TEXT("async asset load %d/%d"),Loaded,Requested));
			}
			return false;
		}
		TArray<UObject*> Loaded;
		for (const auto& Path:MatchLoadingPaths)
		{
			auto* Asset=Path.ResolveObject();
			if (!Asset) { FailMatchResources(FString::Printf(TEXT("Missing asset %s"),*Path.ToString())); return false; }
			Loaded.Add(Asset); MatchResourceAssets.AddUnique(Asset);
		}
		MatchResourceLoad.Reset(); MatchLoadingPaths.Reset(); CollectMatchResources(Loaded);
	}
	if (!MatchResourceQueue.IsEmpty()) { return false; }
	if (!bMatchRosterCollected && MatchCatalogPath.ResolveObject())
	{
		const auto* Catalog=Cast<UHALVehicleCatalog>(MatchCatalogPath.ResolveObject());
		if (!Catalog) { FailMatchResources(TEXT("The round catalog is not a vehicle catalog")); return false; }
		for (const FName Id:MatchVehicleIds)
		{
			const auto* Entry=Catalog->Vehicles.FindByPredicate([Id](const FHALVehicleCatalogEntry& E){ return E.VehicleId==Id; });
			if (!Entry || Entry->VehicleClass.IsNull()) { FailMatchResources(FString::Printf(TEXT("Missing round vehicle %s"),*Id.ToString())); return false; }
			AddMatchResourcePath(Entry->VehicleClass.ToSoftObjectPath());
			// Match HUD falls back to PreviewImage only when the participant has no dedicated icon.
			AddMatchResourcePath((Entry->Icon.IsNull()?Entry->PreviewImage:Entry->Icon).ToSoftObjectPath());
			AddMatchResourcePath(Entry->SkillIcon.ToSoftObjectPath());
		}
		bMatchRosterCollected=true;
	}
	if (!MatchPendingPaths.IsEmpty())
	{
		MatchLoadingPaths=MoveTemp(MatchPendingPaths); MatchPendingPaths.Reset();
		MatchResourceLoad=UAssetManager::GetStreamableManager().RequestAsyncLoad(MatchLoadingPaths,FStreamableDelegate(),FStreamableManager::AsyncLoadHighPriority);
		if (!MatchResourceLoad) { FailMatchResources(TEXT("Could not start match asset loading")); }
		return false;
	}
	UWorld* World=PC?PC->GetWorld():GetWorld();
	if (!World || UWorld::RemovePIEPrefix(World->GetOutermost()->GetName())!=MatchResourceMap || !bMatchRosterCollected)
	{
		return ShouldLogMatchPreloadWait() ? Wait(FString::Printf(TEXT("world/roster World=%s Expected=%s Roster=%d"),
			World?*UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()):TEXT("None"),*MatchResourceMap,int32(bMatchRosterCollected))) : false;
	}
	if (World->IsVisibilityRequestPending()) { return ShouldLogMatchPreloadWait() ? Wait(TEXT("level visibility request pending")) : false; }
	for (ULevelStreaming* Level:World->GetStreamingLevels())
	{
		if (Level && Level->IsStreamingStatePending())
		{ return ShouldLogMatchPreloadWait() ? Wait(FString::Printf(TEXT("streaming level %s pending"),*Level->GetWorldAssetPackageName())) : false; }
	}
	if (auto* Partition=World->GetSubsystem<UWorldPartitionSubsystem>(); Partition && !Partition->IsAllStreamingCompleted())
	{ return ShouldLogMatchPreloadWait() ? Wait(TEXT("world partition streaming")) : false; }
	if (!bMatchWorldCollected)
	{
		const auto* State=World->GetGameState<AHALMatchGameState>();
		if (!State || State->GetRoom()->GetData().Phase!=EHALRoomPhase::Loading)
		{ return ShouldLogMatchPreloadWait() ? Wait(FString::Printf(TEXT("room phase is not Loading (GameState=%d)"),int32(State!=nullptr))) : false; }
		TArray<UObject*> Roots;
		for (TActorIterator<AActor> It(World);It;++It)
		{
			if (It->IsA<AController>() || It->IsA<AGameModeBase>() || It->IsA<AGameStateBase>() || It->IsA<APlayerState>()) { continue; }
			Roots.Add(*It); TArray<UActorComponent*> Components; It->GetComponents(Components);
			for (auto* Component:Components) { Roots.Add(Component); }
		}
		CollectMatchResources(Roots); bMatchWorldCollected=true;
	}
	if (!MatchResourceQueue.IsEmpty()) { return false; }
	if (FApp::CanEverRender())
	{
		bool bTexturesReady=true;
		// The texture wait starts once every other gate is open; only full mip residency may be given up on.
		if (MatchTextureWaitStart<=0) { MatchTextureWaitStart=FPlatformTime::Seconds(); }
		const double TextureWaited=FPlatformTime::Seconds()-MatchTextureWaitStart;
		const bool bTextureTimedOut=MatchTextureWaitLimitSeconds>0 && TextureWaited>=MatchTextureWaitLimitSeconds;
		const bool bDiag=bTextureTimedOut || ShouldLogMatchPreloadWait();
		int32 NotReady=0; FString Detail;
		int32 MipRequestBudget=ContinuousLoadingSlate?1:MAX_int32;
		auto Note=[&](const UTexture2D* Texture,const FString& Why)
		{ if (bDiag && ++NotReady<=10) { Detail+=FString::Printf(TEXT("\n    %s: %s"),*Texture->GetPathName(),*Why); } };
		for (UTexture2D* Texture:MatchResidentTextures)
		{
#if WITH_EDITOR
			if (Texture->IsCompiling()) { bTexturesReady=false; Note(Texture,TEXT("compiling")); continue; }
#endif
			if (!Texture->GetResource() || Texture->HasPendingInitOrStreaming())
			{ bTexturesReady=false; Note(Texture,Texture->GetResource()?TEXT("pending init/streaming"):TEXT("no render resource")); continue; }
			const auto& State=Texture->GetStreamableResourceState();
			const int32 Wanted=FMath::Max(0,int32(State.MaxNumLODs)-Texture->NumCinematicMipLevels);
			if (State.IsValid() && State.bSupportsStreaming && State.NumResidentLODs<Wanted)
			{
				if (MipRequestBudget>0) { Texture->StreamIn(Wanted,true); --MipRequestBudget; }
				bTexturesReady=false;
				Note(Texture,FString::Printf(TEXT("resident mips %d/%d (%dx%d)"),int32(State.NumResidentLODs),Wanted,Texture->GetSizeX(),Texture->GetSizeY()));
			}
		}
		if (!bTexturesReady && bTextureTimedOut)
		{
			// Leases stay in place, so late mips keep streaming in during Countdown.
			UE_LOG(LogTemp,Warning,TEXT("Match preload texture wait limit %.1fs reached; continuing with %d of %d textures not fully resident (first 10 listed)%s"),
				MatchTextureWaitLimitSeconds,NotReady,MatchResidentTextures.Num(),*Detail);
		}
		else if (!bTexturesReady)
		{
			return bDiag ? Wait(FString::Printf(TEXT("%d of %d textures not fully resident (first 10 listed)%s"),NotReady,MatchResidentTextures.Num(),*Detail)) : false;
		}
	}
	bMatchResourcesReady=true;
	UE_LOG(LogTemp,Display,TEXT("Match preload ready: Map=%s Roots=%d Textures=%d RenderChecks=%d Waited=%.1fs"),*MatchResourceMap,MatchResourcePaths.Num(),MatchResidentTextures.Num(),FApp::CanEverRender(),Waited);
	return RequestFinishTravelPresentation();
}

void UHALNetworkGameInstance::ResetMatchResources()
{
	if (MatchResourceLoad) { MatchResourceLoad->CancelHandle(); MatchResourceLoad.Reset(); }
	for (UTexture2D* Texture:MatchResidentTextures) { HALMatchLoading::Release(Texture); }
	MatchResidentTextures.Reset(); MatchResourceAssets.Reset(); MatchResourceVisited.Reset(); MatchResourceQueue.Reset();
	MatchResourcePaths.Reset(); MatchPendingPaths.Reset(); MatchLoadingPaths.Reset(); MatchVehicleIds.Reset();
	MatchCatalogPath.Reset(); MatchResourceMap.Reset(); MatchResourceError.Reset();
	bMatchResourcesActive=bMatchResourcesReady=bMatchWorldCollected=bMatchRosterCollected=false;
	MatchResourceStartTime=MatchResourceNextDiagTime=MatchTextureWaitStart=0;
}
