#include "SpringPunchGimmick.h"
#include "HALMatchAudio.h"
#include "HALMatchFeverDefinition.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "BasicBallActor.h"
#include "Components/SphereComponent.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/ArrowComponent.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "TimerManager.h"
#include "VehicleHealthComponent.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "DrawDebugHelpers.h"
#include "CombatResolver.h"
#include "HALGameplayTags.h"
#include "VehicleKnockbackSettings.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "Curves/CurveFloat.h"

namespace
{
	float EvaluatePunchCurve(const UCurveFloat* Curve, float Alpha)
	{
		if (Alpha <= 0) { return 0; }
		if (Alpha >= 1) { return 1; }
		if (!Curve || Curve->FloatCurve.GetNumKeys() == 0) { return Alpha; }
		const float Progress = Curve->GetFloatValue(Alpha);
		return FMath::IsFinite(Progress) ? FMath::Clamp(Progress, 0.f, 1.f) : Alpha;
	}
}

float FSpringPunchMotion::EvaluateOffset(double ServerTime, float Distance) const
{
	const double Elapsed = ServerTime - StartsAt;
	if (!bValid || Elapsed <= 0) { return 0; }
	if (Elapsed < ExtendSeconds)
	{
		return Distance * EvaluatePunchCurve(ExtensionCurve, float(Elapsed / FMath::Max(.01f, ExtendSeconds)));
	}
	const float Alpha = float((Elapsed - ExtendSeconds) / FMath::Max(.01f, RetractSeconds));
	return Distance * (1.f - EvaluatePunchCurve(RetractionCurve, Alpha));
}

double FSpringPunchCycle::Period() const
{
	return double(Motion.ExtendSeconds) + Motion.RetractSeconds + CooldownSeconds + WindupSeconds;
}

float FSpringPunchCycle::EvaluateOffset(double ServerTime) const
{
	if (!bValid || ServerTime < Motion.StartsAt) { return 0; }
	const double Elapsed = FMath::Fmod(ServerTime - Motion.StartsAt, Period());
	return Motion.EvaluateOffset(Motion.StartsAt + Elapsed, Distance);
}

ESpringPunchState FSpringPunchCycle::EvaluateState(double ServerTime) const
{
	if (!bValid || ServerTime < Motion.StartsAt - WindupSeconds) { return ESpringPunchState::Idle; }
	if (ServerTime < Motion.StartsAt) { return ESpringPunchState::Windup; }
	const double Elapsed = FMath::Fmod(ServerTime - Motion.StartsAt, Period());
	if (Elapsed < Motion.ExtendSeconds) { return ESpringPunchState::Extending; }
	if (Elapsed < double(Motion.ExtendSeconds) + Motion.RetractSeconds) { return ESpringPunchState::Retracting; }
	if (Elapsed < double(Motion.ExtendSeconds) + Motion.RetractSeconds + CooldownSeconds) { return ESpringPunchState::Cooldown; }
	return ESpringPunchState::Windup;
}

void ASpringPunchGimmick::ConfigureCycle(double FirstExtensionTime)
{
	Cycle.bValid = true;
	Cycle.Motion.bValid = true;
	Cycle.Motion.StartsAt = FirstExtensionTime;
	Cycle.Motion.ExtendSeconds = FMath::Max(.01f, ExtendDuration);
	Cycle.Motion.RetractSeconds = FMath::Max(.01f, RetractDuration);
	Cycle.Motion.ExtensionCurve = ExtensionCurve;
	Cycle.Motion.RetractionCurve = RetractionCurve;
	Cycle.WindupSeconds = FMath::Max(.01f, WindupDuration);
	Cycle.CooldownSeconds = EffectiveCooldown();
	Cycle.Distance = FMath::Max(0.f, PunchDistance);
	Cycle.Origin = RetractedRelativeLocation;
	Cycle.FirstPunchNumber = Phase.PunchNumber + 1;
}

