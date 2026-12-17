#include "VehicleRecoveryComponent.h"
#include "HALMatchAudio.h"
#include "HALRecoveryPromptWidget.h"
#include "HALHookComponent.h"
#include "HALGameFlowPermissions.h"
#include "HALAbilitySystemComponent.h"
#include "ArcadeVehicleMovementComponent.h"
#include "VehicleStabilityRules.h"
#include "BallControlComponent.h"
#include "HALCombatTypes.h"
#include "HALImpactReceiverComponent.h"
#include "HALImpactSourceComponent.h"
#include "HALMatchGameState.h"
#include "HALMatchBallLifecycle.h"
#include "HALArenaEffectGenerator.h"
#include "HALArenaPortal.h"
#include "Components/BoxComponent.h"
#include "EngineUtils.h"
#include "HALVehicleTestGameMode.h"
#include "VehicleHealthComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

static TAutoConsoleVariable<int32> CVarHALRecoveryLog(TEXT("hal.VehicleRecoveryLog"),0,
	TEXT("Vehicle recovery authority phase transitions: 0=off, 1=on."));

UVehicleRecoveryComponent::UVehicleRecoveryComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}
void UVehicleRecoveryComponent::BeginPlay()
{
	Super::BeginPlay();
	auto* Shared = GetWorld()->GetSubsystem<UVehicleStabilitySubsystem>();
	if (Shared && Shared->InitializeRules())
	{
		Rules = Shared->GetRecoveryRules();
		bRulesReady = Rules.bEnabled;
	}
	if (!GetOwner()->HasAuthority()) { return; }
	if (const auto* Arena = GetDefault<UHALMatchBallSettings>()->FindArena(*GetWorld())) { ConfigureFloorRescue(*Arena); }
	if (!bRulesReady && FallDepth<=0.f) { return; }
	LastPhysicsTime = LastUpdateTime = GetWorld()->GetTimeSeconds();
	GetWorld()->GetTimerManager().SetTimer(Timer,this,&ThisClass::UpdateRecovery,.05f,true);
}
void UVehicleRecoveryComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Prompt) { Prompt->RemoveFromParent(); Prompt = nullptr; }
	// GC can finish a component after its world has already been torn down.
	if (UWorld* World = GetWorld()) { World->GetTimerManager().ClearTimer(Timer); }
	else { Timer.Invalidate(); }
	Super::EndPlay(Reason);
}
void UVehicleRecoveryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UVehicleRecoveryComponent,Status);
}

float UVehicleRecoveryComponent::GetDisplayProgress() const
{
	if (IsExecuting()) { return 1; }
	return FMath::Min(1.f, Status.HoldProgress + float(PendingDisplayPresses.Num()) / Rules.RequiredPresses);
}

void UVehicleRecoveryComponent::PressRecovery()
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (!bRulesReady || !Pawn || !Pawn->IsLocallyControlled() || !HALGameFlow::Permissions(GetWorld(),Pawn).bRecovery) { return; }
	if (IsExecuting() || Status.Phase == EVehicleRecoveryPhase::Cooldown) { return; }
	// The owner may already see a valid overturned pose before its first status packet arrives.
	const auto* Movement = Pawn->FindComponentByClass<UArcadeVehicleMovementComponent>();
	const auto Sample = Movement ? Movement->GetStabilityObservation() : FVehicleStabilityObservation();
	const bool bPredict = Movement && !UHALAbilitySystemComponent::IsActorStunned(Pawn)
		&& !UHALHookComponent::BlocksActionsOn(Pawn)
		&& HALVehicleRecovery::EvaluateWindow(Rules,Sample,Movement->PredictRecoveryLanding(Sample)).CanPress();
	if (int32(Status.AcknowledgedPress - LocalPressId) > 0) { LocalPressId = Status.AcknowledgedPress; }
	++LocalPressId;
	if (bPredict)
	{
		LastLocalPressTime = GetWorld()->GetTimeSeconds();
		if (!Pawn->HasAuthority())
		{
			if (PendingDisplayPresses.Num() == Rules.RequiredPresses) { PendingDisplayPresses.RemoveAt(0); }
			PendingDisplayPresses.Add(LocalPressId);
			RefreshLocalPrompt(true);
		}
	}
	ServerPressRecovery(LocalPressId);
}

