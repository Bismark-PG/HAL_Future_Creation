#include "HALHookThrow.h"
#include "HALHookComponent.h"
#include "BasicBallActor.h"
#include "TestVehiclePawn.h"
#include "Components/PrimitiveComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace
{
	// A capsule laid across the hook. Its ends follow the offset bend; its height and thickness stay at the authored radius.
	struct FHookHeadShape
	{
		FHookHeadShape(const FHALHookRules& Rules, const FVector& Forward)
		{
			const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
			Offset = Right * (.5 * (Rules.RightReachExtension - Rules.LeftReachExtension));
			Rotation = FRotationMatrix::MakeFromZ(Right).ToQuat();
			HalfHeight = Rules.HitRadius + .5f * (Rules.LeftReachExtension + Rules.RightReachExtension);
			Shape = HalfHeight > Rules.HitRadius ? FCollisionShape::MakeCapsule(Rules.HitRadius, HalfHeight) : FCollisionShape::MakeSphere(Rules.HitRadius);
		}
		FVector Offset;
		FQuat Rotation;
		FCollisionShape Shape;
		float HalfHeight;
	};

	bool IsHookBlocker(const UPrimitiveComponent& Component)
	{
		return Component.IsPhysicsCollisionEnabled() && (Component.GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block
			|| Component.GetCollisionResponseToChannel(ECC_PhysicsBody) == ECR_Block);
	}

	// Match lateral velocity, then solve the remaining closing speed toward the car. All distances are planar.
	bool HookIntercept(const FVector& ToCar, const FVector& Velocity, const FHALHookRules& Rules, FVector& Intercept)
	{
		const double Distance = ToCar.Size2D();
		if (Distance <= UE_SMALL_NUMBER || Distance > Rules.Range) { return false; }
		const double RadialSpeed = FVector::DotProduct(ToCar, Velocity) / Distance;
		const double LateralSpeedSq = FMath::Max(0., Velocity.SizeSquared2D() - FMath::Square(RadialSpeed));
		const double AvailableSpeedSq = FMath::Square(double(Rules.OutboundSpeed)) - LateralSpeedSq;
		if (AvailableSpeedSq < 0.) { return false; }
		const double ClosingSpeed = FMath::Sqrt(AvailableSpeedSq) - RadialSpeed;
		if (ClosingSpeed <= UE_SMALL_NUMBER) { return false; }
		const double Time = Distance / ClosingSpeed;
		if (Time * Rules.OutboundSpeed > Rules.Range) { return false; }
		Intercept = ToCar + Velocity * Time;
		return true;
	}
}

bool AHALHookThrow::FirstHeadContact(const FVector& From, const FVector& To, const FVector& Forward,
	FHitResult& OutHit, const AActor* IgnoredTarget) const
{
	FCollisionQueryParams Query(SCENE_QUERY_STAT(HookOutbound), false, GetOwner());
	if (IgnoredTarget) { Query.AddIgnoredActor(IgnoredTarget); }
	const FHookHeadShape Head(Rules, Forward);
	for (int32 Retry = 0; Retry < 16; ++Retry)
	{
		TArray<FHitResult> Hits;
		GetWorld()->SweepMultiByObjectType(Hits, From + Head.Offset, To + Head.Offset, Head.Rotation,
			FCollisionObjectQueryParams::AllObjects, Head.Shape, Query);
		const FHitResult* First = nullptr;
		bool bIgnoredComponent = false;
		for (const auto& Hit : Hits)
		{
			auto* Component = Hit.GetComponent();
			if (!Component) { continue; }
			const auto* Vehicle = Cast<ATestVehiclePawn>(Hit.GetActor());
			if ((Vehicle && (Component != Vehicle->GetRootComponent() || !Vehicle->CanReceiveSkillEffects()))
				|| (!Vehicle && (Cast<ABasicBallActor>(Hit.GetActor()) || !IsHookBlocker(*Component))))
			{
				Query.AddIgnoredComponent(Component);
				bIgnoredComponent = true;
				continue;
			}
			if (!First || Hit.Time < First->Time ||
				(Hit.Time == First->Time && !Vehicle && Cast<ATestVehiclePawn>(First->GetActor())))
			{
				First = &Hit;
			}
		}
		if (bIgnoredComponent) { continue; } // An ignored component can truncate the result list.
		if (!First) { return false; }
		OutHit = *First;
		OutHit.Location -= Head.Offset; // Keep the rendered tip on its original axis when it starts reeling in.
		return true;
	}
	OutHit = FHitResult();
	OutHit.Location = From;
	return true;
}

