#include "HALBallPresentationComponent.h"
#include "BasicBallActor.h"
#include "HALGameFlowPermissions.h"
#include "HALHomingBall.h"
#include "HALPlayerController.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsReplicationInterface.h"

static TAutoConsoleVariable<int32> CVarBallFlightLog(TEXT("hal.BallFlightLog"),0,
	TEXT("Ball flight presentation: 0=off, 1=predictions and authoritative turns, 2=all flight samples."));

void UHALBallPresentationComponent::PublishLaunch(const FVector& Velocity)
{
	if (!Ball.IsValid() || !Ball->HasAuthority() || GetNetMode() == NM_Standalone || !Ball->SupportsBallisticPresentation()) { return; }
	FHALBallFlightSample Sample;
	Sample.Position = Ball->GetActorLocation();
	Sample.Velocity = Velocity;
	PublishFlight(Sample, true);
}

void UHALBallPresentationComponent::PublishGuidance(const FHALBallFlightSample& Sample, bool bNewSegment)
{
	if (!Ball.IsValid() || !Ball->HasAuthority() || GetNetMode() == NM_Standalone) { return; }
	if (bNewSegment || GetWorld()->GetTimeSeconds() - ReplicatedFlight.ServerSeconds >= 1. / Config.FlightSendRateHz)
	{
		PublishFlight(Sample, bNewSegment);
	}
}

void UHALBallPresentationComponent::PublishFlight(FHALBallFlightSample Sample, bool bNewSegment)
{
	const double Now = GetWorld()->GetTimeSeconds();
	Sample.Segment = ReplicatedFlight.Segment;
	if (bNewSegment)
	{
		if (++Sample.Segment == 0) { ++Sample.Segment; }
		FlightBurstEnd = Now + Config.FlightExtrapolationSeconds;
	}
	Sample.StateSequence = Ball->GetBallStateSequence();
	Sample.bFreeFlight = Ball->GetBallState() == EBasicBallState::Free;
	Sample.ServerSeconds = Now;
	ReplicatedFlight = Sample;
	PreviousFlightVelocity = Sample.Velocity;
	bObserveFastFlight = true;
	if (CVarBallFlightLog.GetValueOnGameThread() >= (bNewSegment ? 1 : 2))
	{
		UE_LOG(LogTemp,Log,TEXT("BallFlight publish %s segment=%u state=%u server=%.3f velocity=%s"),
			*Ball->GetName(),Sample.Segment,Sample.StateSequence,Now,*Sample.Velocity.ToCompactString());
	}
	if (bNewSegment)
	{
		// Legacy net drivers queue unreliable multicasts until that actor wins a replication slot.
		// An ordinary owning-connection RPC can send the turn in this server tick, including for observers.
		for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
		{
			auto* PC = Cast<AHALPlayerController>(It->Get());
			if (!PC || PC->IsLocalController() || !PC->GetNetConnection()) { continue; }
			FVector Eye; FRotator Rotation;
			PC->GetPlayerViewPoint(Eye, Rotation);
			if (Ball->IsNetRelevantFor(PC, PC->GetViewTarget(), Eye)) { PC->ClientBallFlightChange(Ball.Get(), ReplicatedFlight); }
		}
	}
	Ball->ForceNetUpdate();
}

