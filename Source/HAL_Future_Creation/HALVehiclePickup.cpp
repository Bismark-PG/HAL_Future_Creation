#include "HALVehiclePickup.h"
#include "HALAbilitySystemComponent.h"
#include "HALGameFlowPermissions.h"
#include "HALGameplayTags.h"
#include "HALMatchAudio.h"
#include "HALHealthAttributeSet.h"
#include "HALMovementAttributeSet.h"
#include "HALPickupPad.h"
#include "HALImpactReceiverComponent.h"
#include "HALPickupEffects.h"
#include "HALBoostAreaReceiver.h"
#include "HALPickupProjectionComponent.h"
#include "HALVehicleStatusFXComponent.h"
#include "TestVehiclePawn.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraFunctionLibrary.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarHALPickupLog(TEXT("hal.PickupLog"), 0,
	TEXT("Log accepted authority pickup transactions. 0=off,1=on."));

namespace
{
	EHALMatchSound CollectionSound(EHALVehiclePickupKind Kind)
	{
		switch (Kind)
		{
		case EHALVehiclePickupKind::Healing: return EHALMatchSound::PickupHeal;
		case EHALVehiclePickupKind::Energy: return EHALMatchSound::PickupEnergy;
		case EHALVehiclePickupKind::ImpactImmunity: return EHALMatchSound::PickupGuard;
		case EHALVehiclePickupKind::Boost: return EHALMatchSound::PickupBoost;
		}
		checkNoEntry();
		return EHALMatchSound::PickupHeal;
	}

	FColor PickupColor(EHALVehiclePickupKind Kind)
	{
		switch (Kind)
		{
		case EHALVehiclePickupKind::Healing: return FColor::Green;
		case EHALVehiclePickupKind::Energy: return FColor::Cyan;
		case EHALVehiclePickupKind::ImpactImmunity: return FColor(255, 180, 30);
		default: return FColor(255, 70, 210);
		}
	}
	double ServerNow(const UWorld* World)
	{
		const auto* State = World ? World->GetGameState() : nullptr;
		return State ? State->GetServerWorldTimeSeconds() : World ? World->GetTimeSeconds() : 0.;
	}
	const TCHAR* PickupName(EHALVehiclePickupKind Kind)
	{
		switch (Kind)
		{
		case EHALVehiclePickupKind::Healing: return TEXT("HEAL");
		case EHALVehiclePickupKind::Energy: return TEXT("ENERGY");
		case EHALVehiclePickupKind::ImpactImmunity: return TEXT("IMPACT GUARD");
		default: return TEXT("BOOST");
		}
	}
}

EHALPickupProjectionKind AHALVehiclePickup::ProjectionKind(EHALVehiclePickupKind Kind)
{
	switch (Kind)
	{
	case EHALVehiclePickupKind::Healing: return EHALPickupProjectionKind::Heal;
	case EHALVehiclePickupKind::Energy: return EHALPickupProjectionKind::Energy;
	case EHALVehiclePickupKind::ImpactImmunity: return EHALPickupProjectionKind::Guard;
	default: return EHALPickupProjectionKind::Boost;
	}
}

bool FHALVehiclePickupConfig::IsValid() const
{
	const bool Shape = FMath::IsFinite(Radius) && Radius >= 1.f && Radius <= 1000.f;
	if (!Shape) { return false; }
	switch (Kind)
	{
	case EHALVehiclePickupKind::Healing:
	case EHALVehiclePickupKind::Energy:
		return FMath::IsFinite(Amount) && Amount >= .01f && Amount <= 10000.f;
	case EHALVehiclePickupKind::ImpactImmunity:
		return FMath::IsFinite(DurationSeconds) && DurationSeconds >= .1f && DurationSeconds <= 120.f;
	case EHALVehiclePickupKind::Boost:
		return FMath::IsFinite(DurationSeconds) && DurationSeconds >= .1f && DurationSeconds <= 120.f
			&& FMath::IsFinite(AccelerationMultiplier) && AccelerationMultiplier >= 1 && AccelerationMultiplier <= 3
			&& FMath::IsFinite(SpeedLimitMultiplier) && SpeedLimitMultiplier >= 1 && SpeedLimitMultiplier <= 3
			&& (AccelerationMultiplier > 1 || SpeedLimitMultiplier > 1);
	default: return false;
	}
}

