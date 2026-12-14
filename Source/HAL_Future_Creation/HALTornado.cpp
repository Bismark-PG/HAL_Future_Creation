#include "HALTornado.h"
#include "HALMatchAudio.h"
#include "HALArenaPortal.h"
#include "HALTornadoAbility.h"
#include "HALSlipperyTrail.h"
#include "HALGameFlowPermissions.h"
#include "HALGameplayTags.h"
#include "HALAbilitySystemComponent.h"
#include "HALImpactReceiverComponent.h"
#include "TestVehiclePawn.h"
#include "BasicBallActor.h"
#include "CombatResolver.h"
#include "VehicleHealthComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SphereComponent.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"

namespace
{
	constexpr double TornadoMaxUnconfirmedSeconds = .35;
	// Leave headroom for prediction between packets even if the shared game clock jumps ahead.
	constexpr double MaxSampleTransitSeconds = .1;
	constexpr double MaxReleaseCorrectionSpeedFraction = .35;
	FVector MuzzleVelocity(const AActor& Car, const FVector& Ground)
	{
		const auto* Body = CastChecked<UPrimitiveComponent>(Car.GetRootComponent());
		const FVector Velocity = Body->GetPhysicsLinearVelocityAtPoint(Ground);
		return FVector(Velocity.X, Velocity.Y, 0.);
	}
	TAutoConsoleVariable<int32> LogTornado(TEXT("hal.TornadoLog"), 0, TEXT("Car05 authority phases, wall stops, vehicle hits and ball disarms."));
	bool IsTornadoValueInRange(float V, float Min, float Max) { return FMath::IsFinite(V) && V >= Min && V <= Max; }
	FCollisionObjectQueryParams WorldObjects()
	{ FCollisionObjectQueryParams O; O.AddObjectTypesToQuery(ECC_WorldStatic); O.AddObjectTypesToQuery(ECC_WorldDynamic); return O; }
	bool Solid(const FHitResult& Hit)
	{
		const auto* C = Hit.GetComponent(); const auto* A = Hit.GetActor();
		return C && C->IsPhysicsCollisionEnabled() && !Cast<ATestVehiclePawn>(A) && !Cast<ABasicBallActor>(A)
			&& (C->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block || C->GetCollisionResponseToChannel(ECC_PhysicsBody) == ECR_Block);
	}
	bool GroundAt(const UWorld& W, const AActor* Ignore, const FHALTornadoRules& R, const FVector& Probe, FVector& Out)
	{
		TArray<FHitResult> Hits; FCollisionQueryParams Q(SCENE_QUERY_STAT(TornadoGround), false, Ignore);
		W.LineTraceMultiByObjectType(Hits, Probe + FVector::UpVector * R.MaximumGroundStep,
			Probe - FVector::UpVector * R.GroundProbe, WorldObjects(), Q);
		for (const auto& Hit : Hits) if (Solid(Hit))
		{
			if (Hit.bStartPenetrating || Hit.ImpactNormal.Z < R.MinimumGroundNormalZ || Hit.GetComponent()->IsSimulatingPhysics()) { return false; }
			Out = Hit.ImpactPoint; return true;
		}
		return false;
	}
	bool ClearLine(const UWorld& W, const AActor* Ignore, const FVector& From, const FVector& To)
	{
		TArray<FHitResult> Hits; W.LineTraceMultiByObjectType(Hits, From, To, WorldObjects(), FCollisionQueryParams(SCENE_QUERY_STAT(TornadoOcclusion), false, Ignore));
		for (const auto& Hit : Hits) { if (Solid(Hit) && Hit.Time < .999f) { return false; } } return true;
	}
}
bool FHALTornadoRules::IsValid() const
{
	return IsTornadoValueInRange(GatherSeconds,.1f,5) && IsTornadoValueInRange(ActiveSeconds,.1f,20) && IsTornadoValueInRange(DissipateSeconds,.1f,5)
		&& IsTornadoValueInRange(Speed,0,2000) && IsTornadoValueInRange(FrontOffset,0,300) && IsTornadoValueInRange(Radius,30,400) && IsTornadoValueInRange(Height,60,600)
		&& IsTornadoValueInRange(GroundProbe,20,300) && IsTornadoValueInRange(MaximumGroundStep,5,100) && IsTornadoValueInRange(MinimumGroundNormalZ,.2f,1)
		&& IsTornadoValueInRange(TargetCooldownSeconds,.1f,5) && HALImpact::IsValidPushPreset(PushPreset)
		&& IsTornadoValueInRange(BallSpeed,100,12000) && IsTornadoValueInRange(BallUpwardSpeed,0,2000) && IsTornadoValueInRange(BallCooldownSeconds,.1f,2) && IsTornadoValueInRange(DisarmPickupLockSeconds,.1f,2);
}
EHALTornadoPhase FHALTornadoRules::Phase(double Age) const
{
	if (Age < 0 || !FMath::IsFinite(Age) || Age >= TotalSeconds()) { return EHALTornadoPhase::Finished; }
	if (Age < GatherSeconds) { return EHALTornadoPhase::Gathering; }
	return Age < GatherSeconds + ActiveSeconds ? EHALTornadoPhase::Active : EHALTornadoPhase::Dissipating;
}
float FHALTornadoRules::PhaseProgress(double Age) const
{
	switch (Phase(Age))
	{
	case EHALTornadoPhase::Gathering: return float(Age / GatherSeconds);
	case EHALTornadoPhase::Active: return float((Age - GatherSeconds) / ActiveSeconds);
	case EHALTornadoPhase::Dissipating: return float((Age - GatherSeconds - ActiveSeconds) / DissipateSeconds);
	default: return 1;
	}
}
FVector FHALTornadoState::PresentationGroundAt(double ServerSeconds) const
{
	if (bStopped || bExitOccupied) { return Ground; }
	const double ActiveStart = StartServerTime + Rules.GatherSeconds;
	const double Duration = Rules.ActiveSeconds;
	const double SampleTravel = FMath::Clamp(SampleServerTime - ActiveStart, 0., Duration);
	// A delayed packet can already be ahead of the client's clock. Evaluate both on the same leg.
	// Bound unconfirmed motion during an outage; gathering time never consumes this allowance.
	const double Travel = FMath::Clamp(ServerSeconds - ActiveStart, 0., FMath::Min(Duration, SampleTravel + TornadoMaxUnconfirmedSeconds));
	double GatherTravel = 0.;
	if (SampleServerTime < ActiveStart)
	{
		const double GatherTime = FMath::Clamp(ServerSeconds, StartServerTime, ActiveStart);
		GatherTravel = FMath::Clamp(GatherTime - SampleServerTime, -TornadoMaxUnconfirmedSeconds, TornadoMaxUnconfirmedSeconds);
	}
	return Ground + GatherVelocity * GatherTravel + Direction * (Rules.Speed * (Travel - SampleTravel));
}
bool FHALTornadoFX::IsValid() const
{
	for (auto C : {ShadowColor, MidColor, LightColor, GrayColor}) if (!IsTornadoValueInRange(C.R,0,10) || !IsTornadoValueInRange(C.G,0,10) || !IsTornadoValueInRange(C.B,0,10)) { return false; }
	return IsTornadoValueInRange(ToneSoftness,.02f,.4f) && IsTornadoValueInRange(Opacity,0,1) && IsTornadoValueInRange(SpinRate,0,3600) && IsTornadoValueInRange(FlowSpeed,0,10)
		&& IsTornadoValueInRange(Turbulence,0,10) && IsTornadoValueInRange(GatherRadiusScale,1,3) && IsTornadoValueInRange(GroundLift,0,30)
		&& IsTornadoValueInRange(DifferentialRotation,0,.8f) && IsTornadoValueInRange(RiseSpeed,0,1) && IsTornadoValueInRange(CoreOpacity,0,1)
		&& IsTornadoValueInRange(OuterOpacity,0,1) && IsTornadoValueInRange(OuterRadiusScale,1,1.5) && IsTornadoValueInRange(OuterSpeedScale,.1f,2)
		&& IsTornadoValueInRange(GrayMix,0,1) && IsTornadoValueInRange(ColorCycleSeconds,.2f,10)
		&& IsTornadoValueInRange(FormationExponent,.4f,3) && IsTornadoValueInRange(FormationFeather,.03f,.4f) && IsTornadoValueInRange(GlowStrength,0,4) && IsTornadoValueInRange(GlowPower,1,8)
		&& IsTornadoValueInRange(ShadowThreshold,0,1) && IsTornadoValueInRange(LightThreshold,0,1) && LightThreshold >= ShadowThreshold+.02f;
}
AHALTornado::AHALTornado()
{
	bReplicates = true; bAlwaysRelevant = true; SetReplicateMovement(false); SetNetUpdateFrequency(25);
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("TornadoRoot")));
	PrimaryActorTick.bCanEverTick = true; PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
}
void AHALTornado::BeginPlay()
{
	if (!HasAuthority()) { PrimaryActorTick.TickGroup = TG_PostPhysics; }
	Super::BeginPlay();
}
bool AHALTornado::OwnerReady() const
{
	const auto* V = Cast<ATestVehiclePawn>(GetOwner());
	const auto* H = V ? V->FindComponentByClass<UVehicleHealthComponent>() : nullptr;
	return V && V->IsConfigurationValid() && V->GetController() && V->GetController()->GetPawn() == V
		&& H && H->IsHealthReady() && H->GetCurrentHP() > 0 && HALGameFlow::Permissions(GetWorld(), V).bAbilities;
}
bool AHALTornado::FindStart(const ATestVehiclePawn& V, const FHALTornadoRules& R, FVector& Ground)
{
	return R.IsValid() && AHALSlipperyTrail::CanLay(V) && FindClearMuzzle(V, R, Ground);
}
bool AHALTornado::FindClearMuzzle(const ATestVehiclePawn& V, const FHALTornadoRules& R, FVector& Ground)
{
	const auto* Body = Cast<UPrimitiveComponent>(V.GetRootComponent()); if (!Body) { return false; }
	const auto Forward = Body->GetForwardVector().GetSafeNormal2D(); if (Forward.IsNearlyZero()) { return false; }
	const auto LocalBounds = Body->CalcBounds(FTransform::Identity);
	const FVector Nose = Body->GetComponentTransform().TransformPosition(LocalBounds.Origin + FVector(LocalBounds.BoxExtent.X, 0, 0));
	const FVector Probe = Nose + Forward * (R.Radius + R.FrontOffset);
	if (!GroundAt(*V.GetWorld(), &V, R, Probe, Ground)) { return false; }
	TArray<FHitResult> Hits;
	V.GetWorld()->SweepMultiByObjectType(Hits, Ground + FVector(0,0,R.Radius+2), Ground + FVector(0,0,R.Radius+2),
		FQuat::Identity, WorldObjects(), FCollisionShape::MakeSphere(R.Radius), FCollisionQueryParams(SCENE_QUERY_STAT(TornadoSpawn),false,&V));
	for (const auto& Hit : Hits) if (Solid(Hit) && Hit.ImpactNormal.Z < R.MinimumGroundNormalZ) { return false; }
	return ClearLine(*V.GetWorld(), &V, Body->Bounds.Origin, Ground + FVector(0,0,Body->Bounds.BoxExtent.Z));
}
double AHALTornado::ServerTime() const
{ const auto* S = GetWorld()->GetGameState(); return S ? S->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds(); }
bool AHALTornado::Start(const UHALTornadoConfig& Config, const FVector& Ground)
{
	FString Error;
	if (!HasAuthority() || !OwnerReady() || State.Activation.IsValid() || !Config.Validate(Error) || Ground.ContainsNaN()
		|| !FCombatResolver::CaptureVehicleAttack(*this,*GetOwner(),0,0,Attack)) { return false; }
	State.Rules = Config.Rules; State.FX = Config.FX; State.Ground = Ground;
	State.GatherVelocity = MuzzleVelocity(*GetOwner(), Ground);
	State.Direction = GetOwner()->GetActorForwardVector().GetSafeNormal2D(); if (State.Direction.IsNearlyZero()) { return false; }
	State.Activation = FGuid::NewGuid(); State.StartServerTime = State.SampleServerTime = ServerTime();
	Attack.SourceTag = HALGameplayTags::Combat_Source_Tornado; Attack.bCanHitInstigator = false;
	SetActorLocation(Ground); SetActorTickEnabled(true); ForceNetUpdate();
	UE_CLOG(LogTornado.GetValueOnGameThread(), LogTemp, Log, TEXT("Tornado begin %s Activation=%s"), *GetName(), *State.Activation.ToString()); return true;
}
bool AHALTornado::SweptContact(const FVector& A, const FVector& B, float Radius, float Height, float& Time)
{
	if (A.ContainsNaN() || B.ContainsNaN() || !FMath::IsFinite(Radius) || !FMath::IsFinite(Height) || Radius <= 0 || Height <= 0) { return false; }
	double Min = 0, Max = 1; const FVector D = B-A;
	if (FMath::Abs(D.Z) < SMALL_NUMBER) { if (A.Z < 0 || A.Z > Height) { return false; } }
	else
	{
		double L = -A.Z/D.Z, H = (Height-A.Z)/D.Z; if (L > H) { Swap(L,H); }
		Min = FMath::Max(Min,L); Max = FMath::Min(Max,H); if (Min > Max) { return false; }
	}
	const double Q = D.SizeSquared2D(), C = A.SizeSquared2D()-FMath::Square(double(Radius));
	if ((A+D*Min).SizeSquared2D() <= FMath::Square(double(Radius))) { Time = float(Min); return true; }
	if (Q < SMALL_NUMBER) { return false; }
	const double Linear = 2*(A.X*D.X+A.Y*D.Y), Discriminant = Linear*Linear-4*Q*C;
	if (Discriminant < 0) { return false; }
	const double Entry = (-Linear-FMath::Sqrt(Discriminant))/(2*Q);
	if (Entry < Min || Entry > Max) { return false; } Time = float(Entry); return true;
}
void AHALTornado::Contacts(const FVector& From, const FVector& To, float Horizon)
{
	if (!HasAuthority() || bGameplayEnded || State.Rules.Phase(ServerTime()-State.StartServerTime) != EHALTornadoPhase::Active) { return; }
	const double Now = ServerTime(); const auto& R = State.Rules;
	for (auto It = NextHit.CreateIterator(); It; ++It) if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	for (auto It = BallContacts.CreateIterator(); It; ++It)
	{
		const auto* Ball = It->Get(); float Time = 0;
		const float HalfHeight = Ball ? Ball->GetPhysicsRoot()->Bounds.BoxExtent.Z : 0;
		const FVector Relative = Ball ? Ball->GetActorLocation()-To+FVector(0,0,HalfHeight) : FVector::ZeroVector;
		if (!Ball || !SweptContact(Relative,Relative,R.Radius+Ball->GetPhysicsRoot()->Bounds.BoxExtent.X,R.Height+2*HalfHeight,Time)) { It.RemoveCurrent(); }
	}
	const auto Contact = [&](AActor& Target, UPrimitiveComponent& Body, FVector& Center, FVector& Direction) -> bool
	{
		if (Target.IsActorBeingDestroyed() || !Body.IsSimulatingPhysics()) { return false; }
		if (const auto* Next = NextHit.Find(&Target); Next && Now < *Next) { return false; }
		const FVector P = Body.Bounds.Origin, E = Body.Bounds.BoxExtent;
		const FVector End = P + Body.GetPhysicsLinearVelocity()*Horizon;
		const float Extra = FMath::Min(E.X,E.Y); float Time = 0;
		if (!SweptContact(P-From+FVector(0,0,E.Z),End-To+FVector(0,0,E.Z),R.Radius+Extra,R.Height+2*E.Z,Time)) { return false; }
		Center = FMath::Lerp(From,To,Time); const auto TargetPoint = FMath::Lerp(P,End,Time);
		const FVector Origin(Center.X,Center.Y,FMath::Clamp(TargetPoint.Z,Center.Z+5,Center.Z+R.Height));
		if (!ClearLine(*GetWorld(),this,Origin,TargetPoint)) { return false; }
		// Do not pre-empt a real world obstacle that the ball reaches earlier this physics step.
		if (!ClearLine(*GetWorld(),&Target,P,TargetPoint)) { return false; }
		Direction = (TargetPoint-Center).GetSafeNormal2D(); if (Direction.IsNearlyZero()) { Direction = State.Direction; }
		return true;
	};
	for (TActorIterator<ATestVehiclePawn> It(GetWorld()); It; ++It)
	{
		auto* V = *It; if (V == GetOwner() || !V->CanReceiveSkillEffects()) { continue; }
		auto* Health = V->FindComponentByClass<UVehicleHealthComponent>();
		auto* Body = Cast<UPrimitiveComponent>(V->GetRootComponent());
		FVector Center, Direction;
		if (!Health || !Health->IsHealthReady() || Health->GetCurrentHP() <= 0 || !Body || !Contact(*V,*Body,Center,Direction)) { continue; }
		FHALCombatAction Action; auto Snapshot = Attack; Snapshot.AttackId = FGuid::NewGuid();
		if (!Action.Begin(*this,Snapshot)) { continue; }
		NextHit.Add(V,Now+R.TargetCooldownSeconds);
		FHALCombatHitRequest Request; Request.AttackId = Action.GetSnapshot().AttackId; Request.PulseSequence = Action.GetPulseSequence();
		Request.bApplyDamage = false; Request.bApplyImpact = true; Request.Impact.Mode = EHALImpactMode::ExplicitTier;
		Request.Impact.Tier = EHALImpactTier::Heavy; Request.Impact.PushPreset = R.PushPreset;
		Request.Hit.TargetActor = V; Request.Hit.TargetPhysicsBody = Body;
		Request.Hit.ImpactNormal = -Direction; Request.Hit.ImpactPoint = Body->Bounds.Origin;
		const auto Result = FCombatResolver::ResolveCombatHit(Action,Request);
		if (Result.bHitAccepted && Result.bImpactApplied && Result.RuleMinimumUpwardSpeed > 0.f)
		{
			HALSound::Broadcast(this,EHALMatchSound::TornadoLift,Request.Hit.ImpactPoint);
		}
		if (Result.bHitAccepted) { ++VehicleHitCount; LastAcceptedUpwardSpeed = Result.RuleMinimumUpwardSpeed; }
		UE_CLOG(LogTornado.GetValueOnGameThread(),LogTemp,Log,TEXT("Tornado vehicle Target=%s Accepted=%d Tier=%d Up=%.1f"),*V->GetName(),Result.bHitAccepted,int32(Result.ImpactSummary.EffectiveTier),Result.RuleMinimumUpwardSpeed);
	}
	for (TActorIterator<ABasicBallActor> It(GetWorld()); It; ++It)
	{
		auto* Ball = *It; if (Ball->GetBallState() == EBasicBallState::Controlled || BallContacts.Contains(Ball)) { continue; }
		FVector Center, Direction; auto* Body = Ball->GetPhysicsRoot();
		if (!Body || !Contact(*Ball,*Body,Center,Direction)) { continue; }
		float Entry = 0; const auto E = Body->Bounds.BoxExtent;
		const FVector P = Body->Bounds.Origin, End = P+Body->GetPhysicsLinearVelocity()*Horizon;
		if (!SweptContact(P-From+FVector(0,0,E.Z),End-To+FVector(0,0,E.Z),R.Radius+E.X,R.Height+2*E.Z,Entry)) { continue; }
		if (Entry > SMALL_NUMBER)
		{
			TArray<FHitResult> Earlier;
			GetWorld()->SweepMultiByObjectType(Earlier,P,FMath::Lerp(P,End,Entry),FQuat::Identity,FCollisionObjectQueryParams::AllObjects,
				FCollisionShape::MakeSphere(Body->GetScaledSphereRadius()),FCollisionQueryParams(SCENE_QUERY_STAT(TornadoBallFirstContact),false,Ball));
			bool bBlocked = false;
			for (const auto& Hit : Earlier)
			{
				const auto* C = Hit.GetComponent();
				bBlocked |= C && C->IsPhysicsCollisionEnabled() && Hit.Time < .999f
					&& C->GetCollisionResponseToChannel(Body->GetCollisionObjectType()) == ECR_Block;
			}
			if (bBlocked) { continue; }
		}
		PendingBall = Ball;
		if (Ball->DeflectByTornado(*this, Direction*R.BallSpeed+FVector::UpVector*R.BallUpwardSpeed))
		{ NextHit.Add(Ball,Now+R.BallCooldownSeconds); BallContacts.Add(Ball); ++BallHitCount; }
		PendingBall.Reset();
	}
}
bool AHALTornado::AuthorizesBallContact(const ABasicBallActor& Ball) const
{
	return HasAuthority() && PendingBall.Get() == &Ball && !bGameplayEnded && OwnerReady()
		&& State.Rules.Phase(ServerTime()-State.StartServerTime) == EHALTornadoPhase::Active;
}
void AHALTornado::FinishGameplay()
{
	if (bGameplayEnded) { return; } bGameplayEnded = true; NextHit.Reset(); PendingBall.Reset(); BallContacts.Reset(); OnGameplayEnded.Broadcast(this);
}
void AHALTornado::Simulate(float DeltaSeconds)
{
	if (!OwnerReady()) { Destroy(); return; }
	const double Age = ServerTime()-State.StartServerTime; const auto& R = State.Rules;
	if (R.Phase(Age) == EHALTornadoPhase::Finished) { Destroy(); return; }
	if (R.Phase(Age) == EHALTornadoPhase::Dissipating)
	{
		if (!bGameplayEnded && !State.bStopped)
		{
			// Ground is the last point actually swept, even when a frame crosses the phase boundary.
			State.SampleServerTime = State.StartServerTime + Age;
			ForceNetUpdate();
		}
		FinishGameplay(); LastAge = Age; return;
	}
	if (LastAge < R.GatherSeconds)
	{
		// Keep the visible wind-up in front of a moving car. A wall or a missing floor
		// leaves it at the last clear muzzle position. Only the released wind deals hits.
		const auto* Caster = CastChecked<ATestVehiclePawn>(GetOwner());
		FVector Muzzle;
		State.SampleServerTime = State.StartServerTime + FMath::Min(Age, double(R.GatherSeconds));
		State.GatherVelocity = FVector::ZeroVector;
		State.bGatherBlocked = !FindStart(*Caster, R, Muzzle);
		if (!State.bGatherBlocked)
		{
			State.Ground = Muzzle;
			State.Direction = Caster->GetActorForwardVector().GetSafeNormal2D();
			if (Age < R.GatherSeconds) { State.GatherVelocity = MuzzleVelocity(*Caster, Muzzle); }
			SetActorLocation(Muzzle);
		}
		if (Age >= R.GatherSeconds) { ForceNetUpdate(); }
	}
	if (Age < R.GatherSeconds) { LastAge = Age; return; }
	FVector From = State.Ground;
	auto* Portals = GetWorld()->GetSubsystem<UHALPortalWorld>();
	const bool bWasStopped = State.bStopped;
	const bool bWasWaiting = State.bExitOccupied;
	double Remaining = FMath::Max(0., Age-FMath::Max(LastAge,double(R.GatherSeconds)));
	while (!State.bStopped && Remaining > SMALL_NUMBER)
	{
		const float Step = float(FMath::Min(Remaining,.025)); Remaining -= Step;
		State.bExitOccupied = false;
		FVector Next = State.Ground+State.Direction*R.Speed*Step, Ground;
		if (!GroundAt(*GetWorld(),this,R,Next,Ground) || FMath::Abs(Ground.Z-State.Ground.Z) > R.MaximumGroundStep)
		{ State.bStopped = true; break; }
		const auto Lift = FVector(0,0,FMath::Min(R.Radius,R.Height*.5f)+2);
		TArray<FHitResult> Hits; GetWorld()->SweepMultiByObjectType(Hits,State.Ground+Lift,Ground+Lift,FQuat::Identity,WorldObjects(),
			FCollisionShape::MakeSphere(R.Radius),FCollisionQueryParams(SCENE_QUERY_STAT(TornadoWall),false,this));
		float Limit = 1;
		constexpr float EyeRadius = 12.f;
		for (const auto& Hit : Hits)
		{
			if (!Solid(Hit) || Hit.ImpactNormal.Z >= R.MinimumGroundNormalZ) { continue; }
			if (Hit.GetActor() && Hit.GetActor()->IsA<AHALArenaPortal>())
			{
				// The eye crosses a portal; its wide updraft may brush the jamb first.
				FHitResult EyeHit;
				const FVector EyeLift(0,0,EyeRadius+3.f);
				if (Hit.GetComponent()->SweepComponent(EyeHit,State.Ground+EyeLift,Ground+EyeLift,
					FQuat::Identity,FCollisionShape::MakeSphere(EyeRadius),false)) { Limit=FMath::Min(Limit,EyeHit.Time); }
			}
			else { Limit = FMath::Min(Limit,Hit.Time); }
		}
		FHALPortalCrossing Pass;
		if (Portals && Portals->FindCrossing(*this,State.Ground,Ground,EyeRadius,Pass) && Pass.Fraction < Limit+UE_SMALL_NUMBER)
		{
			if (!Portals->HasSmallExit(Pass,*this,EyeRadius,FVector(0,0,EyeRadius+3)))
			{
				State.Ground = Pass.Intersection + Pass.EntrySide*4.*Pass.Entry->GetActorForwardVector();
				State.bExitOccupied = true;
				Pass.Entry->ShowBlocked(Pass.EntrySide);
				break;
			}
			Contacts(From,Pass.Intersection,0.f);
			State.Direction = Pass.Map.TransformVectorNoScale(State.Direction);
			State.Ground = From = Pass.Map.TransformPosition(Pass.Intersection);
			Remaining += Step*(1.-Pass.Fraction);
			++State.PortalSequence;
			Portals->Commit(*this,Pass);
			ForceNetUpdate();
			continue;
		}
		State.Ground = FMath::Lerp(State.Ground,Ground,Limit < 1 ? FMath::Max(0.f,Limit-.001f) : 1.f);
		if (Limit < 1) { State.bStopped = true; }
	}
	if (!bWasStopped)
	{
		State.SampleServerTime = State.StartServerTime + Age;
		SetActorLocation(State.Ground);
		if (State.bStopped || State.bExitOccupied!=bWasWaiting) { ForceNetUpdate(); }
	}
	LastAge = Age;
	Contacts(From,State.Ground,FMath::Min(DeltaSeconds,float(R.GatherSeconds+R.ActiveSeconds-Age)));
}
void AHALTornado::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds); if (!State.Activation.IsValid()) { return; }
	if (HasAuthority()) { Simulate(DeltaSeconds); }
	else
	{
		const double Previous = ClientTravelTime;
		const double FrameEnd = Previous + DeltaSeconds;
		// The shared server-clock estimate can shift on a network update. Absorb clock error
		// at up to 10% of real time so a late observer never runs backwards toward the spawn.
		const double MaxClockCorrection = .1 * DeltaSeconds;
		const double ClockError = GetWorld()->GetTimeSeconds() + ClientClockOffset - FrameEnd;
		ClientTravelTime = FrameEnd + FMath::Clamp(ClockError, -MaxClockCorrection, MaxClockCorrection);
		const auto& R = State.Rules;
		const double Release = State.StartServerTime + R.GatherSeconds;
		const auto* Caster = Cast<ATestVehiclePawn>(GetOwner());
		const double CorrectionAlpha = 1. - FMath::Exp(-18. * DeltaSeconds);
		if (ClientTravelTime < Release && State.SampleServerTime < Release && !State.bGatherBlocked && Caster && Caster->IsConfigurationValid())
		{
			// Both the driver and observers see this post-physics pose. Fall back to confirmed ground if a local trace misses.
			FVector Muzzle;
			if (FindClearMuzzle(*Caster, R, Muzzle)) { SetActorLocation(Muzzle); }
			else { SetActorLocation(FMath::Lerp(GetActorLocation(), State.Ground, CorrectionAlpha)); }
		}
		else
		{
			const FVector Target = State.PresentationGroundAt(ClientTravelTime);
			const FVector FrameTravel = Target - State.PresentationGroundAt(Previous);
			const FVector Advanced = GetActorLocation() + FrameTravel;
			FVector Correction = (Target - Advanced) * CorrectionAlpha;
			// A moving caster's predicted muzzle may lead the release sample. Converge without reversing the wind.
			if (!State.bStopped && !State.bExitOccupied && R.Speed > 0.f && R.Phase(ClientTravelTime-State.StartServerTime)==EHALTornadoPhase::Active)
			{
				Correction = Correction.GetClampedToMaxSize(MaxReleaseCorrectionSpeedFraction * R.Speed * DeltaSeconds);
			}
			SetActorLocation(Advanced + Correction);
		}
	}
	if (!IsActorBeingDestroyed()) { UpdatePresentation(FMath::Max(0., (HasAuthority() ? ServerTime() : ClientTravelTime) - State.StartServerTime)); }
