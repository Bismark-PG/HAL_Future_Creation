#include "HALMatchFinishPreview.h"

#include "HALMatchFinishWidget.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "HALVehicleCatalog.h"
#include "HALVehicleTestPlayerController.h"
#include "TestVehiclePawn.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/Console.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "TimerManager.h"

namespace
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	FAutoConsoleCommandWithWorldAndArgs TestMatchFinish(TEXT("hal.TestMatchFinish"),
		TEXT("Preview the final hit, finish banner and winner in a solo game. hal.TestMatchFinish stop returns to driving."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&UHALMatchFinishPreview::Run), ECVF_Cheat);
#endif

	// Give the driver time to inspect the turntable before returning control of the screen.
	constexpr float StandingsHoldSeconds = 8.f;

	bool IsSoloGame(UWorld* World)
	{
		if (!World || !World->IsGameWorld() || World->bIsTearingDown || !World->GetGameInstance()
			|| World->GetGameInstance()->GetNumLocalPlayers() != 1) { return false; }
		const auto* Driver = World->GetNetDriver();
		return World->GetNetMode() == NM_Standalone || (World->GetNetMode() == NM_ListenServer && Driver && Driver->ClientConnections.IsEmpty());
	}
}

UHALMatchFinishPreview::UHALMatchFinishPreview()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UHALMatchFinishPreview::Run(const TArray<FString>& Args, UWorld* World)
{
	auto* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->IsLocalController() || !IsSoloGame(World))
	{ UE_LOG(LogTemp, Display, TEXT("hal.TestMatchFinish requires a running solo game.")); return; }
	auto* Active = PC->FindComponentByClass<UHALMatchFinishPreview>();
	if (!Args.IsEmpty())
	{
		if (Args.Num() == 1 && Args[0].Equals(TEXT("stop"), ESearchCase::IgnoreCase))
		{
			if (Active) { Active->Close(); }
			return;
		}
		UE_LOG(LogTemp, Display, TEXT("Usage: hal.TestMatchFinish [stop]"));
		return;
	}
	if (Active) { return; }
	auto* Car = PC->GetPawn<ATestVehiclePawn>();
	if (!Car || Car->IsHidden() || !Car->IsConfigurationValid())
	{ UE_LOG(LogTemp, Display, TEXT("hal.TestMatchFinish: take control of a vehicle first.")); return; }
	auto* Preview = NewObject<UHALMatchFinishPreview>(PC, NAME_None, RF_Transient);
	Preview->RegisterComponent();
	if (!Preview->BeginPreview(*PC, *Car))
	{
		UE_LOG(LogTemp, Warning, TEXT("hal.TestMatchFinish: could not prepare the current car, recall style or match broadcast."));
		Preview->Close();
	}
}