void UVehicleRecoveryComponent::ServerPressRecovery_Implementation(uint32 PressId)
{
	if (!bRulesReady || bOwnerExiting || int32(PressId - Status.AcknowledgedPress) <= 0) { return; }
	// The serial only reconciles the owner's visual prediction. A request is worth at most one press.
	Status.AcknowledgedPress = PressId;
	EvaluateRecovery(true);
	GetOwner()->ForceNetUpdate();
	RefreshLocalPrompt();
}

void UVehicleRecoveryComponent::OnRep_Status()
{
	PendingDisplayPresses.RemoveAll([this](uint32 Id) { return int32(Id - Status.AcknowledgedPress) <= 0; });
	if (IsExecuting() || Status.Phase == EVehicleRecoveryPhase::Cooldown) { PendingDisplayPresses.Reset(); }
	RefreshLocalPrompt();
}

void UVehicleRecoveryComponent::RefreshLocalPrompt(bool bAnticipate)
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	const bool bShow = PC && PC->IsLocalController() && PC->GetLocalPlayer() && PC->GetPawn() == Pawn &&
		!bOwnerExiting && !GetWorld()->bIsTearingDown && (bAnticipate || IsExecuting() ||
		Status.Phase == EVehicleRecoveryPhase::Eligible || Status.Phase == EVehicleRecoveryPhase::Holding);
	if (bShow && !Prompt)
	{
		Prompt = CreateWidget<UHALRecoveryPromptWidget>(PC,UHALRecoveryPromptWidget::StaticClass());
		if (Prompt)
		{
			Prompt->SetVisibility(ESlateVisibility::HitTestInvisible);
			Prompt->ForceVolatile(true);
			Prompt->AddToPlayerScreen(18);
			Prompt->SetAnchorsInViewport(FAnchors(0,0,1,1));
		}
	}
	else if (!bShow && Prompt) { Prompt->RemoveFromParent(); Prompt = nullptr; }
	if (bShow && IsExecuting() && !bShowingExecution) { ExecutionCueTime = GetWorld()->GetTimeSeconds(); }
	bShowingExecution = bShow && IsExecuting();
}

void UVehicleRecoveryComponent::LogTransition(EVehicleRecoveryPhase Before, FName PreviousBlockReason) const
{
	if ((Before != Status.Phase || PreviousBlockReason != Status.BlockReason) && CVarHALRecoveryLog.GetValueOnGameThread() > 0)
	{
		const auto* Movement = GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>();
		const auto Sample = Movement ? Movement->GetStabilityObservation() : FVehicleStabilityObservation();
		const double Tilt = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Sample.Up,Sample.GroundNormal),-1.,1.)));
		UE_LOG(LogTemp,Log,TEXT("Vehicle recovery: Pawn=%s Phase=%d->%d Sequence=%lld TapProgress=%.3f Cooldown=%.3f Outcome=%s Block=%s Ground=%d Tilt=%.2f Speed=%.2f AngularDeg=%.2f Held=%d Frame=%d"),
			*GetNameSafe(GetOwner()),int32(Before),int32(Status.Phase),Status.Sequence,Status.HoldProgress,
			Status.CooldownRemaining,*Status.LastOutcome.ToString(),*Status.BlockReason.ToString(),Sample.bNearGround,Tilt,
			Sample.Speed,FMath::RadiansToDegrees(Sample.AngularSpeed),Sample.bRecoveryHeld,ObservedPhysicsFrame);
	}
}

