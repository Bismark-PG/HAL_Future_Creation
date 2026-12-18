#include "HALBallPresentationComponent.h"
#include "BasicBallActor.h"
#include "HALHomingBall.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "PBDRigidsSolver.h"
#include "Chaos/SimCallbackObject.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

static TAutoConsoleVariable<int32> CVarBallRelativeVisual(TEXT("hal.BallRelativeVisual"),1,TEXT("Client held-ball relative mesh presentation: 0=legacy PI, 1=enabled."));
static TAutoConsoleVariable<int32> CVarBallPresentationLog(TEXT("hal.BallPresentationLog"),0,TEXT("Ball presentation mode changes and once-per-second sample diagnostics."));

namespace
{
	struct FBallPoseOutput : Chaos::FSimCallbackOutput
	{
		FVector Position=FVector::ZeroVector, Linear=FVector::ZeroVector, Angular=FVector::ZeroVector;
		FQuat Rotation=FQuat::Identity;
		int32 Frame=INDEX_NONE;
		void Reset() { Frame=INDEX_NONE; }
	};
}

/** No UObject/GT transform access in this callback. Both poses are from the same solved step. */
class FHALBallPoseCapture : public Chaos::TSimCallbackObject<Chaos::FSimCallbackNoInput,FBallPoseOutput,
	Chaos::ESimCallbackOptions::PostSolve | Chaos::ESimCallbackOptions::ParticleUnregister>
{
public:
	TAtomic<bool> bActive{false};
	Chaos::FSingleParticlePhysicsProxy* BallProxy=nullptr;
	Chaos::FSingleParticlePhysicsProxy* HolderProxy=nullptr;
	// Chaos calls PreSimulate for registered simulation callbacks even when the
	// only requested extension hook is PostSolve. The base implementation asserts.
	virtual void OnPreSimulate_Internal() override {}
	virtual void OnParticleUnregistered_Internal(TArray<TTuple<Chaos::FUniqueIdx, Chaos::FSingleParticlePhysicsProxy*>>& Removed) override
	{
		if (!bActive.Load()) { return; }
		for (const auto& Particle : Removed)
		{
			const auto* RemovedProxy = Particle.Get<1>();
			if (RemovedProxy == BallProxy || RemovedProxy == HolderProxy) { bActive.Store(false); return; }
		}
	}
	virtual void OnPostSolve_Internal() override
	{
		if (!bActive.Load() || !BallProxy || !HolderProxy) { return; }
		const auto* B=BallProxy->GetHandle_LowLevel(); const auto* H=HolderProxy->GetHandle_LowLevel();
		if (!B || !H) { return; }
		const auto* BR=B->CastToRigidParticle(); const auto* HR=H->CastToRigidParticle();
		if (!BR || !HR) { return; }
		const FVector Offset=BR->GetP()-HR->GetP(); const FQuat Inverse=HR->GetQ().Inverse();
		auto& Out=GetProducerOutputData_Internal(); Out.Frame=static_cast<Chaos::FPBDRigidsSolver*>(GetSolver())->GetCurrentFrame();
		Out.Position=Inverse.RotateVector(Offset); Out.Rotation=(Inverse*BR->GetQ()).GetNormalized();
		Out.Linear=Inverse.RotateVector(BR->GetV()-HR->GetV()-FVector::CrossProduct(HR->GetW(),Offset));
		Out.Angular=Inverse.RotateVector(BR->GetW()-HR->GetW());
	}
};

UHALBallPresentationComponent::UHALBallPresentationComponent()
{
	SetIsReplicatedByDefault(true);
	bAutoActivate=true;
	PrimaryComponentTick.bCanEverTick=true; PrimaryComponentTick.TickGroup=TG_PostPhysics;
}

void UHALBallPresentationComponent::Configure(const FHALBallPresentationConfig& InConfig)
{
	FString Error;
	Config=InConfig;
	if (!Config.Validate(Error))
	{ Config={}; Config.bEnabled=false; UE_LOG(LogTemp,Warning,TEXT("%s: %s Using existing ball PI display."),*GetNameSafe(GetOwner()),*Error); }
	if (HasBegunPlay()) { NotifyStateChanged(); }
}

