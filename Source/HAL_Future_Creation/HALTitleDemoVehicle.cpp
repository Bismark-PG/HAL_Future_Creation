#include "HALTitleDemoVehicle.h"

#include "HALPlayerState.h"
#include "HALAbilitySystemComponent.h"
#include "HALHealthAttributeSet.h"
#include "HALUltimateEnergy.h"
#include "HALGameFlowPermissions.h"
#include "HALGameplayTags.h"
#include "HALSideShiftComponent.h"
#include "HALHookComponent.h"
#include "HALBatarang.h"
#include "BallControlComponent.h"
#include "BasicBallActor.h"
#include "HALSpecialBall.h"
#include "HALSpecialBallPad.h"
#include "HALBlackHoleBall.h"
#include "HALMeteorBall.h"
#include "HALTimedBombBall.h"
#include "HALHomingBall.h"
#include "HALMatchGameState.h"
#include "Algo/RandomShuffle.h"
#include "HALElectricWallGimmick.h"
#include "HALElectricSphereGimmick.h"
#include "HALEnergyPulse.h"
#include "SpringPunchGimmick.h"
#include "HALBlackHole.h"
#include "HALArenaPortal.h"
#include "HALExpandingHealingArea.h"
#include "HALExpandingSlipperyArea.h"
#include "HALExpandingEnergyArea.h"
#include "ArcadeVehicleMovementComponent.h"
#include "VehicleRecoveryComponent.h"
#include "HALVehiclePresentationComponent.h"
#include "Components/ActorComponent.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarHALTitleDemoLog(
	TEXT("hal.TitleDemoLog"), 0,
	TEXT("Title demo AI: log controller/behavior/skill/launch/hazard/reset decisions. 0=off, 1=on."));

namespace
{
	float SignedHeadingAngleDeg(const FVector& Forward2D, const FVector& ToTarget2D)
	{
		if (Forward2D.IsNearlyZero() || ToTarget2D.IsNearlyZero()) { return 0.f; }
		return FMath::RadiansToDegrees(FMath::Atan2(
			FVector::CrossProduct(Forward2D, ToTarget2D).Z,
			FVector::DotProduct(Forward2D, ToTarget2D)));
	}

	FVector ResolveGimmickAimPoint(const AActor* Gimmick)
	{
		if (!IsValid(Gimmick)) { return FVector::ZeroVector; }
		if (Gimmick->IsA<AHALEnergyPulse>())
		{
			return Gimmick->GetActorLocation() + Gimmick->GetActorForwardVector().GetSafeNormal2D() * 500.f;
		}
		if (Gimmick->IsA<ASpringPunchGimmick>())
		{
			return Gimmick->GetActorLocation() + Gimmick->GetActorForwardVector().GetSafeNormal2D() * 350.f;
		}
		return Gimmick->GetActorLocation();
	}

	struct FElectricHazardCapsule2D
	{
		FVector SegA = FVector::ZeroVector;
		FVector SegB = FVector::ZeroVector;
		float Radius = 0.f;
		bool bIsWall = false;
	};

	bool ExtractElectricHazardCapsule2D(const AHALElectricWallGimmick* Hazard, FElectricHazardCapsule2D& Out)
	{
		if (!IsValid(Hazard) || Hazard->IsActorBeingDestroyed()) { return false; }
		UPrimitiveComponent* Surface = Hazard->GetEnergizedSurface();
		if (!Surface) { return false; }

		if (const USphereComponent* Sphere = Cast<USphereComponent>(Surface))
		{
			Out.SegA = Sphere->GetComponentLocation();
			Out.SegA.Z = 0.f;
			Out.SegB = Out.SegA;
			Out.Radius = FMath::Max(50.f, Sphere->GetScaledSphereRadius());
			Out.bIsWall = false;
			return true;
		}

		TInlineComponentArray<UCapsuleComponent*> Pillars;
		Hazard->GetComponents(Pillars);
		Pillars.RemoveAll([](const UCapsuleComponent* Cap) { return !IsValid(Cap); });

		const UBoxComponent* Box = Cast<UBoxComponent>(Surface);
		const float BoxY = Box ? Box->GetScaledBoxExtent().Y : 30.f;
		float PillarR = 70.f;

		if (Pillars.Num() >= 2)
		{
			Out.SegA = Pillars[0]->GetComponentLocation();
			Out.SegB = Pillars[1]->GetComponentLocation();
			Out.SegA.Z = 0.f;
			Out.SegB.Z = 0.f;
			PillarR = FMath::Max(Pillars[0]->GetScaledCapsuleRadius(), Pillars[1]->GetScaledCapsuleRadius());
		}
		else
		{
			const FVector Center = Box ? Box->GetComponentLocation() : Hazard->GetActorLocation();
			const FVector AxisX = (Box ? Box->GetForwardVector() : Hazard->GetActorForwardVector()).GetSafeNormal2D();
			const float HalfLen = Box ? (Box->GetScaledBoxExtent().X + 90.f) : 600.f;
			Out.SegA = FVector(Center.X - AxisX.X * HalfLen, Center.Y - AxisX.Y * HalfLen, 0.f);
			Out.SegB = FVector(Center.X + AxisX.X * HalfLen, Center.Y + AxisX.Y * HalfLen, 0.f);
		}

		Out.Radius = FMath::Max(PillarR, BoxY);
		Out.bIsWall = FVector::DistSquared2D(Out.SegA, Out.SegB) > FMath::Square(25.f);
		return true;
	}

	FVector ClosestPointOnSegment2D(const FVector& P, const FVector& A, const FVector& B)
	{
		const FVector AB(B.X - A.X, B.Y - A.Y, 0.f);
		const float LenSq = AB.SizeSquared2D();
		if (LenSq <= KINDA_SMALL_NUMBER)
		{
			return FVector(A.X, A.Y, 0.f);
		}
		const float T = FMath::Clamp(((P.X - A.X) * AB.X + (P.Y - A.Y) * AB.Y) / LenSq, 0.f, 1.f);
		return FVector(A.X + AB.X * T, A.Y + AB.Y * T, 0.f);
	}

	float SegmentToSegmentDist2D(const FVector& P0, const FVector& P1, const FVector& Q0, const FVector& Q1, FVector& OutClosestOnQ)
	{
		const FVector D1(P1.X - P0.X, P1.Y - P0.Y, 0.f);
		const FVector D2(Q1.X - Q0.X, Q1.Y - Q0.Y, 0.f);
		const float Denom = D1.X * D2.Y - D1.Y * D2.X;
		if (FMath::Abs(Denom) > KINDA_SMALL_NUMBER)
		{
			const FVector Delta(Q0.X - P0.X, Q0.Y - P0.Y, 0.f);
			const float T = (Delta.X * D2.Y - Delta.Y * D2.X) / Denom;
			const float U = (Delta.X * D1.Y - Delta.Y * D1.X) / Denom;
			if (T >= 0.f && T <= 1.f && U >= 0.f && U <= 1.f)
			{
				OutClosestOnQ = FVector(Q0.X + D2.X * U, Q0.Y + D2.Y * U, 0.f);
				return 0.f;
			}
		}

		FVector BestQ = FVector(Q0.X, Q0.Y, 0.f);
		float BestDistSq = MAX_flt;

		auto TryPair = [&](const FVector& Pt, const FVector& Closest, const FVector& QCandidate)
		{
			const float DistSq = FMath::Square(Pt.X - Closest.X) + FMath::Square(Pt.Y - Closest.Y);
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				BestQ = QCandidate;
			}
		};

		const FVector C_P0_Q = ClosestPointOnSegment2D(P0, Q0, Q1);
		TryPair(P0, C_P0_Q, C_P0_Q);
		const FVector C_P1_Q = ClosestPointOnSegment2D(P1, Q0, Q1);
		TryPair(P1, C_P1_Q, C_P1_Q);
		const FVector C_Q0_P = ClosestPointOnSegment2D(Q0, P0, P1);
		TryPair(Q0, C_Q0_P, FVector(Q0.X, Q0.Y, 0.f));
		const FVector C_Q1_P = ClosestPointOnSegment2D(Q1, P0, P1);
		TryPair(Q1, C_Q1_P, FVector(Q1.X, Q1.Y, 0.f));

		OutClosestOnQ = BestQ;
		return FMath::Sqrt(BestDistSq);
	}
}

void AHALTitleDemoController::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	if (IsValid(this) && GetNetMode() != NM_Client)
	{
		InitPlayerState();
	}
}

void AHALTitleDemoController::InitPlayerState()
{
	if (GetNetMode() == NM_Client || PlayerState || !GetWorld()) { return; }
	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.Instigator = GetInstigator();
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	if (AHALPlayerState* State = GetWorld()->SpawnActor<AHALPlayerState>(AHALPlayerState::StaticClass(), Params))
	{
		SetPlayerState(State);
		State->SetIsABot(true);
	}
}

void AHALTitleDemoController::AssignDemoPlayerId(int32 Id)
{
	if (PlayerState)
	{
		PlayerState->SetPlayerId(Id);
	}
}

AHALTitleDemoVehicle::AHALTitleDemoVehicle()
{
	ConfigurationSource = EVehicleConfigurationSource::Definition;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	AutoPossessAI = EAutoPossessAI::Disabled;
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
}

void AHALTitleDemoVehicle::OnConstruction(const FTransform& Transform)
{
	ConfigurationSource = EVehicleConfigurationSource::Definition;
	Super::OnConstruction(Transform);
}

