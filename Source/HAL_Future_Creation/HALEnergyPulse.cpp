#include "HALEnergyPulse.h"

#include "BasicBallActor.h"
#include "CombatResolver.h"
#include "Components/ArrowComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "HALGameplayTags.h"
#include "HALMatchAudio.h"
#include "HALMatchFeverDefinition.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "VehicleHealthComponent.h"

int64 FHALEnergyPulseCycle::ShotAt(double Now, double& Start) const
{
	Start = FirstChargeAt;
	if (FirstChargeAt < 0. || Now < FirstChargeAt) { return 0; }
	const int64 Index = FMath::FloorToInt64((Now - FirstChargeAt) / Period);
	Start += Index * Period;
	return FirstShot + Index;
}

double FHALEnergyPulseCycle::PeriodFor(float WaitMultiplier) const
{
	const double Active = double(Tuning.ChargeSeconds) + Tuning.FlightSeconds;
	const double Recovery = FMath::Max(0., Tuning.ShotInterval - Active);
	return Active + FMath::Max(double(Tuning.DissolveSeconds), Recovery * WaitMultiplier);
}

AHALEnergyPulse::AHALEnergyPulse()
{
	bReplicates = true;
	bAlwaysRelevant = true;
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	Mount = CreateDefaultSubobject<USceneComponent>(TEXT("Mount"));
	Mount->SetupAttachment(RootComponent);
	Mount->SetUsingAbsoluteScale(true);
	Ring = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("EmitterRing"));
	Lane = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WarningLane"));
	Field = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ChargeField"));
	Packet = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MovingPulse"));
	Sparks = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("EnergyMotes"));
	const TArray<UPrimitiveComponent*> Art = {Ring, Lane, Field, Packet, Sparks};
	for (UPrimitiveComponent* Part : Art)
	{
		Part->SetupAttachment(Mount);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetCastShadow(false);
	}
	SetActorEnableCollision(false);
#if WITH_EDITORONLY_DATA
	auto* Arrow = CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("FireDirection"));
	if (Arrow)
	{
		Arrow->SetupAttachment(Mount);
		Arrow->SetRelativeLocation(FVector(0,0,100));
		Arrow->ArrowColor = FColor(255,153,37);
		Arrow->ArrowSize = 3.f;
	}
#endif
}

void AHALEnergyPulse::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALEnergyPulse, Cycle);
}

void AHALEnergyPulse::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	ConfigureArt(Settings);
}

void AHALEnergyPulse::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() != NM_Client && HasAuthority())
	{
		Cycle.Tuning = Settings;
		auto& T = Cycle.Tuning;
		T.Range = FMath::Clamp(T.Range, 100.f, 10000.f);
		T.Width = FMath::Clamp(T.Width, 50.f, 3000.f);
		T.Height = FMath::Clamp(T.Height, 50.f, 1000.f);
		T.PacketDepth = FMath::Clamp(T.PacketDepth, 20.f, T.Range);
		T.ChargeSeconds = FMath::Clamp(T.ChargeSeconds, .1f, 15.f);
		T.FlightSeconds = FMath::Clamp(T.FlightSeconds, .05f, 5.f);
		T.DissolveSeconds = FMath::Clamp(T.DissolveSeconds, .05f, 5.f);
		Cycle.FirstChargeAt = UHALMatchAudio::Clock(GetWorld()) + FMath::Max(0.f, FirstChargeDelay);
		Cycle.Period = Cycle.PeriodFor(1.f);
		if (auto* Game = GetWorld()->GetGameState<AHALMatchGameState>())
		{
			Game->GetRoom()->OnFeverChanged.AddUObject(this, &ThisClass::ApplyFever);
			ApplyFever(Game->GetRoom()->GetActiveFever());
		}
		ForceNetUpdate();
	}
	OnRep_Cycle();
}

void AHALEnergyPulse::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(WakeTimer);
	if (auto* Game = GetWorld()->GetGameState<AHALMatchGameState>())
	{
		Game->GetRoom()->OnFeverChanged.RemoveAll(this);
	}
	Attack.Close();
	Super::EndPlay(Reason);
}