void ASpringPunchGimmick::OnRep_Cycle()
{
	if (GetNetMode() != NM_Client) { return; }
	SetActorTickEnabled(Cycle.bValid);
	UpdatePunchVisual();
}

float ASpringPunchGimmick::EffectiveCooldown() const
{
	return FMath::Max(.01f, CooldownDuration * WaitMultiplier);
}

void ASpringPunchGimmick::ApplyFever(const UHALMatchFeverDefinition* Fever)
{
	WaitMultiplier = Fever ? Fever->GimmickWaitMultiplier : 1.f;
	const float NewCooldown = EffectiveCooldown();
	if (!Cycle.bValid || FMath::IsNearlyEqual(Cycle.CooldownSeconds, NewCooldown)) { return; }
	const double Now = GetPhaseTime();
	if (CurrentState == ESpringPunchState::Cooldown)
	{
		const double Remaining = FMath::Clamp((Phase.StartedAt + Phase.Duration - Now) / Phase.Duration, 0., 1.);
		StateStartTime = Now - (1. - Remaining) * NewCooldown;
		Phase.StartedAt = StateStartTime;
		Phase.Duration = NewCooldown;
		Cycle.Motion.StartsAt = StateStartTime - Cycle.Motion.ExtendSeconds - Cycle.Motion.RetractSeconds;
		Cycle.FirstPunchNumber = Phase.PunchNumber;
		GetWorldTimerManager().SetTimer(StateTimerHandle, this, &ThisClass::AdvanceState, FMath::Max(.001f, float(Remaining * NewCooldown)));
	}
	else if (Phase.Motion.bValid)
	{
		// Keep the current punch anchored at its announced time while changing the next interval.
		Cycle.Motion.StartsAt = Phase.Motion.StartsAt;
		Cycle.FirstPunchNumber = Phase.PunchNumber + (CurrentState == ESpringPunchState::Windup ? 1 : 0);
	}
	Cycle.CooldownSeconds = NewCooldown;
	ForceNetUpdate();
}

namespace
{
	void ConfigureFistCollision(UBoxComponent& Box)
	{
		Box.SetSimulatePhysics(false);
		Box.SetCollisionObjectType(ECC_WorldDynamic);
		Box.SetCollisionResponseToAllChannels(ECR_Ignore);
		Box.SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Block);
		Box.SetGenerateOverlapEvents(false);
		Box.SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
	}
}

ASpringPunchGimmick::ASpringPunchGimmick()
{
	// Tick は使用可能にするが、初期状態では停止しておく。
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	bReplicates = true;
	SetNetUpdateFrequency(10);

	// ギミック全体の基準となるルートを作成する。
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	// 土台をルートに取り付ける。
	BaseMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BaseMesh"));
	BaseMesh->SetupAttachment(SceneRoot);
	BaseMesh->SetCollisionProfileName(TEXT("BlockAll"));
	BaseMesh->SetSimulatePhysics(false);

	// 拳と攻撃範囲をまとめて動かすためのノード。
	PunchPivot = CreateDefaultSubobject<USceneComponent>(TEXT("PunchPivot"));
	PunchPivot->SetupAttachment(SceneRoot);

	// 拳のモデルは見た目だけを担当する。
	FistMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FistMesh"));
	FistMesh->SetupAttachment(PunchPivot);
	FistMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	FistMesh->SetGenerateOverlapEvents(false);
	FistMesh->SetSimulatePhysics(false);

	// The same fitted box follows the fist for physics contact and the explicit attack sweep.
	HitBox = CreateDefaultSubobject<UBoxComponent>(TEXT("HitBox"));
	HitBox->SetupAttachment(PunchPivot);
	HitBox->SetBoxExtent(FVector(50.0f, 50.0f, 50.0f));
	ConfigureFistCollision(*HitBox);

	// ローカル X 軸の正方向をパンチの方向として表示する。
	DirectionArrow = CreateDefaultSubobject<UArrowComponent>(
		TEXT("DirectionArrow"));
	DirectionArrow->SetupAttachment(SceneRoot);
	DirectionArrow->SetHiddenInGame(true);
}

