#include "ArcadeVehicleMovementComponent.h"

#include "VehicleWallEscapeMath.h"
#include "Algo/AnyOf.h"
#include "Chaos/CollisionFilterData.h"
#include "Chaos/ContactModification.h"
#include "Components/PrimitiveComponent.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeRWLock.h"
#include "Chaos/ParticleHandle.h"

namespace
{
	// Shape filter ids identify the actual chassis, including other clients' simulated proxies.
	// The solver can read them during replay without following actor or component pointers.
	FRWLock ChassisLock;
	TSet<uint32> ChassisIds;
	constexpr double MaxSideNormalUpDot = .35;
	constexpr double ContactSkinCm = 2.;
	constexpr double TurnProbeDegrees = 6.;
	constexpr double TurnToleranceCm = 1.5;
#if !UE_BUILD_SHIPPING
	TAutoConsoleVariable<int32> ContactDrivingEnabled(TEXT("hal.ContactDriving.Enabled"), 1,
		TEXT("Enable glancing rail and low-speed chassis steering. For network comparisons use the same value on all peers."));
	TAutoConsoleVariable<int32> ContactDrivingLog(TEXT("hal.ContactDriving.Log"), 0,
		TEXT("Log low-speed steering contacts and rail friction on the physics step. 0=off, 1=on."));
#endif

	bool IsFixedWallShape(const Chaos::FGeometryParticleHandle& Particle, const Chaos::FPerShapeData& Shape)
	{
		return Particle.ObjectState() == Chaos::EObjectStateType::Static
			&& Shape.GetCombinedShapeFilterData().GetShapeFilterData().GetCollisionChannelIndex() == ECC_WorldStatic;
	}

}

void UArcadeVehicleMovementComponent::RegisterContactChassis(UPrimitiveComponent* Chassis)
{
	const uint32 NewId = Chassis ? Chassis->GetUniqueID() : 0;
	if (NewId == RegisteredChassisId) { return; }
	FWriteScopeLock Lock(ChassisLock);
	if (RegisteredChassisId) { ChassisIds.Remove(RegisteredChassisId); }
	RegisteredChassisId = NewId;
	if (NewId) { ChassisIds.Add(NewId); }
}

