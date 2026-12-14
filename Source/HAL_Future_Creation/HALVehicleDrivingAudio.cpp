#include "HALVehicleDrivingAudio.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "HALGameFlowPermissions.h"
#include "HALMatchAudio.h"
#include "HALVehiclePresentationComponent.h"
#include "HALVehiclePresentationConfig.h"
#include "TestVehiclePawn.h"
#include "VehicleDefinition.h"
#include "VehicleHealthComponent.h"

FHALDriveAudioMix FHALDriveAudioState::Advance(float Delta, float Speed, float ReverseSpeed, float SideSpeed,
	float DownSpeed, bool bSupported, bool bThrottle, bool bBrake, bool bHandbrake)
{
	FHALDriveAudioMix Mix;
	const bool bReverse = ReverseSpeed > 0.f;
	const uint8 PreviousGear = Gear;
	// Up/down hysteresis avoids gear chatter from network interpolation near a threshold.
	if (bReverse || Speed < .44f) { Gear = 0; }
	else if (Speed >= .81f) { Gear = 2; }
	else if ((Gear == 2 && Speed < .73f) || (Gear == 0 && Speed >= .52f)) { Gear = 1; }
	Mix.bShift = bActive && bThrottle && bSupported && Gear > PreviousGear;
	Mix.bLift = bForwardThrottleHeld && !bThrottle && !bReverse && Revs > .46f;
	if (Mix.bShift) { ShiftTime = .105f; }
	if (bSupported && bBrake && Speed > .16f) { bBrakeLoaded = true; }
	if (bBrakeLoaded && (!bBrake || Speed < .054f))
	{
		Mix.bBrakeRelease = bSupported;
		bBrakeLoaded = false;
	}

	const float Slip = FMath::Clamp((SideSpeed - 100.f) / 550.f, 0.f, 1.f);
	if (bSupported)
	{
		bSeenGround = true;
		if (DownwardPeak > 170.f) { Mix.Landing = FMath::Clamp(DownwardPeak / 850.f, .2f, 1.f); }
		DownwardPeak = 0.f;
		Mix.Roll = FMath::Square(Speed);
		Mix.Skid = FMath::Max(Slip, (bBrake || bHandbrake) ? FMath::Min(1.f, Speed * 1.65f) : 0.f);
		if (bThrottle && !bReverse && Speed > .024f && Speed < .17f && Speed > LastSpeed)
		{
			Mix.Skid = FMath::Max(Mix.Skid, .46f * (1.f - Speed / .17f));
		}
	}
	// Do not layer a touchdown on top of ignition while settling from a PlayerStart.
	else if (bSeenGround) { DownwardPeak = FMath::Max(DownwardPeak, DownSpeed); }
	Mix.Reverse = ReverseSpeed;

	// Audio-only shift points and RPM drops from the two approved engine takes.
	float Target = Gear == 0 ? Speed / .52f : Gear == 1 ? .49f + (Speed - .52f) * 1.74f : .56f + (Speed - .81f) * 2.25f;
	if (bReverse) { Target = .66f * ReverseSpeed; }
	Target = bThrottle ? FMath::Max(Target, .21f + .42f * Slip) : Target * .71f;
	if (!bSupported && bThrottle) { Target = 1.f; }
	Target = FMath::Clamp(Target, 0.f, 1.f);
	Revs = bActive ? FMath::FInterpTo(Revs, Target, Delta, ShiftTime > 0.f ? 24.f : 10.f) : Target;
	const float Gain = (.4f + .29f * Revs + (bThrottle ? .32f : 0.f)) * (ShiftTime > 0.f ? .52f : 1.f);
	ShiftTime = FMath::Max(0.f, ShiftTime - Delta);
	// Constant-power crossfades. The recordings share an idle frequency of about 0.22 of their RPM span.
	const float Low = FMath::SmoothStep(.078f, .167f, Revs);
	const float High = FMath::SmoothStep(.398f, .602f, Revs);
	Mix.Idle = Gain * FMath::Sqrt(1.f - Low);
	Mix.Mid = Gain * FMath::Sqrt(Low * (1.f - High));
	Mix.High = Gain * FMath::Sqrt(High);
	Mix.IdlePitch = (.22f + Revs) / .22f;
	Mix.MidPitch = (.22f + Revs) / .51f;
	Mix.HighPitch = (.22f + Revs) / 1.04f;
	bActive = true;
	bForwardThrottleHeld = bThrottle && !bReverse;
	LastSpeed = Speed;
	return Mix;
}