void UHALBallPresentationComponent::BeginPlay()
{
	Super::BeginPlay(); Ball=Cast<ABasicBallActor>(GetOwner());
	if (!Ball.IsValid()) { SetComponentTickEnabled(false); return; }
	Visual=Ball->GetVisualMesh();
	if (Visual.IsValid())
	{
		AuthoredVisual=Visual->GetRelativeTransform();
		bAuthoredAbsoluteLocation=Visual->IsUsingAbsoluteLocation(); bAuthoredAbsoluteRotation=Visual->IsUsingAbsoluteRotation();
	}
	DisplayPose=FTransform(Ball->GetActorQuat(),Ball->GetActorLocation());
	NotifyStateChanged();
	if (!GetOwner()->HasAuthority()) { OnRep_Flight(); }
}

void UHALBallPresentationComponent::EndPlay(const EEndPlayReason::Type Reason)
{ StopCapture(); RestoreVisual(); Super::EndPlay(Reason); }
void UHALBallPresentationComponent::OnUnregister()
{ StopCapture(); RestoreVisual(); Super::OnUnregister(); }

void UHALBallPresentationComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UHALBallPresentationComponent,ReplicatedPose);
	DOREPLIFETIME(UHALBallPresentationComponent,ReplicatedFlight);
}

void UHALBallPresentationComponent::NotifyStateChanged()
{
	if (!HasBegunPlay() || !Ball.IsValid() || !GetOwner()->HasAuthority()) { return; }
	if (ReplicatedFlight.IsGuided() && Ball->GetBallState() != EBasicBallState::Launched) { bObserveFastFlight = false; }
	if (Ball->GetBallState()!=EBasicBallState::Controlled || !Config.bEnabled
		|| CaptureSequence!=Ball->GetBallStateSequence() || CaptureHolder.Get()!=Ball->GetControlledBy())
	{ StopCapture(); ReplicatedPose={}; LastPublishSeconds=-1; }
	if (Ball->GetBallState()==EBasicBallState::Controlled && Config.bEnabled) { StartCapture(); }
}

void UHALBallPresentationComponent::StartCapture()
{
	if (Capture || !Ball.IsValid() || !IsValid(Ball->GetControlledBy())) { return; }
	auto* HolderBody=Cast<UPrimitiveComponent>(Ball->GetControlledBy()->GetRootComponent());
	auto* B=Ball->GetPhysicsRoot()->GetBodyInstance(); auto* H=HolderBody ? HolderBody->GetBodyInstance() : nullptr;
	if (!B || !H || !GetWorld()->GetPhysicsScene()) { return; }
	const auto BP=B->GetPhysicsActor(); const auto HP=H->GetPhysicsActor();
	if (!BP || !HP) { return; }
	CaptureHolder=Ball->GetControlledBy(); CaptureSequence=Ball->GetBallStateSequence();
	CaptureSolver=GetWorld()->GetPhysicsScene()->GetSolver();
	Capture=CaptureSolver->CreateAndRegisterSimCallbackObject_External<FHALBallPoseCapture>();
	Capture->BallProxy=BP; Capture->HolderProxy=HP; Capture->bActive.Store(true);
}

void UHALBallPresentationComponent::StopCapture()
{
	if (Capture)
	{
		// A contact can release a ball inside Chaos EndFrame. Waiting for that task here
		// deadlocks the game thread. Chaos retires the callback in solver order and the
		// particle-unregister hook revokes reads before either physics proxy is deleted.
		Capture->bActive.Store(false);
		CaptureSolver->UnregisterAndFreeSimCallbackObject_External(Capture);
		Capture=nullptr; CaptureSolver=nullptr;
	}
	CaptureHolder.Reset(); CaptureSequence=0; bSentCaptureMotion=false;
}

void UHALBallPresentationComponent::PollCapture()
{
	if (!Capture) { return; }
	FBallPoseOutput Latest; bool bFound=false;
	while (auto Out=Capture->PopFutureOutputData_External()) { Latest=*Out; bFound=true; }
	const float Now=GetWorld()->GetTimeSeconds();
	if (!bFound || !CaptureHolder.IsValid()) { return; }
	const bool bFirstMotion = !bSentCaptureMotion && Ball->GetPresentationState().CaptureStart.IsValid()
		&& !Latest.Linear.IsNearlyZero(1.);
	if (!bFirstMotion && LastPublishSeconds>=0 && Now-LastPublishSeconds<1.f/Config.SendRateHz) { return; }
	FHALBallRelativePose Next; Next.Holder=CaptureHolder.Get(); Next.StateSequence=CaptureSequence;
	Next.PhysicsFrame=Latest.Frame; Next.ServerPublishSeconds=Now; Next.Position=Latest.Position; Next.Rotation=Latest.Rotation;
	Next.LinearVelocity=Latest.Linear; Next.AngularVelocity=Latest.Angular;
	if (!Next.IsValid(Config.MaximumRelativeDistance) || !Next.IsNewerThan(ReplicatedPose)) { return; }
	ReplicatedPose=Next; LastPublishSeconds=Now; ++PublishedCount; GetOwner()->ForceNetUpdate();
	if (bFirstMotion)
	{
		bSentCaptureMotion = true;
		Ball->SendConfirmedCapture(&Next);
	}
}