#if !UE_BUILD_SHIPPING
	if (State.Rules.bDrawBounds) { DrawDebugCylinder(GetWorld(),GetActorLocation(),GetActorLocation()+FVector::UpVector*State.Rules.Height,State.Rules.Radius,24,FColor::Cyan,false,0); }
#endif
}
void AHALTornado::OnRep_State()
{
	SetActorTickEnabled(State.Activation.IsValid());
	if (!State.Activation.IsValid()) { return; }
	const bool bReset = ClientTravelTime < 0. || DisplayPortalSequence != State.PortalSequence;
	if (bReset || ClientSampleTime != State.SampleServerTime)
	{
		ClientSampleTime = State.SampleServerTime;
		const double SharedNow = ServerTime();
		// A stopped tornado may first become visible long after the last movement sample.
		const double Lead = State.bStopped ? State.Rules.TotalSeconds() : MaxSampleTransitSeconds;
		const double Observed = FMath::Clamp(SharedNow, ClientSampleTime, ClientSampleTime + Lead);
		ClientClockOffset = Observed - GetWorld()->GetTimeSeconds();
		if (bReset)
		{
			DisplayPortalSequence = State.PortalSequence;
			ClientTravelTime = Observed;
			SetActorLocation(State.PresentationGroundAt(ClientTravelTime));
		}
	}
}
void AHALTornado::EndPlay(EEndPlayReason::Type Reason)
{ FinishGameplay(); Super::EndPlay(Reason); }
float AHALTornado::GetNetPriority(const FVector& ViewPos, const FVector& ViewDir, AActor* Viewer,
	AActor* ViewTarget, UActorChannel* Channel, float Time, bool bLowBandwidth)
{
	const float Priority = Super::GetNetPriority(ViewPos, ViewDir, Viewer, ViewTarget, Channel, Time, bLowBandwidth);
	// A released hazard still needs to reach drivers whose network view points away from it.
	return bGameplayEnded ? Priority : FMath::Max(Priority, 4.f * NetPriority * Time);
}
void AHALTornado::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{ Super::GetLifetimeReplicatedProps(OutLifetimeProps); DOREPLIFETIME(AHALTornado,State); }