AHALVehiclePickup::AHALVehiclePickup()
{
	bReplicates = true; SetReplicateMovement(true);
	// Only a supply drop in the air ticks, to move its look along the throw; rules never run on Tick.
	PrimaryActorTick.bCanEverTick = true; PrimaryActorTick.bStartWithTickEnabled = false;
	Bounds = CreateDefaultSubobject<USphereComponent>(TEXT("PickupBounds")); SetRootComponent(Bounds);
	Bounds->SetAbsolute(false, false, true); Bounds->SetWorldScale3D(FVector::OneVector);
	Bounds->SetSphereRadius(Settings.Radius);
	Bounds->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Bounds->SetCollisionObjectType(ECC_WorldDynamic); Bounds->SetCollisionResponseToAllChannels(ECR_Ignore);
	Bounds->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Overlap);
	Bounds->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	Bounds->SetGenerateOverlapEvents(true); Bounds->SetCanEverAffectNavigation(false);
	Bounds->OnComponentBeginOverlap.AddDynamic(this, &ThisClass::OverlapBegan);
	Bounds->OnComponentEndOverlap.AddDynamic(this, &ThisClass::OverlapEnded);
	Visual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PickupVisual")); Visual->SetupAttachment(Bounds);
	Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision); Visual->SetGenerateOverlapEvents(false);
	Visual->SetCanEverAffectNavigation(false);
	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("PickupLabel")); Label->SetupAttachment(Bounds);
	Label->SetRelativeLocation(FVector(0, 0, 100)); Label->SetRelativeRotation(FRotator(90, 0, 0));
	Label->SetHorizontalAlignment(EHTA_Center); Label->SetWorldSize(32);
	Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Projection = CreateDefaultSubobject<UHALPickupProjectionComponent>(TEXT("PickupProjection")); Projection->SetupAttachment(Bounds);
}