void UHALBallPresentationComponent::OnRep_RelativePose()
{
	ReceiveRelativePose(ReplicatedPose);
}

void UHALBallPresentationComponent::ReceiveRelativePose(const FHALBallRelativePose& Sample)
{
	if (Sample.IsValid(Config.MaximumRelativeDistance) && Sample.IsNewerThan(AcceptedPose))
	{
		AcceptedPose = Sample;
		LastReceiveSeconds = GetWorld()->GetTimeSeconds();
		++ReceivedCount;
	}
}

void UHALBallPresentationComponent::SetMode(EHALBallVisualMode Next)
{
	if (Next == Mode) { return; }
	if (CVarBallPresentationLog.GetValueOnGameThread()>0)
	{ UE_LOG(LogTemp,Log,TEXT("Ball presentation: %s Mode=%d->%d Seq=%u Frame=%d Age=%.3f Samples=%u RelativeFrames=%u"),
		*GetNameSafe(GetOwner()),int32(Mode),int32(Next),AcceptedPose.StateSequence,AcceptedPose.PhysicsFrame,SampleAge,ReceivedCount,RelativeFrames); }
	const bool bFlightChanged = Next == EHALBallVisualMode::Flight || Mode == EHALBallVisualMode::Flight;
	Mode=Next;
	if (bFlightChanged)
	{
		if (auto* Missile = Cast<AHALHomingBall>(Ball.Get())) { Missile->RefreshFlightVisual(); }
	}
}

void UHALBallPresentationComponent::RestoreVisual()
{
	if (bVisualOverride && Visual.IsValid())
	{
		Visual->SetAbsolute(bAuthoredAbsoluteLocation,bAuthoredAbsoluteRotation,Visual->IsUsingAbsoluteScale());
		Visual->SetRelativeTransform(AuthoredVisual);
	}
	else if (bHadVisualFacing && Visual.IsValid())
	{
		Visual->SetRelativeRotation(AuthoredVisual.GetRotation());
	}
	bHadVisualFacing = false;
	CaptureCorrectionRemaining = -1.f;
	bVisualOverride=false; DisplayHolder.Reset(); DisplaySequence=0; SetMode(EHALBallVisualMode::Physics);
}

void UHALBallPresentationComponent::BlendRelativeSample(const FTransform& HolderPose, bool bContinuingPossession, float DeltaTime, float CaptureAge)
{
	FTransform Target = HALBallPresentation::Extrapolate(AcceptedPose, SampleAge, Config.MaximumExtrapolationSeconds);
	Target.SetLocation(Target.GetLocation().GetClampedToMaxSize(Config.MaximumRelativeDistance));
	if (!bContinuingPossession || Mode == EHALBallVisualMode::RelativeHold)
	{
		// On recovery the start point turns with the car throughout the blend, even during a fast drift.
		EntryStartRelative = bContinuingPossession ? RelativePose : DisplayPose.GetRelativeTransform(HolderPose);
		EntryAge = 0.f;
		DisplayHolder = AcceptedPose.Holder;
		DisplaySequence = AcceptedPose.StateSequence;
	}

	if (CaptureAge >= 0.f && (!bContinuingPossession
		|| (Mode != EHALBallVisualMode::RelativeHold && CaptureAge <= Config.HandoffSeconds)))
	{
		// The constraint already eased into this sample on the Host. Replaying the local handoff would ease it twice.
		const auto& Start = Ball->GetPresentationState().CaptureStart;
		const double ToSample = AcceptedPose.ServerPublishSeconds - Start.ServerSeconds;
		const double Alpha = ToSample > UE_SMALL_NUMBER ? FMath::Clamp(CaptureAge / ToSample, 0., 1.) : 1.;
		const FVector From = HolderPose.InverseTransformPositionNoScale(Start.Position);
		RelativePose = Target;
		RelativePose.SetLocation(FMath::Lerp(From, Target.GetLocation(), Alpha));
		EntryAge = Config.HandoffSeconds;
		return;
	}

	if (EntryAge < Config.HandoffSeconds)
	{
		const float Alpha = FMath::SmoothStep(0.f, Config.HandoffSeconds, EntryAge);
		RelativePose = HALBallPresentation::Blend(EntryStartRelative, Target, Alpha);
		EntryAge += DeltaTime;
	}
	else
	{
		const float Alpha = Config.RelativeBlendSeconds > 0.f ? 1.f - FMath::Exp(-DeltaTime / Config.RelativeBlendSeconds) : 1.f;
		RelativePose = HALBallPresentation::Blend(RelativePose, Target, Alpha);
	}
}