void UHALBallPresentationComponent::SampleAuthorityFlight()
{
	if (GetNetMode() == NM_Standalone || !Ball->SupportsBallisticPresentation()) { return; }
	if (Ball->GetBallState() == EBasicBallState::Controlled)
	{
		bObserveFastFlight = false;
		PreviousFlightVelocity = FVector::ZeroVector;
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	// The explicit launch can run before Chaos has published this frame's velocities.
	if (bObserveFastFlight && ReplicatedFlight.ServerSeconds == Now && ReplicatedFlight.StateSequence == Ball->GetBallStateSequence()) { return; }
	const FVector Velocity = Ball->GetPhysicsRoot()->GetPhysicsLinearVelocity();
	// Slow rolling uses the normal Chaos updates. Wake its replication on the first push and
	// let the final correction compete for a slot even after the fast samples stop.
	if (Velocity.SizeSquared() >= FMath::Square(Config.RollingPrioritySpeed))
	{
		if (!HasMotionPriority(Now) && PreviousFlightVelocity.SizeSquared() < FMath::Square(Config.RollingPrioritySpeed))
		{ Ball->ForceNetUpdate(); }
		PrioritizeTransition(Now);
	}
	const bool bFast = Velocity.SizeSquared() >= FMath::Square(Config.FastFlightSpeed);
	const bool bTurn = (Velocity - PreviousFlightVelocity).SizeSquared() >= FMath::Square(Config.FastFlightSpeed);
	const bool bNewSegment = bTurn || (bFast && !bObserveFastFlight)
		|| (bObserveFastFlight && ReplicatedFlight.StateSequence != Ball->GetBallStateSequence());
	PreviousFlightVelocity = Velocity;
	if (bNewSegment || (bObserveFastFlight && (bFast || Now < FlightBurstEnd)
		&& Now - ReplicatedFlight.ServerSeconds >= 1. / Config.FlightSendRateHz))
	{
		FHALBallFlightSample Sample;
		Sample.Position = Ball->GetActorLocation();
		Sample.Velocity = Velocity;
		PublishFlight(Sample, bNewSegment);
	}
	else if (!bFast && Now >= FlightBurstEnd) { bObserveFastFlight = false; }
}

bool UHALBallPresentationComponent::PredictLocalShot(const APawn& Holder, uint32 Request, const FVector& Velocity)
{
	if (!Ball.IsValid() || !Visual.IsValid() || GetNetMode() != NM_Client || !Holder.IsLocallyControlled()
		|| !Ball->SupportsFlightPresentation() || Request == 0 || Velocity.ContainsNaN() || Velocity.IsNearlyZero()
		|| !Ball->IsConfigurationValid() || !HALGameFlow::Permissions(GetWorld(),&Holder).bBallControl
		|| Ball->GetBallState() != EBasicBallState::Controlled || Ball->GetControlledBy() != &Holder
		|| (PendingShot && PredictedFlight.StateSequence == Ball->GetBallStateSequence())
		|| (AcceptedFlight.Segment && int32(AcceptedFlight.StateSequence - Ball->GetBallStateSequence()) > 0)
		|| Visual->IsSimulatingPhysics() || bAuthoredAbsoluteLocation || bAuthoredAbsoluteRotation) { return false; }
	PredictedFlight = {};
	PredictedFlight.Velocity = Velocity;
	if (const auto* Missile = Cast<AHALHomingBall>(Ball.Get()))
	{
		const auto* Type = Missile->GetHomingType();
		if (!Type) { return false; }
		// Only predict leaving the local nose; the first server sample supplies the actual turn.
		PredictedFlight.GuidanceAge = 0.f;
		PredictedFlight.Velocity = FRotator(0., Holder.GetActorRotation().Yaw, 0.).Vector() * Type->InitialSpeed;
	}
	PendingShot = Request;
	PredictedHolder = &Holder;
	PredictionStart = GetWorld()->GetTimeSeconds();
	PredictedFlight.StateSequence = Ball->GetBallStateSequence();
	PredictedFlight.Position = bVisualOverride ? DisplayPose.GetLocation() : Ball->GetActorLocation();
	FlightOffset = FVector::ZeroVector;
	bReconcileFlight = false;
	if (CVarBallFlightLog.GetValueOnGameThread() > 0)
	{ UE_LOG(LogTemp,Log,TEXT("BallFlight predict %s request=%u state=%u"),*Ball->GetName(),Request,PredictedFlight.StateSequence); }
	return true;
}

void UHALBallPresentationComponent::ResolveLocalShot(uint32 Request, bool bAccepted, const FHALBallFlightSample& Sample)
{
	if (!PendingShot || Request != PendingShot) { return; }
	if (bAccepted && Sample.Segment) { ReceiveFlight(Sample); }
	else { PendingShot = 0; }
}

void UHALBallPresentationComponent::OnRep_Flight() { ReceiveFlight(ReplicatedFlight); }

void UHALBallPresentationComponent::ReceiveFlight(const FHALBallFlightSample& Sample)
{
	if (!Ball.IsValid() || !Ball->SupportsFlightPresentation() || !Sample.IsNewerThan(AcceptedFlight)
		|| Sample.IsGuided() != Ball->IsA<AHALHomingBall>()
		|| (PortalBarrier && int32(Sample.Segment - PortalBarrier) <= 0)
		|| int32(Sample.StateSequence - Ball->GetPresentationState().StateSequence) < 0) { return; }
	// Net dispatch precedes the world's game-time advance. Measuring receipt-to-draw with that
	// clock adds a whole frame of travel even when the network and display ticks are adjacent.
	const double Receipt = FPlatformTime::Seconds();
	const auto* GS = GetWorld()->GetGameState();
	const double ClockAge = GS ? GS->GetServerWorldTimeSeconds() - Sample.ServerSeconds : 0.;
	const auto* PC = GetWorld()->GetFirstPlayerController();
	const float Transit = PC && PC->PlayerState ? PC->PlayerState->GetPingInMilliseconds() * .0005f : 0.f;
	// Slow actor-property delivery can age a point even on a very low-ping LAN. Advance the
	// previous server-time estimate between receipts so that a queued point can't rewind time.
	const double BaseAge = FMath::Max(ClockAge, double(Transit));
	double Age = BaseAge;
	const double Between = Receipt - FlightReceiveTime;
	if (FlightReceiveTime >= 0. && Between < 2. * Config.FlightExtrapolationSeconds && Sample.ServerSeconds >= AcceptedFlight.ServerSeconds)
	{
		const double ServerNow = AcceptedFlight.ServerSeconds + ReceivedFlightAge + Between * GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation();
		const double ClockTolerance = 1. / Config.FlightSendRateHz + FMath::Min(GetWorld()->GetDeltaSeconds(), 1.f / 30.f);
		Age = FMath::Clamp(ServerNow - Sample.ServerSeconds, BaseAge, BaseAge + ClockTolerance);
	}
	ReceivedFlightAge = FMath::Max(0.f, float(Age));
	const bool bWasPredicting = PendingShot && int32(Sample.StateSequence - PredictedFlight.StateSequence) > 0;
	const bool bGuidanceStopped = Sample.IsGuided() && Sample.Velocity.IsZero();
	const bool bExpired = !bGuidanceStopped && ReceivedFlightAge >= Config.FlightExtrapolationSeconds;
	if (CVarBallFlightLog.GetValueOnGameThread() >= (Sample.Segment != AcceptedFlight.Segment ? 1 : 2))
	{
		UE_LOG(LogTemp,Log,TEXT("BallFlight receive %s segment=%u state=%u localState=%u server=%.3f clockAge=%.3f lead=%.3f predicted=%d"),
			*Ball->GetName(),Sample.Segment,Sample.StateSequence,Ball->GetBallStateSequence(),Sample.ServerSeconds,ClockAge,ReceivedFlightAge,bWasPredicting);
	}
	if (bWasPredicting) { PendingShot = 0; }
	// Retain ordering even for a late property, but never let it seed Chaos, resume a finished
	// segment, or reset the visual offset while handing back to physics. A missile stop is final.
	AcceptedFlight = Sample;
	FlightReceiveTime = bExpired ? -1. : Receipt;
	if (bExpired) { return; }
	bReconcileFlight = !bGuidanceStopped && (bWasPredicting || Sample.Segment == DisplayedFlightSegment);
	FlightOffset = FVector::ZeroVector;
}

FVector UHALBallPresentationComponent::ProjectFlight(const FHALBallFlightSample& Sample, float Age, const AActor* Ignore, FVector& OutVelocity, bool& bClipped) const
{
	bClipped = false;
	const float T = FMath::Clamp(Age, 0.f, Config.FlightExtrapolationSeconds);
	const auto* Body = Ball->GetPhysicsRoot();
	FVector Position = Sample.Position;
	FVector Travel;
	if (Sample.IsGuided())
	{
		const auto* Type = CastChecked<AHALHomingBall>(Ball.Get())->GetHomingType();
		OutVelocity = Sample.Velocity;
		Travel = Type ? Type->ProjectGuidance(Sample, T, OutVelocity) - Position : FVector::ZeroVector;
	}
	else
	{
		const FVector Gravity(0., 0., Ball->UsesFlightGravity() ? GetWorld()->GetGravityZ() : 0.);
		const double Drag = Body->GetLinearDamping();
		const double Decay = FMath::Exp(-Drag * T);
		const double TravelTime = Drag > UE_KINDA_SMALL_NUMBER ? (1. - Decay) / Drag : T;
		const double FallTimeSquared = Drag > UE_KINDA_SMALL_NUMBER ? (T - TravelTime) / Drag : .5 * T * T;
		OutVelocity = Sample.Velocity * Decay + Gravity * TravelTime;
		Travel = Sample.Velocity * TravelTime + Gravity * FallTimeSquared;
	}
	const auto Shape = FCollisionShape::MakeSphere(FMath::Max(1.f, Body->GetScaledSphereRadius() - 1.f));
	FCollisionQueryParams Query(SCENE_QUERY_STAT(HALBallFlightDisplay), false, Ball.Get());
	if (Ignore) { Query.AddIgnoredActor(Ignore); }
	const FCollisionResponseParams Responses(Ball->GetFlightCollisionResponses());
	// Slide along a floor and still test the remaining horizontal leg against the next wall.
	for (int32 Leg = 0; Leg < 3 && !Travel.IsNearlyZero(); ++Leg)
	{
		FHitResult Hit;
		if (!GetWorld()->SweepSingleByChannel(Hit, Position, Position + Travel, FQuat::Identity, Body->GetCollisionObjectType(), Shape, Query, Responses))
		{ Position += Travel; break; }
		const FVector Normal = Hit.Normal.GetSafeNormal();
		if (Sample.IsGuided() && (Cast<ABasicBallActor>(Hit.GetActor()) || Normal.Z > UE_INV_SQRT_2))
		{
			Query.AddIgnoredComponent(Hit.GetComponent());
			continue;
		}
		if (Hit.bStartPenetrating && (Travel | Normal) >= 0. && Hit.GetComponent())
		{
			// A just-bounced ball may still overlap that face. Keep testing other obstacles on its way out.
			Query.AddIgnoredComponent(Hit.GetComponent());
			continue;
		}
		// Horizontal deck contacts still allow tangential corrections. A wall, car or slope
		// must cancel the offset so the displayed ball cannot follow the old path through it.
		bClipped |= Normal.Z < .999;
		Position = Hit.Location + Normal * (Hit.bStartPenetrating ? Hit.PenetrationDepth + .5 : .5);
		if (Sample.IsGuided()) { break; } // Hold at the surface pending the authoritative impact cue.
		Travel = FVector::VectorPlaneProject(Travel * (1.f - Hit.Time), Normal);
		OutVelocity -= FMath::Min(0., OutVelocity | Normal) * Normal;
	}
	return Position;
}

bool UHALBallPresentationComponent::UpdateFlight(float DeltaTime, const FTransform& PhysicsPose)
{
	if (!Ball->SupportsFlightPresentation() || Visual->IsSimulatingPhysics() || bAuthoredAbsoluteLocation || bAuthoredAbsoluteRotation) { return false; }
	const double Now = GetWorld()->GetTimeSeconds();
	const auto& View = Ball->GetPresentationState();
	const uint32 State = View.StateSequence;
	const bool bHeld = View.State == EBasicBallState::Controlled;
	bool bClipped = false;
	if (PendingShot)
	{
		const bool bSamePossession = bHeld && PredictedHolder.IsValid() && View.Holder == PredictedHolder.Get()
			&& State == PredictedFlight.StateSequence;
		const bool bReleased = View.State == EBasicBallState::Launched && State - PredictedFlight.StateSequence == 1;
		const float Age = Now - PredictionStart;
		if ((bSamePossession || bReleased) && Age < Config.FlightExtrapolationSeconds)
		{
			DisplayPose = PhysicsPose;
			DisplayPose.SetLocation(ProjectFlight(PredictedFlight, Age, PredictedHolder.Get(), DisplayVelocity, bClipped));
			SetMode(EHALBallVisualMode::Flight);
			return true;
		}
		PendingShot = 0;
	}
	if (!AcceptedFlight.Segment || FlightReceiveTime < 0.
		|| int32(AcceptedFlight.StateSequence - State) < 0 || (bHeld && State == AcceptedFlight.StateSequence)) { return false; }
	const float Elapsed = (FPlatformTime::Seconds() - FlightReceiveTime) * GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation();
	const bool bGuidanceStopped = AcceptedFlight.IsGuided() && AcceptedFlight.Velocity.IsZero();
	const float Age = ReceivedFlightAge + Elapsed;
	// Projection and expiry must use the same origin, including time spent in transit.
	if (!bGuidanceStopped && Age >= Config.FlightExtrapolationSeconds) { return false; }
	const AActor* Ignore = bHeld ? View.Holder.Get() : (AcceptedFlight.IsGuided() ? View.LastLauncherPawn.Get() : nullptr);
	const bool bEndExhaust = bGuidanceStopped && Mode == EHALBallVisualMode::Flight && !DisplayVelocity.IsZero();
	const FVector Target = ProjectFlight(AcceptedFlight, Age, Ignore, DisplayVelocity, bClipped);
	if (bEndExhaust) { CastChecked<AHALHomingBall>(Ball.Get())->RefreshFlightVisual(); }
	auto* Body = Ball->GetPhysicsRoot();
	if (!AcceptedFlight.IsGuided() && !Ball->HasAuthority() && State == AcceptedFlight.StateSequence && !bHeld && SeededSegment != AcceptedFlight.Segment && Body->IsSimulatingPhysics())
	{
		SeededSegment = AcceptedFlight.Segment;
		// Seed the simulated proxy once per confirmed turn. Periodic samples only steer the mesh.
		if (FVector::DistSquared(PhysicsPose.GetLocation(), Target) > FMath::Square(Body->GetScaledSphereRadius())
			|| (Body->GetPhysicsLinearVelocity() - DisplayVelocity).SizeSquared() > FMath::Square(Config.FastFlightSpeed))
		{
			if (auto* Scene = GetWorld()->GetPhysicsScene())
			{
				if (auto* Replication = Scene->GetPhysicsReplication()) { Replication->RemoveReplicatedTarget(Body); }
			}
			Body->SetWorldLocation(Target, false, nullptr, ETeleportType::TeleportPhysics);
			Body->SetPhysicsLinearVelocity(DisplayVelocity);
		}
	}
	if (bClipped) { FlightOffset = FVector::ZeroVector; }
	else if (bReconcileFlight)
	{
		// A new sample may recover the same flight during or just after handoff. Physics
		// already includes this frame's motion when no visual override is active.
		const FVector Offset = DisplayPose.GetLocation() + DisplayVelocity * (bVisualOverride ? DeltaTime : 0.f) - Target;
		const FVector Direction = DisplayVelocity.GetSafeNormal();
		const double Along = Offset | Direction;
		const double MaxLead = DisplayVelocity.Size() * Config.FlightExtrapolationSeconds;
		FlightOffset = (Offset - Along * Direction).GetClampedToMaxSize(.5f * Body->GetScaledSphereRadius())
			+ Direction * FMath::Clamp(Along, -MaxLead, MaxLead);
	}
	if (!AcceptedFlight.IsGuided() && FMath::IsNearlyZero(DisplayVelocity.Z)) { FlightOffset.Z = 0.; }
	DisplayedFlightSegment = AcceptedFlight.Segment;
	bReconcileFlight = false;
	// Reconcile a small lead along an unchanged flight without reversing a still-forward ball.
	const FVector Correction = FlightOffset * (1.f - FMath::Exp(-DeltaTime * Config.FlightSendRateHz));
	const double MaxCorrection = FMath::Max(double(Body->GetScaledSphereRadius()), .75 * DisplayVelocity.Size()) * DeltaTime;
	FlightOffset -= Correction.GetClampedToMaxSize(MaxCorrection);
	if (!bGuidanceStopped || !bVisualOverride) { DisplayPose = PhysicsPose; }
	DisplayPose.SetLocation(Target + FlightOffset);
	SetMode(EHALBallVisualMode::Flight);
	return true;
}

void UHALBallPresentationComponent::ResetPortalDisplay(uint32 LastEntrySegment, uint32 EntryCaptureSequence)
{
	if (EntryCaptureSequence && (!LastPortalCaptureSequence || int32(EntryCaptureSequence - LastPortalCaptureSequence) > 0))
	{ LastPortalCaptureSequence = EntryCaptureSequence; }
	if (LastEntrySegment && (!PortalBarrier || int32(LastEntrySegment - PortalBarrier) > 0)) { PortalBarrier = LastEntrySegment; }
	PendingShot = 0;
	bObserveFastFlight = false;
	PreviousFlightVelocity = FVector::ZeroVector;
	FlightBurstEnd = -1.;
	if (!AcceptedFlight.Segment || int32(AcceptedFlight.Segment - PortalBarrier) <= 0)
	{
		FlightReceiveTime = -1.;
		FlightOffset = FVector::ZeroVector;
		RestoreVisual();
	}
	else { SeededSegment = 0; } // Exit-side update won the cross-actor packet race.
}

FVector UHALBallPresentationComponent::GetDisplayedVelocity() const
{
	return Mode == EHALBallVisualMode::Flight ? DisplayVelocity : (Ball.IsValid() ? Ball->GetVelocity() : FVector::ZeroVector);
}
