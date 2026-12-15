#include "HALSpecialBallPad.h"
#include "HALArenaResponse.h"
#include "HALMatchAudio.h"

#include "HALBlackHoleBall.h"
#include "HALGameFlowPermissions.h"
#include "HALMatchBallLifecycle.h"
#include "HALMatchGameState.h"
#include "HALMatchFeverDefinition.h"
#include "HALRoomComponent.h"
#include "HALMeteorBall.h"
#include "HALTimedBombBall.h"
#include "HALHomingBall.h"
#include "Algo/RandomShuffle.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALSpecialBallSupply, Log, All);

namespace
{
	UClass* SupplyBallClass(EHALPadBall Kind)
	{
		switch (Kind)
		{
		case EHALPadBall::Explosive: return AHALExplosiveBall::StaticClass();
		case EHALPadBall::BlackHole: return AHALBlackHoleBall::StaticClass();
		case EHALPadBall::Meteor: return AHALMeteorBall::StaticClass();
		case EHALPadBall::TimedBomb: return AHALTimedBombBall::StaticClass();
		case EHALPadBall::Homing: return AHALHomingBall::StaticClass();
		default: return nullptr;
		}
	}

	constexpr float RetrySeconds = .25f;
}

EHALPadBall HALSpecialBall::KindOf(const AHALSpecialBall& Ball)
{
	for (const EHALPadBall Kind : TEnumRange<EHALPadBall>())
	{
		if (Ball.IsA(SupplyBallClass(Kind))) { return Kind; }
	}
	return EHALPadBall::None;
}

AHALSpecialBallPad::AHALSpecialBallPad()
{
	bReplicates = true;
	bAlwaysRelevant = true;
	auto* Anchor = CreateDefaultSubobject<USceneComponent>(TEXT("FloorAnchor"));
	Anchor->SetMobility(EComponentMobility::Static);
	SetRootComponent(Anchor);
	Surface = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PadSurface"));
	Surface->SetupAttachment(Anchor);
	Surface->SetMobility(EComponentMobility::Movable);
	Surface->SetCollisionProfileName(TEXT("NoCollision"));
	Surface->SetGenerateOverlapEvents(false);
	Surface->SetCanEverAffectNavigation(false);
	Surface->SetCastShadow(false);
	SetActorEnableCollision(false);
}

void AHALSpecialBallPad::ApplyMesh()
{
	const auto* Config = GetDefault<UHALMatchBallSettings>()->SpecialBallSupply.LoadSynchronous();
	if (!Config || !Config->PadMesh) { return; }
	Surface->SetStaticMesh(Config->PadMesh);
	// Slot 3 selects the special-ball charge on the casting shared with item pads.
	Surface->SetCustomPrimitiveDataFloat(3, 1.f);
	const FBox Box = Config->PadMesh->GetBoundingBox();
	const FVector Size = Box.GetSize();
	if (Size.GetMin() < UE_SMALL_NUMBER) { return; }
	const double Lateral = Config->PadDiameter / FMath::Max(Size.Y, Size.Z);
	const FVector Scale(Config->PadThickness / Size.X, Lateral, Lateral);
	const FRotator FaceUp(90., 0., 0.);
	// The factory mesh has its six lenses on +X and an off-centre origin behind the casting.
	const FVector LocalFace(Box.Max.X, Box.GetCenter().Y, Box.GetCenter().Z);
	constexpr float SurfaceGap = .2f;
	const FVector Offset = FVector::UpVector * (DeckFinishOffset + SurfaceGap + Config->PadThickness) - FaceUp.RotateVector(Scale * LocalFace);
	const FTransform Relative(FaceUp, Offset, Scale);
	if (!Surface->GetRelativeTransform().Equals(Relative)) { Surface->SetRelativeTransform(Relative); }
}

void AHALSpecialBallPad::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	ApplyMesh();
}

void AHALSpecialBallPad::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() != NM_DedicatedServer) { ApplyMesh(); }
	OnRep_Warning();
}

void AHALSpecialBallPad::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALSpecialBallPad, Warning);
}

void AHALSpecialBallPad::SetWarning(EHALPadBall Ball, float Duration, EHALPadBall Delivered)
{
	check(HasAuthority());
	Warning.Ball = Ball;
	Warning.Delivered = Delivered;
	Warning.StartedAt = GetWorld()->GetTimeSeconds();
	Warning.Duration = Duration;
	OnRep_Warning();
	ForceNetUpdate();
}