void ASpringPunchGimmick::PostInitializeComponents()
{
	Super::PostInitializeComponents();

	// Reapply to existing Blueprint instances that saved the old disabled collision.
	ConfigureFistCollision(*HitBox);
	// Existing Blueprint defaults may still contain the old nonreplicated flag.
	if (GetNetMode() != NM_Client && HasAuthority() && !GetIsReplicated()) { SetReplicates(true); }
}

bool ASpringPunchGimmick::IsFistCollision(const UPrimitiveComponent* Component) const
{
	return Component == HitBox;
}

void ASpringPunchGimmick::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASpringPunchGimmick, Phase);
	DOREPLIFETIME(ASpringPunchGimmick, Cycle);
}

double ASpringPunchGimmick::GetPhaseTime() const
{
	const AGameStateBase* State = GetWorld()->GetGameState();
	return GetNetMode() == NM_Client && State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
}

void ASpringPunchGimmick::OnRep_Phase()
{
	CurrentState = Phase.State;
	StateStartTime = Phase.StartedAt;
	RetractedRelativeLocation = Phase.RetractedLocation;
	// A preannounced windup also ticks on observers: no boundary packet is needed.
	SetActorTickEnabled(CurrentState == ESpringPunchState::Extending || CurrentState == ESpringPunchState::Retracting
		|| (GetNetMode() == NM_Client && (Cycle.bValid || (Phase.Motion.bValid && CurrentState == ESpringPunchState::Windup))));
	UpdatePunchVisual();
}

void ASpringPunchGimmick::BeginPlay()
{
	Super::BeginPlay();

	// Blueprint で設定した拳の初期相対位置を保存する。
	if (GetNetMode() != NM_Client) { RetractedRelativeLocation = PunchPivot->GetRelativeLocation(); }

	// 初期状態では表示更新を停止する。
	SetActorTickEnabled(false);

	// サーバー側で最初の待機状態を開始する。
	if (GetNetMode() != NM_Client && HasAuthority())
	{
		if (const auto* State = GetWorld()->GetGameState<AHALMatchGameState>())
		{
			State->GetRoom()->OnFeverChanged.AddUObject(this, &ThisClass::ApplyFever);
			ApplyFever(State->GetRoom()->GetActiveFever());
		}
		EnterState(ESpringPunchState::Idle);
	}
	else { OnRep_Phase(); }
}

void ASpringPunchGimmick::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	PunchAction.Close();
	HitActorsThisPunch.Reset();
	// 終了後に状態遷移が呼び出されないようにする。
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(StateTimerHandle);
		if (const auto* State = World->GetGameState<AHALMatchGameState>()) { State->GetRoom()->OnFeverChanged.RemoveAll(this); }
	}

	SetActorTickEnabled(false);
	Super::EndPlay(EndPlayReason);
}

void ASpringPunchGimmick::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// 伸縮中の拳の表示位置を更新する。
	UpdatePunchVisual();
	ScanPunchHits();
}