bool UVehicleRecoveryComponent::Start(const FVehicleStabilityObservation& Sample)
{
	if (UHALAbilitySystemComponent::IsActorStunned(GetOwner()) || UHALHookComponent::BlocksActionsOn(GetOwner())) { return false; }
	auto* Movement = GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>();
	FVehicleRecoveryPhysicsState Command;
	Command.Sequence = ++NextSequence;
	if (!Command.Sequence) { Command.Sequence = ++NextSequence; }
	Command.bActive = true; Command.TargetUp = Sample.GroundNormal;
	Command.FallbackAxis = FVector::VectorPlaneProject(Sample.Forward,Command.TargetUp).GetSafeNormal();
	if (Command.FallbackAxis.IsNearlyZero())
	{ Command.FallbackAxis = FVector::VectorPlaneProject(FVector::RightVector,Command.TargetUp).GetSafeNormal(); }
	if (!Movement || !Movement->QueueRecovery(Command)) { return false; }
	// Ball release belongs to the accepted physics action.
	HALSound::Broadcast(GetOwner(),EHALMatchSound::RecoveryFlip,GetOwner()->GetActorLocation());
	Status.Sequence = Command.Sequence; Status.Phase = EVehicleRecoveryPhase::Executing;
	Status.LastOutcome = TEXT("Started"); Status.HoldProgress = 1; Clock.ResetAttempt();
	Status.BlockReason = NAME_None;
	if (auto* Balls = GetOwner()->FindComponentByClass<UBallControlComponent>()) { Balls->ReleaseForRecovery(); }
	GetOwner()->ForceNetUpdate();
	return true;
}

void UVehicleRecoveryComponent::Finish(FName Outcome)
{
	const auto Before = Status.Phase;
	if (IsExecuting())
	{
		FVehicleRecoveryPhysicsState Stop;
		Stop.Sequence = ++NextSequence;
		if (!Stop.Sequence) { Stop.Sequence = ++NextSequence; }
		if (auto* Movement = GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>()) { Movement->QueueRecovery(Stop); }
		Status.Sequence = Stop.Sequence;
		Clock.Finish(Rules); Status.CooldownRemaining = Clock.Cooldown;
		Status.Phase = EVehicleRecoveryPhase::Cooldown;
	}
	else { Clock.ResetAttempt(); Status.Phase = EVehicleRecoveryPhase::Idle; }
	Status.HoldProgress = 0; Status.LastOutcome = Outcome;
	Status.BlockReason = Clock.Cooldown > 0 ? FName(TEXT("Cooldown")) : NAME_None;
	GetOwner()->ForceNetUpdate(); LogTransition(Before);
	RefreshLocalPrompt();
}

void UVehicleRecoveryComponent::CancelForOwnerExit()
{
	PendingDisplayPresses.Reset();
	if (Prompt) { Prompt->RemoveFromParent(); Prompt = nullptr; }
	if (!GetOwner()->HasAuthority()) { return; }
	bOwnerExiting = true; Finish(TEXT("OwnerExit"));
	GetWorld()->GetTimerManager().ClearTimer(Timer);
}

void UVehicleRecoveryComponent::ResumeForOwner()
{
	if (!HasBegunPlay() || !GetOwner()->HasAuthority() || (!bRulesReady && FallDepth<=0.f)) { return; }
	bOwnerExiting = false;
	BelowFloorSince = -1.;
	LastUpdateTime = LastPhysicsTime = GetWorld()->GetTimeSeconds();
	Clock.ResetAttempt();
	Status.AcknowledgedPress = LocalPressId = 0;
	GetWorld()->GetTimerManager().SetTimer(Timer,this,&ThisClass::UpdateRecovery,.05f,true);
}

void UVehicleRecoveryComponent::UpdateRecovery()
{
	if (FallDepth>0.f) { CheckUnderFloor(); }
	if (!bRulesReady) { return; }
	EvaluateRecovery(false);
	RefreshLocalPrompt();
}

void UVehicleRecoveryComponent::ConfigureFloorRescue(const FHALMatchBallArena& Arena)
{
	if (Arena.FloorCenter.ContainsNaN() || !FMath::IsFinite(Arena.PlayableRadius) || Arena.PlayableRadius<100.f
		|| !FMath::IsWithinInclusive(Arena.VehicleFallDepth,0.f,5000.f)
		|| !FMath::IsWithinInclusive(Arena.VehicleFallGraceSeconds,0.f,5.f)) { return; }
	FloorCenter = Arena.FloorCenter;
	ArenaRadius = Arena.PlayableRadius;
	FallDepth = Arena.VehicleFallDepth;
	FallGraceSeconds = Arena.VehicleFallGraceSeconds;
}

