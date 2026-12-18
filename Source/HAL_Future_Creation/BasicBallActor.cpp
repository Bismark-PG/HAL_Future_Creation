// Copyright Epic Games, Inc. All Rights Reserved.

#include "BasicBallActor.h"
#include "HALMatchAudio.h"
#include "HALTornado.h"
#include "HALWaterCannon.h"
#include "CoreGlobals.h"
#include "HALBattleTopComponent.h"
#include "HALBullChargeComponent.h"
#include "HALGameFlowPermissions.h"
#include "HALAbilitySystemComponent.h"
#include "HALBallPresentationComponent.h"
#include "HALPlayerController.h"
#include "UObject/UnrealType.h"
#include "VehicleDefinition.h"
#include "HALTimedBombBall.h"
#include "VehicleConfigurationApplication.h"
#include "VehicleKnockbackSettings.h"

#include "CombatResolver.h"
#include "HALElectricWallGimmick.h"
#include "EngineUtils.h"
#include "ArcadeVehicleMovementComponent.h"
#include "BallControlComponent.h"
#include "HALGameplayTags.h"
#include "HALMagnetBeamPresentationComponent.h"
#include "HALBallComicFXComponent.h"

#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/ActorChannel.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "TimerManager.h"

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarHALBallNetLog(
	TEXT("hal.BallNetLog"), 0,
	TEXT("Log discrete ball state snapshots on server and clients: 0=off, 1=on."));
#endif

namespace
{
	// The top-down camera can discount a ball at the side of the screen even while its holder is turning.
	constexpr float ActiveBallPriorityMultiplier = 4.0f;

	const TCHAR* LexToString(const EBasicBallState State)
	{
		switch (State)
		{
		case EBasicBallState::Free:
			return TEXT("Free");
		case EBasicBallState::Controlled:
			return TEXT("Controlled");
		case EBasicBallState::Launched:
			return TEXT("Launched");
		default:
			return TEXT("Unknown");
		}
	}

	const TCHAR* LexToString(const EVehicleKnockbackTier Tier)
	{
		switch (Tier)
		{
		case EVehicleKnockbackTier::Light:
			return TEXT("Light");
		case EVehicleKnockbackTier::Medium:
			return TEXT("Medium");
		case EVehicleKnockbackTier::Heavy:
			return TEXT("Heavy");
		default:
			return TEXT("Unknown");
		}
	}
}

ABasicBallActor::ABasicBallActor()
{
	bReplicates = true;
	SetReplicateMovement(true);
	SetPhysicsReplicationMode(EPhysicsReplicationMode::PredictiveInterpolation);

	PhysicsRoot = CreateDefaultSubobject<USphereComponent>(TEXT("PhysicsRoot"));
	SetRootComponent(PhysicsRoot);
	PhysicsRoot->InitSphereRadius(50.0f);
	PhysicsRoot->SetCollisionProfileName(TEXT("PhysicsActor"));
	PhysicsRoot->SetSimulatePhysics(true);
	PhysicsRoot->SetEnableGravity(true);
	PhysicsRoot->SetLinearDamping(0.25f);
	PhysicsRoot->SetAngularDamping(0.1f);
	PhysicsRoot->BodyInstance.SetMassOverride(35.0f, true);
	PhysicsRoot->SetNotifyRigidBodyCollision(true);
	PhysicsRoot->BodyInstance.bUseCCD = true;
	PhysicsRoot->OnComponentHit.AddDynamic(this, &ThisClass::OnPhysicsRootHit);

	VisualMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("VisualMesh"));
	VisualMesh->SetupAttachment(PhysicsRoot);
	VisualMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	VisualMesh->SetSimulatePhysics(false);
	NetworkPhysicsSettings = CreateDefaultSubobject<UNetworkPhysicsSettingsComponent>(TEXT("BallNetworkPhysicsSettings"));
	BallPresentation = CreateDefaultSubobject<UHALBallPresentationComponent>(TEXT("BallPresentation"));
	MagnetBeam = CreateDefaultSubobject<UHALMagnetBeamPresentationComponent>(TEXT("MagnetBeam"));
	ComicFX = CreateDefaultSubobject<UHALBallComicFXComponent>(TEXT("ComicFX"));
}

void ABasicBallActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ABasicBallActor, bPrimaryCameraTarget);

	DOREPLIFETIME(ABasicBallActor, RepState);
	DOREPLIFETIME(ABasicBallActor, ElectricCharge);
}

float ABasicBallActor::GetNetPriority(const FVector& ViewPos, const FVector& ViewDir, AActor* Viewer,
	AActor* ViewTarget, UActorChannel* InChannel, float Time, bool bLowBandwidth)
{
	const float BasePriority = Super::GetNetPriority(ViewPos, ViewDir, Viewer, ViewTarget, InChannel, Time, bLowBandwidth);
	const bool bTransitionPending = InChannel && LastTransitionNetSeconds >= 0.0
		&& InChannel->LastUpdateTime <= LastTransitionNetSeconds;
	if (RepState.State == EBasicBallState::Controlled || bTransitionPending
		|| (BallPresentation && BallPresentation->HasMotionPriority(GetWorld()->GetTimeSeconds())))
	{
		// The first update after a change outranks steady motion. Keep UE's per-connection ageing.
		const float Weight = bTransitionPending ? 2.f * ActiveBallPriorityMultiplier : ActiveBallPriorityMultiplier;
		return FMath::Max(BasePriority, NetPriority * Weight * Time);
	}
	return BasePriority;
}

bool ABasicBallActor::CanBeControlledBy(const AActor* CandidateVehicle) const
{
	if (!AllowsAutomaticPickup()) { return false; }
	if (!HALGameFlow::Permissions(GetWorld(),Cast<APawn>(CandidateVehicle)).bBallControl) { return false; }
	if (UHALAbilitySystemComponent::IsActorStunned(CandidateVehicle)) { return false; }
	if (!HasAuthority() || !CanUseBall() || !bConfigurationValid || !VehicleConfiguration::IsReadyForGameplay(CandidateVehicle)
		|| RepState.State != EBasicBallState::Free)
	{
		return false;
	}
	return PassesPickupLocks(CandidateVehicle);
}