void ASpringPunchGimmick::EnterState(ESpringPunchState NewState)
{
	// 状態の切り替えはサーバー側だけで行う。
	if (GetNetMode() == NM_Client || !HasAuthority())
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// 前の状態で設定したタイマーを解除する。
	FTimerManager& TimerManager = World->GetTimerManager();
	TimerManager.ClearTimer(StateTimerHandle);
	PunchAction.Close();

	// 新しい状態と、その開始時刻を記録する。
	CurrentState = NewState;
	StateStartTime = World->GetTimeSeconds();
	if (NewState == ESpringPunchState::Idle)
	{
		ConfigureCycle(StateStartTime + FMath::Max(0.f, InitialDelay) + FMath::Max(.01f, WindupDuration));
		Phase.Motion.bValid = false;
	}
	if (NewState == ESpringPunchState::Windup)
	{
		// Re-anchor only when authored configuration changes, never on every punch.
		const bool SameConfig = Cycle.bValid && Cycle.Motion.ExtendSeconds == FMath::Max(.01f, ExtendDuration)
			&& Cycle.Motion.RetractSeconds == FMath::Max(.01f, RetractDuration)
			&& Cycle.WindupSeconds == FMath::Max(.01f, WindupDuration)
			&& Cycle.CooldownSeconds == EffectiveCooldown()
			&& Cycle.Motion.ExtensionCurve == ExtensionCurve && Cycle.Motion.RetractionCurve == RetractionCurve
			&& Cycle.Distance == FMath::Max(0.f, PunchDistance) && Cycle.Origin == RetractedRelativeLocation;
		if (!SameConfig) { ConfigureCycle(StateStartTime + FMath::Max(.01f, WindupDuration)); }
		Phase.Motion = Cycle.Motion;
		const uint32 Index = Phase.PunchNumber + 1 - Cycle.FirstPunchNumber;
		Phase.Motion.StartsAt += double(Index) * Cycle.Period();
		StateStartTime = Phase.Motion.StartsAt - Cycle.WindupSeconds;
	}
	if (Phase.Motion.bValid && NewState == ESpringPunchState::Extending) { StateStartTime = Phase.Motion.StartsAt; }
	if (Phase.Motion.bValid && NewState == ESpringPunchState::Retracting)
	{
		StateStartTime = Phase.Motion.StartsAt + Phase.Motion.ExtendSeconds;
	}
	if (Phase.Motion.bValid && NewState == ESpringPunchState::Cooldown)
	{
		StateStartTime = Phase.Motion.StartsAt + Phase.Motion.ExtendSeconds + Phase.Motion.RetractSeconds;
		Phase.Motion.bValid = false;
	}
	if (NewState == ESpringPunchState::Windup || NewState == ESpringPunchState::Extending)
	{
		HALSound::At(this, NewState == ESpringPunchState::Windup ? EHALMatchSound::PunchWindup : EHALMatchSound::PunchExtend, GetActorLocation());
	}
	if (NewState == ESpringPunchState::Extending) { ++Phase.PunchNumber; }

	// 新しいパンチの開始時に、ヒット記録と判定開始位置を初期化する。
	if (CurrentState == ESpringPunchState::Extending)
	{
		HitActorsThisPunch.Reset();

		// 拳を初期位置にそろえてから、攻撃ボックスの位置を記録する。
		MovePunchPivot(RetractedRelativeLocation);
		PreviousHitBoxWorldLocation = HitBox->GetComponentLocation();
		BeginPunchAttack();
	}

	float Duration = 0.0f;

	switch (CurrentState)
	{
	case ESpringPunchState::Idle:
		Duration = FMath::Max(0.0f, InitialDelay);
		break;

	case ESpringPunchState::Windup:
		Duration = FMath::Max(0.01f, WindupDuration);
		break;

	case ESpringPunchState::Extending:
		Duration = Phase.Motion.bValid ? Phase.Motion.ExtendSeconds : FMath::Max(0.01f, ExtendDuration);
		break;

	case ESpringPunchState::Retracting:
		Duration = Phase.Motion.bValid ? Phase.Motion.RetractSeconds : FMath::Max(0.01f, RetractDuration);
		break;

	case ESpringPunchState::Cooldown:
		Duration = Cycle.bValid ? Cycle.CooldownSeconds : EffectiveCooldown();
		break;

	default:
		SetActorTickEnabled(false);
		return;
	}
	Phase.State = NewState;
	Phase.StartedAt = StateStartTime;
	Phase.Duration = Duration;
	Phase.Distance = Cycle.bValid ? Cycle.Distance : FMath::Max(0.0f, PunchDistance);
	Phase.RetractedLocation = RetractedRelativeLocation;
	Phase.ExtensionCurve = NewState == ESpringPunchState::Extending ? (Phase.Motion.bValid ? Phase.Motion.ExtensionCurve.Get() : ExtensionCurve.Get()) : nullptr;
	Phase.RetractionCurve = NewState == ESpringPunchState::Retracting ? (Phase.Motion.bValid ? Phase.Motion.RetractionCurve.Get() : RetractionCurve.Get()) : nullptr;
	UpdatePunchVisual();
	ForceNetUpdate();

	// 拳が伸縮している間だけ、表示更新用の Tick を有効にする。
	const bool bMoving =
		CurrentState == ESpringPunchState::Extending ||
		CurrentState == ESpringPunchState::Retracting;

	SetActorTickEnabled(bMoving);

	// Keep announced boundaries despite timer callbacks landing on a later frame.
	Duration = FMath::Max(0.f, float(StateStartTime + Duration - World->GetTimeSeconds()));
	// 待機時間がゼロの場合は、次のゲームフレームで状態を進める。
	if (Duration <= 0.0f)
	{
		StateTimerHandle = TimerManager.SetTimerForNextTick(
			this,
			&ASpringPunchGimmick::AdvanceState);
	}
	else
	{
		// 指定時間後に一度だけ、次の状態へ進める。
		TimerManager.SetTimer(
			StateTimerHandle,
			this,
			&ASpringPunchGimmick::AdvanceState,
			Duration,
			false);
	}
}