void AHALTitleDemoVehicle::PreInitializeComponents()
{
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	AutoPossessAI = EAutoPossessAI::Disabled;
	ConfigurationSource = EVehicleConfigurationSource::Definition;
	if (NetworkPhysicsSettings)
	{
		// Ordinary server-authoritative rigid body simulation without player network physics history.
		NetworkPhysicsSettings->SettingsDataAsset = nullptr;
	}
	Super::PreInitializeComponents();
}

void AHALTitleDemoVehicle::BeginPlay()
{
	Super::BeginPlay();
	SpawnTransform = GetActorTransform();
	WobblePhase = FMath::FRandRange(0.f, 2.f * PI);
	if (bHideForwardArrow && ForwardArrow)
	{
		ForwardArrow->SetHiddenInGame(true);
	}
	if (IsValid(FollowCameraActor))
	{
		FollowCameraActor->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
		CameraOffset = FollowCameraActor->GetActorLocation() - GetActorLocation();
		SetActorTickEnabled(true);
	}
	if (!HasAuthority() || !IsConfigurationValid()) { return; }
	SpawnDemoController();
	const double Now = GetWorld()->GetTimeSeconds();
	NextSkillTime = Now + FMath::FRandRange(InitialSkillDelayMin, FMath::Max(InitialSkillDelayMin, InitialSkillDelayMax));
	BehaviorExpiresAt = Now + FMath::FRandRange(1.5f, 4.5f);
	bWakesTitleBalls = (DemoSlot == 0);
	if (bStartSleepingUntilMenu && !GetWorld()->GetGameState<AHALMatchGameState>())
	{
		ApplyDemoSleepState();
		if (bWakesTitleBalls)
		{
			SetTitleWorldBallsActive(GetWorld(), false);
		}
		GetWorldTimerManager().SetTimer(
			StandaloneFallbackTimer,
			FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				if (!bDemoStateExternallyControlled && !bDemoActive)
				{
					SetDemoActive(true, 0.f);
				}
			}),
			0.6f, false);
	}
	else
	{
		ApplyDemoWakeState();
	}
}

void AHALTitleDemoVehicle::SpawnDemoController()
{
	UWorld* World = GetWorld();
	if (!World) { return; }
	FActorSpawnParameters Params;
	Params.Instigator = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	DemoController = World->SpawnActor<AHALTitleDemoController>(
		AHALTitleDemoController::StaticClass(), GetActorLocation(), GetActorRotation(), Params);
	if (!IsValid(DemoController))
	{
		UE_LOG(LogTemp, Warning, TEXT("%s: failed to spawn AHALTitleDemoController."), *GetNameSafe(this));
		return;
	}
	int32 Slot = 0;
	for (TActorIterator<AHALTitleDemoController> It(World); It; ++It)
	{
		if (*It != DemoController && IsValid(*It)) { ++Slot; }
	}
	DemoSlot = Slot;
	DemoController->AssignDemoPlayerId(Slot);
	DemoController->Possess(this);
	UE_CLOG(CVarHALTitleDemoLog.GetValueOnGameThread() > 0, LogTemp, Log,
		TEXT("TitleDemo %s possessed by %s (PlayerId=%d)"),
		*GetNameSafe(this), *GetNameSafe(DemoController), Slot);
}

void AHALTitleDemoVehicle::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(AITimer);
	GetWorldTimerManager().ClearTimer(SpecialBallTimer);
	GetWorldTimerManager().ClearTimer(DemoWakeTimer);
	GetWorldTimerManager().ClearTimer(StandaloneFallbackTimer);
	AHALTitleDemoController* Old = DemoController;
	DemoController = nullptr;
	Super::EndPlay(EndPlayReason);
	if (IsValid(Old) && (EndPlayReason == EEndPlayReason::Destroyed || EndPlayReason == EEndPlayReason::RemovedFromWorld))
	{
		Old->Destroy();
	}
}

void AHALTitleDemoVehicle::SetWorldTitleDemoActive(UWorld* World, bool bActive, float WarmupDelaySeconds)
{
	if (!World || World->bIsTearingDown || World->GetGameState<AHALMatchGameState>())
	{
		return;
	}
	TArray<AHALTitleDemoVehicle*> Cars;
	for (TActorIterator<AHALTitleDemoVehicle> It(World); It; ++It)
	{
		AHALTitleDemoVehicle* Car = *It;
		if (IsValid(Car) && !Car->IsActorBeingDestroyed())
		{
			Cars.Add(Car);
		}
	}
	if (!bActive)
	{
		for (AHALTitleDemoVehicle* Car : Cars)
		{
			Car->bDemoStateExternallyControlled = true;
			Car->SetDemoActive(false, 0.f);
		}
		SetTitleWorldBallsActive(World, false);
		return;
	}
	if (Cars.IsEmpty())
	{
		SetTitleWorldBallsActive(World, true);
		return;
	}
	for (int32 Index = 0; Index < Cars.Num(); ++Index)
	{
		AHALTitleDemoVehicle* Car = Cars[Index];
		Car->bDemoStateExternallyControlled = true;
		Car->bWakesTitleBalls = (Index == 0);
		const float Delay = WarmupDelaySeconds > 0.f
			? (WarmupDelaySeconds + float(Index) * Car->StaggerWakeIntervalSeconds)
			: (float(Index) * Car->StaggerWakeIntervalSeconds * 0.5f);
		Car->SetDemoActive(true, Delay);
	}
}

void AHALTitleDemoVehicle::SetTitleWorldBallsActive(UWorld* World, bool bActive)
{
	if (!World || World->bIsTearingDown || World->GetGameState<AHALMatchGameState>())
	{
		return;
	}
	for (TActorIterator<ABasicBallActor> It(World); It; ++It)
	{
		ABasicBallActor* Ball = *It;
		if (!IsValid(Ball) || Ball->IsActorBeingDestroyed())
		{
			continue;
		}
		USphereComponent* Root = Ball->GetPhysicsRoot();
		if (!bActive)
		{
			if (Root)
			{
				if (Root->IsSimulatingPhysics())
				{
					Root->SetPhysicsLinearVelocity(FVector::ZeroVector);
					Root->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
					Root->PutRigidBodyToSleep();
				}
				Root->SetSimulatePhysics(false);
			}
			Ball->SetActorTickEnabled(false);
			Ball->SetActorHiddenInGame(true);
		}
		else
		{
			Ball->SetActorHiddenInGame(false);
			Ball->SetActorTickEnabled(true);
			if (Root && Ball->GetBallState() != EBasicBallState::Controlled)
			{
				Root->SetSimulatePhysics(true);
				Root->WakeRigidBody();
			}
		}
	}
}

void AHALTitleDemoVehicle::SetDemoActive(bool bActive, float DelaySeconds)
{
	GetWorldTimerManager().ClearTimer(DemoWakeTimer);
	GetWorldTimerManager().ClearTimer(StandaloneFallbackTimer);
	if (!bActive)
	{
		ApplyDemoSleepState();
		return;
	}
	if (bDemoActive)
	{
		if (bWakesTitleBalls)
		{
			SetTitleWorldBallsActive(GetWorld(), true);
		}
		if (bEnableAI && HasAuthority() && IsConfigurationValid() && !GetWorldTimerManager().IsTimerActive(AITimer))
		{
			GetWorldTimerManager().SetTimer(
				AITimer, this, &ThisClass::UpdateAI, FMath::Max(0.02f, AIUpdateInterval), true,
				FMath::FRandRange(0.02f, FMath::Max(0.02f, AIUpdateInterval)));
		}
		return;
	}
	if (DelaySeconds > KINDA_SMALL_NUMBER && GetWorld() && !GetWorld()->bIsTearingDown)
	{
		GetWorldTimerManager().SetTimer(DemoWakeTimer, this, &ThisClass::ApplyDemoWakeState, DelaySeconds, false);
		return;
	}
	ApplyDemoWakeState();
}

void AHALTitleDemoVehicle::ApplyDemoSleepState()
{
	bDemoActive = false;
	GetWorldTimerManager().ClearTimer(AITimer);
	GetWorldTimerManager().ClearTimer(SpecialBallTimer);
	ApplyVehicleInputCommand(FVehicleInputCmd{});
	if (BallControl && BallControl->GetHeldBall())
	{
		BallControl->ReleaseForRecovery();
	}
	if (CollisionRoot)
	{
		if (CollisionRoot->IsSimulatingPhysics())
		{
			CollisionRoot->SetPhysicsLinearVelocity(FVector::ZeroVector);
			CollisionRoot->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
			CollisionRoot->PutRigidBodyToSleep();
		}
		CollisionRoot->SetSimulatePhysics(false);
	}
	SetActorTickEnabled(false);
	for (UActorComponent* Comp : GetComponents())
	{
		if (IsValid(Comp) && Comp->IsComponentTickEnabled())
		{
			PausedTickComponents.AddUnique(Comp);
			Comp->SetComponentTickEnabled(false);
		}
	}
	SetActorHiddenInGame(true);
}