void UHALBallPresentationComponent::BridgeCapturePosition(const FVector& Previous, const FVector& TargetVelocity, bool bNewTarget, float DeltaTime)
{
	// An on-time relative sample may be meters away in the proxy car's older coordinate frame.
	// Cross that gap in world space, even if another holder supersedes this one in the meantime.
	const FVector Delta = DisplayPose.GetLocation() - Previous;
	if (bNewTarget)
	{
		CaptureCorrectionRemaining = Delta.SizeSquared() > FMath::Square(Ball->GetPhysicsRoot()->GetScaledSphereRadius())
			? Config.HandoffSeconds : 0.f;
	}
	if (CaptureCorrectionRemaining < 0.f) { return; }

	const float Alpha = DeltaTime / FMath::Max(DeltaTime, CaptureCorrectionRemaining);
	CaptureCorrectionRemaining = FMath::Max(0.f, CaptureCorrectionRemaining - DeltaTime);
	// Only add the speed at which the target moves away. An approaching proxy already helps close the gap.
	const double AwaySpeed = FMath::Max(0., FVector::DotProduct(TargetVelocity, Delta.GetSafeNormal()));
	const double Step = (Config.CaptureCorrectionSpeed + AwaySpeed) * DeltaTime;
	if (Alpha >= 1.f && Delta.SizeSquared() <= FMath::Square(Step))
	{
		CaptureCorrectionRemaining = -1.f;
		return;
	}
	DisplayPose.SetLocation(Previous + (Delta * Alpha).GetClampedToMaxSize(Step));
}