void ASpringPunchGimmick::AdvanceState()
{
	// 状態遷移はサーバー側だけで実行する。
	if (GetNetMode() == NM_Client || !HasAuthority())
	{
		return;
	}

	switch (CurrentState)
	{
	case ESpringPunchState::Idle:
		EnterState(ESpringPunchState::Windup);
		break;

	case ESpringPunchState::Windup:
		EnterState(ESpringPunchState::Extending);
		break;

	case ESpringPunchState::Extending:
		// 描画フレームの間隔に関係なく、伸び切った位置を確定する。
		MovePunchPivot(
			RetractedRelativeLocation +
			FVector(Phase.Distance, 0.0f, 0.0f));

		// 戻る状態へ移る前に、最後の移動区間も判定する。
		ScanPunchHits();
		EnterState(ESpringPunchState::Retracting);
		break;

	case ESpringPunchState::Retracting:
		// Tick を止める前に、拳を正確な初期位置へ戻す。
		MovePunchPivot(RetractedRelativeLocation);

		EnterState(ESpringPunchState::Cooldown);
		break;

	case ESpringPunchState::Cooldown:
		EnterState(ESpringPunchState::Windup);
		break;

	default:
		break;
	}
}

void ASpringPunchGimmick::MovePunchPivot(const FVector& Location)
{
	const ECollisionChannel ObjectType = CurrentState == ESpringPunchState::Extending
		? ExtensionCollisionChannel : ECC_WorldDynamic;
	if (HitBox->GetCollisionObjectType() != ObjectType)
	{
		HitBox->SetCollisionObjectType(ObjectType);
	}
	const FVector Start = HitBox->GetComponentLocation();
	PunchPivot->SetRelativeLocation(Location);
	if (!HasAuthority() || GetNetMode() == NM_Client
		|| (CurrentState != ESpringPunchState::Extending && CurrentState != ESpringPunchState::Retracting))
	{
		return;
	}

	const FVector End = HitBox->GetComponentLocation();
	const FVector Travel = End - Start;
	if (Travel.IsNearlyZero()) { return; }

	// A moving kinematic child can advance past a ball between Chaos samples.
	// Sweep the same box across that interval and supply only the missing contact velocity.
	UWorld* World = GetWorld();
	const FVector FistVelocity = Travel / FMath::Max(World->GetDeltaSeconds(), 1.f / 60.f);
	const FCollisionObjectQueryParams Objects(ECC_PhysicsBody);
	FCollisionQueryParams Query(SCENE_QUERY_STAT(SpringPunchBallContact), false, this);
	Query.bFindInitialOverlaps = false;
	TArray<FHitResult> Hits;
	World->SweepMultiByObjectType(Hits, Start, End, HitBox->GetComponentQuat(), Objects,
		FCollisionShape::MakeBox(HitBox->GetScaledBoxExtent()), Query);
	for (const FHitResult& Hit : Hits)
	{
		auto* Ball = Cast<ABasicBallActor>(Hit.GetActor());
		if (!Ball || Ball->GetBallState() == EBasicBallState::Controlled) { continue; }
		auto* Body = Ball->GetPhysicsRoot();
		if (Hit.GetComponent() != Body || !Body->IsSimulatingPhysics()
			|| Body->GetCollisionResponseToChannel(HitBox->GetCollisionObjectType()) != ECR_Block)
		{
			continue;
		}

		const FVector PushNormal = -Hit.ImpactNormal;
		const float MissingSpeed = FVector::DotProduct(FistVelocity - Body->GetPhysicsLinearVelocity(), PushNormal);
		if (MissingSpeed > 0.f && FVector::DotProduct(Travel, PushNormal) > 0.f)
		{
			Body->AddImpulse(PushNormal * MissingSpeed, NAME_None, true);
		}
	}
}