void AHALTitleDemoVehicle::ApplyDemoWakeState()
{
	UWorld* World = GetWorld();
	if (IsActorBeingDestroyed() || !World || World->bIsTearingDown)
	{
		return;
	}
	bDemoActive = true;
	if (bWakesTitleBalls)
	{
		SetTitleWorldBallsActive(World, true);
	}
	SetActorHiddenInGame(false);
	for (TWeakObjectPtr<UActorComponent>& WeakComp : PausedTickComponents)
	{
		if (UActorComponent* Comp = WeakComp.Get(); IsValid(Comp))
		{
			Comp->SetComponentTickEnabled(true);
		}
	}
	PausedTickComponents.Reset();
	if (CollisionRoot)
	{
		CollisionRoot->SetSimulatePhysics(true);
		CollisionRoot->WakeRigidBody();
	}
	SetActorTickEnabled(IsValid(FollowCameraActor));
	NextWorldCacheRefreshAt = -1.;
	NextBallCacheRefreshAt = -1.;
	StuckSince = -1.;
	CrowdedSince = -1.;
	const double Now = World->GetTimeSeconds();
	NextSkillTime = Now + FMath::FRandRange(InitialSkillDelayMin, FMath::Max(InitialSkillDelayMin, InitialSkillDelayMax));
	if (bEnableAI && HasAuthority() && IsConfigurationValid())
	{
		const float Interval = FMath::Max(0.02f, AIUpdateInterval);
		GetWorldTimerManager().SetTimer(
			AITimer, this, &ThisClass::UpdateAI, Interval, true,
			FMath::FRandRange(0.02f, Interval));
	}
	if (DemoSlot == 0 && bEnableDemoSpecialBallSpawns && !World->GetGameState<AHALMatchGameState>())
	{
		GetWorldTimerManager().SetTimer(
			SpecialBallTimer, this, &ThisClass::TrySpawnDemoSpecialBall,
			FMath::Max(1.f, SpecialBallSpawnInterval), true, FMath::Max(1.f, SpecialBallInitialDelay));
	}
}

void AHALTitleDemoVehicle::RefreshActorCaches(double Now)
{
	UWorld* World = GetWorld();
	if (!World) { return; }

	if (NextWorldCacheRefreshAt < 0. || Now >= NextWorldCacheRefreshAt)
	{
		NextWorldCacheRefreshAt = Now + FMath::Max(0.2f, WorldActorCacheInterval);
		CachedRivals.Reset();
		for (TActorIterator<ATestVehiclePawn> It(World); It; ++It)
		{
			if (*It != this && IsValid(*It) && !(*It)->IsActorBeingDestroyed())
			{
				CachedRivals.Add(*It);
			}
		}

		CachedElectricHazards.Reset();
		for (TActorIterator<AHALElectricWallGimmick> It(World); It; ++It)
		{
			if (IsValid(*It) && !(*It)->IsActorBeingDestroyed())
			{
				CachedElectricHazards.Add(*It);
			}
		}

		CachedStaticGimmicks.Reset();
		const float MaxDistSq = FMath::Square(GimmickSearchRadius);
		auto CollectStatic = [&](AActor* Actor)
		{
			if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) { return; }
			if (FVector::DistSquared2D(ResolvedArenaCenter, Actor->GetActorLocation()) <= MaxDistSq)
			{
				CachedStaticGimmicks.Add(Actor);
			}
		};
		for (TActorIterator<AHALEnergyPulse> It(World); It; ++It) { CollectStatic(*It); }
		for (TActorIterator<ASpringPunchGimmick> It(World); It; ++It) { CollectStatic(*It); }
		for (TActorIterator<AHALBlackHole> It(World); It; ++It) { CollectStatic(*It); }
		for (TActorIterator<AHALArenaPortal> It(World); It; ++It) { CollectStatic(*It); }
		for (TActorIterator<AHALExpandingHealingArea> It(World); It; ++It) { CollectStatic(*It); }
		for (TActorIterator<AHALExpandingSlipperyArea> It(World); It; ++It) { CollectStatic(*It); }
		for (TActorIterator<AHALExpandingEnergyArea> It(World); It; ++It) { CollectStatic(*It); }
	}

	if (NextBallCacheRefreshAt < 0. || Now >= NextBallCacheRefreshAt)
	{
		NextBallCacheRefreshAt = Now + FMath::Max(0.1f, BallCacheInterval);
		CachedBalls.Reset();
		for (TActorIterator<ABasicBallActor> It(World); It; ++It)
		{
			if (IsValid(*It) && !(*It)->IsActorBeingDestroyed())
			{
				CachedBalls.Add(*It);
			}
		}
	}
}

void AHALTitleDemoVehicle::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!IsValid(FollowCameraActor))
	{
		SetActorTickEnabled(false);
		return;
	}
	const FVector Goal = GetActorLocation() + CameraOffset;
	const FVector Next = CameraFollowSpeed <= 0.f
		? Goal
		: FMath::VInterpTo(FollowCameraActor->GetActorLocation(), Goal, DeltaSeconds, CameraFollowSpeed);
	FollowCameraActor->SetActorLocation(Next);
}

void AHALTitleDemoVehicle::FellOutOfWorld(const UDamageType& DamageType)
{
	if (HasAuthority())
	{
		ResetToSpawn();
	}
}

void AHALTitleDemoVehicle::ResetToSpawn()
{
	if (BallControl && BallControl->GetHeldBall())
	{
		BallControl->ReleaseForRecovery();
	}
	if (CollisionRoot)
	{
		CollisionRoot->SetPhysicsLinearVelocity(FVector::ZeroVector);
		CollisionRoot->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
	}
	SetActorLocationAndRotation(
		SpawnTransform.GetLocation() + FVector(0.f, 0.f, RespawnLift),
		SpawnTransform.GetRotation(),
		false, nullptr, ETeleportType::TeleportPhysics);
	StuckSince = -1.;
	EscapeUntil = -1.;
	EscapeDriftUntil = -1.;
	FlippedSince = -1.;
	CrowdedSince = -1.;
	HazardReverseUntil = -1.;
	HazardFleeUntil = -1.;
	AvoidingElectricHazard.Reset();
	AvoidingElectricSide = 0;
	if (IsValid(FollowCameraActor))
	{
		FollowCameraActor->SetActorLocation(GetActorLocation() + CameraOffset);
	}
	UE_CLOG(CVarHALTitleDemoLog.GetValueOnGameThread() > 0, LogTemp, Log,
		TEXT("TitleDemo %s reset to spawn."), *GetNameSafe(this));
}

void AHALTitleDemoVehicle::KeepHealthFull()
{
	if (!bKeepHealthFull) { return; }
	UHALAbilitySystemComponent* ASC = Cast<UHALAbilitySystemComponent>(GetAbilitySystemComponent());
	if (!ASC || !ASC->IsHealthInitialized()) { return; }
	const float MaxHP = ASC->GetNumericAttributeBase(UHALHealthAttributeSet::GetMaxHPAttribute());
	if (MaxHP > 0.f && ASC->GetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute()) < MaxHP)
	{
		ASC->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(), MaxHP);
	}
}

void AHALTitleDemoVehicle::ResolveArenaCenter()
{
	bArenaCenterResolved = true;
	if (!bAutoArenaCenter)
	{
		ResolvedArenaCenter = ArenaCenter;
		return;
	}
	FVector Sum = FVector::ZeroVector;
	int32 Count = 0;
	for (TActorIterator<AHALTitleDemoVehicle> It(GetWorld()); It; ++It)
	{
		if (IsValid(*It) && !It->IsActorBeingDestroyed())
		{
			Sum += It->GetActorLocation();
			++Count;
		}
	}
	ResolvedArenaCenter = Count > 0 ? Sum / float(Count) : GetActorLocation();
}

ATestVehiclePawn* AHALTitleDemoVehicle::FindNearestRival() const
{
	const FVector MyLoc = GetActorLocation();
	ATestVehiclePawn* Best = nullptr;
	float BestDistSq = MAX_flt;
	for (const TWeakObjectPtr<ATestVehiclePawn>& Entry : CachedRivals)
	{
		ATestVehiclePawn* Candidate = Entry.Get();
		if (Candidate == this || !IsValid(Candidate) || Candidate->IsActorBeingDestroyed() || !Candidate->IsConfigurationValid())
		{
			continue;
		}
		const float DistSq = FVector::DistSquared2D(MyLoc, Candidate->GetActorLocation());
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			Best = Candidate;
		}
	}
	return Best;
}

ATestVehiclePawn* AHALTitleDemoVehicle::PickRandomRival(const ATestVehiclePawn* Exclude) const
{
	TArray<ATestVehiclePawn*> Candidates;
	for (const TWeakObjectPtr<ATestVehiclePawn>& Entry : CachedRivals)
	{
		ATestVehiclePawn* Candidate = Entry.Get();
		if (Candidate == this || !IsValid(Candidate) || Candidate->IsActorBeingDestroyed() || !Candidate->IsConfigurationValid())
		{
			continue;
		}
		Candidates.Add(Candidate);
	}
	if (Candidates.IsEmpty()) { return nullptr; }
	if (Candidates.Num() > 1 && Exclude)
	{
		Candidates.RemoveAll([Exclude](const ATestVehiclePawn* Entry) { return Entry == Exclude; });
	}
	return Candidates[FMath::RandHelper(Candidates.Num())];
}

ABasicBallActor* AHALTitleDemoVehicle::FindNearestFreeBall() const
{
	const FVector MyLoc = GetActorLocation();
	ABasicBallActor* Best = nullptr;
	float BestDistSq = MAX_flt;
	for (const TWeakObjectPtr<ABasicBallActor>& Entry : CachedBalls)
	{
		ABasicBallActor* Ball = Entry.Get();
		if (!IsValid(Ball) || Ball->IsActorBeingDestroyed() || !Ball->IsConfigurationValid()
			|| Ball->GetBallState() != EBasicBallState::Free)
		{
			continue;
		}
		const FVector BallLoc = Ball->GetActorLocation();
		if (FMath::Abs(BallLoc.Z - MyLoc.Z) > 600.f) { continue; }
		const float DistSq = FVector::DistSquared2D(MyLoc, BallLoc);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			Best = Ball;
		}
	}
	return Best;
}

