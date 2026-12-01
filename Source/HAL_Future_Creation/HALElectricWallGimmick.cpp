#include "HALElectricWallGimmick.h"
#include "HALMatchAudio.h"
#include "BasicBallActor.h"
#include "Components/SphereComponent.h"
#include "HALGameFlowPermissions.h"
#include "HALAbilitySystemComponent.h"
#include "HALGameplayTags.h"
#include "HALImpactSourceComponent.h"
#include "HALMatchGameState.h"
#include "TestVehiclePawn.h"
#include "VehicleHealthComponent.h"
#include "ArcadeVehicleMovementComponent.h"
#include "VehicleKnockbackSettings.h"
#include "Components/CapsuleComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
#include "EngineUtils.h"
#include "CollisionQueryParams.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

static TAutoConsoleVariable<int32> CVarHALElectricWallLog(TEXT("hal.ElectricWallLog"),0,
	TEXT("Paired electric wall accepted contacts, bounce back, Stun and shocked marker. 0=off,1=on."));

bool FHALElectricWallConfig::Validate(FString& Error) const
{
	const auto Positive = [](float V) { return FMath::IsFinite(V) && V > 0; };
	if (!Positive(PillarSpacing) || !Positive(PillarRadius) || !Positive(Height) || Height < 2*PillarRadius
		|| PillarSpacing <= 2*PillarRadius || !Positive(WallHalfThickness) || !FMath::IsFinite(ContactMargin) || ContactMargin < 0
		|| !Positive(ScanInterval) || ScanInterval < .01f || !Positive(StunSeconds)
		|| !Positive(BounceBackDistance) || BounceBackDistance > 1000
		|| !Positive(BounceBackSeconds) || BounceBackSeconds < .05f || BounceBackSeconds > 2
		|| (bChargeLaunchedBalls && (!FMath::IsFinite(BallChargeBonusDamage) || BallChargeBonusDamage<0 || BallChargeBonusDamage>1000
			|| !Positive(BallChargeStunSeconds) || BallChargeStunSeconds<.01f || BallChargeStunSeconds>10)))
	{ Error = TEXT("Require separated pillars, Height >= diameter, positive finite dimensions/times, scan >= .01s, bounce distance (0,1000]cm and duration [.05,2]s."); return false; }
	return true;
}

float FHALElectricWallConfig::BounceDistanceFromEntry(const FVector& Current,const FVector& Entry,const FVector& Direction) const
{
	return FVehicleBounceBackState::DistanceFromEntry(BounceBackDistance,Current,Entry,Direction);
}

