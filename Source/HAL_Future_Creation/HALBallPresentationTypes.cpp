#include "HALBallPresentationTypes.h"

FVector FHALBallCaptureStart::PositionAt(double Age, double Limit) const
{
	const double T = FMath::Clamp(Age, 0., Limit);
	return Position + T * Velocity;
}

bool FHALBallCaptureStart::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	bool bPresent = ServerSeconds >= 0.;
	Ar.SerializeBits(&bPresent, 1);
	if (!bPresent)
	{
		if (Ar.IsLoading()) { *this = {}; }
		bOutSuccess = !Ar.IsError();
		return true;
	}
	Ar << ServerSeconds;
	bool bPositionOK, bVelocityOK;
	Position.NetSerialize(Ar, Map, bPositionOK);
	Velocity.NetSerialize(Ar, Map, bVelocityOK);
	bOutSuccess = bPositionOK && bVelocityOK && !Ar.IsError();
	return true;
}

bool FHALBallPresentationConfig::Validate(FString& Error) const
{
	const auto In=[](float V,float Min,float Max) { return FMath::IsFinite(V) && V>=Min && V<=Max; };
	if (!In(SendRateHz,5,60) || !In(RelativeBlendSeconds,0,.25f) || !In(HandoffSeconds,.01f,.5f)
		|| !In(CaptureCorrectionSpeed,500,20000) || !In(StaleSeconds,.1f,2) || !In(MaximumExtrapolationSeconds,0,.2f)
		|| MaximumExtrapolationSeconds>StaleSeconds || !In(MaximumRelativeDistance,100,10000)
		|| !In(FastFlightSpeed,100,5000) || !In(FlightSendRateHz,10,60) || !In(FlightExtrapolationSeconds,.05f,.35f)
		|| !In(RollingPrioritySpeed,5,500) || !In(PriorityTailSeconds,0,1.5f))
	{ Error=TEXT("Ball Presentation requires finite bounded rates/times/distances and extrapolation <= stale timeout."); return false; }
	return true;
}

bool FHALBallFlightSample::IsNewerThan(const FHALBallFlightSample& Other) const
{
	return Segment != 0 && FMath::IsFinite(ServerSeconds) && ServerSeconds >= 0.
		&& !Position.ContainsNaN() && !Velocity.ContainsNaN()
		&& FMath::IsFinite(GuidanceAge) && (!IsGuided() || FMath::IsWithinInclusive(RemainingTurnDegrees, -180.f, 180.f))
		&& (Other.Segment == 0 || (Segment == Other.Segment ? ServerSeconds > Other.ServerSeconds : int32(Segment - Other.Segment) > 0));
}

bool FHALBallFlightSample::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	// Keep the turn ID, its time, position and velocity atomic on the replicated property as well as the RPC.
	Ar.SerializeIntPacked(Segment);
	Ar.SerializeIntPacked(StateSequence);
	Ar << ServerSeconds;
	bool bPositionOK = false, bVelocityOK = false;
	Position.NetSerialize(Ar,Map,bPositionOK);
	Velocity.NetSerialize(Ar,Map,bVelocityOK);
	Ar.SerializeBits(&bFreeFlight, 1);
	bool bGuided = IsGuided();
	Ar.SerializeBits(&bGuided, 1);
	if (bGuided)
	{
		Ar << GuidanceAge;
		Ar << RemainingTurnDegrees;
	}
	else if (Ar.IsLoading())
	{
		GuidanceAge = -1.f;
		RemainingTurnDegrees = 0.f;
	}
	bOutSuccess = bPositionOK && bVelocityOK && !Ar.IsError();
	return true;
}

bool FHALBallRelativePose::IsValid(float MaximumDistance) const
{
	return Holder && StateSequence && PhysicsFrame>=0 && FMath::IsFinite(ServerPublishSeconds) && ServerPublishSeconds>=0
		&& !Position.ContainsNaN() && Position.SizeSquared()<=FMath::Square(MaximumDistance)
		&& !Rotation.ContainsNaN() && Rotation.IsNormalized() && !LinearVelocity.ContainsNaN() && !AngularVelocity.ContainsNaN()
		&& LinearVelocity.SizeSquared()<=FMath::Square(100000.) && AngularVelocity.SizeSquared()<=FMath::Square(1000.);
}

bool FHALBallRelativePose::IsNewerThan(const FHALBallRelativePose& Previous) const
{
	return StateSequence==Previous.StateSequence ? PhysicsFrame>Previous.PhysicsFrame
		: int32(StateSequence-Previous.StateSequence)>0;
}

FTransform HALBallPresentation::Compose(const FTransform& HolderPose,const FTransform& RelativePose)
{
	return RelativePose * FTransform(HolderPose.GetRotation(),HolderPose.GetLocation());
}

FTransform HALBallPresentation::Extrapolate(const FHALBallRelativePose& Sample,float Age,float Limit)
{
	const float Time=FMath::IsFinite(Age) ? FMath::Clamp(Age,0.f,Limit) : 0;
	const double Speed=Sample.AngularVelocity.Size();
	const FQuat Advance=Speed>SMALL_NUMBER ? FQuat(Sample.AngularVelocity/Speed,Speed*Time) : FQuat::Identity;
	return FTransform((Advance*Sample.Rotation).GetNormalized(),Sample.Position+Sample.LinearVelocity*Time);
}

FTransform HALBallPresentation::Blend(const FTransform& A,const FTransform& B,float Alpha)
{
	const float T=FMath::Clamp(Alpha,0.f,1.f);
	return FTransform(FQuat::Slerp(A.GetRotation(),B.GetRotation(),T).GetNormalized(),FMath::Lerp(A.GetLocation(),B.GetLocation(),T));
}