bool ABasicBallActor::PassesPickupLocks(const AActor* CandidateVehicle) const
{
	const UWorld* World = GetWorld();
	const double CurrentTime = World ? World->GetTimeSeconds() : 0.0;
	if (CurrentTime < RepState.GlobalPickupLockEndServerTime)
	{
		return false;
	}

	const double* Deadline = ReacquireDeadlines.Find(CandidateVehicle);
	return !Deadline || CurrentTime >= *Deadline;
}

bool ABasicBallActor::ApplyDefinition(bool bPreview)
{
	if (ConfigurationSource == EVehicleConfigurationSource::Legacy) { return true; }
	FString Error;
	if (ConfigurationSource != EVehicleConfigurationSource::Definition || !Definition || !Definition->Validate(Error))
	{
		UE_LOG(LogTemp, Error, TEXT("%s: invalid BallDefinition %s: %s. No default fallback."),
			*GetName(), *GetNameSafe(Definition), *Error);
		return false;
	}
	PhysicsRoot->SetSphereRadius(Definition->Radius);
	VehicleConfiguration::ApplyBody(*PhysicsRoot, Definition->Physics);
	VehicleConfiguration::ApplyVisual(*VisualMesh, Definition->Visual);
	if (!bPreview)
	{
		LowSpeedThreshold = Definition->Gameplay.State.LowSpeedThreshold;
		LowSpeedRequiredDuration = Definition->Gameplay.State.LowSpeedRequiredDuration;
		LowSpeedCheckInterval = Definition->Gameplay.State.LowSpeedCheckInterval;
		PostLaunchPickupLockDuration = Definition->Gameplay.Acquisition.PostLaunchPickupLockDuration;
		VehicleHitDamage = Definition->Gameplay.Damage.VehicleHitDamage;
		KnockbackStrengthMultiplier = Definition->Gameplay.Damage.KnockbackStrengthMultiplier;
		RuntimeDamageConfig = Definition->Gameplay.Damage;
		RuntimeImpactConfig = Definition->Gameplay.Impact;
		bLogDamageHits = Definition->Gameplay.Debug.bLogDamageHits;
		bLogStateChanges = Definition->Gameplay.Debug.bLogStateChanges;
		BallPresentation->Configure(Definition->Presentation);
	}
	return true;
}

const FBallRepState& ABasicBallActor::GetPresentationState() const
{
	return IsValid(PendingCapture.Holder) ? PendingCapture : RepState;
}

float ABasicBallActor::GetCaptureAge() const
{
	const auto& View = GetPresentationState();
	if (View.State != EBasicBallState::Controlled || !IsValid(View.Holder) || !View.CaptureStart.IsValid()) { return -1.f; }
	if (!HasAuthority() && !LocalCaptureOrigin.IsSet()) { return -1.f; }
	const double Origin = HasAuthority() ? View.CaptureStart.ServerSeconds : LocalCaptureOrigin.GetValue();
	return FMath::Max(0., GetWorld()->GetTimeSeconds() - Origin);
}

void ABasicBallActor::SendConfirmedCapture(const FHALBallRelativePose* FirstPose)
{
	if (!HasAuthority() || !RepState.CaptureStart.IsValid() || GetNetMode() == NM_Standalone) { return; }
	for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = Cast<AHALPlayerController>(It->Get());
		if (!PC || PC->IsLocalController() || !PC->GetNetConnection()) { continue; }
		FVector Eye; FRotator Rotation;
		PC->GetPlayerViewPoint(Eye, Rotation);
		if (!IsNetRelevantFor(PC, PC->GetViewTarget(), Eye)) { continue; }
		if (FirstPose) { PC->ClientBallCaptureMotion(this, *FirstPose, RepState.CaptureStart); }
		else { PC->ClientBallCaptureStart(this, RepState.Holder, RepState.StateSequence, RepState.CaptureStart); }
	}
}

void ABasicBallActor::ReceiveConfirmedCapture(AActor* Holder, uint32 Sequence, const FHALBallCaptureStart& Start)
{
	const auto& View = GetPresentationState();
	if (HasAuthority() || !HasActorBegunPlay() || !IsValid(Holder) || !Start.IsValid()
		|| int32(Sequence - View.StateSequence) < 0 || BallPresentation->HasFlightAfter(Sequence)
		|| (Sequence == View.StateSequence && (View.State != EBasicBallState::Controlled || (IsValid(View.Holder) && View.Holder != Holder)))) { return; }
	if (Sequence == View.StateSequence && IsValid(View.Holder) && View.CaptureStart.IsValid()) { return; }
	PendingCapture = {};
	PendingCapture.State = EBasicBallState::Controlled;
	PendingCapture.Holder = Holder;
	PendingCapture.StateSequence = Sequence;
	PendingCapture.CaptureStart = Start;
	// This event is authoritative. A delayed actor channel must not briefly show the preceding Free state.
	SyncBallEffects();
}

bool ABasicBallActor::BeginControl(AActor* NewHolder, const FHALBallCaptureStart& Start)
{
	if (!HasAuthority() || !CanBeControlledBy(NewHolder))
	{
		return false;
	}

	CommitContactHolder(*NewHolder, Start);
	return true;
}

void ABasicBallActor::CommitContactHolder(AActor& Holder, const FHALBallCaptureStart& Start)
{
	StopLowSpeedMonitor();
	FBallRepState Next;
	Next.State = EBasicBallState::Controlled;
	Next.Holder = &Holder;
	Next.CaptureStart = Start;
	CommitRepState(Next, &Holder);
}

