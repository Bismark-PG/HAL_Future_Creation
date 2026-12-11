#include "HALPolicePursuit.h"
#include "HALMatchAudio.h"
#include "HALPolicePursuitAbility.h"
#include "HALPursuitTargetComponent.h"
#include "HALMovementAreaReceiver.h"
#include "HALAbilitySystemComponent.h"
#include "HALGameplayTags.h"
#include "HALGameFlowPermissions.h"
#include "TestVehiclePawn.h"
#include "BasicBallActor.h"
#include "VehicleHealthComponent.h"
#include "Components/PrimitiveComponent.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"
namespace { TAutoConsoleVariable<int32> LogPursuit(TEXT("hal.PursuitLog"),0,TEXT("Car06 pursuit start/arrest/cleanup."));
bool IsPursuitValueInRange(float V,float A,float B) { return FMath::IsFinite(V)&&V>=A&&V<=B; } }
bool FHALPursuitRules::IsValid() const
{
	return IsPursuitValueInRange(Duration,1,30)&&IsPursuitValueInRange(Radius,100,3000)&&IsPursuitValueInRange(ExitBuffer,0,100)&&IsPursuitValueInRange(MaximumHeightDifference,50,1000)
		&&IsPursuitValueInRange(Threshold,1,1000)&&IsPursuitValueInRange(GainPerSecond,1,1000)&&IsPursuitValueInRange(DecayPerSecond,1,1000)&&IsPursuitValueInRange(StunSeconds,.1f,10)
		&&IsPursuitValueInRange(ProtectionSeconds,.1f,10)&&IsPursuitValueInRange(ScanInterval,.02f,.2f)
		&&IsPursuitValueInRange(DriveMultiplier,.1f,1.f);
}
float FHALPursuitRules::Integrate(float V,float Dt,bool Inside,bool Stunned,bool Protected) const
{ return FMath::Clamp(V+FMath::Max(0.f,Dt)*(Protected||!Inside?-DecayPerSecond:Stunned?0:GainPerSecond),0.f,Threshold); }
bool FHALPursuitFX::IsValid() const
{
	for(auto C:{Red,Blue,StarColor,StarOutline}) if(!FMath::IsFinite(C.R)||!FMath::IsFinite(C.G)||!FMath::IsFinite(C.B)||!FMath::IsFinite(C.A)) { return false; }
	return RoofMount.IsValid()&&IsPursuitValueInRange(RoofLift,0,100)&&IsPursuitValueInRange(LightSpacing,5,100)&&IsPursuitValueInRange(BeaconRadius,2,30)
		&&IsPursuitValueInRange(FlashHalfPeriod,.1f,2)&&IsPursuitValueInRange(LightIntensity,0,10000)&&IsPursuitValueInRange(LightRadius,50,500)&&IsPursuitValueInRange(SignalGlow,0,10)
		&&IsPursuitValueInRange(RangeOpacity,0,1)&&IsPursuitValueInRange(RangeRingOpacity,0,1)&&IsPursuitValueInRange(ScanSpeed,.05f,4)&&IsPursuitValueInRange(ScanWidth,.02f,.5)
		&&IsPursuitValueInRange(ScanOpacity,0,1)&&IsPursuitValueInRange(RingWidth,.005f,.1f)&&IsPursuitValueInRange(SirenInnerRadius,50,1000)&&IsPursuitValueInRange(SirenFalloff,100,5000)
		&&IsPursuitValueInRange(GroundLift,1,30)&&IsPursuitValueInRange(ArrestSize,10,150)&&IsPursuitValueInRange(ArrestHeight,10,200)&&IsPursuitValueInRange(ArrestPulseSpeed,.1f,5)
		&&StarCount>=1&&StarCount<=10&&IsPursuitValueInRange(StarSize,8,40)&&IsPursuitValueInRange(StarGap,0,15)&&IsPursuitValueInRange(StarsAboveHealth,20,150)&&IsPursuitValueInRange(SirenVolume,0,2);
}
AHALPolicePursuit::AHALPolicePursuit()
{
	bReplicates=true; bAlwaysRelevant=true; SetReplicateMovement(false); SetNetUpdateFrequency(20);
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("PursuitRoot")));
	// A cast lives only for the siren. Tick retries until the replicated owner, assets and ground arrive.
	PrimaryActorTick.bCanEverTick=true;
}
bool AHALPolicePursuit::VehicleReady(const ATestVehiclePawn* V)
{
	const auto* H=V?V->FindComponentByClass<UVehicleHealthComponent>():nullptr;
	return V&&!V->IsActorBeingDestroyed()&&V->IsConfigurationValid()&&V->GetController()&&V->GetController()->GetPawn()==V
		&&H&&H->IsHealthReady()&&H->GetCurrentHP()>0&&HALGameFlow::Permissions(V->GetWorld(),V).bAbilities;
}
bool AHALPolicePursuit::OwnerReady() const { return VehicleReady(Cast<ATestVehiclePawn>(GetOwner())); }
double AHALPolicePursuit::ServerTime() const
{ const auto* S=GetWorld()->GetGameState(); return S?S->GetServerWorldTimeSeconds():GetWorld()->GetTimeSeconds(); }
bool AHALPolicePursuit::Start(const UHALPolicePursuitConfig& Config)
{
	FString Error;
	if(!HasAuthority()||State.Activation.IsValid()||!OwnerReady()||!Config.Validate(Error)) { return false; }
	State.Activation=FGuid::NewGuid(); State.Start=LastScan=ServerTime(); State.Rules=Config.Rules; State.FX=Config.FX;
	UpdateRangeGround();
	SetActorLocation(GetOwner()->GetActorLocation()); ForceNetUpdate();
	GetWorldTimerManager().SetTimer(ScanTimer,this,&ThisClass::Scan,State.Rules.ScanInterval,true);
	UE_CLOG(LogPursuit.GetValueOnGameThread(),LogTemp,Log,TEXT("Pursuit start %s owner=%s"),*GetName(),*GetNameSafe(GetOwner())); return true;
}
bool FHALPursuitState::ProjectRangeCenter(const FVector& Caster, FVector& OutCenter) const
{
	if (GroundNormal.Z <= UE_SMALL_NUMBER) { return false; }
	const double Drop = FVector::DotProduct(Caster - GroundPoint, GroundNormal) / GroundNormal.Z;
	OutCenter = Caster - FVector::UpVector * Drop;
	return true;
}