AHALElectricWallGimmick::AHALElectricWallGimmick()
{
	PrimaryActorTick.bCanEverTick = false; bReplicates = true; SetReplicateMovement(true);
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot")); SetRootComponent(SceneRoot);
	PillarA = CreateDefaultSubobject<UCapsuleComponent>(TEXT("PillarA")); PillarA->SetupAttachment(SceneRoot);
	PillarB = CreateDefaultSubobject<UCapsuleComponent>(TEXT("PillarB")); PillarB->SetupAttachment(SceneRoot);
	for (auto* Pillar : {PillarA.Get(),PillarB.Get()})
	{
		Pillar->SetCollisionProfileName(TEXT("BlockAll")); Pillar->SetCollisionObjectType(ECC_WorldStatic);
		Pillar->SetGenerateOverlapEvents(false); Pillar->SetSimulatePhysics(false);
	}
	ElectricField = CreateDefaultSubobject<UBoxComponent>(TEXT("ElectricField")); ElectricField->SetupAttachment(SceneRoot);
	ElectricField->SetCollisionEnabled(ECollisionEnabled::QueryOnly); ElectricField->SetCollisionObjectType(ECC_WorldDynamic);
	ElectricField->SetCollisionResponseToAllChannels(ECR_Ignore); ElectricField->SetCollisionResponseToChannel(ECC_PhysicsBody,ECR_Overlap);
	ElectricField->SetGenerateOverlapEvents(false);
	PillarVisualA = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PillarVisualA")); PillarVisualA->SetupAttachment(PillarA);
	PillarVisualB = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PillarVisualB")); PillarVisualB->SetupAttachment(PillarB);
	WallVisual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WallVisual")); WallVisual->SetupAttachment(ElectricField);
	for (auto* Visual : {PillarVisualA.Get(),PillarVisualB.Get(),WallVisual.Get()})
	{ Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision); Visual->SetGenerateOverlapEvents(false); Visual->SetSimulatePhysics(false); }
	// Keep the saved native component identity; pillars use ordinary environment collision rules.
	ContactImpactProfile = CreateDefaultSubobject<UHALImpactSourceComponent>(TEXT("ContactImpactProfile"));
	ContactImpactProfile->Mode = EHALCollisionSourceMode::AutomaticCap; ContactImpactProfile->Tier = EHALImpactTier::Heavy;
	UpdateGeometry();
}
void AHALElectricWallGimmick::UpdateGeometry()
{
	FString Error;
	if (!Config.Validate(Error))
	{
		for (UPrimitiveComponent* Surface : TArray<UPrimitiveComponent*>{ElectricField.Get()})
		{ Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
		return;
	}
	PillarA->SetCapsuleSize(Config.PillarRadius,Config.Height*.5f); PillarB->SetCapsuleSize(Config.PillarRadius,Config.Height*.5f);
	PillarA->SetRelativeLocation(FVector(-Config.PillarSpacing*.5f,0,Config.Height*.5f));
	PillarB->SetRelativeLocation(FVector(Config.PillarSpacing*.5f,0,Config.Height*.5f));
	PillarA->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics); PillarB->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	ElectricField->SetRelativeLocation(FVector(0,0,Config.Height*.5f));
	ElectricField->SetBoxExtent(FVector(Config.PillarSpacing*.5f-Config.PillarRadius,Config.WallHalfThickness,Config.Height*.5f));
	ElectricField->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
}
void AHALElectricWallGimmick::OnConstruction(const FTransform& Transform) { Super::OnConstruction(Transform); UpdateGeometry(); }
bool AHALElectricWallGimmick::Configure(const FHALElectricWallConfig& InConfig)
{
	FString Error;
	if (!HasAuthority() || HasActorBegunPlay() || !InConfig.Validate(Error)) { return false; }
	Config = InConfig; UpdateGeometry(); return true;
}
void AHALElectricWallGimmick::OnRep_Config() { UpdateGeometry(); }
void AHALElectricWallGimmick::BeginPlay()
{
	Super::BeginPlay(); UpdateGeometry();
	if (HasAuthority())
	{
		// Legacy replication has no Iris NetRefHandle for runtime actors.
		PhysicsSourceId=GetTypeHash(FGuid::NewGuid());
		if (!PhysicsSourceId) { PhysicsSourceId=1; }
	}
	// Override old saved FixedTier/None defaults without editing Blueprint assets.
	FHALCollisionImpactRules CollisionRules;
	ContactImpactProfile->Mode = EHALCollisionSourceMode::AutomaticCap;
	ContactImpactProfile->Tier = GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(CollisionRules)
		? CollisionRules.EnvironmentTierCap : EHALImpactTier::Heavy;
	FString Error;
	bReady = Config.Validate(Error);
	if (!bReady) { UE_LOG(LogTemp,Error,TEXT("Electric wall %s disabled: invalid geometry/timing. %s"),*GetName(),*Error); return; }
	if (GetContactSurface()==ElectricField) { HALSound::Loop(this,EHALMatchSound::ElectricWallLoop,1.f); }
	GetWorldTimerManager().SetTimer(ScanTimer,this,&ThisClass::ScanContacts,Config.ScanInterval,true,0.f);
}
void AHALElectricWallGimmick::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(ScanTimer); Contacts.Reset(); bReady = false; Super::EndPlay(Reason);
}
void AHALElectricWallGimmick::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALElectricWallGimmick,Config); DOREPLIFETIME(AHALElectricWallGimmick,AcceptedContactCount);
	DOREPLIFETIME(AHALElectricWallGimmick,PhysicsSourceId);
}
UPrimitiveComponent* AHALElectricWallGimmick::GetContactSurface() const { return ElectricField; }
FVector AHALElectricWallGimmick::GetPushDirection(UPrimitiveComponent* Surface,const FVector& Current,const FVector& Previous,const FVector& Velocity) const
{
	// Contact can already have reversed Chaos velocity. Prefer the sampled incoming travel,
	// independent of wall orientation or the vehicle's facing (including reversing/drifting).
	const FVector Travel = Current-Previous;
	if (Travel.SizeSquared2D()>.01) { return -Travel.GetSafeNormal2D(); }
	if (Velocity.SizeSquared2D()>.01) { return -Velocity.GetSafeNormal2D(); }
	// No incoming motion (e.g. a car spawned inside the field): fall back to geometry.
	if (Surface==GetContactSurface())
	{
		const FVector Normal = GetContactSurface()->GetRightVector().GetSafeNormal2D();
		double Side = FVector::DotProduct(Previous-GetContactSurface()->GetComponentLocation(),Normal);
		if (FMath::Abs(Side)<.1) { Side = FVector::DotProduct(Current-GetContactSurface()->GetComponentLocation(),Normal); }
		if (FMath::Abs(Side)<.1) { Side = -FVector::DotProduct(Velocity,Normal); }
		return Normal*(Side<0 ? -1 : 1);
	}
	FVector Direction = (Current-Surface->GetComponentLocation()).GetSafeNormal2D();
	if (Direction.IsNearlyZero()) { Direction = -Velocity.GetSafeNormal2D(); }
	return Direction.IsNearlyZero() ? GetActorRightVector().GetSafeNormal2D() : Direction;
}
void AHALElectricWallGimmick::GetBounceBackParameters(float& Distance, float& Seconds) const
{
	Distance=Config.BounceBackDistance; Seconds=Config.BounceBackSeconds;
}
bool AHALElectricWallGimmick::ApplyContact(ATestVehiclePawn* Target,UPrimitiveComponent* Surface,const FVector& Previous)
{
	if (!IsContactActive() || !bReady || !HasAuthority() || GetNetMode()==NM_Client || !IsValid(Target)
		|| Surface!=GetContactSurface()) { return false; }
	const auto* Match = GetWorld()->GetGameState<AHALMatchGameState>();
	const auto Flow = HALGameFlow::Permissions(GetWorld(),Target);
	if (Flow.bRoomEnabled ? !Flow.bWorldInteractions : Match && Match->GetMatchPhase()!=EHALMatchPhase::Playing) { return false; }
	auto* ASC = Cast<UHALAbilitySystemComponent>(Target->GetAbilitySystemComponent());
	const auto* Health = Target->FindComponentByClass<UVehicleHealthComponent>();
	auto* Body = Cast<UPrimitiveComponent>(Target->GetRootComponent());
	if (!Target->IsConfigurationValid() || !Target->GetController() || Target->GetController()->GetPawn()!=Target
		|| !ASC || ASC->GetAvatarActor()!=Target || !ASC->IsHealthInitialized()
		|| !Health || !Health->IsHealthReady() || Health->GetCurrentHP()<=0 || !Body || !Body->IsSimulatingPhysics()) { return false; }
	auto& Record = Contacts.FindOrAdd(Target);
	if (Record.bTriggered) { return false; }
	const FVector Direction = Record.bInContact && !Record.IncomingPushDirection.IsNearlyZero()
		? Record.IncomingPushDirection : GetPushDirection(Surface,Body->GetComponentLocation(),Previous,Body->GetPhysicsLinearVelocity());
	if (Direction.IsNearlyZero()) { return false; }
	float BounceDistance,BounceSeconds; GetBounceBackParameters(BounceDistance,BounceSeconds);
	auto* Movement=Target->FindComponentByClass<UArcadeVehicleMovementComponent>();
	if (!Movement || !Movement->QueueBounceBack(Direction,BounceDistance,BounceSeconds,PhysicsSourceId,
		Record.bHasEntryLocation ? &Record.EntryLocation : nullptr)) { return false; }
	if (!ASC->ApplyStun(Config.StunSeconds,this)) { return false; }
	const bool bShocked = ASC->MarkShockedForCurrentStun(this);
	HALSound::Broadcast(this,EHALMatchSound::ElectricDischarge,Body->GetComponentLocation());
	Record.bTriggered = true; Record.BounceEndsAt=GetWorld()->GetTimeSeconds()+BounceSeconds+Config.ScanInterval; ++AcceptedContactCount; ForceNetUpdate();
	if (CVarHALElectricWallLog.GetValueOnGameThread())
	{
		UE_LOG(LogTemp,Log,TEXT("Electric wall: Source=%s Target=%s Surface=%s Contact=%u BounceCm=%.2f BounceSeconds=%.3f Direction=%s Stun=%.3f Shocked=%d"),
			*GetName(),*Target->GetName(),*Surface->GetName(),AcceptedContactCount,BounceDistance,BounceSeconds,
			*Direction.ToCompactString(),ASC->GetEffectTimeRemaining(HALGameplayTags::State_Stun),bShocked);
	}
	return true;
}
void AHALElectricWallGimmick::RestartPortalSweep(ATestVehiclePawn& Vehicle, const FVector& Before, const FVector& After)
{
	auto& Record = Contacts.FindOrAdd(&Vehicle);
	Record = {};
	Record.PreviousLocation = After;
	Record.BeforePortal = Before;
	Record.SampledAt = GetWorld()->GetTimeSeconds();
}