bool ABasicBallActor::LaunchFromControl(
	AActor* ExpectedHolder,
	AActor* NewLauncher,
	const FVector& InitialVelocity,
	double ValidatedYawOffset)
{
	if (!HALGameFlow::Permissions(GetWorld(),Cast<APawn>(NewLauncher)).bBallControl) { return false; }
	if (UHALAbilitySystemComponent::IsActorStunned(ExpectedHolder)) { return false; }
	if (!HasAuthority()
		|| RepState.State != EBasicBallState::Controlled
		|| RepState.Holder != ExpectedHolder
		|| !IsValid(NewLauncher) || InitialVelocity.ContainsNaN())
	{
		return false;
	}
	return CommitLaunch(NewLauncher, InitialVelocity, ExpectedHolder, ValidatedYawOffset);
}

bool ABasicBallActor::LaunchFreeFromBattleTop(AActor* NewLauncher, const FVector& InitialVelocity)
{
	return UHALBattleTopComponent::IsActiveOn(NewLauncher) && LaunchFreeFromVehicleSkill(NewLauncher, InitialVelocity);
}

bool ABasicBallActor::LaunchFreeFromVehicleSkill(AActor* NewLauncher, const FVector& InitialVelocity)
{
	if (!HasAuthority() || !bConfigurationValid || RepState.State != EBasicBallState::Free
		|| LastBecameFreeGameFrame == GFrameCounter || !VehicleConfiguration::IsReadyForGameplay(NewLauncher)
		|| (!UHALBattleTopComponent::IsActiveOn(NewLauncher) && !UHALBullChargeComponent::IsActiveOn(NewLauncher))
		|| !HALGameFlow::Permissions(GetWorld(), Cast<APawn>(NewLauncher)).bBallControl
		|| !PassesPickupLocks(NewLauncher) || InitialVelocity.ContainsNaN() || InitialVelocity.IsNearlyZero()) { return false; }
	return CommitLaunch(NewLauncher, InitialVelocity, NewLauncher);
}

bool ABasicBallActor::LaunchFromWaterCannon(AHALWaterCannon& Source, const FVector& Velocity)
{
	AActor* Launcher = Source.GetOwner();
	if (!HasAuthority() || !bConfigurationValid || bResolvingDamageHit || !Source.AuthorizesBallContact(*this)
		|| !HALGameFlow::Permissions(GetWorld(),Cast<APawn>(Launcher)).bBallControl
		|| Velocity.ContainsNaN() || Velocity.IsNearlyZero()) { return false; }
	if (RepState.State == EBasicBallState::Free && (LastBecameFreeGameFrame == GFrameCounter || !PassesPickupLocks(Launcher))) { return false; }
	if (RepState.State != EBasicBallState::Free && RepState.State != EBasicBallState::Launched) { return false; }
	return CommitLaunch(Launcher, Velocity, Launcher);
}

bool ABasicBallActor::DeflectByTornado(AHALTornado& Source, const FVector& InitialVelocity)
{
	if (!HasAuthority() || !bConfigurationValid || bResolvingDamageHit || !Source.AuthorizesBallContact(*this)
		|| InitialVelocity.ContainsNaN() || InitialVelocity.IsNearlyZero()) { return false; }
	if (RepState.State == EBasicBallState::Free)
	{
		if (LastBecameFreeGameFrame == GFrameCounter || !PassesPickupLocks(Source.GetOwner())) { return false; }
		return CommitLaunch(Source.GetOwner(), InitialVelocity, Source.GetOwner());
	}
	if (RepState.State != EBasicBallState::Launched) { return false; }
	StopLowSpeedMonitor();
	FBallRepState Free;
	Free.GlobalPickupLockEndServerTime = GetWorld()->GetTimeSeconds() + Source.DisarmPickupLock();
	// Atomic state commit retires LaunchAction and its damage payload before the new velocity.
	CommitRepState(Free, Source.GetOwner());
	PhysicsRoot->WakeAllRigidBodies(); PhysicsRoot->SetPhysicsLinearVelocity(InitialVelocity);
	BallPresentation->PublishLaunch(InitialVelocity);
	AccumulatedLowSpeedTime = 0;
	return true;
}

bool ABasicBallActor::CommitLaunch(AActor* NewLauncher, const FVector& InitialVelocity, const AActor* FrameSource, double ValidatedYawOffset)
{
	if (!AllowsNormalLaunch() || !CanUseBall()) { return false; }
	FHALAttackSourceSnapshot Attack;
	FHALCollisionImpactRules ImpactRules;
	if (!GetMutableDefault<UVehicleKnockbackSettings>()->InitializeRules()
		|| !GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(ImpactRules)
		|| (ImpactRules.Version == EHALImpactVersion::TieredV1 && RuntimeImpactConfig.Version != ImpactRules.Version)) { return false; }
	if (RuntimeDamageConfig.Version == EHALCombatConfigVersion::AttackSnapshotV1)
	{
		if (!FCombatResolver::CaptureVehicleAttack(*this, *NewLauncher, RuntimeDamageConfig.ActionMultiplier,
			RuntimeDamageConfig.ActionMultiplierDelta, Attack))
		{
			UE_LOG(LogTemp, Warning, TEXT("%s: scaled launch rejected; migrate the vehicle combat config before the ball."), *GetName());
			return false;
		}
	}
	else
	{
		Attack.SourceActor = this;
		Attack.InstigatorActor = NewLauncher;
		Attack.FixedDamage = VehicleHitDamage;
		if (const APawn* Pawn = Cast<APawn>(NewLauncher))
		{
			Attack.InstigatorPlayerState = Pawn->GetPlayerState();
			if (const APlayerState* State = Pawn->GetPlayerState()) { Attack.InstigatorPlayerId = State->GetPlayerId(); }
		}
	}
	Attack.SourceTag = HALGameplayTags::Combat_Source_Ball;
	Attack.Impact = RuntimeImpactConfig;
	Attack.EffectTags = RuntimeDamageConfig.EffectTags;
	Attack.bCanHitInstigator = false;
	return DeliverLaunch(Attack, NewLauncher, InitialVelocity, FrameSource, ValidatedYawOffset);
}