void UHALVehiclePresentationComponent::StopDrivingAudio()
{
	if (!DriveAudio.bActive) { return; }
	for (const auto Id : { EHALMatchSound::EngineIdleLoop, EHALMatchSound::EngineLoop, EHALMatchSound::EngineHighLoop,
		EHALMatchSound::ReverseLoop, EHALMatchSound::SkidLoop, EHALMatchSound::TireRollLoop })
	{
		HALSound::Loop(GetOwner(), Id, 0.f);
	}
	DriveAudio = {};
}

void UHALVehiclePresentationComponent::UpdateDrivingAudio(float DeltaTime, const FVector& Velocity)
{
	auto* Pawn = Cast<ATestVehiclePawn>(GetOwner());
	auto* Mixer = HALSound::Get(Pawn);
	if (!Mixer) { return; }
	const auto* Health = Pawn->FindComponentByClass<UVehicleHealthComponent>();
	// Simulated proxies have a PlayerState but no PlayerController on this machine.
	const bool bLocal = HALSound::IsListener(Pawn);
	const auto Permissions = HALGameFlow::Permissions(GetWorld(), Pawn);
	if ((Health && Health->IsHealthReady() && Health->GetCurrentHP() <= 0.f)
		|| !Permissions.bWorldInteractions || (bLocal && !Permissions.bDrive))
	{
		StopDrivingAudio();
		return;
	}
	const auto* Definition = Pawn->GetVehicleDefinition();
	const auto* Limits = Definition ? &Definition->Movement.Drive : nullptr;
	const float Speed = FMath::Clamp(float(Velocity.Size2D()) / FMath::Max(1.f, Limits ? Limits->MaxForwardSpeed : 2100.f), 0.f, 1.f);
	const float Forward = Frame.ForwardSpeedCmPerSecond;
	const float Reverse = Forward < -60.f ? FMath::Min(1.f, -Forward / FMath::Max(1.f, Limits ? Limits->MaxReverseSpeed : 900.f)) : 0.f;
	const float Side = FMath::Abs(float(Velocity.Dot(Body->GetRightVector())));
	const uint8 Pedals = ReadTireSkidInputs();
	const bool bThrottle = (Pedals & (Reverse > 0.f ? 2 : 4)) != 0;
	const bool bBrake = (Pedals & (Reverse > 0.f ? 4 : 2)) != 0;
	const bool bSupported = WheelSupports[0].bHit || WheelSupports[1].bHit || WheelSupports[2].bHit || WheelSupports[3].bHit;
	const auto Mix = DriveAudio.Advance(DeltaTime, Speed, Reverse, Side, float(-Velocity.Z),
		bSupported, bThrottle, bBrake, (Pedals & 1) != 0);
	const float Gain = bLocal ? 1.f : .55f;
	auto Loop = [&](EHALMatchSound Id, float Level, float Pitch)
	{
		Mixer->UpdateLoop(Pawn, Id, Level * Gain, Pitch, false, Config->DrivingProfile(Id));
	};
	auto Shot = [&](EHALMatchSound Id, float Level)
	{
		Mixer->Shot(Pawn, Id, Body->GetComponentLocation(), Level, false, Config->DrivingProfile(Id));
	};
	if (Config->DrivingAudio)
	{
		if (!bIgnitionPlayed && (Pawn->GetController() || Pawn->GetPlayerState()))
		{
			bIgnitionPlayed = true;
			Shot(EHALMatchSound::Ignition, bLocal ? 1.f : .34f);
		}
		Loop(EHALMatchSound::EngineIdleLoop, Mix.Idle, Mix.IdlePitch);
		Loop(EHALMatchSound::EngineLoop, Mix.Mid, Mix.MidPitch);
		Loop(EHALMatchSound::EngineHighLoop, Mix.High, Mix.HighPitch);
		Loop(EHALMatchSound::TireRollLoop, Mix.Roll, .74f + .46f * Speed);
		Loop(EHALMatchSound::ReverseLoop, Mix.Reverse, .44f + .95f * Reverse);
		if (Mix.bShift) { Shot(EHALMatchSound::GearShift, Gain); }
		if (Mix.bLift) { Shot(EHALMatchSound::ThrottleLift, Gain); }
		if (Mix.bBrakeRelease) { Shot(EHALMatchSound::BrakeRelease, Gain); }
	}
	else
	{
		Loop(EHALMatchSound::EngineLoop, .34f + .54f * Speed + .12f * bThrottle,
			(Reverse > 0.f ? .66f : .73f) + .83f * Speed + .14f * bThrottle);
	}
	Loop(EHALMatchSound::SkidLoop, Mix.Skid, .84f + .16f * Speed + .13f * Mix.Skid);
	if (Mix.Landing > 0.f) { Shot(EHALMatchSound::Landing, Mix.Landing); }
}

