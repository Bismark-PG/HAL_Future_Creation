#include "HALHomingBall.h"
#include "HALBallPresentationComponent.h"
#include "HALMatchAudio.h"

#include "TestVehiclePawn.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"

namespace
{
	FVector VehicleLaunchDirection(const AActor& Vehicle)
	{
		return FRotator(0., Vehicle.GetActorRotation().Yaw, 0.).Vector();
	}

	ATestVehiclePawn* NearestOpponent(AActor& Launcher, const FHALAttackSourceSnapshot& Source)
	{
		ATestVehiclePawn* Best = nullptr;
		double BestDistance = MAX_dbl;
		for (TActorIterator<ATestVehiclePawn> It(Launcher.GetWorld()); It; ++It)
		{
			if (*It == &Launcher || !HALSpecialBall::IsLiveOpponent(*It)) { continue; }
			const APlayerState* Player = It->GetPlayerState();
			if (Player && Source.InstigatorPlayerId != INDEX_NONE && Player->GetPlayerId() == Source.InstigatorPlayerId) { continue; }
			const double Distance = FVector::DistSquared2D(Launcher.GetActorLocation(), It->GetActorLocation());
			if (Distance < BestDistance || (Distance == BestDistance && Best && It->GetFName().LexicalLess(Best->GetFName())))
			{
				Best = *It;
				BestDistance = Distance;
			}
		}
		return Best;
	}
}

float UHALHomingBallDefinition::SpeedFraction(double Age) const
{
	return FMath::SmoothStep(0.f, AccelerationSeconds, float(Age));
}

FVector UHALHomingBallDefinition::ProjectGuidance(const FHALBallFlightSample& Sample, float Seconds, FVector& OutVelocity) const
{
	OutVelocity = Sample.Velocity;
	FVector Position = Sample.Position;
	if (OutVelocity.IsNearlyZero() || Seconds <= 0.f) { return Position; }
	// A snapshot already contains the result of lock selection. Only follow its signed bearing
	// as far as instructed, using the same acceleration and turn limits as the authority.
	double Yaw = OutVelocity.Rotation().Yaw;
	double TurnLeft = Sample.RemainingTurnDegrees;
	const int32 Steps = FMath::Max(1, FMath::CeilToInt(Seconds / AHALContactSpecialBall::FlightStepSeconds));
	const double Dt = double(Seconds) / Steps;
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		const float Gain = SpeedFraction(Sample.GuidanceAge + (Step + .5) * Dt);
		const double Limit = FMath::Lerp(InitialTurnRate, CruiseTurnRate, Gain) * Dt;
		const double Turn = FMath::Clamp(TurnLeft, -Limit, Limit);
		Position += FRotator(0., Yaw + .5 * Turn, 0.).Vector() * (FMath::Lerp(InitialSpeed, CruiseSpeed, Gain) * Dt);
		Yaw += Turn;
		TurnLeft -= Turn;
	}
	OutVelocity = FRotator(0., Yaw, 0.).Vector() * FMath::Lerp(InitialSpeed, CruiseSpeed, SpeedFraction(Sample.GuidanceAge + Seconds));
	return Position;
}