void AHALSpecialBallPad::OnRep_Warning()
{
	if (GetNetMode() == NM_DedicatedServer) { return; }
	const auto* State = GetWorld()->GetGameState();
	const double LocalNow = GetWorld()->GetTimeSeconds();
	const double Age = State ? State->GetServerWorldTimeSeconds() - Warning.StartedAt : 0.;
	if (Warning.Duration>0 && Warning.Ball!=EHALPadBall::None) { HALSound::Phase(this,EHALMatchSound::SupplyIncoming,Warning.StartedAt,GetActorLocation()); }
	// The shader uses these values and game time; even a client joining mid-warning sees the current beat.
	Surface->SetCustomPrimitiveDataFloat(0, static_cast<float>(Warning.Ball));
	Surface->SetCustomPrimitiveDataFloat(1, LocalNow - FMath::Max(0., Age));
	Surface->SetCustomPrimitiveDataFloat(2, Warning.Duration);
	const bool bDelivered = Warning.Delivered != EHALPadBall::None;
	const auto Tint = FHALArenaResponse::BallTint(bDelivered ? Warning.Delivered : Warning.Ball);
	Surface->SetCustomPrimitiveDataVector4f(4, FVector4f(Tint.R, Tint.G, Tint.B, bDelivered ? 1.f : 0.f));
	if (auto* Stage = FHALArenaResponse::Find(GetWorld())) { Stage->Warning(*this); }
}

bool AHALSpecialBallPad::FindSpawnCenter(float Radius, float Clearance, FVector& Center) const
{
	if (!(Radius > 0.f)) { return false; }
	const FVector Anchor = GetActorLocation();
	const FVector Probe = FVector::UpVector * 40.;
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(HALBallSupplyPad), false, this);
	FHitResult Ground;
	if (!GetWorld()->LineTraceSingleByObjectType(Ground, Anchor + Probe, Anchor - Probe,
		FCollisionObjectQueryParams(ECC_WorldStatic), Query)
		|| Ground.ImpactNormal.Z < .9 || FMath::Abs(Ground.ImpactPoint.Z - Anchor.Z) > 8.) { return false; }
	Center = Ground.ImpactPoint + FVector::UpVector * (Radius + Clearance);
	if (GetWorld()->OverlapBlockingTestByChannel(Center, FQuat::Identity, ECC_PhysicsBody,
		FCollisionShape::MakeSphere(Radius + 2.f), Query)) { return false; }
	// Reserve the actual ball volumes, including any using a non-blocking collision response.
	for (TActorIterator<ABasicBallActor> It(GetWorld()); It; ++It)
	{
		if (FVector::DistSquared(It->GetActorLocation(), Center) <= FMath::Square(Radius + It->GetPhysicsRoot()->GetScaledSphereRadius() + 2.f)) { return false; }
	}
	return true;
}

void UHALSpecialBallSupply::SetPlaying(bool bPlaying)
{
	if (!GetOwner()->HasAuthority()) { return; }
	auto* Room = CastChecked<AHALMatchGameState>(GetOwner())->GetRoom();
	Room->OnFeverChanged.RemoveAll(this);
	PendingInterval = 0.f;
	IntervalMultiplier = 1.f;
	ClearDrops();
	Pads.Reset();
	Bag.Reset();
	Settings = nullptr;
	LastDrawn = EHALPadBall::None;
	NextPad = 0;
	if (!bPlaying) { return; }
	TArray<AHALSpecialBallPad*> Sorted;
	for (TActorIterator<AHALSpecialBallPad> It(GetWorld()); It; ++It) { Sorted.Add(*It); }
	if (Sorted.IsEmpty()) { return; }
	Sorted.Sort([](const AHALSpecialBallPad& A, const AHALSpecialBallPad& B)
	{
		return A.RotationOrder == B.RotationOrder ? A.GetFName().LexicalLess(B.GetFName()) : A.RotationOrder < B.RotationOrder;
	});
	for (auto* Pad : Sorted) { Pads.Add(Pad); }
	Settings = GetDefault<UHALMatchBallSettings>()->SpecialBallSupply.LoadSynchronous();
	if (Settings)
	{
		Room->OnFeverChanged.AddUObject(this, &ThisClass::ApplyFever);
		ApplyFever(Room->GetActiveFever());
		ScheduleCycle(Settings->FirstDropSeconds);
	}
	else { UE_LOG(LogHALSpecialBallSupply, Warning, TEXT("Placed special-ball pads have no configured supply DA.")); }
}

void UHALSpecialBallSupply::EndPlay(EEndPlayReason::Type Reason)
{
	if (const auto* Match = Cast<AHALMatchGameState>(GetOwner())) { Match->GetRoom()->OnFeverChanged.RemoveAll(this); }
	ClearDrops();
	Super::EndPlay(Reason);
}