bool ABasicBallActor::DeliverLaunch(const FHALAttackSourceSnapshot& Attack, AActor* NewLauncher, const FVector& InitialVelocity, const AActor* FrameSource, double ValidatedYawOffset)
{
	// A water intercept changes attack ownership without inserting an observable Free state.
	if (!LaunchAction.Replace(*this, Attack)) { return false; }
	FBallRepState Next;
	LastElectricProbePosition=PhysicsRoot->GetComponentLocation();
	Next.State = EBasicBallState::Launched;
	Next.AttackSnapshot = LaunchAction.GetSnapshot();
	Next.LastLauncherPawn = NewLauncher;
	if (const APawn* LauncherPawn = Cast<APawn>(NewLauncher))
	{
		if (const APlayerState* PlayerState = LauncherPawn->GetPlayerState())
		{
			Next.LastLauncherPlayerId = PlayerState->GetPlayerId();
		}
	}
	CommitRepState(Next, FrameSource);

	PhysicsRoot->WakeAllRigidBodies();
	const FVector ShotVelocity = InitialVelocity.RotateAngleAxis(ValidatedYawOffset, FVector::UpVector);
	PhysicsRoot->SetPhysicsLinearVelocity(ShotVelocity);
	BallPresentation->PublishLaunch(ShotVelocity);
	AccumulatedLowSpeedTime = 0.0f;
	if (UsesStandardFlight()) { StartLowSpeedMonitor(); }
	return true;
}

bool ABasicBallActor::ReleaseFromControl(AActor* ExpectedHolder, const float ReacquireLockDuration)
{
	if (!HasAuthority()
		|| RepState.State != EBasicBallState::Controlled
		|| RepState.Holder != ExpectedHolder)
	{
		return false;
	}

	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.;
	for (auto It = ReacquireDeadlines.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || It.Value() <= Now) { It.RemoveCurrent(); }
	}
	double Deadline = Now + FMath::Max(0.0f, ReacquireLockDuration);
	if (ExpectedHolder && Deadline > Now)
	{
		double& StoredDeadline = ReacquireDeadlines.FindOrAdd(ExpectedHolder);
		Deadline = FMath::Max(StoredDeadline, Deadline);
		StoredDeadline = Deadline;
	}
	FBallRepState Next;
	Next.ReacquireLockedVehicle = ExpectedHolder;
	Next.ReacquireLockEndServerTime = Deadline;
	CommitRepState(Next, ExpectedHolder);
	return true;
}

bool ABasicBallActor::HandleVehicleExit(const AActor* LeavingVehicle)
{
	if (!HasAuthority() || !LeavingVehicle) { return false; }
	const bool bRemovedDeadline = ReacquireDeadlines.Remove(LeavingVehicle) > 0;
	FBallRepState Next = RepState;
	bool bChanged = false;
	if (Next.Holder == LeavingVehicle)
	{
		Next.Holder = nullptr;
		if (Next.State == EBasicBallState::Controlled)
		{
			Next.State = EBasicBallState::Free;
			const UWorld* World = GetWorld();
			Next.GlobalPickupLockEndServerTime = (World ? World->GetTimeSeconds() : 0.0f)
				+ FMath::Max(0.0f, PostLaunchPickupLockDuration);
		}
		bChanged = true;
	}
	if (Next.ReacquireLockedVehicle == LeavingVehicle)
	{
		Next.ReacquireLockedVehicle = nullptr;
		Next.ReacquireLockEndServerTime = 0.0f;
		bChanged = true;
	}
	if (Next.LastLauncherPawn == LeavingVehicle)
	{
		Next.LastLauncherPawn = nullptr;
		// LastLauncherPlayerId remains stable until this launch actually finishes.
		bChanged = true;
	}
	if (Next.AttackSnapshot.InstigatorActor.Get() == LeavingVehicle)
	{
		Next.AttackSnapshot.InstigatorActor.Reset();
		Next.AttackSnapshot.InstigatorPlayerState.Reset();
		bChanged = true;
	}
	if (!bChanged) { return bRemovedDeadline; }
	Next.ServerPhysicsFrame = INDEX_NONE;
	CommitRepState(Next, nullptr);
	UE_LOG(LogTemp, Log, TEXT("Ball vehicle-exit cleanup: %s Leaving=%s State=%s Seq=%u Holder=%s Launcher=%s PlayerId=%d"),
		*GetNameSafe(this), *GetNameSafe(LeavingVehicle), LexToString(RepState.State),
		RepState.StateSequence, *GetNameSafe(RepState.Holder.Get()),
		*GetNameSafe(RepState.LastLauncherPawn.Get()), RepState.LastLauncherPlayerId);
	return true;
}

void ABasicBallActor::AddReleaseImpulse(const FVector& Impulse)
{
	if (HasAuthority() && PhysicsRoot && PhysicsRoot->IsSimulatingPhysics())
	{
		PhysicsRoot->WakeAllRigidBodies();
		PhysicsRoot->AddImpulse(Impulse);
	}
}

void ABasicBallActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (EndPlayReason == EEndPlayReason::Destroyed && HasAuthority() && IsValid(RepState.Holder))
	{
		if (auto* Control = RepState.Holder->FindComponentByClass<UBallControlComponent>())
		{
			Control->OnHeldBallDestroyed(this);
		}
	}
	LaunchAction.Close();
	StopLowSpeedMonitor();
	Super::EndPlay(EndPlayReason);
}