void UArcadeVehicleMovementComponent::ModifyDrivingContacts(Chaos::FCollisionContactModifier& Modifier, float DeltaTime)
{
	auto* Self = ContactDriveParticle;
	ContactDriveParticle = nullptr;
#if !UE_BUILD_SHIPPING
	if (!ContactDrivingEnabled.GetValueOnAnyThread()) { JamSeconds = 0.f; return; }
#endif
	if (!Self || DeltaTime <= 0.f) { JamSeconds = 0.f; return; }

	TArray<FVector, TInlineAllocator<2>> RailNormals;
	Chaos::FContactPairModifier OwnContact;
	int32 OwnIndex = INDEX_NONE;
	bool bTouchingCar = false;
	double TurnClearance = 0.;
	const auto* Chassis = Self->CastToRigidParticle();
	if (!Chassis) { JamSeconds = 0.f; return; }
	const FVector Travel = FVector::VectorPlaneProject(Chassis->GetV(), ContactDriveUp);
	const FVector TravelDirection = Travel.GetSafeNormal();
	const bool bPushing = !ContactPropulsion.IsNearlyZero() && Travel.SizeSquared() <= FMath::Square(ContactDriving.JamMaxSpeed);
	const FQuat Turn(ContactDriveUp, FMath::DegreesToRadians(TurnProbeDegrees * FMath::Sign(RequestedContactYaw)));
	const double MaxNormalFraction = FMath::Sin(FMath::DegreesToRadians(ContactDriving.RailGlancingAngle));
	for (Chaos::FContactPairModifier& Pair : Modifier.GetContacts(Self))
	{
		const auto Particles = Pair.GetParticlePair();
		const int32 Own = Particles[0] == Self ? 0 : 1;
		const auto* Shape = Pair.GetShapePair()[1 - Own];
		if (!Shape || Pair.GetIsProbe()) { continue; }

		const bool bWall = IsFixedWallShape(*Particles[1 - Own], *Shape);
		bool bCar = false;
		if (!bWall && bPushing)
		{
			const Chaos::Filter::FInstanceData ShapeIdentity = Shape->GetFilterInstanceData();
			const uint32 OwnerId = ShapeIdentity.GetOwnerId();
			FReadScopeLock Lock(ChassisLock);
			// Match the registered component even when a welded shape has a different physics owner.
			bCar = Algo::AnyOf(ChassisIds, [&ShapeIdentity, OwnerId](uint32 ChassisId)
			{
				return ShapeIdentity == Chaos::Filter::FInstanceData(OwnerId, ChassisId);
			});
		}
		if (!bWall && !bCar) { continue; }

		bool bRailOnly = true;
		TArray<int32, TInlineAllocator<4>> RailPoints;
		for (int32 Index = 0; Index < Pair.GetNumContacts(); ++Index)
		{
			if (Pair.IsContactPointDisabled(Index) || Pair.GetSeparation(Index) > ContactSkinCm) { continue; }
			const FVector Normal = Pair.GetWorldNormal(Index) * (Own == 0 ? 1. : -1.);
			if (FMath::Abs(Normal.Dot(ContactDriveUp)) >= MaxSideNormalUpDot) { bRailOnly = false; continue; }
			const FVector Planar = FVector::VectorPlaneProject(Normal, ContactDriveUp).GetSafeNormal();
			const bool bRail = bWall && FMath::Abs(Planar.Dot(ContactDriveForward)) <= MaxNormalFraction
				&& (Travel.SizeSquared() < FMath::Square(50.) || FMath::Abs(Planar.Dot(TravelDirection)) <= MaxNormalFraction);
			bRailOnly &= bRail;
			OwnContact = Pair;
			OwnIndex = Own;
			if (bRail)
			{
				RailPoints.Add(Index);
				if (!RailNormals.ContainsByPredicate([&](const FVector& N) { return N.Dot(Planar) > .995; }))
				{
					RailNormals.Add(Planar);
				}
			}
			bTouchingCar |= bCar && (ContactPropulsion.Dot(Planar) < 0. || Travel.SizeSquared() < FMath::Square(50.));
			if (RequestedContactYaw != 0.f)
			{
				// Predict a short turn about the COM. A blocked tail vetoes it just as a blocked nose does.
				const FVector Arm = Pair.GetWorldContactLocation(Index) - ContactDriveCenter;
				TurnClearance = FMath::Min(TurnClearance, (Turn.RotateVector(Arm) - Arm).Dot(Normal));
			}
		}
		if (RailPoints.IsEmpty()) { continue; }
		if (bRailOnly)
		{
			Pair.ModifyDynamicFriction(FMath::Min<double>(Pair.GetDynamicFriction(), ContactDriving.RailFrictionCap));
			Pair.ModifyStaticFriction(FMath::Min<double>(Pair.GetStaticFriction(), ContactDriving.RailFrictionCap));
		}
		else if (Pair.GetDynamicFriction() > ContactDriving.RailFrictionCap)
		{
			// Chaos exposes per-point on/off and a per-pair coefficient. A mesh can share one
			// manifold between floor and rail. Release only its glancing points in that case.
			for (int32 Index : RailPoints) { Pair.ModifyEnableFriction(false, Index); }
		}
	}
	if (!RailNormals.IsEmpty() && !ContactPropulsion.IsNearlyZero())
	{
		const FVector Allowed = VehicleWallEscape::ConstrainThrottle(ContactPropulsion, RailNormals, 0.f, 1.f);
		const FVector Correction = (Allowed - ContactPropulsion) * DeltaTime;
		const FVector V = OwnContact.GetParticleVelocity(OwnIndex);
		const double InwardSpeed = -V.Dot(Correction.GetSafeNormal());
		if (InwardSpeed > 0. && !Correction.IsNearlyZero())
		{
			OwnContact.ModifyParticleVelocity(V + Correction.GetClampedToMaxSize(InwardSpeed), OwnIndex);
		}
	}
#if !UE_BUILD_SHIPPING
	if (ContactDrivingLog.GetValueOnAnyThread() && (RequestedContactYaw != 0.f || !RailNormals.IsEmpty()))
	{
		UE_LOG(LogTemp, Display, TEXT("ContactDrive frame=%d car=%d yaw=%.2f wait=%.3f clearance=%.2f speed=%.1f rails=%d"),
			LastPhysicsFrame.Load(), bTouchingCar, RequestedContactYaw, JamSeconds, TurnClearance, ForwardSpeed, RailNormals.Num());
	}
#endif
	if (!bPushing) { JamSeconds = 0.f; return; }
	if (!bTouchingCar)
	{
		// A loaded bumper can leave the manifold for one step. Lose accumulated time in a gap,
		// and never grant torque on a step without physical contact.
		JamSeconds = FMath::Max(0.f, JamSeconds - 2.f * DeltaTime);
		return;
	}
	JamSeconds = FMath::Min(JamSeconds + DeltaTime, ContactDriving.JamDelay);
	if (RequestedContactYaw != 0.f && TurnClearance >= -TurnToleranceCm && JamSeconds >= ContactDriving.JamDelay)
	{
		// Drive forces have already integrated. Apply only the missing, bounded angular impulse to our
		// chassis before Chaos solves all contacts; steering into a closed gap never moves another body.
		const FVector W = OwnContact.GetParticleAngularVelocity(OwnIndex);
		const float MaxStep = ContactDriving.JamYawAcceleration * DeltaTime;
		const float DeltaYaw = FMath::Clamp(RequestedContactYaw - float(W.Dot(ContactDriveUp)), -MaxStep, MaxStep);
		if (DeltaYaw * RequestedContactYaw > 0.f)
		{
			OwnContact.ModifyParticleAngularVelocity(W + ContactDriveUp * DeltaYaw, OwnIndex);
		}
	}
}
