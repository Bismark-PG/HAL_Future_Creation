#include "HALExpandingHealingArea.h"
#include "HALMatchAudio.h"
#include "HALHealingAreaReceiver.h"
#include "HALGameFlowPermissions.h"
#include "TestVehiclePawn.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#if WITH_EDITORONLY_DATA
#include "HALHealingAreaGizmoComponent.h"
#endif

bool FHALExpandingHealingAreaConfig::IsValid() const
{
	const auto Range = [](float V, float Min, float Max) { return FMath::IsFinite(V) && V >= Min && V <= Max; };
	return Range(ExpansionSeconds, 0, 60) && Range(DurationSeconds, .01f, 120)
		&& Range(MaximumRadius, 1, 10000) && Range(HalfHeight, 1, 1000) && Healing.IsValid();
}

AHALExpandingHealingArea::AHALExpandingHealingArea()
{
	bReplicates = true; bAlwaysRelevant = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("AreaCenter")));
#if WITH_EDITORONLY_DATA
	EditorGizmo = CreateEditorOnlyDefaultSubobject<UHALHealingAreaGizmoComponent>(TEXT("HealingAreaGizmo"));
	if (EditorGizmo) { EditorGizmo->SetupAttachment(GetRootComponent()); }
#endif
	AreaEffect = CreateDefaultSubobject<UNiagaraComponent>(TEXT("AreaEffect"));
	AreaEffect->SetupAttachment(GetRootComponent());
	AreaEffect->SetAutoActivate(false);
	// Like the rules, the effect ignores actor rotation and scale.
	AreaEffect->SetUsingAbsoluteRotation(true);
	AreaEffect->SetUsingAbsoluteScale(true);
	AreaRing = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("AreaRing"));
	AreaRing->SetupAttachment(GetRootComponent());
	AreaRing->SetUsingAbsoluteRotation(true);
	AreaRing->SetUsingAbsoluteScale(true);
	AreaRing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	AreaRing->SetGenerateOverlapEvents(false);
	AreaRing->SetCanEverAffectNavigation(false);
	AreaRing->SetCastShadow(false);
	AreaRing->bReceivesDecals = false;
	AreaRing->SetHiddenInGame(true);
	PrimaryActorTick.bCanEverTick = ENABLE_DRAW_DEBUG && FApp::CanEverRender();
	PrimaryActorTick.bAllowTickOnDedicatedServer = false;
}
bool AHALExpandingHealingArea::ConfigureArea(const FHALExpandingHealingAreaConfig& Config)
{
	if (!HasAuthority() || HasActorBegunPlay() || !Config.IsValid()) { return false; }
	Settings = Config; return true;
}
double AHALExpandingHealingArea::Age() const
{
	const auto* State = GetWorld()->GetGameState();
	return (State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds()) - StartedAt;
}
float AHALExpandingHealingArea::GetCurrentRadius() const
{
	if (StartedAt < 0) { return 0; }
	const double Elapsed = Age();
	return Elapsed < 0 || Settings.IsExpired(Elapsed) ? 0 : Settings.RadiusAt(Elapsed);
}
void AHALExpandingHealingArea::BeginPlay()
{
	Super::BeginPlay();
	SetActorTickEnabled(PrimaryActorTick.bCanEverTick && !IsNetMode(NM_DedicatedServer));
	if (!IsNetMode(NM_DedicatedServer) && (AreaEffect->GetAsset() || AreaRing->GetStaticMesh()))
	{
		// Clients wait here for the replicated start time.
		GetWorldTimerManager().SetTimer(AreaEffectTimer, this, &ThisClass::UpdateAreaEffect, 1.f / 30.f, true);
	}
	if (!HasAuthority()) { return; }
	if (!Settings.IsValid()) { UE_LOG(LogTemp, Error, TEXT("%s: invalid expanding healing area settings."), *GetNameSafe(this)); Destroy(); return; }
	const auto* State = GetWorld()->GetGameState();
	StartedAt = State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
	HALSound::Broadcast(this,EHALMatchSound::HealFieldOpen,GetActorLocation());
	UpdateArea();
	UpdateAreaEffect();
	SetLifeSpan(Settings.ExpansionSeconds + Settings.DurationSeconds);
	GetWorldTimerManager().SetTimer(UpdateTimer, this, &ThisClass::UpdateArea, .02f, true);
	ForceNetUpdate();
}
void AHALExpandingHealingArea::UpdateArea()
{
	if (!HasAuthority() || StartedAt < 0) { return; }
	const double Elapsed = Age();
	if (Settings.IsExpired(Elapsed)) { Destroy(); return; }
	TSet<TWeakObjectPtr<UHALHealingAreaReceiver>> Inside;
	for (TActorIterator<ATestVehiclePawn> It(GetWorld()); It; ++It)
	{
		if (!It->IsConfigurationValid() || !HALGameFlow::Permissions(GetWorld(), *It).bWorldInteractions
			|| !HALExpandingArea::Contains(GetActorLocation(), It->GetActorLocation(), Settings.RadiusAt(Elapsed), Settings.HalfHeight)) { continue; }
		auto* Receiver = It->FindComponentByClass<UHALHealingAreaReceiver>();
		if (Receiver && Receiver->RegisterArea(this, Settings.Healing)) { Inside.Add(Receiver); }
	}
	for (const auto& Entry : Occupants)
	{
		if (auto* Receiver = Entry.Get(); Receiver && !Inside.Contains(Entry)) { Receiver->UnregisterArea(this); }
	}
	Occupants = MoveTemp(Inside);
}
void AHALExpandingHealingArea::UpdateAreaEffect()
{
	static const FName RadiusParameter(TEXT("FX_Radius"));
	// Lifts the marker off the floor it lies on.
	constexpr float RingLiftCm = 3.f;
	// Side length of the unit plane the marker expects.
	constexpr float RingMeshSizeCm = 100.f;
	if (IsNetMode(NM_DedicatedServer)) { return; }
	const float Radius = GetCurrentRadius();
	if (Radius <= 0) { return; }
	const bool bFirstShow = AreaEffect->GetAsset() ? !AreaEffect->IsActive() : AreaRing->bHiddenInGame;
	FVector Ground = GetActorLocation(), Normal = FVector::UpVector;
	if (bFirstShow) { HALExpandingArea::FindGround(*this, Settings.HalfHeight, Ground, Normal); }
	if (AreaEffect->GetAsset())
	{
		AreaEffect->SetVariableFloat(RadiusParameter, Radius);
		if (bFirstShow) { AreaEffect->SetWorldLocation(Ground); AreaEffect->Activate(true); }
	}
	if (AreaRing->GetStaticMesh())
	{
		const float Scale = 2.f * Radius / RingMeshSizeCm;
		AreaRing->SetWorldScale3D(FVector(Scale, Scale, 1.f));
		if (bFirstShow) { AreaRing->SetWorldLocation(Ground + FVector(0, 0, RingLiftCm)); AreaRing->SetHiddenInGame(false); }
	}
	if (Age() >= Settings.ExpansionSeconds) { GetWorldTimerManager().ClearTimer(AreaEffectTimer); }
}
void AHALExpandingHealingArea::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
#if ENABLE_DRAW_DEBUG
	if (!bDebugDraw || StartedAt < 0 || Age() < 0 || Settings.IsExpired(Age())) { return; }
	HALExpandingArea::DrawGroundDebug(*this, GetCurrentRadius(), Settings.HalfHeight,
		Age() < Settings.ExpansionSeconds ? FColor::Cyan : FColor::Green);
