#include "HALMatchFinishWidget.h"
#include "HALChampionStudio.h"
#include "HALMatchAudio.h"
#include "HALPracticeRoomWidget.h"
#include "HALVehicleCatalog.h"
#include "TestVehiclePawn.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/GameStateBase.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Sound/SoundBase.h"

FString UHALMatchFinishWidget::DriverLabel(const FHALRoundParticipant& Driver)
{
	const FString Name=Driver.PlayerName.TrimStartAndEnd();
	int32 Dash=INDEX_NONE;
	bool Generated=false;
	if (Name.FindLastChar('-',Dash) && Dash>=4 && Name.Len()-Dash-1==10)
	{
		Generated=true;
		for (int32 I=Dash-4; I<Dash; ++I) { Generated &= FChar::IsDigit(Name[I]); }
		for (int32 I=Dash+1; I<Name.Len(); ++I) { Generated &= FChar::IsHexDigit(Name[I]); }
	}
	return Name.IsEmpty() || Generated ? FString::Printf(TEXT("PLAYER %02d"),Driver.Number) : Name;
}

TSharedRef<SWidget> UHALMatchFinishWidget::RebuildWidget()
{
	if (WidgetTree && !ReturnControl)
	{
		auto* Scale=WidgetTree->ConstructWidget<UScaleBox>();
		auto* Size=WidgetTree->ConstructWidget<USizeBox>();
		auto* Canvas=WidgetTree->ConstructWidget<UCanvasPanel>();
		WidgetTree->RootWidget=Scale;
		Scale->SetStretch(EStretch::ScaleToFit);
		Scale->AddChild(Size);
		Size->SetWidthOverride(1600); Size->SetHeightOverride(900);
		Size->AddChild(Canvas);
		ReturnControl=WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(),TEXT("ReturnToSelection"));
		ReturnControl->SetBackgroundColor(FLinearColor::Transparent);
		ReturnControl->SetToolTipText(OnExitPreview.IsBound() ? NSLOCTEXT("HALResults","ExitPreview","テストに戻る") : NSLOCTEXT("HALResults","Return","車両選択へ"));
		ReturnControl->SetVisibility(ESlateVisibility::Collapsed);
		ReturnControl->OnClicked.AddUniqueDynamic(this,&ThisClass::ReturnPressed);
		auto* ButtonSlot=Canvas->AddChildToCanvas(ReturnControl);
		ButtonSlot->SetPosition({1150,777}); ButtonSlot->SetSize({380,72});
	}
	return Super::RebuildWidget();
}

float UHALMatchFinishWidget::Elapsed() const
{
	const auto& Match=GetCachedRoomView().Match;
	if (const auto* State=GetWorld()?GetWorld()->GetGameState():nullptr; State && Match.FinishedAt>=0.)
	{ return FMath::Max(0.,State->GetServerWorldTimeSeconds()-Match.FinishedAt); }
	return FMath::Max(0.,SampleAge+FPlatformTime::Seconds()-SampleReal);
}

void UHALMatchFinishWidget::OnRoomViewApplied(const FHALRoomView& View)
{
	if (View.Match.FinishedAt>=0. || Round!=View.RoundId)
	{
		SampleReal=FPlatformTime::Seconds();
		SampleAge=View.Match.FinishedAt>=0. ? View.ServerWorldTimeSeconds-View.Match.FinishedAt : 0.;
	}
	if (IsRoomScreenActive()) { LoadLineup(View); }
}

void UHALMatchFinishWidget::OnScreenActiveChanged(bool bActive)
{
	if (bActive) { LoadLineup(GetCachedRoomView()); }
	else { ReleaseLineup(); }
}

void UHALMatchFinishWidget::LoadLineup(const FHALRoomView& View)
{
	if (Round==View.RoundId && Catalog.Get()==View.LoadedCatalog) { return; }
	ReleaseLineup();
	Round=View.RoundId;
	Catalog=View.LoadedCatalog;
	if (!Catalog.IsValid()) { return; }
	TArray<FSoftObjectPath> Paths;
	for (const auto& P:View.Match.RankedPlayers)
	{
		const auto* Entry=Catalog->Vehicles.FindByPredicate([&](const auto& V){return V.VehicleId==P.VehicleId;});
		if (!Entry) { continue; }
		const auto& Art=Entry->PreviewImage.IsNull()?Entry->Icon:Entry->PreviewImage;
		if (!Art.IsNull()) { Paths.AddUnique(Art.ToSoftObjectPath()); }
		if (P.bWinner && !Entry->VehicleClass.IsNull()) { Paths.AddUnique(Entry->VehicleClass.ToSoftObjectPath()); }
	}
	if (!Paths.IsEmpty())
	{ Assets=UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths,FStreamableDelegate::CreateUObject(this,&ThisClass::PrepareStudio)); }
}