void UVehicleRecoveryComponent::CheckUnderFloor()
{
	auto* Pawn = Cast<APawn>(GetOwner());
	auto* Body = Pawn ? Cast<UPrimitiveComponent>(Pawn->GetRootComponent()) : nullptr;
	if (!Body || Body->Bounds.Origin.Z >= FloorCenter.Z-FallDepth || bOwnerExiting || !Pawn->HasAuthority()
		|| !Body->IsSimulatingPhysics() || !Pawn->GetController() || Pawn->GetController()->GetPawn()!=Pawn
		|| !HALGameFlow::Permissions(GetWorld(),Pawn).bDrive)
	{ BelowFloorSince=-1.; return; }
	const auto* Health = Pawn->FindComponentByClass<UVehicleHealthComponent>();
	if (!Health || !Health->IsHealthReady() || Health->GetCurrentHP()<=0.f) { BelowFloorSince=-1.; return; }
	const double Now = GetWorld()->GetTimeSeconds();
	if (BelowFloorSince<0.) { BelowFloorSince=Now; }
	if (Now-BelowFloorSince<FallGraceSeconds || Now<NextRescueSearch) { return; }
	const FRotator Upright(0,Body->GetComponentRotation().Yaw,0);
	FVector Point;
	if (!FindRescuePoint(*Body,Upright,Point)) { NextRescueSearch=Now+.25; return; }

	if (CVarHALRecoveryLog.GetValueOnGameThread()>0)
	{
		UE_LOG(LogTemp,Log,TEXT("Vehicle floor rescue: Pawn=%s From=%s To=%s Below=%.2f"),
			*GetNameSafe(Pawn),*Body->GetComponentLocation().ToCompactString(),*Point.ToCompactString(),Now-BelowFloorSince);
	}
	BelowFloorSince=-1.;
	if (IsExecuting()) { Finish(TEXT("FloorRescue")); }
	if (auto* Control=Pawn->FindComponentByClass<UBallControlComponent>()) { Control->ReleaseForRecovery(); }
	MulticastFloorRescue(Point,Upright.Yaw);
}

bool UVehicleRecoveryComponent::FindRescuePoint(const UPrimitiveComponent& Body, const FRotator& Yaw, FVector& Point) const
{
	// Account for offset pivots, scaled vehicles and the upright pose after rescue.
	const auto Bounds = Body.CalcBounds(FTransform(Yaw,FVector::ZeroVector,Body.GetComponentScale()));
	const FVector Extent = Bounds.BoxExtent + FVector(12.,12.,4.);
	const double Radius = Extent.Size2D();
	if (Radius+1.>=ArenaRadius || Extent.ContainsNaN()) { return false; }
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(HALVehicleFloorRescue),false,GetOwner());
	TArray<FBox> Pillars;
	for (TActorIterator<AHALArenaEffectGenerator> It(GetWorld()); It; ++It)
	{
		// Even a temporarily submerged generator is an unsafe landing point.
		if (const auto* Box=It->FindComponentByClass<UBoxComponent>()) { Pillars.Add(Box->Bounds.GetBox()); }
	}
	const auto TryPoint = [&](FVector XY)
	{
		XY.Z=FloorCenter.Z;
		if (FVector::DistSquared2D(XY,FloorCenter)>FMath::Square(ArenaRadius-Radius)) { return false; }
		FHitResult Floor;
		const FVector Probe(0,0,100);
		if (!GetWorld()->LineTraceSingleByObjectType(Floor,XY+Probe,XY-Probe,FCollisionObjectQueryParams(ECC_WorldStatic),Query)
			|| Floor.bStartPenetrating || Floor.ImpactNormal.Z<.9 || FMath::Abs(Floor.ImpactPoint.Z-FloorCenter.Z)>30.) { return false; }
		const FVector Center = Floor.ImpactPoint + FVector(0,0,Extent.Z+8.);
		const FBox Space(Center-Extent,Center+Extent);
		if (Pillars.ContainsByPredicate([&Space](const FBox& Box){ return Box.Intersect(Space); })) { return false; }
		if (GetWorld()->OverlapBlockingTestByChannel(Center,FQuat::Identity,Body.GetCollisionObjectType(),
			FCollisionShape::MakeBox(Extent),Query)) { return false; }
		Point = Center-Bounds.Origin;
		return true;
	};
	const FVector Nearby = FloorCenter+(Body.Bounds.Origin-FloorCenter).GetClampedToMaxSize2D(ArenaRadius-Radius-1.);
	if (TryPoint(Nearby)) { return true; }
	const double Step = FMath::Max(300.,Radius*1.5);
	for (int32 Ring=1; Ring<=3; ++Ring)
	{
		for (int32 I=0; I<8*Ring; ++I)
		{
			const double Angle = I*UE_TWO_PI/(8*Ring);
			if (TryPoint(Nearby+FVector(FMath::Cos(Angle),FMath::Sin(Angle),0)*(Ring*Step))) { return true; }
		}
	}
	return TryPoint(FloorCenter);
}