void AHALVehiclePickup::UpdateAppearance()
{
	Bounds->SetWorldScale3D(FVector::OneVector);
	Bounds->SetSphereRadius(FMath::IsFinite(Settings.Radius) ? FMath::Clamp(Settings.Radius, 1.f, 1000.f) : 350.f);
	Bounds->ShapeColor = PickupColor(Settings.Kind);
	Label->SetText(FText::FromString(PickupName(Settings.Kind))); Label->SetTextRenderColor(PickupColor(Settings.Kind));
	// The pickup's origin is on the floor: the hologram stands there and its ground ring marks the real pickup range.
	Projection->SetRelativeLocation(FVector::ZeroVector);
	Projection->SetGroundRadius(Bounds->GetUnscaledSphereRadius());
	Projection->SetKind(ProjectionKind(Settings.Kind)); Projection->SetProjectionShown(!IsCollected());
	// Nothing is built where nothing renders or no material is configured; the placeholders stay in that case.
	const bool bPlaceholder = !IsCollected() && !IsInFlight() && !(bProjectionReplacesPlaceholder && Projection->GetPanel());
	Visual->SetVisibility(bPlaceholder, true); Label->SetVisibility(bPlaceholder, true);
}
void AHALVehiclePickup::OnConstruction(const FTransform& Transform) { Super::OnConstruction(Transform); UpdateAppearance(); }
void AHALVehiclePickup::OnRep_Settings() { UpdateAppearance(); }
bool AHALVehiclePickup::ConfigurePickup(const FHALVehiclePickupConfig& Config)
{
	if (!HasAuthority() || bReady || HasActorBegunPlay() || !Config.IsValid()) { return false; }
	Settings = Config; UpdateAppearance(); return true;
}
bool AHALVehiclePickup::BeginDelivery(const FVector& Origin, float Seconds, float ArcHeight)
{
	if (!HasAuthority() || bReady || HasActorBegunPlay() || Origin.ContainsNaN() || !FMath::IsFinite(Seconds) || Seconds < .05f
		|| Seconds > 30.f || !FMath::IsFinite(ArcHeight) || ArcHeight < 0.f || ArcHeight > 50000.f) { return false; }
	Delivery.Origin = Origin; Delivery.Seconds = Seconds; Delivery.ArcHeight = ArcHeight; Delivery.bLanded = false;
	Delivery.StartedAt = ServerNow(GetWorld());
	return true;
}
FVector AHALVehiclePickup::FlightPoint(const FVector& Origin, const FVector& Landing, float ArcHeight, double Alpha)
{
	const double A = FMath::Clamp(Alpha, 0., 1.);
	// Even sideways speed and a symmetric bump: the same parabola a thrown ball draws.
	return FMath::Lerp(Origin, Landing, A) + FVector::UpVector * (4. * ArcHeight * A * (1. - A));
}
void AHALVehiclePickup::Land()
{
	if (!HasAuthority() || !IsInFlight() || IsActorBeingDestroyed()) { return; }
	Delivery.bLanded = true; OnRep_Delivery(); ForceNetUpdate();
	if (IsCollected() || !Settings.IsValid()) { return; }
	// Only now can it be taken: a car already parked on the spot gets it on touchdown.
	Bounds->SetCollisionEnabled(ECollisionEnabled::QueryOnly); bReady = true; RefreshCandidates();
}
void AHALVehiclePickup::OnRep_Delivery()
{
	if (GetNetMode() == NM_DedicatedServer) { return; }
	const bool bFlying = IsInFlight() && !IsCollected();
	SetActorTickEnabled(bFlying);
	if (bFlying)
	{
		// Shares the supply's sound profile; a phase cue plays once however often this is called.
		HALSound::Phase(this, EHALMatchSound::SupplyIncoming, Delivery.StartedAt, GetActorLocation(),
			GetDefault<UHALPickupSupplySettings>()->Supply.LoadSynchronous());
	}
	UpdateFlightPresentation(); UpdateAppearance();
}
void AHALVehiclePickup::UpdateFlightPresentation()
{
	if (GetNetMode() == NM_DedicatedServer) { return; }
	if (!IsInFlight() || IsCollected()) { Projection->SetIncoming(false); return; }
	const double Alpha = Delivery.Seconds > 0.f ? FMath::Clamp((ServerNow(GetWorld()) - Delivery.StartedAt) / Delivery.Seconds, 0., 1.) : 1.;
	const FVector Landing = GetActorLocation();
	const float StartScale = FMath::Clamp(GetDefault<UHALPickupProjectionSettings>()->LandingRingStartScale, 1.f, 4.f);
	Projection->SetIncoming(true, FlightPoint(Delivery.Origin, Landing, Delivery.ArcHeight, Alpha) - Landing,
		FMath::Lerp(StartScale, 1.f, float(Alpha)));
}
void AHALVehiclePickup::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateFlightPresentation();
}
void AHALVehiclePickup::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALVehiclePickup, Settings); DOREPLIFETIME(AHALVehiclePickup, Collection);
	DOREPLIFETIME(AHALVehiclePickup, bDebugDraw); DOREPLIFETIME(AHALVehiclePickup, Delivery);
}
void AHALVehiclePickup::BeginPlay()
{
	Super::BeginPlay(); UpdateAppearance();
	if (!HasAuthority()) { Bounds->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
	else if (!Settings.IsValid())
	{
		Bounds->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		UE_LOG(LogTemp, Warning, TEXT("%s: invalid pickup configuration; disabled."), *GetNameSafe(this));
	}
	else if (IsInFlight())
	{
		// Thrown in: nothing can take it before it lands.
		Bounds->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		GetWorldTimerManager().SetTimer(LandTimer, this, &ThisClass::Land,
			FMath::Max(.001, Delivery.StartedAt + Delivery.Seconds - ServerNow(GetWorld())));
	}
	else { bReady = true; RefreshCandidates(); }
	OnRep_Delivery();
#if !UE_BUILD_SHIPPING
	UpdateDebugTimer();
#endif
}

bool AHALVehiclePickup::TryCollect(ATestVehiclePawn* Vehicle)
{
	if (!HasAuthority() || !bReady || IsCollected() || bClaimInProgress || IsActorBeingDestroyed()
		|| !Settings.IsValid() || !IsValid(Vehicle) || Vehicle->IsActorBeingDestroyed() || !Vehicle->HasAuthority()
		|| Vehicle->GetWorld() != GetWorld() || !Vehicle->IsConfigurationValid() || !Vehicle->GetController()
		|| Vehicle->GetController()->GetPawn() != Vehicle
		|| !Bounds->IsOverlappingComponent(Cast<UPrimitiveComponent>(Vehicle->GetRootComponent()))) { return false; }
	const auto Flow = HALGameFlow::Permissions(GetWorld(), Vehicle);
	if (!Flow.bWorldInteractions || !Flow.bRecovery) { return false; }
	auto* ASC = Cast<UHALAbilitySystemComponent>(Vehicle->GetAbilitySystemComponent());
	const auto* Health = ASC ? ASC->GetSet<UHALHealthAttributeSet>() : nullptr;
	if (!ASC || ASC->GetAvatarActor() != Vehicle || !ASC->IsHealthInitialized() || !Health || Health->GetCurrentHP() <= 0) { return false; }
	TGuardValue<bool> Claim(bClaimInProgress, true);
	// A full resource still takes the item (receipt 0): an item that ignores a touching car reads as broken.
	float Accepted = 0; bool bTaken = false;
	if (Settings.Kind == EHALVehiclePickupKind::Energy)
	{
		Accepted = ASC->GrantUltimateEnergy(Settings.Amount);
		const auto View = ASC->GetUltimateEnergyView();
		// Zero points with a full gauge is "nothing to add"; zero with no gauge or a stopped clock is still a refusal.
		bTaken = Accepted > 0 || (View.FullRechargeSeconds > 0 && View.Energy >= HALUltimate::Capacity);
	}
	else if (Settings.Kind == EHALVehiclePickupKind::Boost)
	{
		if (!ASC->GetSet<UHALMovementAttributeSet>()) { return false; }
		const auto* Area = Vehicle->FindComponentByClass<UHALBoostAreaReceiver>();
		const float Held = Area ? Area->GetHeldBoostSeconds() : 0.f;
		// Inside a field the shared boost is already full. Consume the pickup without stacking another modifier.
		Accepted = Held > 0.f ? Held : Settings.DurationSeconds;
		bTaken = Held > 0.f || UHALPickupBoostEffect::ApplyBoost(*ASC, this, Accepted,
			Settings.AccelerationMultiplier, Settings.SpeedLimitMultiplier);
	}
	else
	{
		TSubclassOf<UGameplayEffect> Effect;
		switch (Settings.Kind)
		{
		case EHALVehiclePickupKind::Healing:
			Effect = UHALPickupHealingEffect::StaticClass(); break;
		case EHALVehiclePickupKind::ImpactImmunity:
			if (!ASC->IsImpactInitialized()) { return false; }
			if (const auto* Receiver = Vehicle->FindComponentByClass<UHALImpactReceiverComponent>();
				!Receiver || Receiver->GetConfiguration().Version != EHALImpactVersion::TieredV1) { return false; }
			Effect = UHALPickupImpactImmunityEffect::StaticClass(); break;
		default: return false;
		}
		auto Context = ASC->MakeEffectContext(); Context.AddSourceObject(this);
		const auto Spec = ASC->MakeOutgoingSpec(Effect, 1.f, Context);
		if (!Spec.IsValid()) { return false; }
		if (Settings.Kind == EHALVehiclePickupKind::Healing)
		{
			const float Before = Health->GetCurrentHP();
			Spec.Data->SetSetByCallerMagnitude(HALGameplayTags::Data_Pickup_Healing, Settings.Amount);
			ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
			// Instant GE handles are invalid even after success: observe the clamped transaction.
			Accepted = FMath::Max(0.f, Health->GetCurrentHP() - Before);
			bTaken = Accepted > 0 || Health->GetCurrentHP() >= Health->GetMaxHP();
		}
		else
		{
			Spec.Data->SetDuration(Settings.DurationSeconds, true);
			if (ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data).IsValid()) { Accepted = Settings.DurationSeconds; bTaken = Accepted > 0; }
		}
	}
	if (!bTaken) { return false; }
	Collection.bCollected = true; Collection.Vehicle = Vehicle; Collection.ActualAmount = Accepted;
	GetWorldTimerManager().ClearTimer(RetryTimer); GetWorldTimerManager().ClearTimer(DebugTimer);
	OnRep_Collection(); ForceNetUpdate();
	// Keep the replicated receipt alive briefly, including when the item is collected in its spawn frame.
	SetLifeSpan(1.f);
	UE_CLOG(CVarHALPickupLog.GetValueOnGameThread(), LogTemp, Log,
		TEXT("Pickup collected: Item=%s Kind=%s Vehicle=%s Accepted=%.2f"), *GetNameSafe(this),
		PickupName(Settings.Kind), *GetNameSafe(Vehicle), Accepted);
	return true;
}