float ABasicBallActor::GetConfiguredSphereRadius() const
{
	if (ConfigurationSource == EVehicleConfigurationSource::Definition && Definition)
	{
		return Definition->GetScaledPhysicsRadius();
	}
	return PhysicsRoot->GetScaledSphereRadius();
}

bool ABasicBallActor::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
	// The match objective can be off camera and beyond the usual physics actor cull distance.
	return IsPrimaryMatchBall() || Super::IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation);
}

void ABasicBallActor::SetPrimaryMatchBall(bool bPrimary)
{
	if (HasAuthority() && bPrimaryCameraTarget != bPrimary) { bPrimaryCameraTarget = bPrimary; ForceNetUpdate(); }
}

void ABasicBallActor::BeginPlay()
{
	Super::BeginPlay();
	AuthoredCollisionResponses = PhysicsRoot->GetCollisionResponseToChannels();
	bAuthoredGravityEnabled = PhysicsRoot->IsGravityEnabled();
	ApplyReplicatedPresentation();
	SyncBallEffects();
}

void ABasicBallActor::OnRep_BallRepState()
{
	if (!HasActorBegunPlay()) { return; }
	ApplyReplicatedPresentation();
	if (PendingCapture.State == EBasicBallState::Controlled
		&& (int32(RepState.StateSequence - PendingCapture.StateSequence) > 0 ||
			(RepState.StateSequence == PendingCapture.StateSequence && (RepState.State != EBasicBallState::Controlled ||
				(IsValid(RepState.Holder) && RepState.CaptureStart.IsValid())))))
	{
		PendingCapture = {};
	}
	SyncBallEffects();
#if !UE_BUILD_SHIPPING
	if (CVarHALBallNetLog.GetValueOnGameThread() > 0)
	{
		UE_LOG(LogTemp, Log, TEXT("Ball state received: %s State=%s Seq=%u Holder=%s Launcher=%s PlayerId=%d ServerFrame=%d Sim=%d Collision=%d Gravity=%d"),
			*GetName(), LexToString(RepState.State), RepState.StateSequence,
			*GetNameSafe(RepState.Holder.Get()), *GetNameSafe(RepState.LastLauncherPawn.Get()),
			RepState.LastLauncherPlayerId, RepState.ServerPhysicsFrame,
			PhysicsRoot->IsSimulatingPhysics() ? 1 : 0,
			static_cast<int32>(PhysicsRoot->GetCollisionEnabled()),
			PhysicsRoot->IsGravityEnabled() ? 1 : 0);
	}
#endif
}

void ABasicBallActor::SyncBallEffects()
{
	const auto& View = GetPresentationState();
	if (!HasAuthority() && View.State == EBasicBallState::Controlled && BallPresentation->HasFlightAfter(View.StateSequence)) { return; }
	if (!HasAuthority() && View.State == EBasicBallState::Controlled && View.CaptureStart.IsValid())
	{
		if (!LocalCaptureOrigin.IsSet() || CaptureClockSequence != View.StateSequence)
		{
			const auto* GS = GetWorld()->GetGameState();
			const auto* PC = GetWorld()->GetFirstPlayerController();
			const double OneWay = PC && PC->PlayerState ? PC->PlayerState->GetPingInMilliseconds() * .0005 : 0.;
			const double ClockAge = GS ? GS->GetServerWorldTimeSeconds() - View.CaptureStart.ServerSeconds : 0.;
			LocalCaptureOrigin = GetWorld()->GetTimeSeconds() - FMath::Max3(0., ClockAge, OneWay);
			CaptureClockSequence = View.StateSequence;
		}
	}
	else { LocalCaptureOrigin.Reset(); }
	if (MagnetBeam) { MagnetBeam->SyncToBallState(View.State, View.Holder); }
	if (ComicFX) { ComicFX->SyncToBallState(View); }
}

void ABasicBallActor::ApplyReplicatedPresentation()
{
	if (HasAuthority()) { return; }
	if (bHasAppliedRepState
		&& RepState.StateSequence != LastAppliedStateSequence
		&& static_cast<int32>(RepState.StateSequence - LastAppliedStateSequence) <= 0)
	{
		RepState = LastAppliedRepState;
		return;
	}
	bHasAppliedRepState = true;
	LastAppliedStateSequence = RepState.StateSequence;
	LastAppliedRepState = RepState;
	if (RepState.State == EBasicBallState::Controlled)
	{
		if (!bControlledPresentationActive)
		{
			// Keep Chaos simulation alive: the existing replicated rigid-body
			// targets and PI now display the server's actual acquisition path.
			// Keep collision *enabled* so Chaos retains the rigid-body state,
			// but ignore every channel so it cannot push the predicted vehicle.
			PhysicsRoot->SetCollisionResponseToAllChannels(ECR_Ignore);
			PhysicsRoot->SetEnableGravity(false);
			bControlledPresentationActive = true;
			if (!PhysicsRoot->IsSimulatingPhysics())
			{
				UE_LOG(LogTemp, Error, TEXT("%s: controlled client ball has no physics state for authoritative PI. CollisionEnabled=%d"),
					*GetName(), static_cast<int32>(PhysicsRoot->GetCollisionEnabled()));
			}
		}
	}
	else
	{
		StopControlledPresentation();
		if (!UsesStandardFlight()) { PhysicsRoot->SetEnableGravity(bAuthoredGravityEnabled && RepState.State != EBasicBallState::Launched); }
	}
}

void ABasicBallActor::StopControlledPresentation()
{
	if (!bControlledPresentationActive) { return; }
	// The same physics-replication stream continues across the state change.
	PhysicsRoot->SetEnableGravity(bAuthoredGravityEnabled);
	PhysicsRoot->SetCollisionResponseToChannels(AuthoredCollisionResponses);
	bControlledPresentationActive = false;
}

