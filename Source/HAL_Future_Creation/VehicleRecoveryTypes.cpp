#include "VehicleRecoveryTypes.h"

bool FVehicleRecoveryConfig::Validate(FString& Error) const
{
	const auto In = [](float V, float A, float B) { return FMath::IsFinite(V) && V >= A && V <= B; };
	if (!In(MaximumGroundSlope,0,80) || !In(DriveEnterTilt,1,85) || !In(DriveExitTilt,1,89)
		|| DriveEnterTilt >= DriveExitTilt || !In(DriveStableSeconds,0,1) || !In(SupportDistance,0,100)
		|| !In(MinimumRecoveryTilt,1,180) || MinimumRecoveryTilt <= SuccessTilt || !In(FlippedSeconds,0,10)
		|| !In(MaximumLinearSpeed,1,1000) || !In(MaximumAngularSpeed,1,360) || !In(SuccessAngularSpeed,1,360)
		|| !In(MaximumSupportGap,0,30) || !In(MaximumSupportNormalSpeed,1,500) || !In(InputLeadSeconds,0,1)
		|| !In(MaximumInputLinearSpeed,MaximumLinearSpeed,5000) || !In(MaximumInputAngularSpeed,MaximumAngularSpeed,1080)
		|| !In(FullBufferSeconds,0,5) || RequiredPresses < 1 || RequiredPresses > 16 || !In(PressDecayDelay,0,5)
		|| !In(SecondsPerLostPress,.1f,5) || !In(SupportGraceSeconds,0,.5f)
		|| !In(MaximumExecutionSeconds,.1f,5) || !In(CooldownSeconds,0,30)
		|| (MinimumInterruptTier != EHALImpactTier::Medium && MinimumInterruptTier != EHALImpactTier::Heavy)
		|| !In(SuccessTilt,1,40) || SuccessTilt >= DriveEnterTilt || !In(AngularPositionGain,1,100)
		|| !In(AngularDampingGain,0,30) || !In(MaximumAngularAcceleration,1,100) || !In(MaximumRecoveryAngularSpeed,.1f,10)
		|| !In(LiftBrakingAcceleration,0,8000))
	{ Error = TEXT("Invalid recovery thresholds, tap settings, response or interrupt tier"); return false; }
	return true;
}

FString FVehicleRecoveryConfig::SignatureKey() const
{
	FString Key = FString::Printf(TEXT(":RecoveryTapsV4:%d:%d:%d"), bEnabled, int32(MinimumInterruptTier), RequiredPresses);
	for (float V : {MaximumGroundSlope, DriveEnterTilt, DriveExitTilt, DriveStableSeconds, SupportDistance,
		MinimumRecoveryTilt, FlippedSeconds, MaximumLinearSpeed, MaximumAngularSpeed, SuccessAngularSpeed,
		MaximumSupportGap, MaximumSupportNormalSpeed, InputLeadSeconds, MaximumInputLinearSpeed, MaximumInputAngularSpeed,
		FullBufferSeconds, SupportGraceSeconds, PressDecayDelay, SecondsPerLostPress, MaximumExecutionSeconds,
		CooldownSeconds, SuccessTilt, AngularPositionGain, AngularDampingGain, MaximumAngularAcceleration, MaximumRecoveryAngularSpeed, LiftBrakingAcceleration})
	{ Key += FString::Printf(TEXT(":%.9g"), V); }
	return Key;
}

bool FVehicleRecoveryConfig::GroundIsValid(bool bNear, const FVector& Normal) const
{
	return bNear && !Normal.ContainsNaN() && Normal.IsNormalized()
		&& Normal.Z >= FMath::Cos(FMath::DegreesToRadians(MaximumGroundSlope));
}

bool FVehicleRecoveryConfig::CanDrive(bool bPreviouslyAllowed, const FVector& Up, const FVector& Normal) const
{
	return !Up.ContainsNaN() && Up.IsNormalized() && FVector::DotProduct(Up, Normal)
		>= FMath::Cos(FMath::DegreesToRadians(bPreviouslyAllowed ? DriveExitTilt : DriveEnterTilt));
}

bool FVehicleRecoveryConfig::IsEligible(bool bNear, const FVector& Up, const FVector& Normal, float Speed, float AngularRadians) const
{
	return EligibilityBlockReason(bNear,Up,Normal,Speed,AngularRadians).IsNone();
}