FVector AHALHookThrow::ResolveCastDirection(const FVector& Origin, const FVector& Bearing) const
{
	const double HalfAngle = Rules.AimAssistHalfAngle;
	if (HalfAngle <= 0.) { return Bearing; }
	const FVector Right = FVector::CrossProduct(FVector::UpVector, Bearing);
	auto YawFromBearing = [&](const FVector& Delta)
	{
		return FMath::RadiansToDegrees(FMath::Atan2(FVector::DotProduct(Delta, Right), FVector::DotProduct(Delta, Bearing)));
	};

	const ATestVehiclePawn* Best = nullptr;
	double BestAngle = 0., BestDistance = 0.;
	FVector BestDirection = Bearing;
	for (TActorIterator<ATestVehiclePawn> It(GetWorld()); It; ++It)
	{
		const auto* Car = *It;
		const auto* Body = Cast<UPrimitiveComponent>(Car->GetRootComponent());
		if (Car == GetOwner() || !Car->CanReceiveSkillEffects() || !Body || !Body->IsSimulatingPhysics()) { continue; }
		const auto* Claim = Car->FindComponentByClass<UHALHookComponent>();
		if (!Claim || IsValid(Claim->GetCapturingHook())) { continue; }
		FVector ToCar = Body->Bounds.Origin - Origin;
		if (FMath::Abs(ToCar.Z) > Body->Bounds.BoxExtent.Z + Rules.HitRadius) { continue; }
		ToCar.Z = 0.;
		if (FMath::Abs(YawFromBearing(ToCar)) > HalfAngle + UE_KINDA_SMALL_NUMBER) { continue; }
		FVector Velocity = Body->GetPhysicsLinearVelocity();
		Velocity.Z = 0.;
		FVector Intercept;
		if (!HookIntercept(ToCar, Velocity, Rules, Intercept)) { continue; }
		const double RequiredYaw = YawFromBearing(Intercept);
		const double Yaw = FMath::Clamp(RequiredYaw, -HalfAngle, HalfAngle);
		const FVector Direction = Bearing.RotateAngleAxis(Yaw, FVector::UpVector);
		const FVector CastRight = FVector::CrossProduct(FVector::UpVector, Direction);
		const double Miss = FVector::DotProduct(Intercept, CastRight);
		const double CarHalfWidth = FVector::DotProduct(CastRight.GetAbs(), Body->Bounds.BoxExtent);
		const double SideReach = Miss >= 0. ? Rules.RightReachExtension : Rules.LeftReachExtension;
		if (FMath::Abs(Miss) > CarHalfWidth + Rules.HitRadius + SideReach) { continue; }

		const double Angle = FMath::Abs(Yaw);
		const double Distance = Intercept.Size2D();
		const bool bPreferred = !Best || Angle < BestAngle || (Angle == BestAngle &&
			(Distance < BestDistance || (Distance == BestDistance && Car->GetFName().LexicalLess(Best->GetFName()))));
		if (!bPreferred) { continue; }
		FHitResult Hit;
		if (FirstHeadContact(Origin, Origin + ToCar, ToCar.GetSafeNormal2D(), Hit) && Hit.GetActor() != Car) { continue; }
		if (!Intercept.Equals(ToCar, 1.) && FirstHeadContact(Origin, Origin + Direction * Distance, Direction, Hit, Car)) { continue; }
		Best = Car;
		BestAngle = Angle;
		BestDistance = Distance;
		BestDirection = Direction;
	}
	return BestDirection;
}

void AHALHookThrow::DrawHeadBounds(const FVector& Tip) const
{
	const FHookHeadShape Head(Rules, State.Forward);
	DrawDebugCapsule(GetWorld(), Tip + Head.Offset, Head.HalfHeight, Rules.HitRadius, Head.Rotation, FColor::Cyan);
}