void ASpringPunchGimmick::UpdatePunchVisual()
{
	UWorld* World = GetWorld();
	if (!World || !PunchPivot)
	{
		return;
	}

	if (GetNetMode() == NM_Client && Cycle.bValid)
	{
		const double Now = GetPhaseTime();
		CurrentState = Cycle.EvaluateState(Now);
		// Use the replicated cycle for audio too. Synchronized punches need no per-phase network traffic.
		const bool bWindup = CurrentState == ESpringPunchState::Windup;
		if (bWindup || CurrentState == ESpringPunchState::Extending)
		{
			const double First = Cycle.Motion.StartsAt - (bWindup ? Cycle.WindupSeconds : 0.f);
			const double Stamp = First + FMath::FloorToDouble((Now - First) / Cycle.Period()) * Cycle.Period();
			HALSound::Phase(this, bWindup ? EHALMatchSound::PunchWindup : EHALMatchSound::PunchExtend, Stamp, GetActorLocation());
		}
		MovePunchPivot(Cycle.Origin + FVector(Cycle.EvaluateOffset(Now), 0, 0));
		return;
	}
	if (GetNetMode() == NM_Client && Phase.Motion.bValid)
	{
		const double Elapsed = GetPhaseTime() - Phase.Motion.StartsAt;
		CurrentState = Elapsed < 0 ? ESpringPunchState::Windup
			: Elapsed < Phase.Motion.ExtendSeconds ? ESpringPunchState::Extending
			: ESpringPunchState::Retracting;
		MovePunchPivot(RetractedRelativeLocation
			+ FVector(Phase.Motion.EvaluateOffset(GetPhaseTime(), Phase.Distance), 0, 0));
		return;
	}

	// 現在の状態が始まってからの経過時間を求める。
	const double ElapsedTime = FMath::Max(
		0.0,
		GetPhaseTime() - Phase.StartedAt);

	// 初期位置からローカル X 軸方向へ伸ばした位置。
	const FVector ExtendedRelativeLocation =
		RetractedRelativeLocation +
		FVector(Phase.Distance, 0.0f, 0.0f);

	switch (CurrentState)
	{
	case ESpringPunchState::Extending:
	{
		// 伸びる動作の進行度を 0～1 に制限する。
		const float Alpha = FMath::Clamp(
			static_cast<float>(
				ElapsedTime / FMath::Max(0.01f, Phase.Duration)),
			0.0f,
			1.0f);

		MovePunchPivot(
			FMath::Lerp(
				RetractedRelativeLocation,
				ExtendedRelativeLocation,
				EvaluateExtensionProgress(Alpha)));
		break;
	}

	case ESpringPunchState::Retracting:
	{
		// 戻る動作の進行度を 0～1 に制限する。
		const float Alpha = FMath::Clamp(
			static_cast<float>(
				ElapsedTime / FMath::Max(0.01f, Phase.Duration)),
			0.0f,
			1.0f);

		MovePunchPivot(
			FMath::Lerp(
				ExtendedRelativeLocation,
				RetractedRelativeLocation,
				EvaluatePunchCurve(Phase.RetractionCurve, Alpha)));
		break;
	}

	default:
		// 待機・予告・クールダウン中は初期位置を維持する。
		MovePunchPivot(RetractedRelativeLocation);
		break;
	}
}