FName FVehicleRecoveryConfig::EligibilityBlockReason(bool bNear, const FVector& Up, const FVector& Normal, float Speed, float AngularRadians) const
{
	if (!bEnabled) { return TEXT("Disabled"); }
	if (!bNear) { return TEXT("NoGround"); }
	if (!GroundIsValid(bNear,Normal)) { return TEXT("SteepGround"); }
	if (Up.ContainsNaN() || !Up.IsNormalized()) { return TEXT("InvalidPose"); }
	if (FVector::DotProduct(Up,Normal) > FMath::Cos(FMath::DegreesToRadians(MinimumRecoveryTilt))) { return TEXT("Tilt"); }
	if (!FMath::IsFinite(Speed) || Speed < 0 || Speed > MaximumLinearSpeed) { return TEXT("LinearSpeed"); }
	if (!FMath::IsFinite(AngularRadians) || AngularRadians < 0 || AngularRadians > FMath::DegreesToRadians(MaximumAngularSpeed)) { return TEXT("AngularSpeed"); }
	return NAME_None;
}

FVehicleRecoveryGate HALVehicleRecovery::EvaluateWindow(const FVehicleRecoveryConfig& Config,
	const FVehicleStabilityObservation& Sample, const FVector& PredictedNormal)
{
	using EWindow = EVehicleRecoveryWindow;
	if (!Config.bEnabled) { return {EWindow::Blocked, TEXT("Disabled")}; }
	if (!Sample.bValid || Sample.Up.ContainsNaN() || !Sample.Up.IsNormalized() || Sample.Velocity.ContainsNaN()
		|| Sample.AngularVelocity.ContainsNaN() || !FMath::IsFinite(Sample.SupportGap))
	{ return {EWindow::Blocked, TEXT("InvalidPose")}; }

	const bool bNear = Config.GroundIsValid(Sample.bNearGround, Sample.GroundNormal);
	const bool bLanding = !Sample.bNearGround && Config.InputLeadSeconds > 0 && Sample.Velocity.Z < 0
		&& Config.GroundIsValid(true, PredictedNormal);
	const FVector Normal = bNear ? Sample.GroundNormal : bLanding ? PredictedNormal : FVector::UpVector;
	// A naturally recovered car cancels banked taps even during a bounce.
	const FName PoseBlock = Config.EligibilityBlockReason(true, Sample.Up, Normal, 0, 0);
	if (!PoseBlock.IsNone()) { return {EWindow::Blocked, PoseBlock}; }
	if (!bNear && !bLanding)
	{ return {EWindow::Grace, Sample.bNearGround ? FName(TEXT("SteepGround")) : FName(TEXT("NoGround"))}; }

	const float Horizontal = Sample.Velocity.Size2D();
	if (Horizontal > Config.MaximumInputLinearSpeed) { return {EWindow::Grace, TEXT("LinearSpeed")}; }
	if (Sample.AngularVelocity.Size() > FMath::DegreesToRadians(Config.MaximumInputAngularSpeed))
	{ return {EWindow::Grace, TEXT("AngularSpeed")}; }
	if (!bNear) { return {EWindow::Buffer, TEXT("ApproachingGround")}; }
	const double NormalSpeed = FVector::DotProduct(Sample.Velocity, Normal);
	if (Sample.SupportGap > Config.MaximumSupportGap || FMath::Abs(NormalSpeed) > Config.MaximumSupportNormalSpeed)
	{
		return NormalSpeed < 0 ? FVehicleRecoveryGate{EWindow::Buffer, TEXT("ApproachingGround")}
			: FVehicleRecoveryGate{EWindow::Grace, TEXT("Bouncing")};
	}
	const float Tumble = FVector::VectorPlaneProject(Sample.AngularVelocity, Normal).Size();
	const FName Block = Config.EligibilityBlockReason(true, Sample.Up, Normal, Horizontal, Tumble);
	return {Block.IsNone() ? EWindow::Supported : EWindow::Buffer, Block};
}