ABasicBallActor* AHALTitleDemoVehicle::FindNearestFreeSpecialBall() const
{
	const FVector MyLoc = GetActorLocation();
	ABasicBallActor* Best = nullptr;
	float BestDistSq = MAX_flt;
	for (const TWeakObjectPtr<ABasicBallActor>& Entry : CachedBalls)
	{
		AHALSpecialBall* Ball = Cast<AHALSpecialBall>(Entry.Get());
		if (!IsValid(Ball) || Ball->IsActorBeingDestroyed() || !Ball->IsConfigurationValid()
			|| Ball->GetBallState() != EBasicBallState::Free)
		{
			continue;
		}
		const FVector BallLoc = Ball->GetActorLocation();
		if (FMath::Abs(BallLoc.Z - MyLoc.Z) > 600.f) { continue; }
		const float DistSq = FVector::DistSquared2D(MyLoc, BallLoc);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			Best = Ball;
		}
	}
	return Best;
}

ATestVehiclePawn* AHALTitleDemoVehicle::FindBallHolder() const
{
	const FVector MyLoc = GetActorLocation();
	ATestVehiclePawn* BestHolder = nullptr;
	float BestDistSq = MAX_flt;
	for (const TWeakObjectPtr<ABasicBallActor>& Entry : CachedBalls)
	{
		const ABasicBallActor* Ball = Entry.Get();
		if (!IsValid(Ball) || Ball->IsActorBeingDestroyed() || Ball->GetBallState() != EBasicBallState::Controlled)
		{
			continue;
		}
		ATestVehiclePawn* Holder = Cast<ATestVehiclePawn>(Ball->GetControlledBy());
		if (!IsValid(Holder) || Holder == this || Holder->IsActorBeingDestroyed() || !Holder->IsConfigurationValid())
		{
			continue;
		}
		const float DistSq = FVector::DistSquared2D(MyLoc, Holder->GetActorLocation());
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			BestHolder = Holder;
		}
	}
	return BestHolder;
}

AActor* AHALTitleDemoVehicle::PickRandomGimmick(double Now) const
{
	const float MaxDistSq = FMath::Square(GimmickSearchRadius);
	TArray<AActor*> Pool;
	Pool.Reserve(CachedStaticGimmicks.Num() + CachedElectricHazards.Num());

	for (const TWeakObjectPtr<AActor>& Entry : CachedStaticGimmicks)
	{
		AActor* Actor = Entry.Get();
		if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
		{
			Pool.Add(Actor);
		}
	}
	if (Now >= AvoidElectricUntil)
	{
		for (const TWeakObjectPtr<AHALElectricWallGimmick>& Entry : CachedElectricHazards)
		{
			AHALElectricWallGimmick* Electric = Entry.Get();
			if (IsValid(Electric) && !Electric->IsActorBeingDestroyed()
				&& Electric->GetEnergizedSurface() != nullptr
				&& FVector::DistSquared2D(ResolvedArenaCenter, Electric->GetActorLocation()) <= MaxDistSq)
			{
				Pool.Add(Electric);
			}
		}
	}

	if (Pool.IsEmpty()) { return nullptr; }
	if (Pool.Num() >= 2 && TargetGimmick.IsValid())
	{
		AActor* Previous = TargetGimmick.Get();
		Pool.RemoveAll([Previous](const AActor* Entry) { return Entry == Previous; });
	}
	return Pool[FMath::RandHelper(Pool.Num())];
}

AHALElectricWallGimmick* AHALTitleDemoVehicle::FindNearestActiveElectricHazard(float MaxRadius, FVector* OutClosestPoint) const
{
	if (MaxRadius <= 0.f) { return nullptr; }
	const FVector MyLoc = GetActorLocation();
	AHALElectricWallGimmick* Best = nullptr;
	float BestSurfDist = MaxRadius;
	FVector BestClosest = MyLoc;
	FElectricHazardCapsule2D Cap;
	for (const TWeakObjectPtr<AHALElectricWallGimmick>& Entry : CachedElectricHazards)
	{
		AHALElectricWallGimmick* Hazard = Entry.Get();
		if (!ExtractElectricHazardCapsule2D(Hazard, Cap))
		{
			continue;
		}
		const FVector Closest = ClosestPointOnSegment2D(MyLoc, Cap.SegA, Cap.SegB);
		const float SurfDist = FMath::Max(0.f, FVector::Dist2D(MyLoc, Closest) - Cap.Radius);
		if (SurfDist <= BestSurfDist)
		{
			BestSurfDist = SurfDist;
			Best = Hazard;
			BestClosest = FVector(Closest.X, Closest.Y, MyLoc.Z);
		}
	}
	if (Best && OutClosestPoint)
	{
		*OutClosestPoint = BestClosest;
	}
	return Best;
}

bool AHALTitleDemoVehicle::IsPointNearElectricHazard(const FVector& Point, float ExtraMargin) const
{
	FElectricHazardCapsule2D Cap;
	for (const TWeakObjectPtr<AHALElectricWallGimmick>& Entry : CachedElectricHazards)
	{
		if (!ExtractElectricHazardCapsule2D(Entry.Get(), Cap)) { continue; }
		const FVector Closest = ClosestPointOnSegment2D(Point, Cap.SegA, Cap.SegB);
		if (FVector::Dist2D(Point, Closest) <= Cap.Radius + ExtraMargin)
		{
			return true;
		}
	}
	return false;
}

bool AHALTitleDemoVehicle::AdjustGoalAroundElectricHazards(const FVector& MyLoc, const FVector& MyFwd, const AActor* AllowedGimmick, FVector& InOutGoal)
{
	if (ElectricAvoidMargin <= 0.f)
	{
		AvoidingElectricHazard.Reset();
		AvoidingElectricSide = 0;
		return false;
	}

	AHALElectricWallGimmick* BestHazard = nullptr;
	FElectricHazardCapsule2D BestCap;
	FVector BestClosestToMe = FVector::ZeroVector;
	float BestSurfDist = MAX_flt;
	float BestClosestMeDist = MAX_flt;

	FElectricHazardCapsule2D Cap;
	const bool bHasGoalSpan = FVector::DistSquared2D(MyLoc, InOutGoal) > FMath::Square(60.f);
	for (const TWeakObjectPtr<AHALElectricWallGimmick>& Entry : CachedElectricHazards)
	{
		AHALElectricWallGimmick* Hazard = Entry.Get();
		if (Hazard == AllowedGimmick || !ExtractElectricHazardCapsule2D(Hazard, Cap))
		{
			continue;
		}
		const float ClearRadius = Cap.Radius + ElectricAvoidMargin;
		const FVector ClosestToMe = ClosestPointOnSegment2D(MyLoc, Cap.SegA, Cap.SegB);
		const float MyCenterDist = FVector::Dist2D(MyLoc, ClosestToMe);
		const float MySurfDist = MyCenterDist - Cap.Radius;
		FVector ClosestOnPath;
		const float PathDist = SegmentToSegmentDist2D(MyLoc, InOutGoal, Cap.SegA, Cap.SegB, ClosestOnPath);
		const bool bPathBlocked = bHasGoalSpan && PathDist < ClearRadius;
		const bool bTooClose = MySurfDist < ElectricAvoidMargin;
		if (!bPathBlocked && !bTooClose)
		{
			continue;
		}
		if (MyCenterDist < BestClosestMeDist)
		{
			BestClosestMeDist = MyCenterDist;
			BestHazard = Hazard;
			BestCap = Cap;
			BestClosestToMe = ClosestToMe;
			BestSurfDist = MySurfDist;
		}
	}

	if (!BestHazard)
	{
		AvoidingElectricHazard.Reset();
		AvoidingElectricSide = 0;
		return false;
	}

	const float ClearRadius = BestCap.Radius + ElectricAvoidMargin;
	if (BestCap.bIsWall)
	{
		const FVector SegDir = (BestCap.SegB - BestCap.SegA).GetSafeNormal2D();
		FVector WallNormal(-SegDir.Y, SegDir.X, 0.f);
		if (FVector::DotProduct(FVector(MyLoc.X - BestClosestToMe.X, MyLoc.Y - BestClosestToMe.Y, 0.f), WallNormal) < 0.f)
		{
			WallNormal = -WallNormal;
		}

		const float SideOffset = BestSurfDist < ElectricAvoidMargin + 220.f ? (ClearRadius * 0.65f) : (ClearRadius * 0.25f);
		const FVector EndA = BestCap.SegA - SegDir * (ClearRadius + 110.f) + WallNormal * SideOffset;
		const FVector EndB = BestCap.SegB + SegDir * (ClearRadius + 110.f) + WallNormal * SideOffset;

		int8 Side = (AvoidingElectricHazard.Get() == BestHazard && AvoidingElectricSide != 0) ? AvoidingElectricSide : 0;
		if (Side == 0)
		{
			auto ScoreEnd = [&](const FVector& End) -> float
			{
				const FVector ToEnd = (End - FVector(MyLoc.X, MyLoc.Y, 0.f)).GetSafeNormal2D();
				const float FwdDot = MyFwd.IsNearlyZero() ? 0.f : FVector::DotProduct(MyFwd, ToEnd);
				return FVector::Dist2D(MyLoc, End) + FVector::Dist2D(End, InOutGoal) - 180.f * FwdDot;
			};
			Side = ScoreEnd(EndA) <= ScoreEnd(EndB) ? -1 : 1;
		}

		AvoidingElectricHazard = BestHazard;
		AvoidingElectricSide = Side;

		FVector Chosen = Side < 0 ? EndA : EndB;
		if (BestSurfDist < ElectricAvoidMargin * 0.55f)
		{
			Chosen += WallNormal * (ElectricAvoidMargin * 0.7f);
		}
		InOutGoal = FVector(Chosen.X, Chosen.Y, MyLoc.Z);
		return true;
	}

	// Sphere avoidance: step tangentially around the radius and peel outward if already close.
	const FVector ToCenter = (BestCap.SegA - FVector(MyLoc.X, MyLoc.Y, 0.f)).GetSafeNormal2D();
	const FVector Perp = ToCenter.IsNearlyZero() ? FVector::RightVector : FVector(-ToCenter.Y, ToCenter.X, 0.f);
	int8 Side = (AvoidingElectricHazard.Get() == BestHazard && AvoidingElectricSide != 0) ? AvoidingElectricSide : 0;
	if (Side == 0)
	{
		const FVector PosDetour = BestCap.SegA + Perp * (ClearRadius + 110.f);
		const FVector NegDetour = BestCap.SegA - Perp * (ClearRadius + 110.f);
		auto ScoreDetour = [&](const FVector& Pt) -> float
		{
			const FVector ToPt = (Pt - FVector(MyLoc.X, MyLoc.Y, 0.f)).GetSafeNormal2D();
			const float FwdDot = MyFwd.IsNearlyZero() ? 0.f : FVector::DotProduct(MyFwd, ToPt);
			return FVector::Dist2D(Pt, InOutGoal) - 180.f * FwdDot;
		};
		Side = ScoreDetour(PosDetour) <= ScoreDetour(NegDetour) ? 1 : -1;
	}

	AvoidingElectricHazard = BestHazard;
	AvoidingElectricSide = Side;

	FVector Chosen = BestCap.SegA + Perp * (float(Side) * (ClearRadius + 110.f));
	if (BestSurfDist < ElectricAvoidMargin * 0.55f && !ToCenter.IsNearlyZero())
	{
		Chosen = (Chosen - ToCenter * (ElectricAvoidMargin * 0.7f));
	}
	InOutGoal = FVector(Chosen.X, Chosen.Y, MyLoc.Z);
	return true;
}