void AHALVehiclePickup::RefreshCandidates()
{
	if (!HasAuthority() || !bReady || IsCollected() || bRefreshing) { return; }
	TGuardValue<bool> Refresh(bRefreshing, true);
	Bounds->UpdateOverlaps();
	TArray<UPrimitiveComponent*> Components; Bounds->GetOverlappingComponents(Components);
	TArray<ATestVehiclePawn*> Candidates;
	for (auto* Component : Components)
	{
		auto* Vehicle = Component ? Cast<ATestVehiclePawn>(Component->GetOwner()) : nullptr;
		if (Vehicle && Component == Vehicle->GetRootComponent()) { Candidates.AddUnique(Vehicle); }
	}
	Candidates.Sort([](const ATestVehiclePawn& A, const ATestVehiclePawn& B)
	{
		const auto* PA = A.GetPlayerState(); const auto* PB = B.GetPlayerState();
		const int32 IA = PA ? PA->GetPlayerId() : INDEX_NONE, IB = PB ? PB->GetPlayerId() : INDEX_NONE;
		return IA == IB ? A.GetUniqueID() < B.GetUniqueID() : IA < IB;
	});
	for (auto* Vehicle : Candidates) { if (TryCollect(Vehicle)) { return; } }
	// Retry only while a chassis remains inside (phase transition or late initialization).
	if (Candidates.IsEmpty()) { GetWorldTimerManager().ClearTimer(RetryTimer); }
	else if (!GetWorldTimerManager().IsTimerActive(RetryTimer))
	{ GetWorldTimerManager().SetTimer(RetryTimer, this, &ThisClass::RefreshCandidates, .1f, true); }
}
void AHALVehiclePickup::OverlapBegan(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent* OtherComponent,
	int32, bool, const FHitResult&)
{
	if (auto* Vehicle = Cast<ATestVehiclePawn>(Other); bReady && Vehicle && OtherComponent == Vehicle->GetRootComponent()) { RefreshCandidates(); }
}
void AHALVehiclePickup::OverlapEnded(UPrimitiveComponent*, AActor*, UPrimitiveComponent*, int32)
{
	if (bReady && !IsCollected()) { RefreshCandidates(); }
}
void AHALVehiclePickup::OnRep_Collection()
{
	if (!IsCollected()) { return; }
	Bounds->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Visual->SetVisibility(false, true); Label->SetVisibility(false, true);
	GetWorldTimerManager().ClearTimer(RetryTimer); GetWorldTimerManager().ClearTimer(DebugTimer);
	if (bFeedbackPlayed || GetNetMode() == NM_DedicatedServer) { Projection->SetProjectionShown(false); return; }
	bFeedbackPlayed = true;
	Projection->PlayCollected();
	// Healing and energy leave no lasting state, so the car flashes locally; ram guard and boost tint it through their own GE tags.
	if (const bool bHeal = Settings.Kind == EHALVehiclePickupKind::Healing; bHeal || Settings.Kind == EHALVehiclePickupKind::Energy)
	{
		if (auto* StatusFX = Collection.Vehicle ? Collection.Vehicle->FindComponentByClass<UHALVehicleStatusFXComponent>() : nullptr)
		{ StatusFX->PlayTimed(bHeal ? HALGameplayTags::State_Visual_Pickup_Heal : HALGameplayTags::State_Visual_Pickup_Energy, InstantFlashSeconds); }
	}
	// Collection already replicates. Play once locally, respecting an intentionally muted slot.
	const auto* Supply = GetDefault<UHALPickupSupplySettings>()->Supply.LoadSynchronous();
	const EHALMatchSound Cue = CollectionSound(Settings.Kind);
	if (Supply && Supply->Audio.Contains(Cue))
	{
		HALSound::At(this, Cue, GetActorLocation(), 1.f, Supply);
	}
	else if (PickupSound)
	{
		UGameplayStatics::PlaySoundAtLocation(this, PickupSound, GetActorLocation());
	}
	if (PickupFX) { UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, PickupFX, GetActorLocation()); }
	ReceiveCollected(Collection.Vehicle, Collection.ActualAmount);