bool UHALMatchFinishPreview::BeginPreview(APlayerController& PC, ATestVehiclePawn& Car)
{
	auto* World = GetWorld();
	auto* State = World->GetGameState<AHALMatchGameState>();
	if (!State || State->GetRoom()->GetData().Phase == EHALRoomPhase::Results) { return false; }
	const auto* Style = State->GetRecallStyle();
	if (!Style) { Style = Cast<UHALVehicleRecallStyle>(State->GetRecallStylePath().TryLoad()); }
	const auto* FlowClass = MatchFlowClass.LoadSynchronous();
	const auto* Flow = FlowClass ? FlowClass->GetDefaultObject<UHALGameFlowScreenWidget>() : nullptr;
	auto* Catalog = State->GetRoom()->GetData().Catalog.LoadSynchronous();
	if (!Catalog) { Catalog = VehicleCatalog.LoadSynchronous(); }
	if (!Style || !Flow || !Flow->FinishScreenClass || !Catalog) { return false; }

	const auto* Model = Catalog->Vehicles.FindByPredicate([&Car](const auto& Entry)
	{ return Entry.VehicleClass.Get() && Car.IsA(Entry.VehicleClass.Get()); });
	if (!Model)
	{
		// Some test pawns use the same vehicle definition with a different Blueprint class.
		Model = Catalog->Vehicles.FindByPredicate([&Car](const auto& Entry)
		{
			const UClass* Class = Entry.VehicleClass.LoadSynchronous();
			return Class && Car.GetVehicleDefinition() && Class->GetDefaultObject<ATestVehiclePawn>()->GetVehicleDefinition() == Car.GetVehicleDefinition();
		});
	}
	// A prototype without a catalog entry can still rehearse with an official champion model.
	if (!Model) { Model = Catalog->Vehicles.FindByPredicate([](const auto& Entry){ return !Entry.VehicleClass.IsNull(); }); }
	if (!Model) { return false; }

	FHALVehicleRecallCue Cue;
	if (!AHALVehicleRecall::Capture(Car, *Style, Cue)) { return false; }
	Screen = CreateWidget<UHALMatchFinishWidget>(&PC, Flow->FinishScreenClass);
	if (!Screen) { return false; }
	const double Now = State->GetServerWorldTimeSeconds();
	const FVector Right = FRotator(0., Car.GetActorRotation().Yaw, 0.).RotateVector(FVector::RightVector);
	FVector HitPoint = Cue.Bounds.GetCenter();
	HitPoint.Y = Cue.Bounds.Min.Y;
	Cue.Driver = FGuid::NewGuid();
	Cue.SetFinalContact({Now, Cue.Body, Cue.Body.TransformPosition(HitPoint), -Right}, *Style);
	Cue.Velocity = FVector(Cue.Velocity) + Right * 340. + FVector::UpVector * 470.;
	Cue.AngularRadians = FVector(Cue.AngularRadians) + Cue.Body.TransformVectorNoScale(FVector(2.4, -1.6, 0.));
	Recall = AHALVehicleRecall::SpawnVisual(*World, Cue, *Style);
	if (!Recall.IsValid()) { return false; }

	FHALRoomView View;
	View.Phase = EHALRoomPhase::Results;
	View.bHost = View.bCanReturnToRoom = View.bShowResults = true;
	View.LoadedCatalog = Catalog;
	View.LocalNumber = 1;
	View.ServerWorldTimeSeconds = View.Match.FinishedAt = Now;
	View.Match.bActive = true;
	const int32 Seats = State->GetRoom()->GetData().Rules.MaximumPlayers();
	View.Match.LastEliminationBatch = Seats - 1;
	auto& Driver = View.Match.Players.AddDefaulted_GetRef();
	Driver.PlayerKey = Cue.Driver;
	Driver.Number = View.LocalNumber;
	Driver.VehicleId = Model->VehicleId;
	Driver.Life = EHALRoundLife::Eliminated;
	Driver.EliminationBatch = View.Match.LastEliminationBatch;
	// Only this local view has demonstration opponents. No controllers or gameplay actors are spawned for them.
	for (int32 Seat = 2, Index = 0; Seat <= Seats; ++Seat)
	{
		while (Catalog->Vehicles.IsValidIndex(Index) && (Catalog->Vehicles[Index].VehicleId == Model->VehicleId
			|| Catalog->Vehicles[Index].VehicleClass.IsNull())) { ++Index; }
		auto& Opponent = View.Match.Players.AddDefaulted_GetRef();
		Opponent.PlayerKey = FGuid::NewGuid();
		Opponent.Number = Seat;
		Opponent.VehicleId = Catalog->Vehicles.IsValidIndex(Index) ? Catalog->Vehicles[Index++].VehicleId : Model->VehicleId;
		Opponent.MaxHP = 100.f;
		Opponent.HP = Seat == 2 ? Opponent.MaxHP : 0.f;
		Opponent.Life = Seat == 2 ? EHALRoundLife::Alive : EHALRoundLife::Eliminated;
		Opponent.EliminationBatch = Seat == 2 ? 0 : Seats - Seat + 1;
	}
	HALRoundMatch::Decide(View.Match, false);

	TArray<UUserWidget*> Widgets;
	UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UUserWidget::StaticClass(), true);
	for (auto* Widget : Widgets)
	{
		if (Widget->GetOwningPlayer() == &PC && Widget->IsVisible())
		{ HUDOpacities.Add(Widget, Widget->GetRenderOpacity()); }
	}
	HiddenCar = &Car;
	if (PC.GetViewTarget() != &Car)
	{
		PreviousViewTarget = PC.GetViewTarget();
		PC.SetViewTarget(&Car);
	}
	if (auto* TestPC = Cast<AHALVehicleTestPlayerController>(&PC)) { TestPC->SetTestPanelVisible(false); }
	Car.SetActorHiddenInGame(true);
	if (auto* Viewport = World->GetGameViewport(); Viewport && Viewport->ViewportConsole && Viewport->ViewportConsole->ConsoleActive())
	{ Viewport->ViewportConsole->FakeGotoState(NAME_None); }
	Screen->OnExitPreview.BindUObject(this, &ThisClass::Close);
	Screen->AddToPlayerScreen(100);
	Screen->PresentView(View);
	Screen->UpdateActive(true);
	World->GetTimerManager().SetTimer(CloseTimer, this, &ThisClass::Close, UHALMatchFinishWidget::StandingsAt + StandingsHoldSeconds);
	UE_LOG(LogTemp, Display, TEXT("hal.TestMatchFinish: playing local finish preview for %s."), *Model->VehicleId.ToString());
	return true;
}