float AHALTitleDemoVehicle::ComputeElectricAvoidSteer(const FVector& MyLoc, const FVector& MyFwd, const AActor* AllowedGimmick) const
{
	if (ElectricAvoidSteerWeight <= 0.f || ElectricAvoidMargin <= 0.f || MyFwd.IsNearlyZero())
	{
		return 0.f;
	}

	FVector Push2D = FVector::ZeroVector;
	FElectricHazardCapsule2D Cap;
	const FVector Vel2D = GetVelocity().GetSafeNormal2D();
	for (const TWeakObjectPtr<AHALElectricWallGimmick>& Entry : CachedElectricHazards)
	{
		AHALElectricWallGimmick* Hazard = Entry.Get();
		if (Hazard == AllowedGimmick || !ExtractElectricHazardCapsule2D(Hazard, Cap))
		{
			continue;
		}
		const FVector Closest = ClosestPointOnSegment2D(MyLoc, Cap.SegA, Cap.SegB);
		const float SurfDist = FVector::Dist2D(MyLoc, Closest) - Cap.Radius;
		if (SurfDist >= ElectricAvoidMargin)
		{
			continue;
		}

		FVector Away = FVector(MyLoc.X - Closest.X, MyLoc.Y - Closest.Y, 0.f).GetSafeNormal2D();
		if (Away.IsNearlyZero())
		{
			const FVector SegDir = (Cap.SegB - Cap.SegA).GetSafeNormal2D();
			Away = SegDir.IsNearlyZero() ? -MyFwd : FVector(-SegDir.Y, SegDir.X, 0.f);
			if (!Vel2D.IsNearlyZero() && FVector::DotProduct(Away, Vel2D) > 0.f)
			{
				Away = -Away;
			}
		}

		const float Proximity = 1.f - FMath::Clamp(SurfDist / ElectricAvoidMargin, 0.f, 1.f);
		const float FacingDot = FVector::DotProduct(MyFwd, -Away);
		const float FacingBoost = FacingDot > -0.2f ? (1.f + 0.65f * FMath::Max(0.f, FacingDot)) : 0.45f;
		Push2D += Away * (Proximity * FacingBoost);
	}

	if (Push2D.IsNearlyZero()) { return 0.f; }
	const float PushAngle = SignedHeadingAngleDeg(MyFwd, Push2D.GetSafeNormal2D());
	return FMath::Clamp(PushAngle / FMath::Max(1.f, SteeringFullAngleDeg), -1.f, 1.f) * ElectricAvoidSteerWeight;
}

FVector AHALTitleDemoVehicle::PickRandomRoamPoint(const FVector& AwayFrom, bool bPreferAway) const
{
	const float MaxRadius = ArenaReturnRadius > 0.f ? ArenaReturnRadius * 0.85f : 2500.f;
	const float MinRadius = FMath::Min(600.f, MaxRadius * 0.25f);
	const int32 Samples = 8;
	const float HazardClearMargin = ElectricAvoidMargin + 150.f;

	FVector BestClean = ResolvedArenaCenter;
	float BestCleanScore = -MAX_flt;
	bool bFoundClean = false;

	FVector Fallback = ResolvedArenaCenter;
	float FallbackScore = -MAX_flt;

	for (int32 i = 0; i < Samples; ++i)
	{
		const float Angle = FMath::FRandRange(0.f, 2.f * PI);
		const float Radius = FMath::FRandRange(MinRadius, MaxRadius);
		const FVector Candidate = ResolvedArenaCenter + FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, 0.f);
		const bool bNearHazard = IsPointNearElectricHazard(Candidate, HazardClearMargin);
		const float Score = bPreferAway ? FVector::DistSquared2D(Candidate, AwayFrom) : float(Samples - i);
		if (!bNearHazard)
		{
			if (!bFoundClean || Score > BestCleanScore)
			{
				bFoundClean = true;
				BestCleanScore = Score;
				BestClean = Candidate;
			}
			if (!bPreferAway) { return Candidate; }
		}
		if (Score > FallbackScore)
		{
			FallbackScore = Score;
			Fallback = Candidate;
		}
	}
	return bFoundClean ? BestClean : Fallback;
}

float AHALTitleDemoVehicle::ComputeSeparationSteer(const FVector& MyLoc, const FVector& MyFwd, const ATestVehiclePawn* AllowedTarget) const
{
	if (SeparationRadius <= 0.f || SeparationWeight <= 0.f || MyFwd.IsNearlyZero()) { return 0.f; }
	FVector Push2D = FVector::ZeroVector;
	for (const TWeakObjectPtr<ATestVehiclePawn>& Entry : CachedRivals)
	{
		const ATestVehiclePawn* Other = Entry.Get();
		if (Other == this || Other == AllowedTarget || !IsValid(Other) || Other->IsActorBeingDestroyed())
		{
			continue;
		}
		const FVector Delta = FVector(MyLoc.X - Other->GetActorLocation().X, MyLoc.Y - Other->GetActorLocation().Y, 0.f);
		const float Dist = Delta.Size();
		if (Dist < SeparationRadius)
		{
			const FVector Away = Dist > KINDA_SMALL_NUMBER
				? (Delta / Dist)
				: (GetUniqueID() < Other->GetUniqueID() ? FVector::RightVector : -FVector::RightVector);
			const float Strength = 1.f - (Dist / SeparationRadius);
			Push2D += Away * Strength;
		}
	}
	if (Push2D.IsNearlyZero()) { return 0.f; }
	const float PushAngle = SignedHeadingAngleDeg(MyFwd, Push2D.GetSafeNormal2D());
	return FMath::Clamp(PushAngle / FMath::Max(1.f, SteeringFullAngleDeg), -1.f, 1.f) * SeparationWeight;
}

void AHALTitleDemoVehicle::PickNextBehavior(double Now, EHALTitleDemoBehavior Exclude)
{
	TArray<EHALTitleDemoBehavior> Pool;
	if (FindNearestFreeSpecialBall() != nullptr)
	{
		Pool.Add(EHALTitleDemoBehavior::ChaseSpecialBall);
		Pool.Add(EHALTitleDemoBehavior::ChaseSpecialBall);
	}
	if (FindNearestFreeBall() != nullptr)
	{
		Pool.Add(EHALTitleDemoBehavior::ChaseBall);
		Pool.Add(EHALTitleDemoBehavior::ChaseBall);
	}
	if (CanUseSkillNow() && FindNearestRival() != nullptr)
	{
		Pool.Add(EHALTitleDemoBehavior::ChaseRival);
		Pool.Add(EHALTitleDemoBehavior::ChaseRival);
	}
	Pool.Add(EHALTitleDemoBehavior::FreeRoam);
	if (PickRandomGimmick(Now) != nullptr)
	{
		Pool.Add(EHALTitleDemoBehavior::SeekGimmick);
	}

	const bool bHasOtherChoice = Pool.ContainsByPredicate([Exclude](EHALTitleDemoBehavior Candidate)
	{
		return Candidate != Exclude;
	});
	if (bHasOtherChoice)
	{
		Pool.RemoveAll([Exclude](EHALTitleDemoBehavior Candidate) { return Candidate == Exclude; });
	}

	const EHALTitleDemoBehavior Chosen = Pool.IsEmpty()
		? EHALTitleDemoBehavior::FreeRoam
		: Pool[FMath::RandHelper(Pool.Num())];

	PreviousBehavior = CurrentBehavior;
	CurrentBehavior = Chosen;
	BehaviorExpiresAt = Now + FMath::FRandRange(BehaviorDurationMin, FMath::Max(BehaviorDurationMin, BehaviorDurationMax));

	switch (Chosen)
	{
	case EHALTitleDemoBehavior::ChaseRival:
		TargetRival = PickRandomRival(TargetRival.Get());
		break;
	case EHALTitleDemoBehavior::FreeRoam:
		RoamWaypoint = PickRandomRoamPoint();
		break;
	case EHALTitleDemoBehavior::SeekGimmick:
		TargetGimmick = PickRandomGimmick(Now);
		break;
	default:
		break;
	}

	UE_CLOG(CVarHALTitleDemoLog.GetValueOnGameThread() > 0, LogTemp, Log,
		TEXT("TitleDemo %s Behavior %d -> %d (Duration=%.2fs)"),
		*GetNameSafe(this), int32(PreviousBehavior), int32(CurrentBehavior), BehaviorExpiresAt - Now);
}