void UHALBallPresentationComponent::UpdateClient(float DeltaTime)
{
	if (!Ball.IsValid() || !Visual.IsValid() || !FMath::IsFinite(DeltaTime) || DeltaTime<=0) { return; }
	// RepNotify can precede holder NetGUID resolution or the ball's own state notification.
	OnRep_RelativePose();
	const float Now=GetWorld()->GetTimeSeconds();
	float ServerNow=Now;
	if (const auto* GS=GetWorld()->GetGameState()) { ServerNow=GS->GetServerWorldTimeSeconds(); }
	SampleAge=FMath::Max(0.f,ServerNow-AcceptedPose.ServerPublishSeconds);
	const auto& View = Ball->GetPresentationState();
	AActor* Holder=View.Holder;
	const bool bShowHeld=Config.bEnabled && CVarBallRelativeVisual.GetValueOnGameThread()>0
		&& View.State==EBasicBallState::Controlled && IsValid(Holder)
		&& !HasFlightAfter(View.StateSequence)
		&& !Visual->IsSimulatingPhysics() && !bAuthoredAbsoluteLocation && !bAuthoredAbsoluteRotation;
	// The entrance's world position no longer describes a ball that crossed with its holder.
	const bool bAfterPortal = !LastPortalCaptureSequence || int32(View.StateSequence - LastPortalCaptureSequence) > 0;
	const float CaptureAge = bShowHeld && bAfterPortal ? Ball->GetCaptureAge() : -1.f;
	const bool bMatchingSample = bShowHeld && AcceptedPose.Holder == Holder && AcceptedPose.StateSequence == View.StateSequence
		&& AcceptedPose.IsValid(Config.MaximumRelativeDistance) && LastReceiveSeconds >= 0;
	if (bMatchingSample && CaptureAge >= 0.f)
	{
		const double SinceStart = AcceptedPose.ServerPublishSeconds - View.CaptureStart.ServerSeconds;
		SampleAge = FMath::Max(SampleAge, float(CaptureAge - SinceStart));
	}
	const bool bContinuingPossession = (Mode == EHALBallVisualMode::Relative || Mode == EHALBallVisualMode::RelativeHold)
		&& DisplayHolder.Get() == Holder && DisplaySequence == View.StateSequence;
	const float Age = FMath::Max(SampleAge, Now - LastReceiveSeconds);
	const bool bFresh = Age <= Config.StaleSeconds;
	const bool bCanHold = bContinuingPossession && Age <= 2.f * Config.StaleSeconds;
	const FTransform PhysicsPose(Ball->GetActorQuat(),Ball->GetActorLocation());
	if (!bVisualOverride) { DisplayPose=PhysicsPose; }
	const FVector Previous = DisplayPose.GetLocation();
	const EHALBallVisualMode PreviousMode = Mode;
	if (UpdateFlight(DeltaTime,PhysicsPose))
	{
		// An impact may produce one frame of fast free flight between two grips. Do not snap
		// to the newly seeded physics root, or smooth a real shot, a prediction or a portal exit.
		const bool bFromGrip = PreviousMode == EHALBallVisualMode::Relative || PreviousMode == EHALBallVisualMode::RelativeHold
			|| PreviousMode == EHALBallVisualMode::Capture || PreviousMode == EHALBallVisualMode::Handoff;
		if (!PendingShot && AcceptedFlight.bFreeFlight && !AcceptedFlight.IsGuided()
			&& (bFromGrip || (PreviousMode == EHALBallVisualMode::Flight && CaptureCorrectionRemaining >= 0.f)))
		{
			BridgeCapturePosition(Previous, DisplayVelocity, bFromGrip, DeltaTime);
		}
		else { CaptureCorrectionRemaining = -1.f; }
		// The confirmed turn may just have seeded the proxy, so record its post-seed pose.
		HandoffStart = FTransform(Ball->GetActorQuat(), Ball->GetActorLocation());
		ApplyDisplayPose();
		return;
	}
	if (bMatchingSample && (bFresh || bCanHold))
	{
		const FTransform HolderPose(Holder->GetActorQuat(), Holder->GetActorLocation());
		if (bFresh)
		{
			BlendRelativeSample(HolderPose, bContinuingPossession, DeltaTime, CaptureAge);
		}
		DisplayPose = HALBallPresentation::Compose(HolderPose, RelativePose);
		const bool bEnteringGrip = !bContinuingPossession || (Mode != EHALBallVisualMode::RelativeHold
			&& (CaptureCorrectionRemaining >= 0.f || CaptureAge <= Config.HandoffSeconds));
		if (CaptureAge >= 0.f && bFresh && bEnteringGrip)
		{
			BridgeCapturePosition(Previous, Holder->GetVelocity(), !bContinuingPossession || CaptureCorrectionRemaining < 0.f, DeltaTime);
		}
		else { CaptureCorrectionRemaining = -1.f; }
		++RelativeFrames;
		SetMode(bFresh ? EHALBallVisualMode::Relative : EHALBallVisualMode::RelativeHold);
	}
	else if (!bMatchingSample && CaptureAge >= 0.f && CaptureAge <= Config.StaleSeconds)
	{
		// Confirmed grip, but the first PostSolve sample can arrive on a later replication update.
		// Keep projection short. If samples are lost, smoothly rejoin the existing PI display.
		const FVector Start = View.CaptureStart.PositionAt(CaptureAge, Config.MaximumExtrapolationSeconds);
		const float Weight = 1.f - FMath::SmoothStep(Config.MaximumExtrapolationSeconds,
			Config.MaximumExtrapolationSeconds + Config.HandoffSeconds, CaptureAge);
		DisplayPose = PhysicsPose;
		DisplayPose.SetLocation(FMath::Lerp(PhysicsPose.GetLocation(), Start, Weight));
		const bool bStartChanged = Mode != EHALBallVisualMode::Capture || DisplaySequence != View.StateSequence;
		BridgeCapturePosition(Previous, View.CaptureStart.Velocity, bStartChanged || CaptureCorrectionRemaining < 0.f, DeltaTime);
		DisplaySequence = View.StateSequence;
		SetMode(EHALBallVisualMode::Capture);
	}
	else if (Mode == EHALBallVisualMode::Flight || Mode == EHALBallVisualMode::FlightHandoff)
	{
		if (Mode == EHALBallVisualMode::Flight)
		{
			// Include the physics step on the first frame of the handoff. Using the current
			// root for both ends would pin the mesh for one frame every time samples expire.
			const FVector Travel = PhysicsPose.GetLocation() - HandoffStart.GetLocation();
			const FVector Step = Travel.GetClampedToMaxSize(DisplayVelocity.Size() * DeltaTime);
			FlightOffset = DisplayPose.GetLocation() + Step - PhysicsPose.GetLocation();
			HandoffAge = 0.f;
			SetMode(EHALBallVisualMode::FlightHandoff);
		}
		HandoffAge += DeltaTime;
		if (HandoffAge >= Config.HandoffSeconds) { RestoreVisual(); DisplayPose=PhysicsPose; return; }
		DisplayPose = PhysicsPose;
		DisplayPose.AddToTranslation(FlightOffset * (1.f - FMath::SmoothStep(0.f, Config.HandoffSeconds, HandoffAge)));
	}
	else if (bVisualOverride)
	{
		if (Mode!=EHALBallVisualMode::Handoff) { HandoffStart=DisplayPose; HandoffAge=0; SetMode(EHALBallVisualMode::Handoff); }
		else { HandoffAge += DeltaTime; }
		if (HandoffAge >= Config.HandoffSeconds) { RestoreVisual(); DisplayPose=PhysicsPose; return; }
		DisplayPose=HALBallPresentation::Blend(HandoffStart,PhysicsPose,FMath::SmoothStep(0.f,Config.HandoffSeconds,HandoffAge));
	}
	else { return; }
	ApplyDisplayPose();
}