void AHALPolicePursuit::UpdateRangeGround()
{
	const AActor* Caster = GetOwner();
	const FVector At = Caster->GetActorLocation();
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_WorldStatic);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	TArray<FHitResult> Hits;
	GetWorld()->LineTraceMultiByObjectType(Hits, At + FVector(0,0,100), At - FVector(0,0,1800), Objects,
		FCollisionQueryParams(SCENE_QUERY_STAT(PursuitGroundFX), false, Caster));
	for (const FHitResult& Hit : Hits)
	{
		const auto* Component = Hit.GetComponent();
		if (!Component || !Component->IsPhysicsCollisionEnabled() || Hit.ImpactNormal.Z <= .55f) { continue; }
		// Moving across a level floor needs no new network data. Slopes and height changes replace the plane.
		FVector Previous;
		if (!State.ProjectRangeCenter(At, Previous) || FMath::Abs(Previous.Z - Hit.ImpactPoint.Z) > .5
			|| !State.GroundNormal.Equals(Hit.ImpactNormal, .001))
		{
			State.GroundPoint = Hit.ImpactPoint;
			State.GroundNormal = Hit.ImpactNormal;
			ForceNetUpdate();
		}
		return;
	}
	if (!State.GroundNormal.IsZero())
	{
		State.GroundNormal = FVector::ZeroVector;
		ForceNetUpdate();
	}
}
bool AHALPolicePursuit::InRange(ATestVehiclePawn& Target,bool WasInside) const
{
	const auto* Source=GetOwner(); if(!Source) { return false; }
	const FVector A=Source->GetActorLocation(),B=Target.GetActorLocation(); const auto& R=State.Rules;
	if(FMath::Abs(A.Z-B.Z)>R.MaximumHeightDifference||(A-B).SizeSquared2D()>FMath::Square(R.Radius+(WasInside?R.ExitBuffer:0))) { return false; }
	FCollisionObjectQueryParams Objects; Objects.AddObjectTypesToQuery(ECC_WorldStatic); Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams Query(SCENE_QUERY_STAT(PursuitVisibility),false,Source); Query.AddIgnoredActor(&Target);
	TArray<FHitResult> Hits; GetWorld()->LineTraceMultiByObjectType(Hits,A,B,Objects,Query);
	for(const auto& Hit:Hits)
	{
		const auto* C=Hit.GetComponent(); if(!C||!C->IsPhysicsCollisionEnabled()||Cast<ATestVehiclePawn>(Hit.GetActor())||Cast<ABasicBallActor>(Hit.GetActor())) { continue; }
		if(C->GetCollisionResponseToChannel(ECC_Pawn)==ECR_Block||C->GetCollisionResponseToChannel(ECC_PhysicsBody)==ECR_Block) { return false; }
	}
	return true;
}
void AHALPolicePursuit::SetTargetSlow(ATestVehiclePawn* Target, bool bInside)
{
	auto* Areas = IsValid(Target) ? Target->FindComponentByClass<UHALMovementAreaReceiver>() : nullptr;
	if (!Areas) { return; }
	if (!bInside) { Areas->UnregisterArea(this); return; }
	FHALMovementAreaConfig Slow;
	Slow.AccelerationMultiplier = Slow.SpeedLimitMultiplier = State.Rules.DriveMultiplier;
	Slow.RecoverySeconds = 0.f;
	Areas->RegisterArea(this, Slow);
}
void AHALPolicePursuit::Scan()
{
	if(!HasAuthority()) { return; } if(!OwnerReady()) { Destroy(); return; }
	UpdateRangeGround();
	const double Now=ServerTime(),End=State.Start+State.Rules.Duration;
	const float Dt=float(FMath::Max(0.,FMath::Min(Now,End)-LastScan)); LastScan=FMath::Min(Now,End);
	State.Records.RemoveAll([this](const FHALPursuitRecord& R)
	{
		if (IsValid(R.Target) && R.Target->CanReceiveSkillEffects())
		{
			const auto* ASC = R.Target->GetAbilitySystemComponent();
			if (ASC && ASC->GetAvatarActor() == R.Target) { return false; }
		}
		SetTargetSlow(R.Target, false);
		return true;
	});
	for(TActorIterator<ATestVehiclePawn> It(GetWorld());It;++It)
	{
		auto* V=*It; if(V==GetOwner()||!V->CanReceiveSkillEffects()) { continue; }
		auto* ASC=Cast<UHALAbilitySystemComponent>(V->GetAbilitySystemComponent()); auto* Receiver=V->FindComponentByClass<UHALPursuitTargetComponent>();
		if(!ASC||ASC->GetAvatarActor()!=V||!Receiver) { continue; }
		auto* Record=State.Records.FindByPredicate([&](const auto& R){return R.Target==V;});
		const bool Inside=InRange(*V,Record&&Record->bInside);
		if(!Record) { if(!Inside) { continue; } Record=&State.Records.AddDefaulted_GetRef(); Record->Target=V; }
		if (Inside != Record->bInside) { SetTargetSlow(V, Inside); }
		Record->bInside=Inside; if(Record->bArrested) { continue; }
		const float Previous=Record->Value;
		Record->Value=State.Rules.Integrate(Record->Value,Dt,Inside,ASC->IsStunned(),ASC->HasMatchingGameplayTag(HALGameplayTags::State_PursuitProtected));
		if (Previous<State.Rules.Threshold*.7f && Record->Value>=State.Rules.Threshold*.7f)
		{ HALSound::Broadcast(this,EHALMatchSound::PursuitWarning,V->GetActorLocation(),1.f,V); }
		if(Record->Value>=State.Rules.Threshold)
		{
			PendingTarget=V; const bool Accepted=Receiver->AcceptArrest(*this); PendingTarget.Reset();
			if (Accepted) { HALSound::Broadcast(this,EHALMatchSound::ArrestClasp,V->GetActorLocation()); }
			if(Accepted) { Record->Value=0; Record->bArrested=true; }
			UE_CLOG(LogPursuit.GetValueOnGameThread(),LogTemp,Log,TEXT("Pursuit arrest target=%s accepted=%d"),*V->GetName(),Accepted);
		}
	}
	if(Now>=End) { Destroy(); }
}
bool AHALPolicePursuit::AuthorizesArrest(const AActor* Target) const
{ return HasAuthority()&&!IsActorBeingDestroyed()&&OwnerReady()&&PendingTarget.Get()==Target&&ServerTime()<=State.Start+State.Rules.Duration+State.Rules.ScanInterval; }
void AHALPolicePursuit::Tick(float Dt)
{
	Super::Tick(Dt); if(State.Activation.IsValid()&&GetOwner()) { SetActorLocation(GetOwner()->GetActorLocation()); UpdatePresentation(); }
#if !UE_BUILD_SHIPPING
	if(State.Rules.bDrawBounds&&GetOwner()) { DrawDebugCircle(GetWorld(),GetActorLocation(),State.Rules.Radius,48,FColor::Red,false,0,0,2,FVector::ForwardVector,FVector::RightVector,false); }
#endif
}
void AHALPolicePursuit::EndPlay(EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(ScanTimer);
	if (HasAuthority())
	{
		for (const auto& Record : State.Records) { if (Record.bInside) { SetTargetSlow(Record.Target, false); } }
	}
	PendingTarget.Reset(); State.Records.Reset(); StopPresentation(); Super::EndPlay(Reason);
}
void AHALPolicePursuit::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{ Super::GetLifetimeReplicatedProps(OutLifetimeProps); DOREPLIFETIME(AHALPolicePursuit,State); }
