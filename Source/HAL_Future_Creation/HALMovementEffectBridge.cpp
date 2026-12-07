#include "HALMovementEffectBridge.h"
#include "HALAbilitySystemComponent.h"
#include "HALBattleTopComponent.h"
#include "HALMovementAttributeSet.h"
#include "HALGameplayTags.h"
#include "ArcadeVehicleMovementComponent.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "HALGameFlowPermissions.h"
#include "GameFramework/Pawn.h"

UHALMovementEffectBridge::UHALMovementEffectBridge()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}
void UHALMovementEffectBridge::SetAreaRecoverySeconds(const FVector& Seconds)
{
	// Several sources/families can leave in one GT frame. A later unchanged
	// channel must not erase the recovery requested by an earlier exit.
	for (int32 Index = 0; Index < 3; ++Index) { AreaRecoverySeconds[Index] = FMath::Max(AreaRecoverySeconds[Index], Seconds[Index]); }
}
void UHALMovementEffectBridge::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UHALMovementEffectBridge, Epoch);
}
void UHALMovementEffectBridge::ConfigurePhysics()
{
	if (!Movement) { Movement = GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>(); }
	if (!History) { History = GetOwner()->FindComponentByClass<UNetworkPhysicsComponent>(); }
	if (Movement) { Movement->ConfigureMovementEffects(Epoch, History, GetOwner()->HasAuthority(), BoundPlayerId); }
}
void UHALMovementEffectBridge::OnRep_Epoch() { ConfigurePhysics(); }
void UHALMovementEffectBridge::Bind(UHALAbilitySystemComponent* InASC, int32 PlayerId)
{
	if (!InASC || InASC->GetAvatarActor() != GetOwner() || !InASC->GetSet<UHALMovementAttributeSet>()) { return; }
	if (ASC == InASC && WorldHandle.IsValid()) { ConfigurePhysics(); return; }
	Unbind();
	ASC = InASC;
	BoundPlayerId = PlayerId;
	if (GetOwner()->HasAuthority())
	{
		Epoch = FGuid::NewGuid();
		const FGameplayAttribute Attributes[] = {
			UHALMovementAttributeSet::GetAccelerationMultiplierDeltaAttribute(), UHALMovementAttributeSet::GetSpeedLimitMultiplierDeltaAttribute(),
			UHALMovementAttributeSet::GetLateralGripMultiplierDeltaAttribute(), UHALMovementAttributeSet::GetAreaAccelerationDeltaAttribute(),
			UHALMovementAttributeSet::GetAreaSpeedDeltaAttribute(), UHALMovementAttributeSet::GetAreaGripDeltaAttribute() };
		for (const auto& Attribute : Attributes)
		{
			AttributeHandles.Emplace(Attribute, ASC->GetGameplayAttributeValueChangeDelegate(Attribute).AddUObject(this, &ThisClass::AttributeChanged));
		}
		bDirty = true;
		StunHandle = ASC->RegisterGameplayTagEvent(HALGameplayTags::State_Stun, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::StunChanged);
		BattleTopHandle = ASC->RegisterGameplayTagEvent(HALGameplayTags::State_BattleTop, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::StunChanged);
		DragHandle = ASC->RegisterGameplayTagEvent(HALGameplayTags::State_Movement_Drag, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::StunChanged);
		GetOwner()->ForceNetUpdate();
	}
	WorldHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::Flush);
	ConfigurePhysics();
}
void UHALMovementEffectBridge::SetAreaSway(const FHALMovementAreaSway& Sway)
{
	if (AreaSway == Sway) { return; }
	AreaSway = Sway;
	bDirty = true;
}
void UHALMovementEffectBridge::SetOverdriveMotion(const FHALOverdriveMotion& Motion)
{
	if (Overdrive == Motion) { return; }
	Overdrive = Motion;
	bDirty = true;
}
void UHALMovementEffectBridge::SetOilSpin(const FHALOilSpinMotion& Motion)
{
	if (GetOwner()->HasAuthority() && OilSpin != Motion && Motion.IsValid(false)) { OilSpin = Motion; bDirty = true; }
}
void UHALMovementEffectBridge::EndOverdriveMotion()
{
	Overdrive.bActive = false;
	bDirty = true;
}