void AHALEnergyPulse::ApplyFever(const UHALMatchFeverDefinition* Fever)
{
	const double Period = Cycle.PeriodFor(Fever ? Fever->GimmickWaitMultiplier : 1.f);
	if (FMath::IsNearlyEqual(Cycle.Period, Period)) { return; }
	const double Now = UHALMatchAudio::Clock(GetWorld());
	double Start;
	const int64 Shot = Cycle.ShotAt(Now, Start);
	if (Shot)
	{
		Cycle.FirstShot = Shot;
		Cycle.FirstChargeAt = Start;
		const double Show = double(Cycle.Tuning.ChargeSeconds) + Cycle.Tuning.FlightSeconds + Cycle.Tuning.DissolveSeconds;
		if (Now - Start >= Show)
		{
			// Preserve the part of the idle interval already served. Always show the next full warning.
			const double Remaining = FMath::Clamp((Start + Cycle.Period - Now) / FMath::Max(.001, Cycle.Period - Show), 0., 1.);
			Cycle.FirstChargeAt = Now + Remaining * FMath::Max(0., Period - Show);
			++Cycle.FirstShot;
		}
	}
	Cycle.Period = Period;
	ForceNetUpdate();
	UpdatePulse();
}

void AHALEnergyPulse::OnRep_Cycle()
{
	if (!GetWorld()) { return; }
	ConfigureArt(Cycle.FirstChargeAt >= 0. ? Cycle.Tuning : Settings);
	UpdatePulse();
}

void AHALEnergyPulse::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdatePulse();
}

void AHALEnergyPulse::UpdatePulse()
{
	if (Cycle.FirstChargeAt < 0.) { return; }
	const double Now = UHALMatchAudio::Clock(GetWorld());
	double Start;
	const int64 Shot = Cycle.ShotAt(Now, Start);
	const auto& T = Cycle.Tuning;
	const double Age = Now - Start;
	const double FlightEnd = double(T.ChargeSeconds) + T.FlightSeconds;
	const float Travel = FMath::Clamp(float((Age - T.ChargeSeconds) / T.FlightSeconds), 0.f, 1.f);
	if (HasAuthority() && GetNetMode() != NM_Client && Shot && Age >= T.ChargeSeconds)
	{
		if (Shot != LastShot) { BeginShot(Shot); }
		if (PreviousFront >= 0.f)
		{
			SweepPacket(Travel * T.Range);
			if (Age >= FlightEnd) { Attack.Close(); PreviousFront = -1.f; }
		}
	}

	EHALPulsePhase Phase = EHALPulsePhase::Idle;
	float Alpha = 0.f;
	if (Shot && Age < T.ChargeSeconds)
	{
		Phase = EHALPulsePhase::Charging;
		Alpha = float(Age / T.ChargeSeconds);
	}
	else if (Shot && Age < FlightEnd)
	{
		Phase = EHALPulsePhase::Firing;
		Alpha = Travel;
	}
	else if (Shot && Age < FlightEnd + T.DissolveSeconds)
	{
		Phase = EHALPulsePhase::Dissolving;
		Alpha = float((Age - FlightEnd) / T.DissolveSeconds);
	}
	if (GetNetMode() != NM_DedicatedServer) { Present(Phase, Alpha, Start); }
	VisiblePhase = Phase;
	const bool bAwake = Phase != EHALPulsePhase::Idle;
	SetActorTickEnabled(bAwake);
	if (!bAwake)
	{
		const double Next = Shot ? Start + Cycle.Period : Cycle.FirstChargeAt;
		const double Delay = FMath::Max(.001, Next - Now);
		// A joining client can receive the schedule before the initial GameState clock adjustment.
		const double WakeIn = GetNetMode() == NM_Client ? FMath::Min(Delay, .5) : Delay;
		GetWorldTimerManager().SetTimer(WakeTimer, this, &ThisClass::UpdatePulse, WakeIn, false);
	}
	else if (GetWorldTimerManager().IsTimerActive(WakeTimer)) { GetWorldTimerManager().ClearTimer(WakeTimer); }
}