void UHALSpecialBallSupply::ClearDrops()
{
	auto& Timers = GetWorld()->GetTimerManager();
	Timers.ClearTimer(Timer);
	Timers.ClearTimer(RetryTimer);
	for (const auto& Site : Pads)
	{
		auto* Pad = Site.Get();
		if (Pad && Pad->GetWarning().Ball != EHALPadBall::None) { Pad->SetWarning(EHALPadBall::None); }
	}
	Wave.Reset();
	BlockedDrops.Reset();
}

bool UHALSpecialBallSupply::CanSupply() const
{
	const auto* Match = Cast<AHALMatchGameState>(GetOwner());
	return Settings && Match && Match->HasAuthority() && Match->GetMatchPhase() == EHALMatchPhase::Playing
		&& !GetWorld()->bIsTearingDown && !GetWorld()->IsInSeamlessTravel() && HALGameFlow::Permissions(GetWorld()).bWorldInteractions;
}

void UHALSpecialBallSupply::ScheduleCycle(float Interval, float MissedWarning, float RemainingFraction)
{
	PendingInterval = FMath::Max(.1f, Interval);
	PendingWarningCarry = MissedWarning;
	WarningDuration = FMath::Clamp(Settings->WarningSeconds, .1f, PendingInterval);
	FullIdleSeconds = FMath::Max(.001f, PendingInterval * IntervalMultiplier - WarningDuration) + MissedWarning;
	GetWorld()->GetTimerManager().SetTimer(Timer, this, &ThisClass::BeginCycle, FMath::Max(.001f, FullIdleSeconds * RemainingFraction));
}

void UHALSpecialBallSupply::ApplyFever(const UHALMatchFeverDefinition* Fever)
{
	const float Multiplier = Fever ? Fever->SpecialBallIntervalMultiplier : 1.f;
	if (IntervalMultiplier == Multiplier) { return; }
	IntervalMultiplier = Multiplier;
	if (PendingInterval > 0.f)
	{
		const float Remaining = GetWorld()->GetTimerManager().GetTimerRemaining(Timer);
		ScheduleCycle(PendingInterval, PendingWarningCarry, FMath::Clamp(Remaining / FullIdleSeconds, 0.f, 1.f));
	}
}

void UHALSpecialBallSupply::BeginCycle()
{
	PendingInterval = 0.f;
	if (!CanSupply()) { if (Settings) { ScheduleCycle(Settings->DropInterval); } return; }
	SelectionDeadline = GetWorld()->GetTimeSeconds() + Settings->BlockedGrace;
	Announce();
}

EHALPadBall UHALSpecialBallSupply::PeekNextBall()
{
	if (!Bag.IsEmpty()) { return Bag.Last(); }
	for (EHALPadBall Kind : Settings->BallPool)
	{
		UClass* Class = SupplyBallClass(Kind);
		const auto* Type = Class ? Class->GetDefaultObject<AHALSpecialBall>()->GetSpawnDefinition() : nullptr;
		FString Error;
		if (Type && Type->bReadyForUse && Type->Validate(Error)) { Bag.AddUnique(Kind); }
		else { UE_LOG(LogHALSpecialBallSupply, Warning, TEXT("Skipping unavailable supply type %s. %s"), *UEnum::GetValueAsString(Kind), *Error); }
	}
	if (Bag.IsEmpty()) { return EHALPadBall::None; }
	Algo::RandomShuffle(Bag);
	if (Bag.Num() > 1 && Bag.Last() == LastDrawn) { Bag.Swap(0, Bag.Num() - 1); }
	return Bag.Last();
}