void AHALElectricWallGimmick::ScanContacts()
{
	if (!bReady || !IsContactActive()) { Contacts.Reset(); return; }
	const auto* Match = GetWorld()->GetGameState<AHALMatchGameState>();
	const auto Flow = HALGameFlow::Permissions(GetWorld());
	if (Flow.bRoomEnabled ? !Flow.bWorldInteractions : Match && Match->GetMatchPhase()!=EHALMatchPhase::Playing) { Contacts.Reset(); return; }
	// Sphere subclasses draw all lifecycle phases using their own lifecycle timer.
	if (bDrawDebug && GetContactSurface()==ElectricField)
	{ DrawDebugBox(GetWorld(),ElectricField->GetComponentLocation(),ElectricField->GetScaledBoxExtent(),
		ElectricField->GetComponentQuat(),FColor::Cyan,false,Config.ScanInterval,0,2); }
	for (TActorIterator<ATestVehiclePawn> It(GetWorld()); It; ++It)
	{
		auto* V = *It;
		if (GetNetMode()==NM_Client && !V->IsLocallyControlled()) { continue; }
		auto* Body = Cast<UPrimitiveComponent>(V->GetRootComponent()); if (!Body) { continue; }
		auto* Movement=V->FindComponentByClass<UArcadeVehicleMovementComponent>();
		auto Pose=Movement ? Movement->GetContactObservation() : FVehicleContactObservation();
		auto* Old = Contacts.Find(V);
		if (Old && Old->BeforePortal.IsSet() && Pose.bValid)
		{
			// Async physics may still publish an entrance frame after the game thread has committed the exit.
			if (FVector::DistSquared(Pose.Position,Old->BeforePortal.GetValue()) < FVector::DistSquared(Pose.Position,Body->GetComponentLocation()))
			{ Pose.bValid=false; }
			else { Old->BeforePortal.Reset(); }
		}
		const FVector Current = Pose.bValid ? Pose.Position : Body->GetComponentLocation();
		const FQuat Rotation = Pose.bValid ? Pose.Rotation : Body->GetComponentQuat();
		const FVector Previous = Old && Old->SampledAt>=0 ? Old->PreviousLocation : Current;
		// Query the scene using an explicit physics pose. Avoid pairwise body locks
		// while the async solver is updating those same bodies.
		TArray<FOverlapResult> Overlaps;
		FComponentQueryParams OverlapQuery(SCENE_QUERY_STAT(ElectricWallPhysicsOverlap),V);
		OverlapQuery.bIgnoreBlocks=true;
		GetWorld()->ComponentOverlapMulti(Overlaps,Body,Current,Rotation,OverlapQuery);
		UPrimitiveComponent* Surface=nullptr;
		for (const auto& Overlap : Overlaps)
		{ if (Overlap.GetComponent()==GetContactSurface()) { Surface=GetContactSurface(); break; } }
		const bool bOverlapping = Surface!=nullptr;
		FVector Entry=Current;
		bool HasEntry=false;
		if (!Current.Equals(Previous,.01))
		{
			// Sweep the actual vehicle collision shape. No overlap-event flags or per-frame Tick required.
			TArray<FHitResult> Swept; FComponentQueryParams SweepQuery(SCENE_QUERY_STAT(ElectricWallVehicleSweep),V);
			SweepQuery.bFindInitialOverlaps = true;
			SweepQuery.bIgnoreBlocks = true; // Only the query-only field, never floor/pillar support.
			GetWorld()->ComponentSweepMulti(Swept,Body,Previous,Current,Rotation,SweepQuery);
			for (const auto& Hit : Swept)
			{
				if (Hit.GetActor()==this && Hit.GetComponent()==GetContactSurface())
				{
					Surface=GetContactSurface();
					if (!Hit.bStartPenetrating) { Entry=FMath::Lerp(Previous,Current,Hit.Time); HasEntry=true; }
					break;
				}
			}
		}
		auto& Record = Contacts.FindOrAdd(V);
		if (Surface)
		{
			if (!Record.bInContact)
			{
				Record.IncomingPushDirection = GetPushDirection(Surface,Current,Previous,Pose.bValid ? Pose.Velocity : Body->GetPhysicsLinearVelocity());
				Record.EntryLocation=Entry; Record.bHasEntryLocation=HasEntry;
			}
			Record.bInContact = true;
			if (GetNetMode()!=NM_Client) { ApplyContact(V,Surface,Previous); }
			else if (!Record.bTriggered)
			{
				float BounceDistance,BounceSeconds; GetBounceBackParameters(BounceDistance,BounceSeconds);
				auto* Health=V->FindComponentByClass<UVehicleHealthComponent>();
				if (V->IsConfigurationValid() && Health && Health->IsHealthReady() && Health->GetCurrentHP()>0
					&& !UHALAbilitySystemComponent::IsActorStunned(V) && Movement
					&& Movement->PredictBounceBack(Record.IncomingPushDirection,
						BounceDistance,BounceSeconds,PhysicsSourceId,
						Record.bHasEntryLocation ? &Record.EntryLocation : nullptr))
				{
					Record.bTriggered=true;
					// A rewind can move the owner out and back through the field before the
					// authoritative Stun tag arrives. Keep that correction in this interaction.
					Record.BounceEndsAt=GetWorld()->GetTimeSeconds()
						+FMath::Max(BounceSeconds,Config.StunSeconds)+Config.ScanInterval;
				}
			}
		}
		// One bounce per continuous contact with the electrical field. A completed crossing
		// is not an overlap; a later entry can bounce again.
		// A high-speed full crossing can bounce back through the same field. Keep that
		// return in the same interaction; rearm only after the bounce and a clear sample.
		if (!Surface && GetWorld()->GetTimeSeconds()>=Record.BounceEndsAt) { Record.bTriggered=false; }
		Record.bInContact = bOverlapping;
		if (!bOverlapping) { Record.IncomingPushDirection = FVector::ZeroVector; }
		Record.PreviousLocation = Current; Record.SampledAt = GetWorld()->GetTimeSeconds();
	}
	for (auto It=Contacts.CreateIterator(); It; ++It) { if (!It.Key().IsValid()) { It.RemoveCurrent(); } }
}