void UHALMovementEffectBridge::SetSideShiftMotion(const FHALSideShiftMotion& Motion)
{ if(GetOwner()->HasAuthority()&&Motion.IsValid(false)) { SideShift=Motion; bDirty=true; } }
void UHALMovementEffectBridge::TransformSideShift(const FTransform& Map)
{
	if (!SideShift.bActive || !GetOwner()->HasAuthority()) { return; }
	SideShift.InitialForward = Map.TransformVectorNoScale(SideShift.InitialForward);
	SideShift.Direction = Map.TransformVectorNoScale(SideShift.Direction);
	SideShift.Origin = Map.TransformPosition(SideShift.Origin);
	SideShift.InitialVelocity = Map.TransformVectorNoScale(SideShift.InitialVelocity);
	bDirty = true;
}
void UHALMovementEffectBridge::EndSideShiftMotion()
{ if(SideShift.Activation.IsValid()) { SideShift.bActive=false; bDirty=true; } }
void UHALMovementEffectBridge::ReleaseSideShiftDrift(FGuid Activation)
{ if(GetOwner()->HasAuthority()&&Activation.IsValid()&&SideShift.Activation==Activation) { SideShift.bDriftReleased=true; bDirty=true; } }

void UHALMovementEffectBridge::SetDragDrive(const FHALGravityDrive& Field)
{
	if (!GetOwner()->HasAuthority() || !Field.IsValid(false) || DragDrive == Field) { return; }
	DragDrive = Field; bDirty = true;
}

void UHALMovementEffectBridge::SetHookMotion(const FHALHookMotion& Motion)
{ if(GetOwner()->HasAuthority()&&Motion.IsValid(false)&&HookMotion!=Motion) { HookMotion=Motion; bDirty=true; } }
void UHALMovementEffectBridge::EndHookMotion(FGuid Activation)
{ if(GetOwner()->HasAuthority()&&HookMotion.Activation==Activation&&!HookMotion.bThrow) { HookMotion={}; bDirty=true; } }

void UHALMovementEffectBridge::SetWaterJet(const FHALWaterJetDrive& Drive)
{
	if (GetOwner()->HasAuthority() && Drive.Activation.IsValid() && Drive.IsValid(false))
	{
		WaterJet = Drive;
		bDirty = true;
	}
}
void UHALMovementEffectBridge::EndWaterJet(FGuid Activation)
{
	if (GetOwner()->HasAuthority() && Activation.IsValid() && WaterJet.Activation == Activation)
	{
		WaterJet = {};
		bDirty = true;
	}
}
bool UHALMovementEffectBridge::SetDriveTuning(const FHALDriveTuningValues& Values)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (!GetOwner()->HasAuthority() || !Epoch.IsValid() || !Values.IsValid()) { return false; }
	if (DriveTuning != Values) { DriveTuning = Values; bDirty = true; }
	return true;
#else
	return false;
#endif
}