float ASpringPunchGimmick::EvaluateExtensionProgress(float Alpha) const
{
	return EvaluatePunchCurve(Phase.ExtensionCurve, Alpha);
}

void ASpringPunchGimmick::ScanPunchHits()
{
	// 非複製アクターでもクライアント側の攻撃判定は実行しない。
	if (GetNetMode() == NM_Client || !HasAuthority() ||
		CurrentState != ESpringPunchState::Extending || !PunchAction.IsActive())
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World || !HitBox)
	{
		return;
	}

	const FVector Start = PreviousHitBoxWorldLocation;
	const FVector End = HitBox->GetComponentLocation();
	const FQuat Rotation = HitBox->GetComponentQuat();
	const FVector HalfExtent = HitBox->GetScaledBoxExtent();

	// 次回の掃引開始位置を更新する。
	PreviousHitBoxWorldLocation = End;
	if (HalfExtent.GetMin() <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	// 現在の車両が使用する PhysicsBody を検索対象にする。
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_PhysicsBody);
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(SpringPunchScan), false, this);
	QueryParams.bFindInitialOverlaps = true;

	TArray<FHitResult> Hits;
	World->SweepMultiByObjectType(
		Hits, Start, End, Rotation, ObjectParams,
		FCollisionShape::MakeBox(HalfExtent), QueryParams);

	bool bFoundNewTarget = false;
	for (const FHitResult& Hit : Hits)
	{
		AActor* Target = Hit.GetActor();
		if (!IsValid(Target) || Target == this ||
			!Target->FindComponentByClass<UVehicleHealthComponent>())
		{
			continue;
		}

		const TWeakObjectPtr<AActor> TargetKey(Target);
		if (HitActorsThisPunch.Contains(TargetKey))
		{
			continue;
		}

		const FHALCombatHitResult Result = ResolvePunchHit(Hit);
		if (Result.bHitAccepted)
		{
			HitActorsThisPunch.Add(TargetKey);
			bFoundNewTarget = true;
		}
		if (bDebugPunchHits)
		{
			UE_LOG(LogTemp, Log, TEXT("SpringPunch [%s] Attack=%s Target=%s Accepted=%d Reject=%d Damage=%.2f Impact=%d Tier=%d Drop=%d"),
				*GetNameSafe(this), *PunchAction.GetSnapshot().AttackId.ToString(), *GetNameSafe(Target),
				Result.bHitAccepted, int32(Result.RejectReason), Result.ActualHPRemoved,
				int32(Result.ImpactOutcome), int32(Result.ImpactSummary.EffectiveTier), Result.ImpactSummary.bBallDropped);
		}
	}

	if (bDebugPunchHits)
	{
		const FColor Color = bFoundNewTarget ? FColor::Green : FColor::Yellow;
		// 始点・終点のボックスと移動経路を表示する。
		DrawDebugBox(World, Start, HalfExtent, Rotation, Color, false, 0.15f);
		DrawDebugBox(World, End, HalfExtent, Rotation, Color, false, 0.15f);
		DrawDebugLine(World, Start, End, Color, false, 0.15f, 0, 2.0f);
	}
}