void UHALBallPresentationComponent::ApplyDisplayPose()
{
	if (!bVisualOverride) { Visual->SetAbsolute(true,true,Visual->IsUsingAbsoluteScale()); bVisualOverride=true; }
	const FTransform MeshPose=AuthoredVisual*FTransform(DisplayPose.GetRotation(),DisplayPose.GetLocation(),Ball->GetPhysicsRoot()->GetComponentScale());
	Visual->SetWorldLocationAndRotation(MeshPose.GetLocation(),MeshPose.GetRotation());
}

void UHALBallPresentationComponent::ApplyVisualFacing()
{
	if (!Visual.IsValid() || GetNetMode() == NM_DedicatedServer) { return; }
	const FVector Direction = Ball->GetVisualFacingDirection();
	if (!Direction.IsNearlyZero())
	{
		const FQuat Facing = Direction.ToOrientationQuat();
		// Start a subsequent drop handoff at the orientation the client actually saw.
		if (bVisualOverride) { DisplayPose.SetRotation(Facing); }
		Visual->SetWorldRotation(Facing * AuthoredVisual.GetRotation());
		bHadVisualFacing = true;
	}
	else if (bHadVisualFacing)
	{
		// The client handoff already supplied the mesh rotation if it still owns the world pose.
		if (!bVisualOverride) { Visual->SetRelativeRotation(AuthoredVisual.GetRotation()); }
		bHadVisualFacing = false;
	}
}

void UHALBallPresentationComponent::TickComponent(float DeltaTime,ELevelTick TickType,FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime,TickType,TickFunction);
	if (!Ball.IsValid()) { return; }
	if (GetOwner()->HasAuthority()) { NotifyStateChanged(); PollCapture(); SampleAuthorityFlight(); }
	else { UpdateClient(DeltaTime); }
	ApplyVisualFacing();
	LogAge+=DeltaTime;
	if (CVarBallPresentationLog.GetValueOnGameThread()>0 && LogAge>=1 && Ball->GetBallState()==EBasicBallState::Controlled)
	{
		LogAge=0; UE_LOG(LogTemp,Log,TEXT("Ball presentation sample: %s Authority=%d Seq=%u Frame=%d Published=%u Received=%u Mode=%d Age=%.3f"),
			*GetNameSafe(GetOwner()),GetOwner()->HasAuthority(),Ball->GetBallStateSequence(),GetOwner()->HasAuthority() ? ReplicatedPose.PhysicsFrame : AcceptedPose.PhysicsFrame,
			PublishedCount,ReceivedCount,int32(Mode),SampleAge);
	}
}