void ABasicBallActor::CommitRepState(const FBallRepState& NewState, const AActor* PhysicsFrameSource)
{
	check(HasAuthority());
	const EBasicBallState PreviousState = RepState.State;
	if (NewState.State!=PreviousState)
	{
		if (NewState.State==EBasicBallState::Launched) { HALSound::Broadcast(this,EHALMatchSound::BallLaunch,GetActorLocation(),1.f,nullptr,Definition); }
		else if (NewState.State==EBasicBallState::Controlled && !IsA<AHALTimedBombBall>()) { HALSound::Broadcast(this,EHALMatchSound::BallCapture,GetActorLocation(),1.f,nullptr,Definition); }
		else if (PreviousState==EBasicBallState::Controlled && NewState.State==EBasicBallState::Free) { HALSound::Broadcast(this,EHALMatchSound::BallDrop,GetActorLocation(),1.f,nullptr,Definition); }
	}
	FBallRepState Committed = NewState;
	if (Committed.State != EBasicBallState::Controlled) { Committed.CaptureStart = {}; }
	if (PreviousState != NewState.State || RepState.Holder != NewState.Holder)
	{
		if (const UNetDriver* Driver = GetNetDriver())
		{
			LastTransitionNetSeconds = Driver->GetElapsedTime();
			if (BallPresentation) { BallPresentation->PrioritizeTransition(GetWorld()->GetTimeSeconds()); }
		}
	}
	if (NewState.State == EBasicBallState::Free && RepState.State != EBasicBallState::Free)
	{ LastBecameFreeGameFrame = GFrameCounter; }
	if (NewState.State != EBasicBallState::Launched) { LaunchAction.Close(); }
	Committed.StateSequence = RepState.StateSequence + 1;
	if (const UArcadeVehicleMovementComponent* Movement = IsValid(PhysicsFrameSource)
		? PhysicsFrameSource->FindComponentByClass<UArcadeVehicleMovementComponent>() : nullptr)
	{
		Committed.ServerPhysicsFrame = Movement->GetLastPhysicsFrame();
	}
	RepState = Committed;
	if (!UsesStandardFlight() && (PreviousState == EBasicBallState::Launched || NewState.State == EBasicBallState::Launched))
	{
		PhysicsRoot->SetEnableGravity(bAuthoredGravityEnabled && NewState.State != EBasicBallState::Launched);
	}
	OnAuthorityBallStateChanged(PreviousState);
	if (BallPresentation) { BallPresentation->NotifyStateChanged(); }
	// The client path below returns early on authority, so the listen-server host would
	// otherwise be the one player who never sees who holds the ball.
	SyncBallEffects();
	ForceNetUpdate();

	bool bShouldLogState = bLogStateChanges;
#if !UE_BUILD_SHIPPING
	bShouldLogState |= CVarHALBallNetLog.GetValueOnGameThread() > 0;
#endif
	if (bShouldLogState)
	{
		UE_LOG(
			LogTemp,
			Log,
			TEXT("Ball %s: %s -> %s Seq=%u Holder=%s Launcher=%s PlayerId=%d ServerFrame=%d"),
			*GetName(),
			LexToString(PreviousState),
			LexToString(RepState.State),
			RepState.StateSequence,
			*GetNameSafe(RepState.Holder.Get()),
			*GetNameSafe(RepState.LastLauncherPawn.Get()),
			RepState.LastLauncherPlayerId,
			RepState.ServerPhysicsFrame);
	}
}

void ABasicBallActor::StartLowSpeedMonitor()
{
	GroundRollStartedAt = -1.;
	if (UWorld* World = GetWorld())
	{
		const float Interval = FMath::Max(0.01f, LowSpeedCheckInterval);
		World->GetTimerManager().SetTimer(
			LowSpeedTimerHandle,
			this,
			&ThisClass::CheckLaunchedLowSpeed,
			Interval,
			true);
	}
}

void ABasicBallActor::StopLowSpeedMonitor()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(LowSpeedTimerHandle);
	}
	AccumulatedLowSpeedTime = 0.0f;
	GroundRollStartedAt = -1.;
}

bool ABasicBallActor::HasGroundSupport() const
{
	const float Radius = PhysicsRoot->GetScaledSphereRadius();
	const float Skin = FMath::Min(2.f, Radius * .05f);
	const FVector Center = PhysicsRoot->GetComponentLocation();
	// A slightly inset sphere finds ramps and floor seams without treating a side wall as support.
	FCollisionObjectQueryParams Surfaces(ECC_WorldStatic);
	Surfaces.AddObjectTypesToQuery(ECC_WorldDynamic);
	TArray<FHitResult> Hits;
	GetWorld()->SweepMultiByObjectType(Hits, Center, Center - FVector::UpVector * (3.f * Skin),
		FQuat::Identity, Surfaces, FCollisionShape::MakeSphere(Radius - Skin), FCollisionQueryParams(SCENE_QUERY_STAT(BallGroundRoll), false, this));
	return Hits.ContainsByPredicate([this](const FHitResult& Hit)
	{
		const UPrimitiveComponent* Floor = Hit.GetComponent();
		return Floor && Hit.ImpactNormal.Z >= UE_INV_SQRT_2 && Floor->IsPhysicsCollisionEnabled()
			&& Floor->GetCollisionResponseToChannel(PhysicsRoot->GetCollisionObjectType()) == ECR_Block
			&& PhysicsRoot->GetCollisionResponseToChannel(Floor->GetCollisionObjectType()) == ECR_Block;
	});
}