bool AHALElectricWallGimmick::GetBallChargeParameters(float& BonusDamage,float& StunSeconds) const
{
	if (!HasAuthority() || !bReady || !IsContactActive() || GetContactSurface()!=ElectricField
		|| !Config.bChargeLaunchedBalls || !FMath::IsFinite(Config.BallChargeBonusDamage)
		|| Config.BallChargeBonusDamage<0 || Config.BallChargeBonusDamage>1000
		|| !FMath::IsFinite(Config.BallChargeStunSeconds) || Config.BallChargeStunSeconds<.01f || Config.BallChargeStunSeconds>10
		|| !HALGameFlow::Permissions(GetWorld()).bWorldInteractions) { return false; }
	BonusDamage=Config.BallChargeBonusDamage; StunSeconds=Config.BallChargeStunSeconds; return true;
}
bool AHALElectricWallGimmick::TryChargeBallAlongSegment(ABasicBallActor& Ball,const FVector& Start,const FVector& End) const
{
	float Bonus,Seconds;
	if (!GetBallChargeParameters(Bonus,Seconds) || Ball.GetWorld()!=GetWorld()) { return false; }
	auto* Body=Ball.GetPhysicsRoot(); if (!Body) { return false; }
	const auto Shape=FCollisionShape::MakeSphere(Body->GetScaledSphereRadius());
	FHitResult Hit;
	const bool bTouch=ElectricField->OverlapComponent(End,FQuat::Identity,Shape)
		|| (!Start.Equals(End,.01) && ElectricField->SweepComponent(Hit,Start,End,FQuat::Identity,Shape,false));
	if (!bTouch || !Ball.TryElectrifyFromWall(*this)) { return false; }
	if (CVarHALElectricWallLog.GetValueOnGameThread())
	{ UE_LOG(LogTemp,Log,TEXT("Electric ball charged: Wall=%s Ball=%s Bonus=%.2f Stun=%.3f"),*GetName(),*Ball.GetName(),Bonus,Seconds); }
	return true;
}