void UHALMatchFinishWidget::PrepareStudio()
{
	if (!IsRoomScreenActive() || !Catalog.IsValid() || !GetWorld() || GetWorld()->bIsTearingDown) { return; }
	TArray<const UVehicleDefinition*> Winners;
	Icons.Reset();
	for (const auto& Player:GetCachedRoomView().Match.RankedPlayers)
	{
		const auto* Entry=Catalog->Vehicles.FindByPredicate([&](const auto& V){return V.VehicleId==Player.VehicleId;});
		Icons.Add(Entry?(Entry->PreviewImage.IsNull()?Entry->Icon.Get():Entry->PreviewImage.Get()):nullptr);
		if (!Player.bWinner) { continue; }
		const auto* Car=Entry && Entry->VehicleClass.Get()?Entry->VehicleClass.Get()->GetDefaultObject<ATestVehiclePawn>():nullptr;
		Winners.Add(Car?Car->GetVehicleDefinition():nullptr);
	}
	if (GUsingNullRHI || !PortraitMaterial || Winners.IsEmpty() || Winners.Contains(nullptr)) { return; }
	FActorSpawnParameters Spawn; Spawn.ObjectFlags|=RF_Transient; Spawn.Owner=GetOwningPlayer();
	Studio=GetWorld()->SpawnActor<AHALChampionStudio>(FVector(0,0,50000),FRotator::ZeroRotator,Spawn);
	if (Studio && Studio->Frame(Winners))
	{
		Portrait=UMaterialInstanceDynamic::Create(PortraitMaterial,this);
		Portrait->SetTextureParameterValue(TEXT("ChampionCapture"),Studio->GetTarget());
	}
	else if (Studio) { Studio->Destroy(); Studio=nullptr; }
}

void UHALMatchFinishWidget::ReleaseLineup()
{
	if (Assets) { Assets->CancelHandle(); Assets.Reset(); }
	if (Studio) { Studio->Destroy(); Studio=nullptr; }
	Portrait=nullptr; bPortraitReady=false; Icons.Reset(); Catalog.Reset(); Round=INDEX_NONE; LastCapture=-1.;
	if (ReturnControl) { ReturnControl->SetVisibility(ESlateVisibility::Collapsed); }
}

void UHALMatchFinishWidget::NativeTick(const FGeometry& Geometry,float Delta)
{
	Super::NativeTick(Geometry,Delta);
	if (!IsRoomScreenActive()) { return; }
	const float Age=Elapsed();
	const auto& View=GetCachedRoomView();
	if (SoundRound!=Round) { SoundRound=Round; bWhistled=false; bCheered=false; }
	if (!bWhistled && Age>=BannerAt)
	{
		bWhistled=true;
		if (Age<BannerAt+.4f && Whistle && View.Match.Reason!=EHALMatchEndReason::Aborted) { UGameplayStatics::PlaySound2D(this,Whistle,.64f); }
	}
	if (!bCheered && Age>=ChampionAt)
	{
		bCheered=true;
		if (Age<ChampionAt+.5f && View.Match.RankedPlayers.ContainsByPredicate([](const auto& P){return P.bWinner;}))
		{ if (auto* Mixer=GetWorld()->GetSubsystem<UHALMatchAudio>()) { Mixer->Shot(GetWorld()->GetGameState(),EHALMatchSound::CrowdReaction,{},1.f,true); } }
	}
	if (Studio && (LastCapture<0. || Age-LastCapture>=1./30.))
	{
		if (!bPortraitReady && LastCapture>=0. && !PortraitMaterial->IsCompiling() && Studio->AreCarsReady()) { bPortraitReady=true; }
		Studio->CaptureAt(FMath::Max(0.f,Age-ChampionAt),TurntableDegreesPerSecond);
		LastCapture=Age;
	}
	const bool CanReturn=View.bCanReturnToRoom && Age>=ControlsAt;
	if (ReturnControl && ReturnControl->IsVisible()!=CanReturn)
	{
		ReturnControl->SetVisibility(CanReturn?ESlateVisibility::Visible:ESlateVisibility::Collapsed);
		if (CanReturn && GetRoomRoot() && GetOwningPlayer())
		{ GetRoomRoot()->SetMenuFocusTarget(ReturnControl); ReturnControl->SetUserFocus(GetOwningPlayer()); }
	}
	if (auto Slate=GetCachedWidget()) { Slate->Invalidate(EInvalidateWidgetReason::Paint); }
}

UWidget* UHALMatchFinishWidget::GetDefaultFocusTarget_Implementation() const
{ return ReturnControl && ReturnControl->IsVisible()?ReturnControl.Get():nullptr; }

void UHALMatchFinishWidget::ReturnPressed()
{
	if (OnExitPreview.IsBound()) { OnExitPreview.Execute(); return; }
	if (GetRoomRoot() && GetCachedRoomView().bCanReturnToRoom && Elapsed()>=ControlsAt) { GetRoomRoot()->ReturnToRoom(); }
}