void ABasicBallActor::CheckLaunchedLowSpeed()
{
	if (!HasAuthority() || RepState.State != EBasicBallState::Launched)
	{
		StopLowSpeedMonitor();
		return;
	}
	ProbeElectricWalls(PhysicsRoot->GetComponentLocation());

	const float Interval = FMath::Max(0.01f, LowSpeedCheckInterval);
	const float SpeedSquared = PhysicsRoot->GetPhysicsLinearVelocity().SizeSquared();
	if (ConfigurationSource == EVehicleConfigurationSource::Definition && Definition)
	{
		const FBallStateConfig& State = Definition->Gameplay.State;
		if (State.GroundRollReleaseSpeed > 0.f && SpeedSquared <= FMath::Square(State.GroundRollReleaseSpeed) && HasGroundSupport())
		{
			const double Now = GetWorld()->GetTimeSeconds();
			if (GroundRollStartedAt < 0.) { GroundRollStartedAt = Now; }
			if (Now - GroundRollStartedAt >= State.GroundRollRequiredDuration)
			{
				FinishLaunchAsFree(Definition->Gameplay.Acquisition.GroundRollPickupLockDuration);
			}
			AccumulatedLowSpeedTime = 0.f;
			return;
		}
	}
	GroundRollStartedAt = -1.;
	if (SpeedSquared <= FMath::Square(LowSpeedThreshold))
	{
		AccumulatedLowSpeedTime += Interval;
		if (AccumulatedLowSpeedTime >= LowSpeedRequiredDuration)
		{
			FinishLaunchAsFree(PostLaunchPickupLockDuration);
		}
	}
	else
	{
		AccumulatedLowSpeedTime = 0.0f;
	}
}

void ABasicBallActor::FinishLaunchAsFree(float PickupLockSeconds)
{
	UWorld* World = GetWorld();
	StopLowSpeedMonitor();
	FBallRepState Next;
	Next.GlobalPickupLockEndServerTime = (World ? World->GetTimeSeconds() : 0.0f)
		+ FMath::Max(0.0f, PickupLockSeconds);
	CommitRepState(Next, nullptr);
}

void ABasicBallActor::OnPhysicsRootHit(
	UPrimitiveComponent* HitComponent,
	AActor* OtherActor,
	UPrimitiveComponent* OtherComponent,
	FVector NormalImpulse,
	const FHitResult& Hit)
{
	if (HasAuthority() && IsValid(OtherActor) && !Cast<APawn>(OtherActor) && RepState.State!=EBasicBallState::Controlled
		&& (UsesStandardFlight() || RepState.State==EBasicBallState::Free) && PhysicsRoot->GetMass()>0.f)
	{
		const float DeltaSpeed=NormalImpulse.Size()/PhysicsRoot->GetMass();
		const double Now=GetWorld()->GetTimeSeconds();
		if (DeltaSpeed>100.f && Now-LastBounceSound>.18) { LastBounceSound=Now; HALSound::Broadcast(this,EHALMatchSound::BallBounce,Hit.ImpactPoint,FMath::Clamp(DeltaSpeed/650.f,.20f,1.f),nullptr,Definition); }
	}
	if (!HasAuthority() || bResolvingDamageHit || RepState.State != EBasicBallState::Launched
		|| !IsValid(OtherActor) || OtherActor == RepState.LastLauncherPawn)
	{
		return;
	}

	TGuardValue<bool> Resolving(bResolvingDamageHit, true);
	const FVector Normal=Hit.ImpactNormal.GetSafeNormal();
	const FVector ContactCenter=Normal.IsNearlyZero() ? PhysicsRoot->GetComponentLocation()
		: Hit.ImpactPoint+Normal*PhysicsRoot->GetScaledSphereRadius();
	ProbeElectricWalls(ContactCenter);
	ResolveLaunchedContact(OtherActor, OtherComponent, NormalImpulse, Hit);
}

bool ABasicBallActor::PreparePortalCrossing(const FVector& Entry)
{
	ProbeElectricWalls(Entry);
	return !IsActorBeingDestroyed();
}
void ABasicBallActor::OnPortalCrossed(const FTransform& Map, const FVector& Exit)
{
	LastElectricProbePosition = Exit;
}
void ABasicBallActor::ProbeElectricWalls(const FVector& End)
{
	if (!HasAuthority() || !AllowsElectricWallCharge() || GetBallState()!=EBasicBallState::Launched) { return; }
	if (!ElectricCharge.bActive)
	{
		for (TActorIterator<AHALElectricWallGimmick> It(GetWorld()); It; ++It)
		{ if (It->TryChargeBallAlongSegment(*this,LastElectricProbePosition,End)) { break; } }
	}
	LastElectricProbePosition=End;
}
bool ABasicBallActor::TryElectrifyFromWall(const AHALElectricWallGimmick& Wall)
{
	float Bonus,Seconds;
	if (!HasAuthority() || !IsConfigurationValid() || !AllowsElectricWallCharge() || !CanUseBall()
		|| GetBallState()!=EBasicBallState::Launched || ElectricCharge.bActive || Wall.GetWorld()!=GetWorld()
		|| !Wall.GetBallChargeParameters(Bonus,Seconds)) { return false; }
	HALSound::Broadcast(this,EHALMatchSound::BallCharged,GetActorLocation(),1.f,nullptr,Definition);
	ElectricCharge.bActive=true; ElectricCharge.BonusDamage=Bonus; ElectricCharge.StunSeconds=Seconds;
	ForceNetUpdate(); OnRep_ElectricCharge(); return true;
}
void ABasicBallActor::ConsumeElectricCharge()
{
	if (!HasAuthority() || !ElectricCharge.bActive) { return; }
	ElectricCharge={}; ForceNetUpdate(); OnRep_ElectricCharge();
}
void ABasicBallActor::OnRep_ElectricCharge()
{
	if (ComicFX) { ComicFX->SyncElectricCharge(); }
	OnElectricChargeChanged(ElectricCharge.bActive);
}