bool AHALTitleDemoVehicle::CanUseSkillNow() const
{
	if (!bEnableSkills || !GetWorld() || GetWorld()->GetTimeSeconds() < NextSkillTime) { return false; }
	if (!HALGameFlow::Permissions(GetWorld(), this).bAbilities) { return false; }
	const UHALAbilitySystemComponent* ASC = Cast<UHALAbilitySystemComponent>(GetAbilitySystemComponent());
	if (!ASC) { return false; }
	const FHALUltimateEnergyView View = ASC->GetUltimateEnergyView();
	return View.bCanActivate && !View.bSkillActive;
}

void AHALTitleDemoVehicle::TrySpawnDemoSpecialBall()
{
	UWorld* World = GetWorld();
	if (!bDemoActive || !HasAuthority() || !World || World->bIsTearingDown || World->GetGameState<AHALMatchGameState>())
	{
		return;
	}
	int32 ActiveSpecialBalls = 0;
	for (TActorIterator<AHALSpecialBall> It(World); It; ++It)
	{
		if (IsValid(*It) && !It->IsActorBeingDestroyed()) { ++ActiveSpecialBalls; }
	}
	if (ActiveSpecialBalls >= MaxActiveDemoSpecialBalls) { return; }

	const UClass* AllClasses[] = {
		AHALExplosiveBall::StaticClass(),
		AHALBlackHoleBall::StaticClass(),
		AHALMeteorBall::StaticClass(),
		AHALTimedBombBall::StaticClass(),
		AHALHomingBall::StaticClass()
	};
	TArray<UClass*> ReadyClasses;
	for (const UClass* Candidate : AllClasses)
	{
		const AHALSpecialBall* CDO = Candidate ? Candidate->GetDefaultObject<AHALSpecialBall>() : nullptr;
		const UHALSpecialBallDefinition* Type = CDO ? CDO->GetSpawnDefinition() : nullptr;
		FString Error;
		if (Type && Type->bReadyForUse && Type->Validate(Error))
		{
			ReadyClasses.Add(const_cast<UClass*>(Candidate));
		}
	}
	if (ReadyClasses.IsEmpty()) { return; }

	UClass* ChosenClass = ReadyClasses[FMath::RandHelper(ReadyClasses.Num())];
	const UHALSpecialBallDefinition* ChosenType = ChosenClass->GetDefaultObject<AHALSpecialBall>()->GetSpawnDefinition();
	const float Radius = ChosenType->GetScaledPhysicsRadius();

	TArray<AHALSpecialBallPad*> Pads;
	for (TActorIterator<AHALSpecialBallPad> It(World); It; ++It)
	{
		if (IsValid(*It) && !It->IsActorBeingDestroyed()) { Pads.Add(*It); }
	}
	Algo::RandomShuffle(Pads);

	bool bFoundSpot = false;
	FVector SpawnCenter = FVector::ZeroVector;
	for (AHALSpecialBallPad* Pad : Pads)
	{
		if (Pad->FindSpawnCenter(Radius, 8.f, SpawnCenter))
		{
			bFoundSpot = true;
			break;
		}
	}
	if (!bFoundSpot && Pads.IsEmpty())
	{
		SpawnCenter = PickRandomRoamPoint() + FVector(0.f, 0.f, Radius + 15.f);
		SpawnCenter.Z = SpawnTransform.GetLocation().Z + Radius + 15.f;
		bFoundSpot = true;
	}
	if (!bFoundSpot) { return; }

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
	AHALSpecialBall* Spawned = World->SpawnActor<AHALSpecialBall>(ChosenClass, SpawnCenter, FRotator::ZeroRotator, Params);
	UE_CLOG(CVarHALTitleDemoLog.GetValueOnGameThread() > 0 && IsValid(Spawned), LogTemp, Log,
		TEXT("TitleDemo spawned special ball %s at %s"), *GetNameSafe(Spawned), *SpawnCenter.ToCompactString());
}

bool AHALTitleDemoVehicle::StepElectricHazardEscape(double Now, FVehicleInputCmd& OutCmd)
{
	const bool bBouncing = ArcadeMovement && ArcadeMovement->IsBounceBackActive();
	const bool bStunned = UHALAbilitySystemComponent::IsActorStunned(this);
	const UHALAbilitySystemComponent* ASC = Cast<UHALAbilitySystemComponent>(GetAbilitySystemComponent());
	const bool bShocked = ASC && ASC->HasMatchingGameplayTag(HALGameplayTags::State_Visual_Shocked);
	FVector ClosestHazardPt = FVector::ZeroVector;
	AHALElectricWallGimmick* NearbyElectric = FindNearestActiveElectricHazard(ElectricAvoidRadius, &ClosestHazardPt);

	const bool bElectricHit = (bBouncing || bStunned || bShocked) && (bBouncing || NearbyElectric != nullptr || bShocked);
	if (bElectricHit && (!bWasElectricShocked || Now >= HazardFleeUntil))
	{
		const FVector Loc = GetActorLocation();
		const FVector Fwd = GetActorForwardVector().GetSafeNormal2D();
		HazardOrigin = NearbyElectric ? ClosestHazardPt : (Loc + Fwd * 250.f);
		HazardReverseUntil = Now + HazardReverseSeconds;
		HazardFleeUntil = HazardReverseUntil + HazardFleeSeconds;
		AvoidElectricUntil = Now + ElectricAvoidCooldown;

		const FVector ToHazard = (HazardOrigin - Loc).GetSafeNormal2D();
		const float CrossZ = FVector::CrossProduct(Fwd, ToHazard).Z;
		HazardEscapeSteer = FMath::Abs(CrossZ) < 0.15f ? (FMath::RandBool() ? 1.f : -1.f) : (CrossZ >= 0.f ? 1.f : -1.f);

		TargetGimmick.Reset();
		PreviousBehavior = CurrentBehavior;
		CurrentBehavior = EHALTitleDemoBehavior::FreeRoam;
		RoamWaypoint = PickRandomRoamPoint(HazardOrigin, true);
		BehaviorExpiresAt = HazardFleeUntil;

		UE_CLOG(CVarHALTitleDemoLog.GetValueOnGameThread() > 0, LogTemp, Log,
			TEXT("TitleDemo %s electric hazard escape triggered (Origin=%s)"),
			*GetNameSafe(this), *HazardOrigin.ToCompactString());
	}
	bWasElectricShocked = bElectricHit;

	if (Now < HazardReverseUntil)
	{
		if (bStunned || bBouncing)
		{
			// Wait out stun/bounceback before timing the reverse pivot so we actually back clear of the sphere/wall.
			HazardReverseUntil = FMath::Max(HazardReverseUntil, Now + HazardReverseSeconds);
			HazardFleeUntil = HazardReverseUntil + HazardFleeSeconds;
			OutCmd = FVehicleInputCmd();
			return true;
		}
		OutCmd.Throttle = 0.f;
		OutCmd.Brake = 1.f;
		OutCmd.Steering = HazardEscapeSteer;
		OutCmd.bHandbrake = false;
		return true;
	}

	if (Now < HazardFleeUntil)
	{
		const FVector Loc = GetActorLocation();
		const FVector Fwd = GetActorForwardVector().GetSafeNormal2D();
		const FVector AwayDir = (Loc - HazardOrigin).GetSafeNormal2D();
		const float AngleDeg = SignedHeadingAngleDeg(Fwd, AwayDir);
		const float Speed = GetVelocity().Size2D();
		OutCmd.Steering = FMath::Clamp(AngleDeg / FMath::Max(1.f, SteeringFullAngleDeg), -1.f, 1.f);
		OutCmd.Throttle = FMath::Abs(AngleDeg) > 110.f ? BaseThrottle * 0.6f : BaseThrottle;
		OutCmd.bHandbrake = FMath::Abs(AngleDeg) > 45.f && Speed > DriftMinSpeed * 0.7f;
		return true;
	}

	return false;
}

bool AHALTitleDemoVehicle::StepChaseBall(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased)
{
	if (ABasicBallActor* FreeBall = FindNearestFreeBall())
	{
		OutGoal = FreeBall->GetActorLocation();
		OutChased = nullptr;
		return true;
	}
	return false;
}