void UHALMovementEffectBridge::Unbind()
{
	if (ASC)
	{
		ASC->RegisterGameplayTagEvent(HALGameplayTags::State_Stun, EGameplayTagEventType::NewOrRemoved).Remove(StunHandle);
		ASC->RegisterGameplayTagEvent(HALGameplayTags::State_BattleTop, EGameplayTagEventType::NewOrRemoved).Remove(BattleTopHandle);
		ASC->RegisterGameplayTagEvent(HALGameplayTags::State_Movement_Drag, EGameplayTagEventType::NewOrRemoved).Remove(DragHandle);
		for (const auto& Pair : AttributeHandles) { ASC->GetGameplayAttributeValueChangeDelegate(Pair.Key).Remove(Pair.Value); }
	}
	FWorldDelegates::OnWorldPostActorTick.Remove(WorldHandle);
	WorldHandle.Reset(); AttributeHandles.Reset(); StunHandle.Reset(); BattleTopHandle.Reset(); DragHandle.Reset();
	ASC = nullptr;
	bDirty = false;
	LastPublished = {};
	AwaitedOwnerShiftRevision = 0;
	AreaRecoverySeconds = FVector::ZeroVector;
	AreaSway = {};
	OilSpin = {};
	Overdrive = {};
	SideShift = {};
	DragDrive = {};
	HookMotion = {};
	WaterJet = {};
	DriveTuning = {};
	if (GetOwner()->HasAuthority() && Epoch.IsValid()) { Epoch.Invalidate(); GetOwner()->ForceNetUpdate(); }
	if (Movement) { Movement->ConfigureMovementEffects({}, History, GetOwner()->HasAuthority(), BoundPlayerId); }
}
void UHALMovementEffectBridge::EndPlay(const EEndPlayReason::Type Reason) { Unbind(); Super::EndPlay(Reason); }
void UHALMovementEffectBridge::AttributeChanged(const FOnAttributeChangeData& Data) { bDirty = true; }
void UHALMovementEffectBridge::StunChanged(FGameplayTag Tag, int32 Count) { bDirty = true; }
void UHALMovementEffectBridge::ClientAnnounceSideShift_Implementation(const FHALMovementSnapshot& Definition)
{
	if (Movement && !GetOwner()->HasAuthority()) { Movement->ReceiveAnnouncedSideShift(Definition); }
}
void UHALMovementEffectBridge::Flush(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
	if (World != GetWorld() || !ASC || ASC->GetAvatarActor() != GetOwner() || !Movement) { return; }
	if (AwaitedOwnerShiftRevision)
	{
		const auto Status=Movement->GetMovementEffectStatus();
		if (Status.bReady && Status.Definition.Epoch==Epoch && Status.Definition.Revision>=AwaitedOwnerShiftRevision)
		{
			ClientAnnounceSideShift(Status.Definition);
			AwaitedOwnerShiftRevision=0;
		}
	}
	if(GetOwner()->HasAuthority()&&HookMotion.Activation.IsValid()&&HookMotion.bThrow)
	{
		const auto Status=Movement->GetMovementEffectStatus(); const auto& Consumed=Status.Definition.Hook;
		// Clear only after PT has consumed this release lease. Its preceding definition
		// remains in history for replay, without bloating every future current snapshot.
		if(Status.bReady&&Consumed.Activation==HookMotion.Activation&&Consumed.bThrow&&Status.ServerFrame>=Consumed.EndFrame)
		{ HookMotion={}; bDirty=true; }
	}
	// Tick-offset readiness belongs to the GT API; the physics thread only reads this atomic flag.
	if (OilSpin.Sequence)
	{
		const auto Status = Movement->GetMovementEffectStatus();
		const auto& Consumed = Status.Definition.OilSpin;
		if (Status.bReady && Consumed.Sequence == OilSpin.Sequence
			&& int64(Status.ServerFrame) >= int64(Consumed.StartFrame) + Consumed.Frames)
		{
			OilSpin = {};
			bDirty = true;
		}
	}
	Movement->SetMovementTickOffsetReady(GetOwner()->HasAuthority() || !History || History->IsNetworkPhysicsTickOffsetAssigned());
	const bool bFlowBlocked = !HALGameFlow::Permissions(World,Cast<APawn>(GetOwner())).bDrive;
	if (GetOwner()->HasAuthority() && bFlowBlocked != bLastFlowBlocked) { bDirty = true; bLastFlowBlocked = bFlowBlocked; }
	if (!GetOwner()->HasAuthority() || !bDirty) { return; }
	const auto* Values = ASC->GetSet<UHALMovementAttributeSet>();
	FHALMovementSnapshot Snapshot;
	Snapshot.Epoch = Epoch;
	Snapshot.bControlsBlocked = ASC->IsStunned() || bFlowBlocked || (HookMotion.Activation.IsValid()&&!HookMotion.bThrow);
	Snapshot.bHandbrakeBlocked = ASC->HasMatchingGameplayTag(HALGameplayTags::State_BattleTop);
	if (Snapshot.bHandbrakeBlocked)
	{
		if (const auto* Top = GetOwner()->FindComponentByClass<UHALBattleTopComponent>())
		{
			Snapshot.BattleTopSteeringMultiplier = Top->GetActiveSteeringMultiplier();
		}
	}
	Snapshot.Overdrive = Overdrive;
	Snapshot.SideShift = SideShift;
	Snapshot.Hook = HookMotion;
	Snapshot.DriveTuning = DriveTuning;
	if (!bFlowBlocked) { Snapshot.WaterJet = WaterJet; }
	Snapshot.Overdrive.bStunned = Overdrive.bActive && ASC->IsStunned();
	Snapshot.GravityDrive = ASC->HasMatchingGameplayTag(HALGameplayTags::State_Movement_Drag) ? DragDrive : FHALGravityDrive{};
	if (!Values) { return; }
	Snapshot.bHasAreaState = true;
	Snapshot.AreaSway = AreaSway;
	Snapshot.OilSpin = OilSpin;
	Snapshot.AreaAcceleration.OrdinaryDelta = Values->GetAccelerationMultiplierDelta();
	Snapshot.AreaSpeed.OrdinaryDelta = Values->GetSpeedLimitMultiplierDelta();
	Snapshot.AreaGrip.OrdinaryDelta = Values->GetLateralGripMultiplierDelta();
	Snapshot.AreaAcceleration.Target = 1 + Values->GetAreaAccelerationDelta();
	Snapshot.AreaSpeed.Target = 1 + Values->GetAreaSpeedDelta();
	Snapshot.AreaGrip.Target = 1 + Values->GetAreaGripDelta();
	Snapshot.AreaAcceleration.RecoverySeconds = AreaRecoverySeconds.X;
	Snapshot.AreaSpeed.RecoverySeconds = AreaRecoverySeconds.Y;
	Snapshot.AreaGrip.RecoverySeconds = AreaRecoverySeconds.Z;
	Snapshot.AccelerationScale = Snapshot.AreaAcceleration.EffectiveValue(MAX_int32);
	Snapshot.SpeedScale = Snapshot.AreaSpeed.EffectiveValue(MAX_int32);
	Snapshot.GripScale = Snapshot.AreaGrip.EffectiveValue(MAX_int32);
	const auto SameTarget = [](const FHALMovementAreaChannel& A, const FHALMovementAreaChannel& B)
	{ return A.OrdinaryDelta == B.OrdinaryDelta && A.Target == B.Target; };
	bDirty = false;
	if (LastPublished.IsValidValues() && LastPublished.bControlsBlocked == Snapshot.bControlsBlocked
		&& LastPublished.bHandbrakeBlocked == Snapshot.bHandbrakeBlocked
		&& LastPublished.BattleTopSteeringMultiplier == Snapshot.BattleTopSteeringMultiplier
		&& LastPublished.Overdrive == Snapshot.Overdrive
		&& LastPublished.SideShift == Snapshot.SideShift
		&& LastPublished.Hook == Snapshot.Hook
		&& LastPublished.WaterJet == Snapshot.WaterJet
		&& LastPublished.DriveTuning == Snapshot.DriveTuning
		&& LastPublished.GravityDrive == Snapshot.GravityDrive
		&& LastPublished.AreaSway == Snapshot.AreaSway
		&& LastPublished.OilSpin == Snapshot.OilSpin
		&& SameTarget(LastPublished.AreaAcceleration, Snapshot.AreaAcceleration)
		&& SameTarget(LastPublished.AreaSpeed, Snapshot.AreaSpeed) && SameTarget(LastPublished.AreaGrip, Snapshot.AreaGrip))
	{ AreaRecoverySeconds = FVector::ZeroVector; return; }
	if (LastPublished.Revision == MAX_uint32)
	{
		Epoch = FGuid::NewGuid(); Snapshot.Epoch = Epoch; LastPublished = {};
		ConfigurePhysics(); GetOwner()->ForceNetUpdate();
	}
	Snapshot.Revision = LastPublished.Revision + 1;
	if (Movement->QueueMovementParameters(Snapshot))
	{
		if (Snapshot.SideShift.StartLeadFrames && Snapshot.SideShift!=LastPublished.SideShift && GetOwner()->GetNetConnection())
		{
			AwaitedOwnerShiftRevision=Snapshot.Revision;
		}
		LastPublished = Snapshot; AreaRecoverySeconds = FVector::ZeroVector;
	}
	else { bDirty = true; }
}