void ABasicBallActor::ResolveLaunchedContact(AActor* OtherActor, UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit)
{
	FVehicleHitContext Context;
	Context.SourceActor = this;
	Context.TargetActor = OtherActor;
	Context.InstigatorActor = RepState.LastLauncherPawn;
	Context.InstigatorPlayerId = RepState.LastLauncherPlayerId;
	uint32 CandidateEventSequence = LastResolvedHitEventSequence + 1;
	if (CandidateEventSequence == 0) { ++CandidateEventSequence; }
	Context.ServerHitEventSequence = CandidateEventSequence;
	Context.TargetPhysicsBody = OtherComponent;
	Context.SourcePhysicsBody = PhysicsRoot;
	Context.ImpactPoint = Hit.ImpactPoint;
	Context.ImpactNormal = Hit.ImpactNormal;
	Context.NormalImpulse = -NormalImpulse; // Hit callback delivers impulse on the ball; receiver needs impulse on target.
	Context.SourceVelocity = PhysicsRoot->GetPhysicsLinearVelocity();
	Context.SourceMass = PhysicsRoot->GetMass();
	if (IsValid(OtherComponent) && OtherComponent->IsSimulatingPhysics())
	{
		Context.TargetVelocityAtImpactPoint =
			OtherComponent->GetPhysicsLinearVelocityAtPoint(Hit.ImpactPoint);
	}

	FHALCombatHitRequest Request;
	Request.AttackId = LaunchAction.GetSnapshot().AttackId;
	Request.PulseSequence = LaunchAction.GetPulseSequence();
	Request.Hit = Context;
	Request.bApplyImpact = true;
	if (LaunchAction.GetSnapshot().Impact.Version == EHALImpactVersion::TieredV1)
	{
		Request.Impact.Mode = EHALImpactMode::ExplicitTier;
		Request.Impact.Tier = LaunchAction.GetSnapshot().Impact.Tier;
		Request.Impact.PushPreset = LaunchAction.GetSnapshot().Impact.PushPreset;
	}
	Request.KnockbackStrengthMultiplier = KnockbackStrengthMultiplier;
	Request.ElectricCharge = ElectricCharge;
	const FHALCombatHitResult Resolution = FCombatResolver::ResolveCombatHit(LaunchAction, Request);
	if (Resolution.bHitAccepted)
	{
		HALSound::Broadcast(this,EHALMatchSound::BallHit,Hit.ImpactPoint,1.f,nullptr,Definition);
		ConsumeElectricCharge(); // Resolve accepted, including immune targets; rejected contacts preserve charge.
		LastResolvedHitEventSequence = CandidateEventSequence;
		bool bShouldLogHit = bLogDamageHits;
#if !UE_BUILD_SHIPPING
		bShouldLogHit |= CVarHALBallNetLog.GetValueOnGameThread() > 0;
#endif
		if (bShouldLogHit)
		{
			UE_LOG(LogTemp, Log, TEXT("Ball %s hit vehicle %s, launcher %s, PlayerId=%d EventSeq=%u damage %.1f, impact %.1f, tier %s"),
				*GetName(),
				*GetNameSafe(OtherActor),
				*GetNameSafe(RepState.LastLauncherPawn.Get()),
				RepState.LastLauncherPlayerId,
				LastResolvedHitEventSequence,
				Resolution.ResolvedDamage,
				Resolution.ImpactSpeed,
				LexToString(Resolution.KnockbackTier));
		}
		OnAcceptedVehicleHit();
	}
}

void ABasicBallActor::OnAcceptedVehicleHit()
{
	FinishLaunchAsFree(PostLaunchPickupLockDuration);
}

void ABasicBallActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (!HasActorBegunPlay() && !GetWorld()->IsGameWorld()) { ApplyDefinition(true); }
}

void ABasicBallActor::PreInitializeComponents()
{
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		// Blueprint editor and thumbnail previews spawn the actor into a world that never simulates.
		// OnConstruction already applies the preview configuration there, and the authoritative checks
		// below assume gameplay components a preview actor is not guaranteed to have.
		Super::PreInitializeComponents();
		return;
	}
	if (GetNetMode() != NM_Standalone && GetLocalRole() == ROLE_SimulatedProxy)
	{
		// Preserve PI even if an older Blueprint serialized the actor's former default mode.
		// A per-ball settings asset may override this in its component BeginPlay.
		SetPhysicsReplicationMode(EPhysicsReplicationMode::PredictiveInterpolation);
	}
	bConfigurationValid = ApplyDefinition(false);
	if (!GetMutableDefault<UVehicleKnockbackSettings>()->InitializeRules()) { bConfigurationValid = false; }
	FHALCollisionImpactRules ImpactRules;
	if (GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(ImpactRules)
		&& ImpactRules.Version == EHALImpactVersion::TieredV1 && RuntimeImpactConfig.Version != ImpactRules.Version)
	{
		UE_LOG(LogTemp, Error, TEXT("%s: TieredV1 rules require migrated BallDefinition.Gameplay.Impact. No default fallback."), *GetName());
		bConfigurationValid = false;
	}
	if (!bConfigurationValid)
	{
		if (!PhysicsRoot)
		{
			UE_LOG(LogTemp, Error, TEXT("%s: invalid configuration and no physics root to disable."), *GetName());
		}
		else
		{
			PhysicsRoot->SetSimulatePhysics(false);
			PhysicsRoot->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
	}
	Super::PreInitializeComponents();
}

#if WITH_EDITOR
bool ABasicBallActor::CanEditChange(const FProperty* Property) const
{
	if (ConfigurationSource == EVehicleConfigurationSource::Definition && Property
		&& Property->GetOwnerClass() == StaticClass() && Property->HasAnyPropertyFlags(CPF_Edit)
		&& Property->GetFName() != GET_MEMBER_NAME_CHECKED(ABasicBallActor, ConfigurationSource)
		&& Property->GetFName() != GET_MEMBER_NAME_CHECKED(ABasicBallActor, Definition)
		// Per-level identity is not a legacy tuning value owned by BallDefinition.
		&& Property->GetFName() != GET_MEMBER_NAME_CHECKED(ABasicBallActor, bPrimaryCameraTarget)) { return false; }
	return Super::CanEditChange(Property);
}
#endif