void AHALEnergyPulse::BeginShot(int64 Shot)
{
	LastShot = Shot;
	PreviousFront = 0.f;
	PushedBalls.Reset();
	FHALAttackSourceSnapshot Source;
	Source.SourceActor = this;
	Source.SourceTag = HALGameplayTags::Combat_Source_EnergyPulse;
	Source.FixedDamage = BaseDamage;
	Source.Impact.Version = EHALImpactVersion::TieredV1;
	Source.Impact.Tier = ImpactTier;
	Source.Impact.PushPreset = PushPreset;
	Attack.Replace(*this, Source);
}

void AHALEnergyPulse::SweepPacket(float Front)
{
	const auto& T = Cycle.Tuning;
	const float Back = FMath::Max(0.f, PreviousFront - T.PacketDepth);
	PreviousFront = Front;
	const FVector Forward = GetActorForwardVector();
	const FVector Center = GetActorLocation() + Forward * ((Back + Front) * .5f) + GetActorUpVector() * (T.Height * .5f);
	// Union of the old and new packet in a straight lane. Includes initial overlaps and the final slice,
	// can collect multiple vehicles in depth, and never places a solid body in the physics scene.
	const FVector Extent(FMath::Max(.1f, (Front - Back) * .5f), T.Width * .5f, T.Height * .5f);
	TArray<FOverlapResult> Hits;
	GetWorld()->OverlapMultiByObjectType(Hits, Center, GetActorQuat(), FCollisionObjectQueryParams(ECC_PhysicsBody),
		FCollisionShape::MakeBox(Extent), FCollisionQueryParams(SCENE_QUERY_STAT(EnergyPulse), false, this));
	for (const FOverlapResult& Hit : Hits)
	{
		AActor* Target = Hit.GetActor();
		UPrimitiveComponent* Body = Hit.GetComponent();
		if (!IsValid(Target) || !Body || Body != Target->GetRootComponent()) { continue; }
		if (auto* Ball = Cast<ABasicBallActor>(Target))
		{
			if (Ball->GetBallState() == EBasicBallState::Controlled || !Body->IsSimulatingPhysics() || PushedBalls.Contains(Ball)) { continue; }
			PushedBalls.Add(Ball);
			const float Speed = FMath::Min(BallPushSpeed, T.Range / T.FlightSeconds);
			const float Missing = Speed - FVector::DotProduct(Body->GetPhysicsLinearVelocity(), Forward);
			if (Missing > 0.f) { Body->AddImpulse(Forward * Missing, NAME_None, true); }
		}
		else if (Attack.IsActive() && Target->FindComponentByClass<UVehicleHealthComponent>())
		{
			FVector Point;
			if (Body->GetClosestPointOnCollision(Center, Point) < 0.f) { Point = Body->GetComponentLocation(); }
			ResolveVehicle(*Target, *Body, Point);
		}
	}
}

void AHALEnergyPulse::ResolveVehicle(AActor& Target, UPrimitiveComponent& Body, const FVector& Point)
{
	const auto& Source = Attack.GetSnapshot();
	FHALCombatHitRequest Request;
	Request.AttackId = Source.AttackId;
	Request.PulseSequence = Attack.GetPulseSequence();
	Request.bApplyImpact = true;
	Request.Impact.Mode = EHALImpactMode::ExplicitTier;
	Request.Impact.Tier = Source.Impact.Tier;
	Request.Impact.PushPreset = Source.Impact.PushPreset;
	Request.Hit.SourceActor = this;
	Request.Hit.TargetActor = &Target;
	Request.Hit.TargetPhysicsBody = &Body;
	Request.Hit.ImpactNormal = -GetActorForwardVector();
	Request.Hit.ImpactPoint = Point;
	if (FCombatResolver::ResolveCombatHit(Attack, Request).bHitAccepted)
	{
		MulticastPulseHitSound(Point);
		// Idle emitters update infrequently. Flush this contact before later vehicles enter the wave.
		ForceNetUpdate();
	}
}

void AHALEnergyPulse::MulticastPulseHitSound_Implementation(FVector_NetQuantize Point)
{
	HALSound::At(this, EHALMatchSound::PulseHit, Point);
}