void UHALSpecialBallSupply::Announce()
{
	if (!CanSupply()) { if (Settings) { ScheduleCycle(Settings->DropInterval); } return; }
	const int32 Start = NextPad;
	const int32 Count = FMath::Clamp(Settings->PadsPerWave, 1, Pads.Num());
	for (int32 Step = 0; Step < Pads.Num() && Wave.Num() < Count; ++Step)
	{
		const int32 Index = (Start + Step) % Pads.Num();
		auto* Pad = Pads[Index].Get();
		// A pad still retrying an earlier wave already owns its warning and reserved ball.
		if (!Pad || Pad->GetWarning().Ball != EHALPadBall::None) { continue; }
		const EHALPadBall Kind = PeekNextBall();
		if (Kind == EHALPadBall::None)
		{
			UE_LOG(LogHALSpecialBallSupply, Warning, TEXT("No ready ball types in the supply pool."));
			break;
		}
		const auto* Type = SupplyBallClass(Kind)->GetDefaultObject<AHALSpecialBall>()->GetSpawnDefinition();
		const float Radius = Type->GetScaledPhysicsRadius();
		// Single-drop tuning keeps its original preference for the next clear pad.
		if (Settings->PadsPerWave <= 1)
		{
			FVector Center;
			if (!Pad->FindSpawnCenter(Radius, Settings->SpawnClearance, Center)) { continue; }
		}
		Wave.Add({Pad, Kind, Radius});
		LastDrawn = Bag.Pop();
		NextPad = (Index + 1) % Pads.Num();
		Pad->SetWarning(Kind, WarningDuration);
	}
	if (!Wave.IsEmpty())
	{
		GetWorld()->GetTimerManager().SetTimer(Timer, this, &ThisClass::Deliver, WarningDuration);
		return;
	}
	if (Settings->PadsPerWave <= 1 && !Bag.IsEmpty() && GetWorld()->GetTimeSeconds() < SelectionDeadline)
	{
		GetWorld()->GetTimerManager().SetTimer(Timer, this, &ThisClass::Announce, RetrySeconds);
		return;
	}
	NextPad = (Start + 1) % Pads.Num();
	// No warning could start. Include this cycle's unplayed warning in the interval between due dates.
	ScheduleCycle(Settings->DropInterval, WarningDuration);
}

void UHALSpecialBallSupply::Deliver()
{
	const double Now = GetWorld()->GetTimeSeconds();
	for (FPadDrop& Drop : Wave)
	{
		Drop.ExpiresAt = Now + Settings->BlockedGrace;
		if (!ResolveDrop(Drop, Now)) { BlockedDrops.Add(Drop); }
	}
	Wave.Reset();
	if (!GetWorld()->GetTimerManager().IsTimerActive(RetryTimer)) { ScheduleRetry(); }
	ScheduleCycle(Settings->DropInterval);
}

bool UHALSpecialBallSupply::ResolveDrop(const FPadDrop& Drop, double Now)
{
	auto* Pad = Drop.Pad.Get();
	const bool bCanDeliver = Pad && CanSupply();
	FVector Center;
	// The timer runs on frames. Sample once on the frame that crosses the deadline.
	const bool bWithinGrace = Now - GetWorld()->GetDeltaSeconds() <= Drop.ExpiresAt;
	if (bCanDeliver && bWithinGrace && Pad->FindSpawnCenter(Drop.Radius, Settings->SpawnClearance, Center))
	{
		FActorSpawnParameters Spawn;
		Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
		auto* Ball = GetWorld()->SpawnActor<AHALSpecialBall>(SupplyBallClass(Drop.Kind), Center, FRotator::ZeroRotator, Spawn);
		if (IsValid(Ball) && Ball->IsConfigurationValid())
		{
			Ball->NotifySupplyDelivered();
			Pad->SetWarning(EHALPadBall::None, 0.f, Drop.Kind);
			UE_LOG(LogHALSpecialBallSupply, Log, TEXT("Drop %s at %s, center %s."), *Ball->GetName(), *Pad->GetName(), *Center.ToCompactString());
			return true;
		}
	}
	if (bCanDeliver && Now < Drop.ExpiresAt) { return false; }
	if (Pad)
	{
		Pad->SetWarning(EHALPadBall::None);
		UE_LOG(LogHALSpecialBallSupply, Verbose, TEXT("Skipping %s; returning its reserved ball to the bag."), *Pad->GetName());
	}
	Bag.Add(Drop.Kind);
	return true;
}

void UHALSpecialBallSupply::RetryBlockedDrops()
{
	const double Now = GetWorld()->GetTimeSeconds();
	BlockedDrops.RemoveAll([this, Now](const FPadDrop& Drop) { return ResolveDrop(Drop, Now); });
	ScheduleRetry();
}

void UHALSpecialBallSupply::ScheduleRetry()
{
	if (BlockedDrops.IsEmpty()) { GetWorld()->GetTimerManager().ClearTimer(RetryTimer); return; }
	double Delay = RetrySeconds;
	const double Now = GetWorld()->GetTimeSeconds();
	for (const FPadDrop& Drop : BlockedDrops) { Delay = FMath::Min(Delay, Drop.ExpiresAt - Now); }
	GetWorld()->GetTimerManager().SetTimer(RetryTimer, this, &ThisClass::RetryBlockedDrops, static_cast<float>(FMath::Max(.001, Delay)));
}
