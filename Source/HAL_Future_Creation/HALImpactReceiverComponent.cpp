#include "HALImpactReceiverComponent.h"
#include "HALHookComponent.h"
#include "VehicleRecoveryComponent.h"
#include "HALVehiclePresentationComponent.h"

#include "HALImpactAttributeSet.h"
#include "HALImpactSourceComponent.h"
#include "HALBattleTopComponent.h"
#include "HALBullChargeComponent.h"
#include "HALAbilitySystemComponent.h"
#include "HALGameplayTags.h"
#include "CombatResolver.h"
#include "VehicleKnockbackSettings.h"
#include "VehicleHealthComponent.h"
#include "ArcadeVehicleMovementComponent.h"
#include "BallControlComponent.h"
#include "BasicBallActor.h"
#include "HALTimedBombBall.h"
#include "SpringPunchGimmick.h"
#include "AbilitySystemGlobals.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

UHALImpactReceiverComponent::UHALImpactReceiverComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

bool UHALImpactReceiverComponent::ApplyConfiguration(const FHALVehicleImpactConfig& InConfig)
{
	FString Error;
	if (HasBegunPlay() || !InConfig.Validate(Error)) { return false; }
	Config = InConfig;
	return true;
}

bool UHALImpactReceiverComponent::InitializeStabilityRules()
{
	if (bStabilityInitialized) { return bStabilityValid; }
	bStabilityInitialized = true;
	auto* Shared = GetWorld()->GetSubsystem<UVehicleStabilitySubsystem>();
	if (!Shared || !Shared->InitializeRules()) { return false; }
	StabilityRules = Shared->GetContactRules();
	LocalStabilitySignature = Shared->GetSignature();
	if (auto* Root = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()))
	{
		Shared->ConfigureVehicleGravity(Root);
		if (auto* Material = Shared->GetVehicleMaterial()) { Root->SetPhysMaterialOverride(Material); }
	}
	bStabilityValid = true;
	if (GetOwner()->HasAuthority()) { StabilitySignature = LocalStabilitySignature; }
	else { OnRep_StabilitySignature(); }
	return bStabilityValid;
}

void UHALImpactReceiverComponent::OnRep_StabilitySignature()
{
	if (!bStabilityInitialized || !StabilitySignature || StabilitySignature == LocalStabilitySignature) { return; }
	bStabilityValid = false;
	UE_LOG(LogTemp, Error, TEXT("%s: VehicleStabilityRules mismatch local=%u authority=%u. Client vehicle physics blocked; restart with matching configuration."),
		*GetNameSafe(GetOwner()), LocalStabilitySignature, StabilitySignature);
	if (auto* Movement = GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>()) { Movement->Deactivate(); }
	if (auto* Root = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()))
	{
		Root->SetSimulatePhysics(false); Root->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
}

bool UHALImpactReceiverComponent::CheckConfiguredRules()
{
	if (!InitializeStabilityRules()) { return false; }
	FHALCollisionImpactRules Rules;
	if (!GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(Rules)) { return false; }
	if (Rules.Version == EHALImpactVersion::TieredV1 && Config.Version != Rules.Version)
	{
		UE_LOG(LogTemp, Error, TEXT("%s: TieredV1 rules require migrated VehicleDefinition.Impact. No default fallback."), *GetNameSafe(GetOwner()));
		return false;
	}
	return true;
}

void UHALImpactReceiverComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!InitializeStabilityRules()) { return; }
	if (!GetOwner()->HasAuthority()) { return; }
	FHALCollisionImpactRules Rules;
	if (!GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(Rules) || Rules.Version != EHALImpactVersion::TieredV1) { return; }
	if (UPrimitiveComponent* Root = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()))
	{
		Root->SetNotifyRigidBodyCollision(true);
		Root->OnComponentHit.AddUniqueDynamic(this, &ThisClass::HandleContact);
	}
	GetWorld()->GetTimerManager().SetTimer(ContactTimer, this, &ThisClass::ExpireContacts, Rules.ContactRearmSeconds, true);
}

void UHALImpactReceiverComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (UWorld* World = GetWorld()) { World->GetTimerManager().ClearTimer(ContactTimer); }
	else { ContactTimer.Invalidate(); }
	AActor* Owner = GetOwner();
	if (UPrimitiveComponent* Root = Owner ? Cast<UPrimitiveComponent>(Owner->GetRootComponent()) : nullptr)
	{
		Root->OnComponentHit.RemoveDynamic(this, &ThisClass::HandleContact);
	}
	Contacts.Empty();
	Super::EndPlay(Reason);
}

void UHALImpactReceiverComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UHALImpactReceiverComponent, LastImpact);
	DOREPLIFETIME(UHALImpactReceiverComponent, StabilitySignature);
}

void UHALImpactReceiverComponent::ExpireContacts()
{
	FHALCollisionImpactRules Rules;
	if (!GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(Rules)) { return; }
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It = Contacts.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || Now - It.Value().LastSeen > Rules.ContactRearmSeconds) { It.RemoveCurrent(); }
	}
}

void UHALImpactReceiverComponent::SuppressContact(UPrimitiveComponent* OtherBody)
{
	if (!IsValid(OtherBody)) { return; }
	if (!Contacts.Contains(OtherBody) && Contacts.Num() >= 128) { ExpireContacts(); }
	if (!Contacts.Contains(OtherBody) && Contacts.Num() >= 128) { return; }
	FContact& Contact = Contacts.FindOrAdd(OtherBody);
	Contact.LastSeen = GetWorld()->GetTimeSeconds();
	Contact.bResolved = true;
}

void UHALImpactReceiverComponent::HandleContact(UPrimitiveComponent* Body, AActor* Other,
	UPrimitiveComponent* OtherBody, FVector NormalImpulse, const FHitResult& Hit)
{
	if (!bStabilityValid || !GetOwner()->HasAuthority() || !IsValid(Other) || Other == GetOwner() || !IsValid(Body)
		|| !IsValid(OtherBody) || OtherBody->GetOwner() != Other || Body != GetOwner()->GetRootComponent() || !Body->IsSimulatingPhysics()
		|| NormalImpulse.ContainsNaN()) { return; }
	FHALCollisionImpactRules Rules;
	if (!GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(Rules)
		|| Rules.Version != EHALImpactVersion::TieredV1 || Config.Version != Rules.Version) { return; }
	// The fist still blocks in Chaos. The explicit punch sweep owns its gameplay impact.
	if (const auto* Punch = Cast<ASpringPunchGimmick>(Other); Punch && Punch->IsFistCollision(OtherBody))
	{
		return;
	}
	if (Other->IsA<AHALTimedBombBall>()) { return; } // The ball owns its contact pickup.
	if (auto* Top = GetOwner()->FindComponentByClass<UHALBattleTopComponent>(); Top && Top->IsActive())
	{ Top->ObserveContact(*Body, *OtherBody, NormalImpulse, Hit); }
	if (auto* Charge = GetOwner()->FindComponentByClass<UHALBullChargeComponent>();
		Charge && Charge->DeferContact(Body, OtherBody, NormalImpulse, Hit)) { return; }
	// Active attack owns its one response. Controlled balls cannot attack through their constraints.
	if (const ABasicBallActor* Ball = Cast<ABasicBallActor>(Other))
	{
		if (Ball->GetBallState() != EBasicBallState::Free) { return; }
	}
	if (UHALBullChargeComponent::HandleVehiclePair(*Body, *OtherBody, NormalImpulse, Hit)
		|| UHALBattleTopComponent::HandleVehiclePair(*Body, *OtherBody, NormalImpulse, Hit))
	{
		SuppressContact(OtherBody);
		if (auto* Receiver = Other->FindComponentByClass<UHALImpactReceiverComponent>()) { Receiver->SuppressContact(Body); }
		return;
	}
	if (auto* Charge = GetOwner()->FindComponentByClass<UHALBullChargeComponent>(); Charge && Charge->IsActive())
	{
		if (auto* Ball = Cast<ABasicBallActor>(Other); Ball && Charge->HandleFreeBall(*Ball, Hit)) { return; }
	}
	if (auto* Top = GetOwner()->FindComponentByClass<UHALBattleTopComponent>(); Top && Top->IsActive())
	{
		if (auto* Ball = Cast<ABasicBallActor>(Other); Ball && Top->HandleFreeBall(*Ball)) { return; }
		FVector Delta;
		if (Top->ResolveWallContact(*Body, *OtherBody, NormalImpulse, Hit, StabilityRules, Delta))
		{
			SuppressContact(OtherBody);
			if (!Delta.IsNearlyZero())
			{
				if (auto* Movement = GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>())
				{
					FVehicleImpactAction Rebound;
					Rebound.EventSequence = ++NextEvent;
					if (NextEvent == 0) { Rebound.EventSequence = ++NextEvent; }
					Rebound.DeltaVelocity = Delta;
					Movement->QueueImpact(Rebound);
				}
			}
			return;
		}
	}
	if (!Contacts.Contains(OtherBody) && Contacts.Num() >= 128) { ExpireContacts(); }
	if (!Contacts.Contains(OtherBody) && Contacts.Num() >= 128) { return; }
	FContact& Contact = Contacts.FindOrAdd(OtherBody);
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now - Contact.LastSeen > Rules.ContactRearmSeconds) { Contact.bResolved = false; }
	Contact.LastSeen = Now;
	if (Contact.bResolved) { return; }
	const float Mass = Body->GetMass();
	if (!FMath::IsFinite(Mass) || Mass <= SMALL_NUMBER) { return; }
	const float Delta = NormalImpulse.Size() / Mass;
	if (Rules.SelectTier(Delta, EHALImpactTier::Heavy) == EHALImpactTier::None) { return; }
	EHALImpactTier Tier;
	if (const UHALImpactSourceComponent* Profile = Other->FindComponentByClass<UHALImpactSourceComponent>())
	{
		Tier = Profile->Mode == EHALCollisionSourceMode::FixedTier ? Profile->Tier : Rules.SelectTier(Delta, Profile->Tier);
	}
	else if (const UHALImpactReceiverComponent* Vehicle = Other->FindComponentByClass<UHALImpactReceiverComponent>())
	{
		Tier = Rules.SelectTier(Delta, Vehicle->Config.CollisionTierCap);
	}
	else { Tier = Rules.SelectTier(Delta, Other->IsA<ABasicBallActor>() ? Rules.FreeBallTierCap : Rules.EnvironmentTierCap); }
	Contact.bResolved = true; // Including immune/None outcomes: holding contact is not a new strike.
	FHALAttackSourceSnapshot Source;
	Source.SourceActor = Other;
	Source.FixedDamage = 0;
	Source.SourceTag = HALGameplayTags::Combat_Source_Collision;
	FHALCombatAction Action;
	if (!Action.Begin(*GetOwner(), Source)) { return; }
	FHALCombatHitRequest Request;
	Request.AttackId = Action.GetSnapshot().AttackId;
	Request.PulseSequence = Action.GetPulseSequence();
	Request.bApplyDamage = false;
	Request.bApplyImpact = true;
	Request.Impact.Mode = EHALImpactMode::PhysicalContact;
	Request.Impact.Tier = Tier;
	Request.Hit.SourceActor = Other;
	Request.Hit.TargetActor = GetOwner();
	Request.Hit.SourcePhysicsBody = OtherBody;
	Request.Hit.TargetPhysicsBody = Body;
	Request.Hit.NormalImpulse = NormalImpulse;
	Request.Hit.ImpactPoint = Hit.ImpactPoint;
	Request.Hit.ImpactNormal = Hit.ImpactNormal;
	Request.Hit.SourceMass = OtherBody->IsSimulatingPhysics() ? OtherBody->GetMass() : 0;
	FCombatResolver::ResolveCombatHit(Action, Request);
	Action.Close();
}