void UVehicleRecoveryComponent::MulticastFloorRescue_Implementation(FVector_NetQuantize10 Position, float Yaw)
{
	FHALPortalBodyPose Pose;
	Pose.Actor = GetOwner();
	Pose.Position = Position;
	Pose.Rotation = FRotator(0,Yaw,0);
	Pose.Velocity = FVector::ZeroVector;
	Pose.AngularVelocity = FVector::ZeroVector;
	Pose.Apply(true);
}

void UVehicleRecoveryComponent::EvaluateRecovery(bool bPressed)
{
	const auto Before = Status.Phase;
	const FName PreviousBlockReason = Status.BlockReason;
	const double Now = GetWorld()->GetTimeSeconds();
	const float Delta = FMath::Max(0.f,float(Now-LastUpdateTime)); LastUpdateTime = Now;
	auto* Movement = GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>();
	const auto Sample = Movement ? Movement->GetStabilityObservation() : FVehicleStabilityObservation();
	if (Sample.bValid && Sample.PhysicsFrame != ObservedPhysicsFrame)
	{ ObservedPhysicsFrame = Sample.PhysicsFrame; LastPhysicsTime = Now; }
	const auto* Pawn = Cast<APawn>(GetOwner());
	const auto* Health = GetOwner()->FindComponentByClass<UVehicleHealthComponent>();
	const bool bHealthReady = Health && Health->IsHealthReady();
	const bool bDefeated = bHealthReady && Health->GetCurrentHP() <= 0.f && !AHALVehicleTestGameMode::AllowsRecoveryAtZeroHP(Pawn);
	const bool bStunned = UHALAbilitySystemComponent::IsActorStunned(GetOwner());
	const bool bPermitted = !bOwnerExiting && Pawn && Pawn->GetController() && Pawn->GetController()->GetPawn() == Pawn
		&& !bStunned && !UHALHookComponent::BlocksActionsOn(GetOwner())
		&& HALGameFlow::Permissions(GetWorld(),Pawn).bRecovery
		&& bHealthReady && !bDefeated && Sample.bValid && Now-LastPhysicsTime <= .25;
	Status.bDrivingAllowed = Sample.bDrivingAllowed; Status.bNearGround = Sample.bNearGround;
	if (!bPermitted)
	{
		if (IsExecuting()) { Finish(TEXT("InvalidOwnerOrPhysics")); }
		else { Clock.Advance(Rules,EVehicleRecoveryWindow::Blocked,false,Delta); Status.HoldProgress = 0;
			Status.CooldownRemaining = Clock.Cooldown; Status.Phase = Clock.Cooldown > 0 ? EVehicleRecoveryPhase::Cooldown : EVehicleRecoveryPhase::Idle;
			Status.BlockReason = bDefeated ? FName(TEXT("ZeroHP")) : bStunned ? FName(TEXT("Stunned")) : FName(TEXT("OwnerOrPhysics"));
			LogTransition(Before,PreviousBlockReason); }
		return;
	}
	if (IsExecuting())
	{
		// Wait for the queued action to be consumed before evaluating its physical outcome.
		if (Sample.Recovery.Sequence != Status.Sequence) { return; }
		// Rolling the convex proxy can briefly lift it out of the short support probe.
		// Start still requires stable ground; execution gets only its existing bounded two seconds.
		if (Rules.GroundIsValid(Sample.bNearGround,Sample.GroundNormal)
			&& FVector::DotProduct(Sample.Up,Sample.GroundNormal) >= FMath::Cos(FMath::DegreesToRadians(Rules.SuccessTilt))
			&& Sample.AngularSpeed <= FMath::DegreesToRadians(Rules.SuccessAngularSpeed)) { Finish(TEXT("Succeeded")); return; }
		if (!Sample.Recovery.bActive) { Finish(TEXT("Timeout")); }
		return;
	}
	// The prediction only opens input. The clock rechecks actual support on every tap and timer update.
	const auto Gate = HALVehicleRecovery::EvaluateWindow(Rules,Sample,Movement->PredictRecoveryLanding(Sample));
	Status.BlockReason = Gate.Reason;
	const bool bSupported = Gate.Window == EVehicleRecoveryWindow::Supported;
	const float PreviousPresses=Clock.Presses;
	const bool bStart = Clock.Advance(Rules,Gate.Window,bPressed,Delta);
	Status.CooldownRemaining = Clock.Cooldown;
	if (bPressed && (bStart || Clock.Presses>PreviousPresses)) { HALSound::Broadcast(GetOwner(),EHALMatchSound::RecoveryTap,GetOwner()->GetActorLocation(),.68f+.32f*FMath::Clamp(Clock.Presses/Rules.RequiredPresses,0.f,1.f),Cast<APawn>(GetOwner())); }
	Status.HoldProgress = Clock.Presses / Rules.RequiredPresses;
	Status.Phase = Clock.Cooldown > 0 ? EVehicleRecoveryPhase::Cooldown
		: Clock.Presses > 0 ? EVehicleRecoveryPhase::Holding
		: Clock.bAttemptActive ? EVehicleRecoveryPhase::Eligible : EVehicleRecoveryPhase::Idle;
	if (Clock.Cooldown > 0) { Status.BlockReason = TEXT("Cooldown"); }
	else if (bSupported && Delta > .1f) { Status.BlockReason = TEXT("FrameGap"); }
	else if (bSupported && Clock.Flipped+KINDA_SMALL_NUMBER < Rules.FlippedSeconds) { Status.BlockReason = TEXT("Stabilizing"); }
	if (bStart && !Start(Sample)) { Clock.ResetAttempt(); Status.HoldProgress = 0; Status.Phase = EVehicleRecoveryPhase::Idle; Status.LastOutcome = TEXT("ActionRejected"); }
	if (Status.Phase != Before) { GetOwner()->ForceNetUpdate(); }
	LogTransition(Before,PreviousBlockReason);
}