#endif
}
void AHALExpandingHealingArea::NotifyDebugHealing(AActor* Vehicle, float ActualHealing, float CurrentHP, float MaxHP)
{
#if ENABLE_DRAW_DEBUG && !UE_BUILD_SHIPPING
	if (!HasAuthority() || !bDebugDraw || IsActorBeingDestroyed() || GetCurrentRadius() <= 0
		|| !IsValid(Vehicle) || Vehicle->IsActorBeingDestroyed() || Vehicle->GetWorld() != GetWorld()
		|| !FMath::IsFinite(ActualHealing) || ActualHealing <= 0 || !FMath::IsFinite(CurrentHP)
		|| !FMath::IsFinite(MaxHP) || MaxHP <= 0 || CurrentHP <= 0 || CurrentHP > MaxHP) { return; }
	MulticastDebugHealing(Vehicle, ActualHealing, CurrentHP, MaxHP);
#endif
}
void AHALExpandingHealingArea::MulticastDebugHealing_Implementation(AActor* Vehicle, float ActualHealing, float CurrentHP, float MaxHP)
{
#if ENABLE_DRAW_DEBUG && !UE_BUILD_SHIPPING
	if (IsNetMode(NM_DedicatedServer) || !IsValid(Vehicle) || Vehicle->IsActorBeingDestroyed()
		|| Vehicle->GetWorld() != GetWorld() || !FMath::IsFinite(ActualHealing) || ActualHealing <= 0
		|| !FMath::IsFinite(CurrentHP) || !FMath::IsFinite(MaxHP)) { return; }
	const FString Text = FString::Printf(TEXT("+%.2f HP (%.2f / %.2f)"), ActualHealing, CurrentHP, MaxHP);
	// This is per-pulse debug text, not a predicted client-side change to HP.
	DrawDebugString(GetWorld(), FVector(0, 0, 180), Text, Vehicle, FColor::Green, .8f, true, 1.2f);
#endif
}
void AHALExpandingHealingArea::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(UpdateTimer);
	GetWorldTimerManager().ClearTimer(AreaEffectTimer);
	for (const auto& Entry : Occupants) { if (auto* Receiver = Entry.Get()) { Receiver->UnregisterArea(this); } }
	Occupants.Reset(); Super::EndPlay(Reason);
}
void AHALExpandingHealingArea::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALExpandingHealingArea, Settings);
	DOREPLIFETIME(AHALExpandingHealingArea, StartedAt);
	DOREPLIFETIME(AHALExpandingHealingArea, bDebugDraw);
}