bool UHALHomingBallDefinition::Validate(FString& Error) const
{
	if (!Super::Validate(Error)) { return false; }
	if (!FMath::IsWithinInclusive(InitialSpeed, 100.f, 10000.f) || !FMath::IsWithinInclusive(CruiseSpeed, InitialSpeed, 12000.f)
		|| !FMath::IsWithinInclusive(AccelerationSeconds, .1f, 15.f) || !FMath::IsWithinInclusive(FlightSeconds, .1f, 30.f)
		|| !FMath::IsWithinInclusive(InitialTurnRate, 0.f, 720.f) || !FMath::IsWithinInclusive(CruiseTurnRate, 0.f, InitialTurnRate)
		|| !FMath::IsWithinInclusive(BreakLockSpeedFraction, 0.f, 1.f) || !FMath::IsWithinInclusive(PassDistance, 50.f, 2500.f)
		|| !FMath::IsWithinInclusive(ExplosionRadius, 1.f, 5000.f) || !FMath::IsWithinInclusive(ExhaustLength, .25f, 5.f)
		|| !FMath::IsWithinInclusive(ExhaustWidth, .5f, 3.f) || !FMath::IsWithinInclusive(ExhaustGlow, 0.f, 4.f)
		|| !FMath::IsWithinInclusive(WarningScreenFraction, .015f, .12f) || !FMath::IsWithinInclusive(WarningBottomInset, 0.f, .30f)
		|| !FMath::IsWithinInclusive(WarningApproachSeconds, .2f, 5.f)
		|| !ExhaustMesh || Gameplay.Impact.Version != EHALImpactVersion::TieredV1)
	{
		Error = TEXT("Check homing ball speed and turn ranges, pass window, flight lifetime, blast, HUD, exhaust and tiered impact.");
		return false;
	}
	return true;
}

AHALHomingBall::AHALHomingBall()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	Exhaust = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CruiseExhaust"));
	Exhaust->SetupAttachment(VisualMesh);
	Exhaust->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Exhaust->SetGenerateOverlapEvents(false);
	Exhaust->SetCanEverAffectNavigation(false);
	Exhaust->SetCastShadow(false);
	Exhaust->SetVisibility(false);
}

UHALSpecialBallDefinition* AHALHomingBall::DefaultType() const
{
	return GetDefault<UHALMatchBallSettings>()->HomingBallType.LoadSynchronous();
}

const ATestVehiclePawn* AHALHomingBall::GetLockedVehicle() const
{
	return GetBallState() == EBasicBallState::Launched ? Flight.Target.Get() : nullptr;
}

FVector AHALHomingBall::GetVisualFacingDirection() const
{
	if (!HasAuthority() && BallPresentation->GetVisualMode() == EHALBallVisualMode::Flight)
	{
		return BallPresentation->GetDisplayedVelocity().GetSafeNormal2D();
	}
	if (GetBallState() == EBasicBallState::Controlled && IsValid(GetControlledBy()))
	{
		return VehicleLaunchDirection(*GetControlledBy());
	}
	if (GetBallState() == EBasicBallState::Launched)
	{
		if (HasAuthority()) { return Heading; }
		const FVector Direction = PhysicsRoot->GetPhysicsLinearVelocity().GetSafeNormal2D();
		if (Flight.Started >= 0. && !Direction.IsNearlyZero()) { return Direction; }
		if (IsValid(GetLaunchedBy())) { return VehicleLaunchDirection(*GetLaunchedBy()); }
	}
	return FVector::ZeroVector;
}

void AHALHomingBall::BeginPlay()
{
	Super::BeginPlay();
	if (const auto* Type = GetHomingType(); Type && GetNetMode() != NM_DedicatedServer)
	{
		Exhaust->SetStaticMesh(Type->ExhaustMesh);
		if (auto* Jet = Exhaust->CreateDynamicMaterialInstance(0))
		{
			Jet->SetVectorParameterValue(TEXT("CurrentColor"), Type->CurrentColor);
			Jet->SetVectorParameterValue(TEXT("CoronaColor"), Type->CoronaColor);
			Jet->SetScalarParameterValue(TEXT("Glow"), Type->Glow * Type->ExhaustGlow);
		}
		Exhaust->SetRelativeLocation(FVector(-38., 0., 0.));
		RefreshFlightVisual();
	}
}