void UVehicleRecoveryComponent::NotifyExternalImpact(const FHALCombatHitRequest& Request, EHALImpactTier EffectiveTier)
{
	if (!GetOwner()->HasAuthority() || !IsExecuting() || uint8(EffectiveTier) < uint8(Rules.MinimumInterruptTier)
		|| !IsValid(Request.Hit.SourceActor) || Request.Hit.SourceActor == GetOwner()) { return; }
	if (Request.Impact.Mode == EHALImpactMode::PhysicalContact)
	{
		const FName Source = HALVehicleStability::ClassifySupportSource(Request.Hit.SourcePhysicsBody,Request.Hit.ImpactPoint);
		if (Source != TEXT("SpecializedSource") && Source != TEXT("MovingSource") && Source != TEXT("SimulatedSource")) { return; }
		// Self-righting can strike an idle car/ball. Require incoming source motion for raw contacts;
		// explicit attacks carry their own external action semantics and need no velocity inference.
		const auto* Body = Request.Hit.SourcePhysicsBody;
		const FVector SourceMotion = IsValid(Body) ? Body->GetPhysicsLinearVelocityAtPoint(Request.Hit.ImpactPoint) : FVector::ZeroVector;
		if (SourceMotion.ContainsNaN() || FVector::DotProduct(SourceMotion,Request.Hit.NormalImpulse.GetSafeNormal()) <= KINDA_SMALL_NUMBER) { return; }
	}
	Finish(TEXT("Interrupted"));
}