bool AHALTitleDemoVehicle::StepChaseSpecialBall(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased)
{
	if (ABasicBallActor* SpecialBall = FindNearestFreeSpecialBall())
	{
		OutGoal = SpecialBall->GetActorLocation();
		OutChased = nullptr;
		return true;
	}
	return false;
}

void AHALTitleDemoVehicle::StepAttackWithBall(double Now, ABasicBallActor* Held, FVector& OutGoal, ATestVehiclePawn*& OutChased)
{
	if (!TargetRival.IsValid() || TargetRival->IsActorBeingDestroyed() || !TargetRival->IsConfigurationValid())
	{
		TargetRival = FindNearestRival();
	}
	if (TargetRival.IsValid())
	{
		OutGoal = TargetRival->GetActorLocation();
		OutChased = TargetRival.Get();
	}
	else
	{
		OutGoal = ResolvedArenaCenter;
		OutChased = nullptr;
	}
}

bool AHALTitleDemoVehicle::StepChaseRival(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased)
{
	if (!CanUseSkillNow()) { return false; }
	if (!TargetRival.IsValid() || TargetRival->IsActorBeingDestroyed() || !TargetRival->IsConfigurationValid())
	{
		TargetRival = PickRandomRival();
	}
	if (!TargetRival.IsValid()) { return false; }
	OutGoal = TargetRival->GetActorLocation();
	OutChased = TargetRival.Get();
	return true;
}

bool AHALTitleDemoVehicle::StepFreeRoam(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased)
{
	if (FVector::Dist2D(GetActorLocation(), RoamWaypoint) <= RoamWaypointReachRadius)
	{
		PickNextBehavior(Now, EHALTitleDemoBehavior::FreeRoam);
		return false;
	}
	OutGoal = RoamWaypoint;
	OutChased = nullptr;
	return true;
}

bool AHALTitleDemoVehicle::StepSeekGimmick(double Now, FVector& OutGoal, ATestVehiclePawn*& OutChased)
{
	AActor* Gimmick = TargetGimmick.Get();
	if (!IsValid(Gimmick) || Gimmick->IsActorBeingDestroyed()) { return false; }
	if (const AHALElectricWallGimmick* Electric = Cast<AHALElectricWallGimmick>(Gimmick))
	{
		if (Electric->GetEnergizedSurface() == nullptr || Now < AvoidElectricUntil) { return false; }
	}
	const FVector Aim = ResolveGimmickAimPoint(Gimmick);
	if (FVector::Dist2D(GetActorLocation(), Aim) <= GimmickReachRadius)
	{
		return false;
	}
	OutGoal = Aim;
	OutChased = nullptr;
	return true;
}

bool AHALTitleDemoVehicle::TryLaunchHeldBall()
{
	ABasicBallActor* Held = BallControl ? BallControl->GetHeldBall() : nullptr;
	if (!IsValid(Held) || !Held->AllowsNormalLaunch()) { return false; }
	if (HookThrow && HookThrow->BlocksActions()) { return false; }
	if (UHALAbilitySystemComponent::IsActorStunned(this)) { return false; }
	if (VehicleRecovery && VehicleRecovery->IsExecuting()) { return false; }
	if (!HALGameFlow::Permissions(GetWorld(), this).bBallControl) { return false; }

	FVector Recoil = FVector::ZeroVector;
	if (!BallControl->LaunchHeldBall(Recoil)) { return false; }
	if (ArcadeMovement)
	{
		ArcadeMovement->QueueRecoil(Recoil);
	}
	if (++DemoLaunchSequence == 0) { ++DemoLaunchSequence; }
	if (VehiclePresentation)
	{
		VehiclePresentation->PublishAcceptedLaunch(DemoLaunchSequence, GetWorld()->GetTimeSeconds());
	}
	HeldBallSeen.Reset();
	BallHeldSince = -1.;
	UE_CLOG(CVarHALTitleDemoLog.GetValueOnGameThread() > 0, LogTemp, Log,
		TEXT("TitleDemo %s launched ball %s (Seq=%u)"),
		*GetNameSafe(this), *GetNameSafe(Held), DemoLaunchSequence);
	return true;
}

void AHALTitleDemoVehicle::UpdateBatarangFollowUp(double Now)
{
	AHALBatarang* Dart = GetActiveBatarang();
	if (IsValid(Dart) && Dart->GetState().Phase == EHALDartPhase::Pinned)
	{
		if (BatarangPinnedSince < 0.)
		{
			BatarangPinnedSince = Now;
		}
		else if (Now - BatarangPinnedSince >= BatarangDetonateDelay)
		{
			const bool bDetonated = RequestPrimarySkill();
			BatarangPinnedSince = -1.;
			UE_CLOG(CVarHALTitleDemoLog.GetValueOnGameThread() > 0, LogTemp, Log,
				TEXT("TitleDemo %s batarang detonate request=%d"), *GetNameSafe(this), bDetonated ? 1 : 0);
		}
	}
	else
	{
		BatarangPinnedSince = -1.;
	}
}