bool UHALImpactReceiverComponent::TryPillarLift(const FVector& OutwardVelocity, float UpSpeed)
{
	AActor* Vehicle = GetOwner();
	if (!Vehicle->HasAuthority() || Vehicle->IsActorBeingDestroyed() || UHALBattleTopComponent::IsActiveOn(Vehicle)) { return false; }
	const auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Vehicle);
	if (ASC && ASC->HasMatchingGameplayTag(HALGameplayTags::State_Combat_ImpactImmune)) { return false; }
	const auto* Health = Vehicle->FindComponentByClass<UVehicleHealthComponent>();
	if (Health && Health->IsHealthReady() && Health->GetCurrentHP() <= 0.f) { return false; }
	auto* Movement = Vehicle->FindComponentByClass<UArcadeVehicleMovementComponent>();
	if (!Movement) { return false; }
	const auto Sample = Movement->GetStabilityObservation();
	if (!Sample.bValid || (!Sample.bGrounded && !Sample.bNearGround)) { return false; }

	FVehicleImpactAction Lift;
	Lift.EventSequence = ++NextEvent;
	if (!NextEvent) { Lift.EventSequence = ++NextEvent; }
	Lift.DeltaVelocity = OutwardVelocity;
	Lift.bLimitOutwardSpeed = true;
	Lift.bMinimumUpwardSpeed = UpSpeed > 0.f;
	Lift.MinimumUpwardSpeed = UpSpeed;
	if ((!Lift.bMinimumUpwardSpeed && OutwardVelocity.IsNearlyZero()) || !Movement->QueueImpact(Lift)) { return false; }
	if (auto* Hook = Vehicle->FindComponentByClass<UHALHookComponent>()) { Hook->NotifyExternalLaunch(); }
	if (auto* Control = Vehicle->FindComponentByClass<UBallControlComponent>())
	{
		Control->ReleaseFromImpact(OutwardVelocity.IsNearlyZero() ? Vehicle->GetActorForwardVector() : OutwardVelocity.GetSafeNormal2D());
	}
	return true;
}