#if !UE_BUILD_SHIPPING
	if (bDebugDraw)
	{
		DrawDebugString(GetWorld(), GetActorLocation() + FVector(0,0,120),
			FString::Printf(TEXT("%s +%.2f%s"), PickupName(Settings.Kind), Collection.ActualAmount,
				Settings.Kind == EHALVehiclePickupKind::Healing || Settings.Kind == EHALVehiclePickupKind::Energy ? TEXT("") : TEXT("s")),
			nullptr, PickupColor(Settings.Kind), 1.5f, true);
	}
#endif
}
void AHALVehiclePickup::UpdateDebugTimer()
{
#if !UE_BUILD_SHIPPING
	GetWorldTimerManager().ClearTimer(DebugTimer);
	if (bDebugDraw && !IsCollected() && GetNetMode() != NM_DedicatedServer)
	{ GetWorldTimerManager().SetTimer(DebugTimer, this, &ThisClass::DrawPickupDebug, .1f, true); }
#endif
}
void AHALVehiclePickup::OnRep_DebugDraw() { UpdateDebugTimer(); }
void AHALVehiclePickup::DrawPickupDebug()
{
#if !UE_BUILD_SHIPPING
	if (bDebugDraw && !IsCollected())
	{ DrawDebugSphere(GetWorld(), Bounds->GetComponentLocation(), Bounds->GetScaledSphereRadius(), 24, PickupColor(Settings.Kind), false, .12f, 0, 2.f); }
#endif
}
void AHALVehiclePickup::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(RetryTimer); GetWorldTimerManager().ClearTimer(DebugTimer); GetWorldTimerManager().ClearTimer(LandTimer);
	Super::EndPlay(Reason);
}
