#include "HALExpandingEnergyArea.h"
#include "HALEnergyAreaReceiver.h"
#include "HALExpandingAreaVisualComponent.h"
#include "HALGameFlowPermissions.h"
#include "TestVehiclePawn.h"
#include "Components/SceneComponent.h"
#include "DrawDebugHelpers.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Misc/App.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#if WITH_EDITORONLY_DATA
#include "HALHealingAreaGizmoComponent.h"
#endif

bool FHALExpandingEnergyAreaConfig::IsValid() const
{
	const auto Range = [](float V, float Min, float Max) { return FMath::IsFinite(V) && V >= Min && V <= Max; };
	return Range(ExpansionSeconds, 0, 60) && Range(DurationSeconds, .01f, 120)
		&& Range(MaximumRadius, 1, 10000) && Range(HalfHeight, 1, 1000) && Energy.IsValid();
}

AHALExpandingEnergyArea::AHALExpandingEnergyArea()
{
	bReplicates = true; bAlwaysRelevant = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("AreaCenter")));
	CreateDefaultSubobject<UHALExpandingAreaVisualComponent>(TEXT("AreaVisual"))->SetupAttachment(GetRootComponent());
#if WITH_EDITORONLY_DATA
	EditorGizmo = CreateEditorOnlyDefaultSubobject<UHALHealingAreaGizmoComponent>(TEXT("EnergyAreaGizmo"));
	if (EditorGizmo) { EditorGizmo->SetupAttachment(GetRootComponent()); }
#endif
	PrimaryActorTick.bCanEverTick = ENABLE_DRAW_DEBUG && FApp::CanEverRender();
	PrimaryActorTick.bAllowTickOnDedicatedServer = false;
}
bool AHALExpandingEnergyArea::ConfigureArea(const FHALExpandingEnergyAreaConfig& Config)
{
	if (!HasAuthority() || HasActorBegunPlay() || !Config.IsValid()) { return false; }
	Settings = Config; return true;
}
double AHALExpandingEnergyArea::Age() const
{
	const auto* State = GetWorld()->GetGameState();
	return (State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds()) - StartedAt;
}
float AHALExpandingEnergyArea::GetCurrentRadius() const
{
	if (StartedAt < 0) { return 0; }
	const double Elapsed = Age();
	return Elapsed < 0 || Settings.IsExpired(Elapsed) ? 0 : Settings.RadiusAt(Elapsed);
}
void AHALExpandingEnergyArea::BeginPlay()
{
	Super::BeginPlay();
	SetActorTickEnabled(PrimaryActorTick.bCanEverTick && !IsNetMode(NM_DedicatedServer));
	if (!HasAuthority()) { return; }
	if (!Settings.IsValid()) { UE_LOG(LogTemp, Error, TEXT("%s: invalid expanding energy area settings."), *GetNameSafe(this)); Destroy(); return; }
	const auto* State = GetWorld()->GetGameState();
	StartedAt = State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
	UpdateArea();
	SetLifeSpan(Settings.ExpansionSeconds + Settings.DurationSeconds);
	GetWorldTimerManager().SetTimer(UpdateTimer, this, &ThisClass::UpdateArea, .02f, true);
	ForceNetUpdate();
}
void AHALExpandingEnergyArea::UpdateArea()
{
	if (!HasAuthority() || StartedAt < 0) { return; }
	const double Elapsed = Age();
	if (Settings.IsExpired(Elapsed)) { Destroy(); return; }
	TSet<TWeakObjectPtr<UHALEnergyAreaReceiver>> Inside;
	for (TActorIterator<ATestVehiclePawn> It(GetWorld()); It; ++It)
	{
		if (!It->IsConfigurationValid() || !HALGameFlow::Permissions(GetWorld(), *It).bWorldInteractions
			|| !HALExpandingArea::Contains(GetActorLocation(), It->GetActorLocation(), Settings.RadiusAt(Elapsed), Settings.HalfHeight)) { continue; }
		auto* Receiver = It->FindComponentByClass<UHALEnergyAreaReceiver>();
		if (Receiver && Receiver->RegisterArea(this, Settings.Energy)) { Inside.Add(Receiver); }
	}
	for (const auto& Entry : Occupants)
	{
		if (auto* Receiver = Entry.Get(); Receiver && !Inside.Contains(Entry)) { Receiver->UnregisterArea(this); }
	}
	Occupants = MoveTemp(Inside);
}
void AHALExpandingEnergyArea::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
#if ENABLE_DRAW_DEBUG
	if (!bDebugDraw || StartedAt < 0 || Age() < 0 || Settings.IsExpired(Age())) { return; }
	HALExpandingArea::DrawGroundDebug(*this, GetCurrentRadius(), Settings.HalfHeight,
		Age() < Settings.ExpansionSeconds ? FColor::Cyan : FColor::Yellow);
#endif
}
void AHALExpandingEnergyArea::NotifyDebugEnergy(AActor* Vehicle, float ActualEnergy, float CurrentEnergy, float MaxEnergy)
{
#if ENABLE_DRAW_DEBUG && !UE_BUILD_SHIPPING
	if (!HasAuthority() || !bDebugDraw || IsActorBeingDestroyed() || GetCurrentRadius() <= 0
		|| !IsValid(Vehicle) || Vehicle->IsActorBeingDestroyed() || Vehicle->GetWorld() != GetWorld()
		|| !FMath::IsFinite(ActualEnergy) || ActualEnergy <= 0 || !FMath::IsFinite(CurrentEnergy)
		|| !FMath::IsFinite(MaxEnergy) || MaxEnergy <= 0 || CurrentEnergy <= 0 || CurrentEnergy > MaxEnergy) { return; }
	MulticastDebugEnergy(Vehicle, ActualEnergy, CurrentEnergy, MaxEnergy);
#endif
}
void AHALExpandingEnergyArea::MulticastDebugEnergy_Implementation(AActor* Vehicle, float ActualEnergy, float CurrentEnergy, float MaxEnergy)
{
#if ENABLE_DRAW_DEBUG && !UE_BUILD_SHIPPING
	if (IsNetMode(NM_DedicatedServer) || !IsValid(Vehicle) || Vehicle->IsActorBeingDestroyed()
		|| Vehicle->GetWorld() != GetWorld() || !FMath::IsFinite(ActualEnergy) || ActualEnergy <= 0
		|| !FMath::IsFinite(CurrentEnergy) || !FMath::IsFinite(MaxEnergy)) { return; }
	const FString Text = FString::Printf(TEXT("+%.2f Energy (%.2f / %.2f)"), ActualEnergy, CurrentEnergy, MaxEnergy);
	// Accepted area points only; natural recharge and client-side interpolation do not emit pulses.
	DrawDebugString(GetWorld(), FVector(0, 0, 180), Text, Vehicle, FColor::Yellow, .8f, true, 1.2f);
#endif
}
void AHALExpandingEnergyArea::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(UpdateTimer);
	for (const auto& Entry : Occupants) { if (auto* Receiver = Entry.Get()) { Receiver->UnregisterArea(this); } }
	Occupants.Reset(); Super::EndPlay(Reason);
}
void AHALExpandingEnergyArea::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALExpandingEnergyArea, Settings);
	DOREPLIFETIME(AHALExpandingEnergyArea, StartedAt);
	DOREPLIFETIME(AHALExpandingEnergyArea, bDebugDraw);
}
