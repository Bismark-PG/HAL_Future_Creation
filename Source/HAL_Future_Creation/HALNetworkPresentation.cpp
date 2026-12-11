#include "HALNetworkGameInstance.h"
#include "HALFrontEndConfig.h"
#include "HALArcadeStyle.h"
#include "HALGameFlowWidgets.h"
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
#include "Components/Image.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInterface.h"
#include "MoviePlayer.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"

/** Only immutable brushes cross to the loading thread; no UMG tick, bindings or UObject callbacks. */
struct FHALTravelLoadingSlate : SCompoundWidget
{
	SLATE_BEGIN_ARGS(FHALTravelLoadingSlate) {} SLATE_END_ARGS()
	FSlateBrush Background, Foreground;
	void Construct(const FArguments&,const FSlateBrush& InBackground,UTextureRenderTarget2D* InForeground)
	{
		Background=InBackground;
		Foreground.SetResourceObject(InForeground); Foreground.DrawAs=ESlateBrushDrawType::Image;
		Foreground.ImageSize=FVector2D(InForeground->SizeX,InForeground->SizeY);
		ChildSlot[SNew(SImage).Image(&Background)];
	}
	int32 OnPaint(const FPaintArgs& Args,const FGeometry& Geometry,const FSlateRect& Clip,
		FSlateWindowElementList& Elements,int32 Layer,const FWidgetStyle& Style,bool bEnabled) const override
	{
		const int32 BackgroundLayer=SCompoundWidget::OnPaint(Args,Geometry,Clip,Elements,Layer,Style,bEnabled);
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
	if (TravelMovieSlate)
	{ if (auto* Screen=Cast<UHALGameFlowScreenWidget>(TravelLoadingWidget)) { Screen->SetLoadingPlaybackSuspended(true); } }
}

void UHALNetworkGameInstance::ResumeTravelLoadingPlayback()
{
	if (auto* Screen=Cast<UHALGameFlowScreenWidget>(TravelLoadingWidget)) { Screen->SetLoadingPlaybackSuspended(false); }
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

void UHALNetworkGameInstance::PrepareTravelLoadingMovie()
{
	check(IsInGameThread());
	if (!TravelLoadingWidget || !TravelOverlay || !FSlateApplication::IsInitialized()) { return; }
	auto* Image=Cast<UImage>(TravelLoadingWidget->GetWidgetFromName(TEXT("IMG_Background")));
	auto* Material=Image?Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject()):nullptr;
	if (!Material || !Material->IsUIMaterial()) { return; }
	FVector2D Size; GetGameViewportClient()->GetViewportSize(Size);
	if (Size.X<=0 || Size.Y<=0) { return; }
	// Keep the existing text at its current frame while the game thread is unavailable.
	// Capturing happens here, on the game thread; the original UMG animation is never advanced off-thread.
	const auto Visibility=Image->GetVisibility(); Image->SetVisibility(ESlateVisibility::Hidden);
	FWidgetRenderer Renderer(true,true);
	TravelLoadingForeground=Renderer.DrawWidget(TravelLoadingWidget->TakeWidget(),Size);
	Image->SetVisibility(Visibility);
	if (!TravelLoadingForeground) { return; }
	FSlateBrush Brush=Image->GetBrush(); Brush.TintColor=FSlateColor(Image->GetColorAndOpacity());
	TravelMovieSlate=SNew(FHALTravelLoadingSlate,Brush,TravelLoadingForeground.Get());
	// Cache both resources on the game thread, before the loading thread reads them.
	FSlateApplication::Get().GetRenderer()->GetResourceHandle(TravelMovieSlate->Background,FVector2f(Size),1.f);
	FSlateApplication::Get().GetRenderer()->GetResourceHandle(TravelMovieSlate->Foreground,FVector2f(Size),1.f);
	FlushRenderingCommands();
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
		ReturnToEntry(FText::FromString(TEXT("Connection cancelled. Create or join a room to try again.")));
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
	if (SelectedClass==RoomToPracticeLoadingClass || SelectedClass==MatchTravelLoadingClass) { CaptureTravelRoster(); }
	ResetMatchResources();
	if (bMatchTravel) { BeginMatchResources(DestinationURL); }
	EndTravelPresentation(); ReplaceVisibleWidget(nullptr); BeginTravelPresentationWithClass(SelectedClass,true);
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
		if (Catalog && !Slot.VehicleId.IsNone())
		{
			if (const FHALVehicleCatalogEntry* Entry=Catalog->Vehicles.FindByPredicate([&](const FHALVehicleCatalogEntry& E){ return E.VehicleId==Slot.VehicleId; }))
			{
				Slot.VehicleIcon=!Entry->Icon.IsNull()?Entry->Icon.LoadSynchronous():Entry->PreviewImage.LoadSynchronous();
			}
		}
	}
}
void UHALNetworkGameInstance::BeginTravelPresentation(bool bMatchTravel)
{
	BeginTravelPresentationWithClass(bMatchTravel?MatchTravelLoadingClass:TSubclassOf<UUserWidget>(),true);
}
void UHALNetworkGameInstance::BeginTravelPresentationWithClass(TSubclassOf<UUserWidget> LoadingClass,bool bFallbackToLegacy)
{
	if (TravelOverlay || !GetGameViewportClient()) { return; }
	if (LoadingClass && !LoadingClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists))
	{
		// A fresh loading view belongs to the GameInstance, never to the departing Room/PlayerController.
		TravelLoadingWidget=CreateWidget<UUserWidget>(this,LoadingClass);
		if (TravelLoadingWidget)
		{
			UHALTravelLoadingWidget* TravelWidget=Cast<UHALTravelLoadingWidget>(TravelLoadingWidget);
			TravelLoadingWidget->SetPlayerContext(FLocalPlayerContext());
			TravelLoadingWidget->SetVisibility(TravelWidget?ESlateVisibility::Visible:ESlateVisibility::HitTestInvisible);
			TravelOverlay=SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.Padding(0).BorderBackgroundColor(HALArcade::Ink())[TravelLoadingWidget->TakeWidget()];
			GetGameViewportClient()->AddViewportWidgetContent(TravelOverlay.ToSharedRef(),1000);
			if (TravelWidget) { TravelWidget->StartPresentation(); }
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
void UHALNetworkGameInstance::BeginReturnToEntryPresentation()
{
	if (!FApp::CanEverRender() || bReturningToEntry || bReturnToEntryLoadingPending || !GetWorld()) { return; }
	const bool bHasReturnLoading = RoomToEntryLoadingClass && !RoomToEntryLoadingClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists);
	if (!bHasReturnLoading) { return; }
	bReturnToEntryLoadingPending = true;
	EndTravelPresentation(); ReplaceVisibleWidget(nullptr); BeginTravelPresentationWithClass(RoomToEntryLoadingClass,false);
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
		EndTravelPresentation();
		return true;
	}
	if (UHALTravelLoadingWidget* TravelWidget=Cast<UHALTravelLoadingWidget>(TravelLoadingWidget))
	{
		TWeakObjectPtr<UHALNetworkGameInstance> WeakThis(this);
		TravelWidget->BeginFinishHold([WeakThis]()
		{
			if (WeakThis.IsValid()) { WeakThis->EndTravelPresentation(); }
		});
		return !TravelOverlay;
	}
	EndTravelPresentation();
	return true;
}