bool FVehicleRecoveryPhysicsState::IsValid() const
{
	return (!bActive || Sequence != 0) && !TargetUp.ContainsNaN() && TargetUp.IsNormalized()
		&& !FallbackAxis.ContainsNaN() && FallbackAxis.IsNormalized()
		&& FMath::Abs(FVector::DotProduct(TargetUp, FallbackAxis)) < .01
		&& FMath::IsFinite(ElapsedSeconds) && ElapsedSeconds >= 0 && ElapsedSeconds <= 5.1f;
}
bool FVehicleRecoveryPhysicsState::Equals(const FVehicleRecoveryPhysicsState& Other) const
{
	return Sequence == Other.Sequence && bActive == Other.bActive && TargetUp.Equals(Other.TargetUp,.001)
		&& FallbackAxis.Equals(Other.FallbackAxis,.001) && FMath::IsNearlyEqual(ElapsedSeconds,Other.ElapsedSeconds,.025f);
}
void FVehicleRecoveryPhysicsState::Serialize(FArchive& Ar)
{
	Ar << Sequence << bActive << TargetUp << FallbackAxis << ElapsedSeconds;
	if (!IsValid()) { Ar.SetError(); }
}

void FVehicleRecoveryClock::ResetAttempt()
{
	bAttemptActive = false;
	bWasSupported = false;
	Flipped = Presses = IdleSeconds = UnsupportedSeconds = 0;
}

bool FVehicleRecoveryClock::Advance(const FVehicleRecoveryConfig& Config, EVehicleRecoveryWindow Window,
	bool bPressed, float DeltaTime)
{
	if (!FMath::IsFinite(DeltaTime) || DeltaTime < 0) { return false; }
	Cooldown = FMath::Max(0.f, Cooldown-DeltaTime);
	if (Cooldown > 0) { return false; }
	if (Window == EVehicleRecoveryWindow::Blocked) { ResetAttempt(); return false; }
	const bool bSupported = Window == EVehicleRecoveryWindow::Supported;
	// Time in flight, a lost contact and a single sample after a hitch never count as stable support.
	Flipped = bSupported && bWasSupported && DeltaTime <= .1f + KINDA_SMALL_NUMBER
		? FMath::Min(Config.FlippedSeconds, Flipped + DeltaTime) : 0.f;
	bWasSupported = bSupported;
	if (Window == EVehicleRecoveryWindow::Grace)
	{
		UnsupportedSeconds += DeltaTime;
		if (UnsupportedSeconds > Config.SupportGraceSeconds + KINDA_SMALL_NUMBER) { ResetAttempt(); }
		return false;
	}
	if (bAttemptActive && UnsupportedSeconds == 0)
	{
		const float Delay = Presses >= Config.RequiredPresses ? Config.FullBufferSeconds : Config.PressDecayDelay;
		IdleSeconds += DeltaTime;
		const float DecayTime = FMath::Clamp(IdleSeconds - Delay, 0.f, DeltaTime);
		Presses = FMath::Max(0.f, Presses - DecayTime / Config.SecondsPerLostPress);
	}
	bAttemptActive = true;
	UnsupportedSeconds = 0;
	if (bPressed)
	{
		Presses = FMath::Min(float(Config.RequiredPresses), Presses + 1);
		IdleSeconds = 0;
	}
	return bSupported && Flipped + KINDA_SMALL_NUMBER >= Config.FlippedSeconds && Presses + KINDA_SMALL_NUMBER >= Config.RequiredPresses;
}

FVector HALVehicleRecovery::AngularAcceleration(const FVehicleRecoveryConfig& Config, const FVehicleRecoveryPhysicsState& State,
	const FVector& Up, const FVector& AngularVelocity, float DeltaTime)
{
	if (!State.bActive || !State.IsValid() || Up.ContainsNaN() || AngularVelocity.ContainsNaN() || DeltaTime <= 0) { return FVector::ZeroVector; }
	const double Dot = FMath::Clamp(FVector::DotProduct(Up,State.TargetUp), -1., 1.);
	FVector Cross = FVector::CrossProduct(Up,State.TargetUp);
	const double Sin = Cross.Size();
	const FVector Axis = Sin > .001 ? Cross/Sin : State.FallbackAxis;
	const FVector W = FVector::VectorPlaneProject(AngularVelocity,State.TargetUp);
	const FVector Desired = (Axis * (FMath::Atan2(Sin,Dot)*Config.AngularPositionGain) - W*Config.AngularDampingGain)
		.GetClampedToMaxSize(Config.MaximumAngularAcceleration);
	const FVector NextW = (W+Desired*DeltaTime).GetClampedToMaxSize(FMath::Max(double(Config.MaximumRecoveryAngularSpeed), W.Size()));
	return FVector::VectorPlaneProject((NextW-W)/DeltaTime, State.TargetUp).GetClampedToMaxSize(Config.MaximumAngularAcceleration);
}