bool AHALHomingBall::DeliverLaunch(const FHALAttackSourceSnapshot& Attack, AActor* Launcher, const FVector& Velocity, const AActor* FrameSource, double ValidatedYawOffset)
{
	const auto* Type = GetHomingType();
	if (!HasAuthority() || !IsValid(Launcher) || !Type || bConsumed) { return false; }
	const FVector Forward = VehicleLaunchDirection(*Launcher).RotateAngleAxis(ValidatedYawOffset, FVector::UpVector);
	const FVector Direction = GetBallState() == EBasicBallState::Controlled ? Forward : Velocity.GetSafeNormal2D(UE_SMALL_NUMBER, Forward);
	if (!Super::DeliverLaunch(Attack, Launcher, Direction * Type->InitialSpeed, FrameSource, 0.)) { return false; }
	Heading = Direction;
	Flight.Started = LastUpdate = ServerNow();
	Flight.Target = NearestOpponent(*Launcher, Attack);
	PreviousOffset = Flight.Target ? Flight.Target->GetActorLocation() - GetActorLocation() : FVector::ZeroVector;
	PreviousOffset.Z = 0.;
	bCrossedTarget = false;
	RefreshFlightVisual();
	PublishGuidance(GetActorLocation(), true);
	ForceNetUpdate();
	return true;
}

void AHALHomingBall::OnAuthorityBallStateChanged(EBasicBallState Previous)
{
	Super::OnAuthorityBallStateChanged(Previous);
	if (Previous == EBasicBallState::Launched && GetBallState() != Previous)
	{
		Flight = {};
		RefreshFlightVisual();
	}
}

void AHALHomingBall::DropPortalLock()
{
	if (HasAuthority() && Flight.Target)
	{
		Flight.Target = nullptr;
		PreviousOffset = FVector::ZeroVector;
		bCrossedTarget = false;
		PublishGuidance(GetActorLocation(), true);
		ForceNetUpdate();
	}
}
void AHALHomingBall::OnPortalCrossed(const FTransform& Map, const FVector& Exit)
{
	Super::OnPortalCrossed(Map,Exit);
	if (!HasAuthority() || GetBallState() != EBasicBallState::Launched) { return; }
	Heading = Map.TransformVectorNoScale(Heading);
	Flight.Target = nullptr;
	// The portal calls this hook before placing the body. Start the new segment on its exit side.
	PublishGuidance(Map.TransformPosition(GetActorLocation()), true);
	ForceNetUpdate();
}
void AHALHomingBall::UpdateFlightMovement()
{
	const auto& Type = *GetHomingType();
	const double Now = ServerNow();
	const double Age = Now - Flight.Started;
	if (Age >= Type.FlightSeconds) { Expire(); return; }
	const double Delta = Now - LastUpdate;
	if (Delta <= UE_SMALL_NUMBER) { return; }
	LastUpdate = Now;
	const float Gain = Type.SpeedFraction(Age);
	const bool bHadTarget = Flight.Target != nullptr;
	if (Flight.Target)
	{
		bool bLost = !HALSpecialBall::IsLiveOpponent(Flight.Target);
		if (!bLost)
		{
			FVector Offset = Flight.Target->GetActorLocation() - GetActorLocation();
			Offset.Z = 0.;
			const bool bAhead = FVector::DotProduct(Offset, Heading) >= 0.;
			if (bAhead) { bCrossedTarget = false; }
			else if (Gain >= Type.BreakLockSpeedFraction && FVector::DotProduct(PreviousOffset, Heading) >= 0.)
			{
				// Check the whole relative-motion segment: a fast car can cross between two samples.
				bCrossedTarget = FMath::PointDistToSegmentSquared(FVector::ZeroVector, PreviousOffset, Offset) <= FMath::Square(Type.PassDistance);
			}
			bLost = bCrossedTarget && !bAhead && Offset.SizeSquared() > PreviousOffset.SizeSquared();
			if (!bLost && !Offset.IsNearlyZero())
			{
				const double MaxTurn = FMath::Lerp(Type.InitialTurnRate, Type.CruiseTurnRate, Gain) * Delta;
				const double Yaw = Heading.Rotation().Yaw;
				Heading = FRotator(0., Yaw + FMath::Clamp(FMath::FindDeltaAngleDegrees(Yaw, Offset.Rotation().Yaw), -MaxTurn, MaxTurn), 0.).Vector();
			}
			PreviousOffset = Offset;
		}
		if (bLost) { Flight.Target = nullptr; ForceNetUpdate(); }
	}
	PhysicsRoot->SetPhysicsLinearVelocity(Heading * FMath::Lerp(Type.InitialSpeed, Type.CruiseSpeed, Gain));
	PublishGuidance(GetActorLocation(), bHadTarget && !Flight.Target);
}