void UHALNetworkGameInstance::TravelLoadingFinished()
{ if (bTravelFinishRequested) { EndTravelPresentation(); } }

void UHALNetworkGameInstance::EndTravelPresentation()
{
	bTravelFinishRequested=false;
	if (TravelMovieSlate && GetMoviePlayer())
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
	if (TravelOverlay && GetGameViewportClient()) { GetGameViewportClient()->RemoveViewportWidgetContent(TravelOverlay.ToSharedRef()); }
	TravelOverlay.Reset();
	TravelLoadingWidget=nullptr;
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
	TArray<UObject*> Queue=Roots;
	for (int32 Index=0;Index<Queue.Num();++Index)
	{
		UObject* Object=Queue[Index];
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
	if (FApp::CanEverRender())
	{
		bool bTexturesReady=true;
		// The texture wait starts once every other gate is open; only full mip residency may be given up on.
		if (MatchTextureWaitStart<=0) { MatchTextureWaitStart=FPlatformTime::Seconds(); }
		const double TextureWaited=FPlatformTime::Seconds()-MatchTextureWaitStart;
		const bool bTextureTimedOut=MatchTextureWaitLimitSeconds>0 && TextureWaited>=MatchTextureWaitLimitSeconds;
		const bool bDiag=bTextureTimedOut || ShouldLogMatchPreloadWait();
		int32 NotReady=0; FString Detail;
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
				Texture->StreamIn(Wanted,true); bTexturesReady=false;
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
	MatchResidentTextures.Reset(); MatchResourceAssets.Reset(); MatchResourceVisited.Reset();
	MatchResourcePaths.Reset(); MatchPendingPaths.Reset(); MatchLoadingPaths.Reset(); MatchVehicleIds.Reset();
	MatchCatalogPath.Reset(); MatchResourceMap.Reset(); MatchResourceError.Reset();
	bMatchResourcesActive=bMatchResourcesReady=bMatchWorldCollected=bMatchRosterCollected=false;
	MatchResourceStartTime=MatchResourceNextDiagTime=MatchTextureWaitStart=0;
}