void UHALMatchFinishPreview::TickComponent(float Delta, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(Delta, TickType, TickFunction);
	const auto* PC = Cast<APlayerController>(GetOwner());
	const auto* State = GetWorld()->GetGameState<AHALMatchGameState>();
	if (!Screen || !PC || !HiddenCar.IsValid() || PC->GetPawn() != HiddenCar.Get() || !IsSoloGame(GetWorld())
		|| !State || State->GetRoom()->GetData().Phase == EHALRoomPhase::Results)
	{ Close(); return; }
	if (bHUDFaded) { return; }
	const float Fade = 1.f - FMath::SmoothStep(0.f, UHALMatchFinishWidget::HUDFadeSeconds, Screen->Elapsed());
	for (const auto& Entry : HUDOpacities)
	{ if (auto* Widget = Entry.Key.Get()) { Widget->SetRenderOpacity(Entry.Value * Fade); } }
	bHUDFaded = Fade <= 0.f;
}

void UHALMatchFinishPreview::Close() { DestroyComponent(); }

void UHALMatchFinishPreview::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorld()->GetTimerManager().ClearTimer(CloseTimer);
	auto* PC = Cast<APlayerController>(GetOwner());
	if (auto* Car = HiddenCar.Get(); Car && PC && Car->GetController() == PC)
	{
		Car->SetActorHiddenInGame(false);
		if (PreviousViewTarget.IsValid() && PC->GetViewTarget() == Car) { PC->SetViewTarget(PreviousViewTarget.Get()); }
	}
	if (auto* TestPC = Cast<AHALVehicleTestPlayerController>(PC); TestPC && !HiddenCar.IsExplicitlyNull())
	{ TestPC->SetTestPanelVisible(true); }
	if (auto* Visual = Recall.Get()) { Visual->Destroy(); }
	for (const auto& Entry : HUDOpacities)
	{ if (auto* Widget = Entry.Key.Get()) { Widget->SetRenderOpacity(Entry.Value); } }
	if (Screen)
	{
		Screen->OnExitPreview.Unbind();
		Screen->UpdateActive(false);
		Screen->RemoveFromParent();
		Screen = nullptr;
	}
	Super::EndPlay(Reason);
}