void UHALImpactReceiverComponent::Resolve(const FHALCombatHitRequest& Request, FHALCombatHitResult& Result)
{
	Result.ImpactOutcome = EHALImpactOutcome::TargetNotReady;
	UHALAbilitySystemComponent* ASC = Cast<UHALAbilitySystemComponent>(UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner()));
	const UHALImpactAttributeSet* Attributes = ASC ? ASC->GetSet<UHALImpactAttributeSet>() : nullptr;
	if (!bStabilityValid || !GetOwner()->HasAuthority() || Config.Version != EHALImpactVersion::TieredV1 || !ASC
		|| !ASC->IsImpactInitialized() || ASC->GetAvatarActor() != GetOwner() || !Attributes) { return; }
	Result.ImpactOutcome = EHALImpactOutcome::InvalidMeasurement;
	if ((Request.Impact.Mode != EHALImpactMode::ExplicitTier && Request.Impact.Mode != EHALImpactMode::PhysicalContact)
		|| !HALImpact::IsValidTier(Request.Impact.Tier) || !HALImpact::IsValidPushPreset(Request.Impact.PushPreset)
		|| !FMath::IsFinite(Request.Impact.OutwardSpeedScale) || !FMath::IsWithinInclusive(Request.Impact.OutwardSpeedScale,0.f,4.f)
		|| (Request.Impact.Mode == EHALImpactMode::PhysicalContact && (Request.Impact.PushPreset != EHALImpactPushPreset::Standard || Request.Impact.OutwardSpeedScale != 0.f))) { return; }
	const auto& Hit = Request.Hit;
	if (Hit.ImpactNormal.ContainsNaN() || Hit.NormalImpulse.ContainsNaN()) { return; }
	SuppressContact(Hit.SourcePhysicsBody);
	FHALImpactSummary Summary;
	Summary.EventId = Request.AttackId;
	Summary.PulseSequence = Request.PulseSequence;
	Summary.SourceTier = Request.Impact.Tier;
	Summary.PushPreset = Request.Impact.PushPreset;
	Summary.bImmune = ASC->HasMatchingGameplayTag(HALGameplayTags::State_Combat_ImpactImmune);
	Summary.EffectiveTier = HALImpact::Reduce(Summary.SourceTier, FMath::FloorToInt(Attributes->GetTierReduction()), Summary.bImmune);
	UArcadeVehicleMovementComponent* Movement = GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>();
	Summary.ServerPhysicsFrame = Movement ? Movement->GetLastPhysicsFrame() : INDEX_NONE;
	// Keep accepted tier diagnostics even when a later physics-body/direction check fails.
	LastImpact = Summary;
	Result.ImpactSummary = Summary;
	GetOwner()->ForceNetUpdate();
	Result.ImpactOutcome = EHALImpactOutcome::Suppressed;
	FVector AcceptedDirection = FVector::ZeroVector;
	if (Summary.EffectiveTier != EHALImpactTier::None)
	{
		UPrimitiveComponent* Body = Hit.TargetPhysicsBody;
		if (!IsValid(Body) || Body->GetOwner() != GetOwner()) { Body = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()); }
		FVehicleKnockbackConfig Table;
		FHALCollisionImpactRules Rules;
		Result.ImpactOutcome = EHALImpactOutcome::NoPhysicsBody;
		if (!Body || !Body->IsSimulatingPhysics()) { return; }
		Result.ImpactOutcome = EHALImpactOutcome::RulesUnavailable;
		if (!GetDefault<UVehicleKnockbackSettings>()->GetRuntimeRules(Table)
			|| !GetDefault<UVehicleKnockbackSettings>()->GetCollisionImpactRules(Rules)) { return; }
		const float Mass = Body->GetMass();
		if (!FMath::IsFinite(Mass) || Mass <= SMALL_NUMBER) { return; }
		const bool bPhysical = Request.Impact.Mode == EHALImpactMode::PhysicalContact;
		FVector Direction = bPhysical ? Hit.NormalImpulse.GetSafeNormal()
			: FVector::VectorPlaneProject(-Hit.ImpactNormal, FVector::UpVector).GetSafeNormal();
		if (Direction.IsNearlyZero())
		{
			Direction = IsValid(Hit.SourceActor) ? (GetOwner()->GetActorLocation() - Hit.SourceActor->GetActorLocation()).GetSafeNormal2D() : FVector::ZeroVector;
		}
		Result.ImpactOutcome = EHALImpactOutcome::NoDirection;
		if (Direction.IsNearlyZero()) { return; }
		Result.KnockbackTier = HALImpact::ToLegacy(Summary.EffectiveTier);
		const auto& Tier = Table.GetTierDefinition(Result.KnockbackTier);
		FHALImpactPushRules PushRules;
		Result.ImpactOutcome = EHALImpactOutcome::RulesUnavailable;
		if (!GetDefault<UVehicleKnockbackSettings>()->GetImpactPushRules(PushRules)) { return; }
		const float Multiplier = bPhysical ? 1.f : PushRules.GetMultiplier(Summary.PushPreset);
		const bool bOutwardSpeedTarget = Request.Impact.OutwardSpeedScale > 0.f;
		const float Desired = Tier.HorizontalDeltaSpeed * Multiplier * (bOutwardSpeedTarget ? Request.Impact.OutwardSpeedScale : 1.f);
		if (!FMath::IsFinite(Desired) || Desired < 0) { return; }
		Summary.DesiredHorizontalDeltaSpeed = Desired;
		const float Natural = FMath::Max(0.0, FVector::DotProduct(Hit.NormalImpulse, Direction)) / Mass;
		float Supplement = FMath::Max(0.0f, Desired - Natural);
		if (bPhysical)
		{
			const FVector OtherVelocity = IsValid(Hit.SourcePhysicsBody) && Hit.SourcePhysicsBody->IsSimulatingPhysics()
				? Hit.SourcePhysicsBody->GetPhysicsLinearVelocityAtPoint(Hit.ImpactPoint) : FVector::ZeroVector;
			const float RelativeAfter = FVector::DotProduct(Body->GetPhysicsLinearVelocityAtPoint(Hit.ImpactPoint) - OtherVelocity, Direction);
			const float Ratio = Hit.SourceMass > SMALL_NUMBER ? Mass / Hit.SourceMass : 0;
			Supplement = HALImpact::PhysicalSupplement(Desired, Natural, RelativeAfter, Ratio, Rules.MaximumRuleRestitution);
			const auto* OtherBody = Hit.SourcePhysicsBody;
			const auto* Other = Hit.SourceActor;
			Result.NaturalNormalDeltaSpeed = Natural;
			Result.RelativeNormalSpeedAfter = RelativeAfter;
			Result.SupportSourceReason = IsValid(OtherBody) && IsValid(Other) && OtherBody->GetOwner() == Other
				? HALVehicleStability::ClassifySupportSource(OtherBody, Hit.ImpactPoint) : FName(TEXT("InvalidSource"));
			if (StabilityRules.SuppressesSupplement(Result.SupportSourceReason == TEXT("StationaryWorld"), Hit.ImpactNormal, Direction))
			{
				Result.bSupportSupplementSuppressed = true;
				Supplement = 0; // Keep accepted tier, resistance, contact episode and drop below.
			}
		}
		FVehicleImpactAction PhysicsAction;
		PhysicsAction.EventSequence = ++NextEvent;
		if (NextEvent == 0) { PhysicsAction.EventSequence = ++NextEvent; }
		PhysicsAction.DeltaVelocity = Direction * Supplement;
		PhysicsAction.bLimitOutwardSpeed = bOutwardSpeedTarget;
		// Natural contacts never reuse a projectile's launch/flip profile.
		if (!bPhysical && Tier.TargetVerticalSpeed > KINDA_SMALL_NUMBER
			&& !UHALBattleTopComponent::IsActiveOn(GetOwner()))
		{
			PhysicsAction.bMinimumUpwardSpeed = true;
			PhysicsAction.MinimumUpwardSpeed = Tier.TargetVerticalSpeed;
			if (Tier.AirborneFlipTurns > 0)
			{
				PhysicsAction.bSetPlanarAngularVelocity = true;
				PhysicsAction.PlanarAngularVelocity = FVector::CrossProduct(FVector::UpVector, Direction).GetSafeNormal()
					* HALVehicleStability::FlipAngularSpeed(Tier.TargetVerticalSpeed,Tier.AirborneFlipTurns,
						HALVehicleStability::GetVehicleGravityZ(Body),Table.MaxAirborneAngularSpeed);
			}
		}
		const FVector RequestedPush = bOutwardSpeedTarget ? PhysicsAction.ResolvePlanarPush(Body->GetPhysicsLinearVelocity()) : PhysicsAction.DeltaVelocity;
		bool bQueued = false;
		if (Movement) { bQueued = Movement->QueueImpact(PhysicsAction, Request.AttackId, Request.PulseSequence); }
		else
		{
			Body->AddImpulse(PhysicsAction.ResolveLinearDelta(Body->GetPhysicsLinearVelocity()), NAME_None, true);
			if (PhysicsAction.bSetPlanarAngularVelocity) { Body->SetPhysicsAngularVelocityInRadians(PhysicsAction.ResolveAngularVelocity(Body->GetPhysicsAngularVelocityInRadians())); }
			bQueued = true;
		}
		if (!bQueued) { return; }
		Result.RuleDeltaVelocity = RequestedPush;
		Result.RuleMinimumUpwardSpeed = PhysicsAction.bMinimumUpwardSpeed ? PhysicsAction.MinimumUpwardSpeed : 0;
		Result.bImpactApplied = true;
		if(PhysicsAction.bMinimumUpwardSpeed && PhysicsAction.MinimumUpwardSpeed>KINDA_SMALL_NUMBER)
		{ if(auto* Hook=GetOwner()->FindComponentByClass<UHALHookComponent>()) { Hook->NotifyExternalLaunch(); } }
		Result.ImpactOutcome = EHALImpactOutcome::Applied;
		AcceptedDirection = Direction;
		if (auto* Recovery = GetOwner()->FindComponentByClass<UVehicleRecoveryComponent>())
		{ Recovery->NotifyExternalImpact(Request,Summary.EffectiveTier); }
		if (Config.bDropOnImpact && uint8(Summary.EffectiveTier) >= uint8(Config.MinimumDropTier))
		{
			Result.bWallDropSuppressed=bPhysical && !StabilityRules.AllowsWallDrop(Result.SupportSourceReason==TEXT("StationaryWorld"),Hit.ImpactNormal,Natural);
			Result.WallDropThreshold=StabilityRules.WallDropNormalDeltaSpeed;
			if (UBallControlComponent* BallControl = GetOwner()->FindComponentByClass<UBallControlComponent>(); BallControl && !Result.bWallDropSuppressed)
			{
				const bool bClaspHolds = bPhysical && Cast<AHALTimedBombBall>(BallControl->GetHeldBall())
					&& (Result.SupportSourceReason == TEXT("StationaryWorld") || (Hit.SourceActor && Hit.SourceActor->FindComponentByClass<UBallControlComponent>()));
				if (!bClaspHolds) { Summary.bBallDropped = BallControl->ReleaseFromImpact(Direction); }
			}
		}
	}
	LastImpact = Summary;
	Result.ImpactSummary = Summary;
	// LastImpact is only a diagnostic snapshot. Publish after all physics/result checks and drop handling,
	// including zero additional impulse when natural Chaos response already met the authored target.
	if (auto* Presentation = GetOwner()->FindComponentByClass<UHALVehiclePresentationComponent>())
	{ Presentation->PublishAcceptedImpact(Result, AcceptedDirection, Hit.ImpactPoint, Hit.SourceActor, Hit.InstigatorActor); }
}