void UHALVehiclePresentationComponent::HandleBodyContactSound(UPrimitiveComponent* Other, const FVector& Impulse, const FHitResult& Hit)
{
	if (!GetOwner()->HasAuthority() || !IsValid(Body) || !IsValid(Other) || Other == Body
		|| !IsValid(Other->GetOwner()) || Hit.ImpactPoint.ContainsNaN() || Hit.ImpactNormal.ContainsNaN()
		|| FMath::Abs(Hit.ImpactNormal.Z) >= .74f || Impulse.ContainsNaN()) { return; }
	// Either side of a car pair may receive the only hit notification. Use one latch for both.
	auto* Peer = Other->GetOwner()->FindComponentByClass<UHALVehiclePresentationComponent>();
	if (Peer && Peer->Body == Other && GetOwner()->GetUniqueID() > Peer->GetOwner()->GetUniqueID())
	{
		Peer->HandleBodyContactSound(Body, Impulse, Hit);
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now - LastBodySound < .48) { return; }
	const FVector Tangent = FVector::CrossProduct(FVector::UpVector, Hit.ImpactNormal).GetSafeNormal();
	const FVector OwnV = Body->GetPhysicsLinearVelocityAtPoint(Hit.ImpactPoint);
	const FVector OtherV = Other->IsSimulatingPhysics() ? Other->GetPhysicsLinearVelocityAtPoint(Hit.ImpactPoint) : Other->GetComponentVelocity();
	const float Slip = FMath::Abs(float((OwnV - OtherV).Dot(Tangent)));
	const float DeltaSpeed = Impulse.Size() / FMath::Max(1.f, Body->GetMass());
	// A glancing rail pass can be loud even with little normal impulse.
	if (DeltaSpeed < 125.f && (Slip < 690.f || DeltaSpeed < 3.f)) { return; }
	LastBodySound = Now;
	const float Strength = FMath::Clamp(FMath::Max(DeltaSpeed / 740.f, Slip / 1900.f), .20f, 1.f);
	auto* Emitter = Peer && Peer->Body == Other && OtherV.SizeSquared2D() > OwnV.SizeSquared2D() ? Peer : this;
	auto* Profile = Emitter->Config ? Emitter->Config->DrivingProfile(EHALMatchSound::BodyImpact) : nullptr;
	HALSound::Broadcast(Emitter->GetOwner(), EHALMatchSound::BodyImpact, Hit.ImpactPoint, Strength, nullptr, Profile);
}