bool ASpringPunchGimmick::BeginPunchAttack()
{
	PunchAction.Close();
	FHALCollisionImpactRules Rules;
	if (GetNetMode() == NM_Client || !HasAuthority() || CurrentState != ESpringPunchState::Extending
		|| !FMath::IsFinite(BaseDamage) || BaseDamage < 0 || BaseDamage > 10000
		|| uint8(ImpactTier) > uint8(EHALImpactTier::Heavy)
		|| !HALImpact::IsValidPushPreset(ImpactPushPreset)
		|| !GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(Rules)
		|| Rules.Version != EHALImpactVersion::TieredV1)
	{
		if (bDebugPunchHits) { UE_LOG(LogTemp, Warning, TEXT("SpringPunch [%s]: attack not ready; check damage, tier and TieredV1 combat rules."), *GetName()); }
		return false;
	}
	FHALAttackSourceSnapshot Source;
	Source.SourceActor = this;
	Source.SourceTag = HALGameplayTags::Combat_Source_SpringPunch;
	Source.DamageMode = EHALDamageMode::SourceFixedDamage;
	Source.FixedDamage = BaseDamage;
	Source.Impact.Version = EHALImpactVersion::TieredV1;
	Source.Impact.Tier = ImpactTier;
	Source.Impact.PushPreset = ImpactPushPreset;
	return PunchAction.Begin(*this, Source);
}

FHALCombatHitResult ASpringPunchGimmick::ResolvePunchHit(const FHitResult& Hit)
{
	if (GetNetMode() == NM_Client || !HasAuthority() || CurrentState != ESpringPunchState::Extending)
	{
		FHALCombatHitResult Result;
		Result.RejectReason = EHALHitRejectReason::ClosedAction;
		return Result;
	}
	FHALCombatHitRequest Request;
	Request.AttackId = PunchAction.GetSnapshot().AttackId;
	Request.PulseSequence = PunchAction.GetPulseSequence();
	Request.bApplyDamage = true;
	Request.bApplyImpact = true;
	Request.Impact.Mode = EHALImpactMode::ExplicitTier;
	Request.Impact.Tier = PunchAction.GetSnapshot().Impact.Tier;
	Request.Impact.PushPreset = PunchAction.GetSnapshot().Impact.PushPreset;
	Request.Hit.SourceActor = this;
	Request.Hit.TargetActor = Hit.GetActor();
	Request.Hit.TargetPhysicsBody = Hit.GetActor()
		? Cast<UPrimitiveComponent>(Hit.GetActor()->GetRootComponent()) : nullptr;
	Request.Hit.ImpactPoint = Hit.ImpactPoint;
	// The punch travels along its parent's local +X, independent of the struck face.
	Request.Hit.ImpactNormal = -SceneRoot->GetForwardVector();
	const UVehicleHealthComponent* Health = Hit.GetActor()
		? Hit.GetActor()->FindComponentByClass<UVehicleHealthComponent>() : nullptr;
	const float HPBefore = Health ? Health->GetCurrentHP() : 0.0f;
	const FHALCombatHitResult Result = FCombatResolver::ResolveCombatHit(PunchAction, Request);
	if (Result.bHitAccepted) { HALSound::Broadcast(this,EHALMatchSound::PunchHit,Hit.ImpactPoint); }
#if !UE_BUILD_SHIPPING
	if (bDebugDamageOnScreen && Result.bHitAccepted && Result.ActualHPRemoved > 0 && GEngine
		&& GetNetMode() != NM_DedicatedServer)
	{
		const FString Tier = StaticEnum<EHALImpactTier>()->GetNameStringByValue(int64(Result.ImpactSummary.EffectiveTier));
		const FString Message = FString::Printf(TEXT("[SpringPunch] %s -> %s | HP %.1f -> %.1f (-%.1f) | Impact %s (%d), Applied=%s"),
			*GetActorNameOrLabel(), *Hit.GetActor()->GetActorNameOrLabel(), HPBefore, HPBefore - Result.ActualHPRemoved,
			Result.ActualHPRemoved, *Tier, int32(Result.ImpactSummary.EffectiveTier), Result.bImpactApplied ? TEXT("Yes") : TEXT("No"));
		GEngine->AddOnScreenDebugMessage(INDEX_NONE, 6.0f, FColor::Yellow, Message);
	}
#endif
	return Result;
}