void AHALHomingBall::PublishGuidance(const FVector& Position, bool bNewSegment, bool bStopped)
{
	if (GetNetMode() == NM_Standalone || Flight.Started < 0.) { return; }
	const auto& Type = *GetHomingType();
	FHALBallFlightSample Sample;
	Sample.Position = Position;
	Sample.GuidanceAge = FMath::Max(0., ServerNow() - Flight.Started);
	if (!bStopped)
	{
		Sample.Velocity = Heading * FMath::Lerp(Type.InitialSpeed, Type.CruiseSpeed, Type.SpeedFraction(Sample.GuidanceAge));
		if (Flight.Target)
		{
			const FVector ToTarget = Flight.Target->GetActorLocation() - Position;
			if (ToTarget.SizeSquared2D() > UE_SMALL_NUMBER) { Sample.RemainingTurnDegrees = FMath::FindDeltaAngleDegrees(Heading.Rotation().Yaw, ToTarget.Rotation().Yaw); }
		}
	}
	BallPresentation->PublishGuidance(Sample, bNewSegment);
}

void AHALHomingBall::PlayCue(EHALBallCue Cue, const FVector& Location, float Radius, const FVector& ContactNormal)
{
	if (HasAuthority() && GetBallState() == EBasicBallState::Launched && (Cue == EHALBallCue::Impact || Cue == EHALBallCue::Expiration))
	{
		PublishGuidance(GetActorLocation(), true, true);
	}
	Super::PlayCue(Cue, Location, Radius, ContactNormal);
}
bool AHALHomingBall::ApplyContact(AActor*, const FVector& Origin, const FVector& Normal, const FVector& Travel)
{
	const auto& Type = *GetHomingType();
	// A physics callback can precede the flight timer in the frame the lifetime ends.
	if (ServerNow() - Flight.Started >= Type.FlightSeconds)
	{
		PlayCue(EHALBallCue::Expiration, GetActorLocation(), PhysicsRoot->GetScaledSphereRadius());
	}
	else { ApplyContactBlast(Type.ExplosionRadius, Origin, Normal, Travel); }
	return true;
}

void AHALHomingBall::RefreshFlightVisual()
{
	if (GetNetMode() == NM_DedicatedServer) { return; }
	const bool bShowingFlight = !HasAuthority() && BallPresentation->GetVisualMode() == EHALBallVisualMode::Flight;
	const bool bFlying = bShowingFlight ? !BallPresentation->GetDisplayedVelocity().IsZero() : Flight.Started >= 0.;
	if (!bFlying) { HALSound::Loop(this,EHALMatchSound::MissileMotorLoop,0.f); }
	Exhaust->SetVisibility(bFlying);
	SetActorTickEnabled(bFlying);
}

void AHALHomingBall::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const auto* Type = GetHomingType();
	if (!Type) { return; }
	const double Age = Flight.Started >= 0. ? FMath::Max(0., ServerNow() - Flight.Started) : 0.;
	const float Gain = Type->SpeedFraction(Age);
	HALSound::Loop(this,EHALMatchSound::MissileMotorLoop,.62f+.38f*Gain,.78f+.68f*Gain,false,Type);
	const float Flutter = 1.f + .07f * FMath::Sin(float(Age) * 31.f);
	const float Length = Type->ExhaustLength * FMath::Lerp(.60f, 1.f, Gain);
	const float Width = Type->ExhaustWidth * FMath::Lerp(.82f, 1.f, Gain);
	Exhaust->SetRelativeScale3D(FVector(Length, Width, Width) * Flutter);
}

void AHALHomingBall::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALHomingBall, Flight);
}