void AHALTitleDemoVehicle::UpdateAI()
{
	if (!bDemoActive || !HasAuthority() || !IsConfigurationValid() || !IsValid(DemoController) || DemoController->GetPawn() != this)
	{
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (!bArenaCenterResolved)
	{
		ResolveArenaCenter();
	}
	KeepHealthFull();
	RefreshActorCaches(Now);

	FVehicleInputCmd Cmd;

	// 1. Fall / out-of-bounds Z safety reset.
	if (GetActorLocation().Z < SpawnTransform.GetLocation().Z - FallResetDepth)
	{
		ResetToSpawn();
		ApplyVehicleInputCommand(Cmd);
		return;
	}

	// 2. Auto self-righting recovery (replaces player R mashing).
	if (VehicleRecovery && VehicleRecovery->IsExecuting())
	{
		ApplyVehicleInputCommand(Cmd);
		return;
	}
	const EVehicleRecoveryPhase Phase = VehicleRecovery ? VehicleRecovery->GetStatus().Phase : EVehicleRecoveryPhase::Idle;
	const bool bFlipped = GetActorUpVector().Z < 0.35f;
	if (bFlipped)
	{
		if (FlippedSince < 0.) { FlippedSince = Now; }
		if (Now - FlippedSince > FlipResetSeconds)
		{
			ResetToSpawn();
			ApplyVehicleInputCommand(Cmd);
			return;
		}
	}
	else
	{
		FlippedSince = -1.;
	}

	if (bFlipped || Phase == EVehicleRecoveryPhase::Eligible || Phase == EVehicleRecoveryPhase::Holding)
	{
		ApplyVehicleInputCommand(Cmd);
		if ((Phase == EVehicleRecoveryPhase::Eligible || Phase == EVehicleRecoveryPhase::Holding)
			&& VehicleRecovery && Now - LastRecoveryTap >= AutoRecoveryTapInterval)
		{
			LastRecoveryTap = Now;
			VehicleRecovery->PressRecovery();
		}
		return;
	}

	// 3. Electric hazard escape (wall or sphere stun/bounce -> reverse clear & flee).
	if (StepElectricHazardEscape(Now, Cmd))
	{
		ApplyVehicleInputCommand(Cmd);
		return;
	}

	// 4. Follow-up detonation if a batarang is currently pinned.
	UpdateBatarangFollowUp(Now);

	// 5. Ball state & modular behavior state machine.
	const FVector Loc = GetActorLocation();
	const FVector Fwd = GetActorForwardVector().GetSafeNormal2D();
	const float Speed = GetVelocity().Size2D();
	ABasicBallActor* Held = BallControl ? BallControl->GetHeldBall() : nullptr;
	ATestVehiclePawn* Chased = nullptr;
	FVector Goal = ResolvedArenaCenter;

	if (IsValid(Held))
	{
		if (HeldBallSeen.Get() != Held)
		{
			HeldBallSeen = Held;
			BallHeldSince = Now;
			TargetRival = FindNearestRival();
		}
		CurrentBehavior = EHALTitleDemoBehavior::AttackWithBall;
		StepAttackWithBall(Now, Held, Goal, Chased);
	}
	else
	{
		HeldBallSeen.Reset();
		BallHeldSince = -1.;

		if (CurrentBehavior == EHALTitleDemoBehavior::None
			|| CurrentBehavior == EHALTitleDemoBehavior::AttackWithBall
			|| Now >= BehaviorExpiresAt)
		{
			PickNextBehavior(Now, CurrentBehavior);
		}

		// Anti-clumping: if crowded with 2+ rivals without a ball for too long, peel out to free roam.
		int32 NearbyCars = 0;
		const float CrowdDistSq = FMath::Square(CrowdRadius);
		for (const TWeakObjectPtr<ATestVehiclePawn>& Entry : CachedRivals)
		{
			const ATestVehiclePawn* Other = Entry.Get();
			if (Other != this && IsValid(Other) && !Other->IsActorBeingDestroyed()
				&& FVector::DistSquared2D(Loc, Other->GetActorLocation()) <= CrowdDistSq)
			{
				++NearbyCars;
			}
		}
		if (NearbyCars >= 2)
		{
			if (CrowdedSince < 0.) { CrowdedSince = Now; }
			else if (Now - CrowdedSince >= CrowdDisperseSeconds)
			{
				CrowdedSince = -1.;
				CurrentBehavior = EHALTitleDemoBehavior::FreeRoam;
				RoamWaypoint = PickRandomRoamPoint(Loc, true);
				BehaviorExpiresAt = Now + FMath::FRandRange(BehaviorDurationMin, FMath::Max(BehaviorDurationMin, BehaviorDurationMax));
				EscapeUntil = Now + 0.65;
				EscapeDriftUntil = EscapeUntil + EscapeDriftSeconds;
				EscapeSteer = FMath::RandBool() ? 1.f : -1.f;
			}
		}
		else
		{
			CrowdedSince = -1.;
		}

		bool bStepValid = false;
		for (int32 Attempt = 0; Attempt < 2 && !bStepValid; ++Attempt)
		{
			switch (CurrentBehavior)
			{
			case EHALTitleDemoBehavior::ChaseSpecialBall:
				bStepValid = StepChaseSpecialBall(Now, Goal, Chased);
				break;
			case EHALTitleDemoBehavior::ChaseBall:
				bStepValid = StepChaseBall(Now, Goal, Chased);
				break;
			case EHALTitleDemoBehavior::ChaseRival:
				bStepValid = StepChaseRival(Now, Goal, Chased);
				break;
			case EHALTitleDemoBehavior::SeekGimmick:
				bStepValid = StepSeekGimmick(Now, Goal, Chased);
				break;
			case EHALTitleDemoBehavior::FreeRoam:
			default:
				bStepValid = StepFreeRoam(Now, Goal, Chased);
				break;
			}
			if (!bStepValid)
			{
				PickNextBehavior(Now, CurrentBehavior);
			}
		}
		if (!bStepValid)
		{
			Goal = RoamWaypoint.IsNearlyZero() ? ResolvedArenaCenter : RoamWaypoint;
		}
	}

	if (ArenaReturnRadius > 0.f && FVector::Dist2D(Loc, ResolvedArenaCenter) > ArenaReturnRadius)
	{
		Goal = ResolvedArenaCenter;
		Chased = nullptr;
	}

	const AActor* AllowedElectricGimmick = (CurrentBehavior == EHALTitleDemoBehavior::SeekGimmick && Now >= AvoidElectricUntil)
		? TargetGimmick.Get()
		: nullptr;

	// Avoid driving straight back into an active electric wall/sphere right after escaping.
	if (Now < AvoidElectricUntil)
	{
		FVector ClosestElectricPt = FVector::ZeroVector;
		if (FindNearestActiveElectricHazard(ElectricAvoidRadius, &ClosestElectricPt) != nullptr)
		{
			const FVector AwayFromElectric = (Loc - ClosestElectricPt).GetSafeNormal2D();
			if (!AwayFromElectric.IsNearlyZero())
			{
				Goal = Loc + AwayFromElectric * ElectricAvoidRadius;
				Chased = nullptr;
			}
		}
	}

	const bool bAvoidingElectric = AdjustGoalAroundElectricHazards(Loc, Fwd, AllowedElectricGimmick, Goal);
	const float ElectricSteer = ComputeElectricAvoidSteer(Loc, Fwd, AllowedElectricGimmick);
	const bool bElectricDetourActive = bAvoidingElectric || FMath::Abs(ElectricSteer) > 0.05f;
	if (bElectricDetourActive)
	{
		Chased = nullptr;
	}

	// 6. Steering + separation + electric detour + sine wobble + occasional drift.
	const FVector To = (Goal - Loc).GetSafeNormal2D();
	const float AngleDeg = SignedHeadingAngleDeg(Fwd, To);
	const float BaseSteer = FMath::Clamp(AngleDeg / FMath::Max(1.f, SteeringFullAngleDeg), -1.f, 1.f);
	const float Wobble = bElectricDetourActive
		? 0.f
		: SteeringWobbleAmplitude * FMath::Sin(2.f * PI * SteeringWobbleFrequency * float(Now) + WobblePhase);
	const ATestVehiclePawn* AllowedTarget = (CurrentBehavior == EHALTitleDemoBehavior::AttackWithBall || CurrentBehavior == EHALTitleDemoBehavior::ChaseRival)
		? Chased
		: nullptr;
	const float SeparationSteer = (CurrentBehavior == EHALTitleDemoBehavior::AttackWithBall)
		? 0.f
		: ComputeSeparationSteer(Loc, Fwd, AllowedTarget);
	Cmd.Steering = FMath::Clamp(BaseSteer + Wobble + SeparationSteer + ElectricSteer, -1.f, 1.f);
	Cmd.Throttle = FMath::Abs(AngleDeg) > 110.f ? BaseThrottle * 0.55f : BaseThrottle;
	Cmd.bHandbrake = FMath::Abs(AngleDeg) > DriftAngleThresholdDeg && Speed > DriftMinSpeed;

	// 7. Fast stuck escape (reverse + drift peel-out).
	const bool bReversing = Now < EscapeUntil;
	const bool bDriftPeelOut = !bReversing && Now < EscapeDriftUntil;
	const bool bEscaping = bReversing || bDriftPeelOut;
	if (bReversing)
	{
		Cmd.Throttle = 0.f;
		Cmd.Brake = 1.f;
		Cmd.Steering = EscapeSteer;
		Cmd.bHandbrake = false;
	}
	else if (bDriftPeelOut)
	{
		Cmd.Throttle = BaseThrottle;
		Cmd.Brake = 0.f;
		Cmd.Steering = -EscapeSteer;
		Cmd.bHandbrake = true;
	}
	else if (Cmd.Throttle > 0.3f && Speed < StuckSpeed && !UHALAbilitySystemComponent::IsActorStunned(this))
	{
		if (StuckSince < 0.)
		{
			StuckSince = Now;
		}
		else if (Now - StuckSince > StuckSeconds)
		{
			EscapeUntil = Now + ReverseEscapeSeconds;
			EscapeDriftUntil = EscapeUntil + EscapeDriftSeconds;
			EscapeSteer = Cmd.Steering >= 0.f ? -1.f : 1.f;
			StuckSince = -1.;
			if (!IsValid(Held))
			{
				CurrentBehavior = EHALTitleDemoBehavior::FreeRoam;
				RoamWaypoint = PickRandomRoamPoint(Loc, true);
				BehaviorExpiresAt = EscapeDriftUntil + FMath::FRandRange(2.5f, 4.5f);
			}
		}
	}
	else
	{
		StuckSince = -1.;
	}

	// 8. Skill activation decision (only when not escaping).
	bool bCast = false;
	ATestVehiclePawn* SkillTarget = IsValid(Chased) ? Chased : FindNearestRival();
	if (!bEscaping && bEnableSkills && IsValid(SkillTarget) && Now >= NextSkillTime)
	{
		if (const UHALAbilitySystemComponent* ASC = Cast<UHALAbilitySystemComponent>(GetAbilitySystemComponent()))
		{
			if (HALGameFlow::Permissions(GetWorld(), this).bAbilities)
			{
				const FHALUltimateEnergyView View = ASC->GetUltimateEnergyView();
				const float Dist = FVector::Dist2D(Loc, SkillTarget->GetActorLocation());
				const FVector ToSkillTarget = (SkillTarget->GetActorLocation() - Loc).GetSafeNormal2D();
				const float SkillAngle = SignedHeadingAngleDeg(Fwd, ToSkillTarget);
				if (View.bCanActivate && !View.bSkillActive && Dist <= SkillTriggerRange && FMath::Abs(SkillAngle) <= SkillAimHalfAngleDeg)
				{
					bCast = true;
					if (SideShift && SideShift->UsesPrimary() && FMath::Abs(Cmd.Steering) < 0.6f)
					{
						Cmd.Steering = (SkillAngle >= 0.f ? 1.f : -1.f);
					}
				}
			}
		}
	}

	// 9. Push input through formal vehicle pipeline.
	ApplyVehicleInputCommand(Cmd);

	// 10. Execute discrete skill request after applying updated steering (for SideShift/Batarang mirror).
	if (bCast)
	{
		const bool bOk = RequestPrimarySkill();
		NextSkillTime = Now + (bOk ? FMath::FRandRange(PostSkillDelayMin, FMath::Max(PostSkillDelayMin, PostSkillDelayMax)) : 0.5);
		UE_CLOG(CVarHALTitleDemoLog.GetValueOnGameThread() > 0, LogTemp, Log,
			TEXT("TitleDemo %s RequestPrimarySkill -> %d (Next=%.2f)"),
			*GetNameSafe(this), bOk ? 1 : 0, NextSkillTime);
		if (bOk && CurrentBehavior == EHALTitleDemoBehavior::ChaseRival)
		{
			PickNextBehavior(Now, EHALTitleDemoBehavior::ChaseRival);
		}
	}

	// 11. Ball launch check (only for launchable balls; non-launchable like TimedBomb keep ramming rivals).
	if (!bEscaping && IsValid(Held) && Held->AllowsNormalLaunch() && BallHeldSince >= 0.)
	{
		const double HeldFor = Now - BallHeldSince;
		const ATestVehiclePawn* AimTarget = IsValid(Chased) ? Chased : FindNearestRival();
		const float AimAngle = AimTarget
			? FMath::Abs(SignedHeadingAngleDeg(Fwd, (AimTarget->GetActorLocation() - Loc).GetSafeNormal2D()))
			: 180.f;
		const bool bAligned = AimTarget
			&& AimAngle <= LaunchAimHalfAngleDeg
			&& FVector::Dist2D(Loc, AimTarget->GetActorLocation()) <= LaunchMaxRange;
		if (HeldFor >= MinBallHoldSeconds && (bAligned || HeldFor >= MaxBallHoldSeconds))
		{
			if (TryLaunchHeldBall())
			{
				PickNextBehavior(Now, EHALTitleDemoBehavior::AttackWithBall);
			}
		}
	}
}
