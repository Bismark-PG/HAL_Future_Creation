#include "TestVehiclePawn.h"
#include "ArcadeVehicleMovementComponent.h"
#include "HALDrivingControls.h"
#include "HALHookComponent.h"
#include "HALHookThrow.h"
#include "Components/StaticMeshComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"

namespace
{
	constexpr double StickDeadZone = .18;
	FVector2D FilterStick(const FVector2D& Stick)
	{
		const double Size = Stick.Size();
		return Size > StickDeadZone ? Stick / Size * FMath::Clamp((Size-StickDeadZone)/(1.-StickDeadZone),0.,1.) : FVector2D::ZeroVector;
	}
}

void ATestVehiclePawn::PrepareScreenDriveMapping()
{
	if (ScreenDriveAction) { return; }
	ScreenDriveAction = NewObject<UInputAction>(this);
	ScreenDriveAction->ValueType = EInputActionValueType::Axis2D;
	ScreenDriveAction->AccumulationBehavior = EInputActionAccumulationBehavior::Cumulative;
	ScreenDriveContext = NewObject<UInputMappingContext>(this);
	ScreenDriveContext->MapKey(ScreenDriveAction,EKeys::Gamepad_LeftX);
	auto* Y = NewObject<UInputModifierSwizzleAxis>(ScreenDriveContext);
	Y->Order = EInputAxisSwizzle::YXZ;
	ScreenDriveContext->MapKey(ScreenDriveAction,EKeys::Gamepad_LeftY).Modifiers.Add(Y);
}

void ATestVehiclePawn::RefreshDrivingControls()
{
	auto* Subsystem = DrivingInputSubsystem.Get();
	auto* PC = Cast<APlayerController>(GetController());
	auto* Controls = UHALDrivingControls::For(PC);
	if (!Subsystem || !Controls) { return; }
	bScreenContextActive = Controls->UsesScreenDriving();
	ResetInputCommand();
	if (!HasAuthority() && !bNetworkPhysicsHistoryActive) { SendInputSnapshot(); }
	bRequireStickCenter = !FilterStick(FVector2D(PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftX),
		PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftY))).IsNearlyZero();
	// After a switch or menu resume, capture both axes until neutral before handing them to wheel steering.
	if (bScreenContextActive || bRequireStickCenter)
	{
		PrepareScreenDriveMapping();
		if (!Subsystem->HasMappingContext(ScreenDriveContext)) { Subsystem->AddMappingContext(ScreenDriveContext,1); }
	}
	else if (ScreenDriveContext && Subsystem->HasMappingContext(ScreenDriveContext)) { Subsystem->RemoveMappingContext(ScreenDriveContext); }
}

FQuat ATestVehiclePawn::DrivingView() const
{
	FVector Position;
	FRotator Rotation = FRotator::ZeroRotator;
	if (const auto* PC = Cast<APlayerController>(GetController())) { PC->GetPlayerViewPoint(Position,Rotation); }
	return Rotation.Quaternion();
}

void ATestVehiclePawn::OnScreenStick(const FInputActionValue& Value)
{
	if (!bScreenContextActive)
	{
		if (bRequireStickCenter && FilterStick(Value.Get<FVector2D>()).IsNearlyZero()) { OnScreenStickReleased(Value); }
		return;
	}
	ScreenStick = FilterStick(Value.Get<FVector2D>());
	if (ScreenStick.IsNearlyZero()) { bRequireStickCenter = false; }
	PushInputCommand();
}

void ATestVehiclePawn::OnScreenStickReleased(const FInputActionValue&)
{
	ScreenStick = FVector2D::ZeroVector;
	if (!bScreenContextActive && bRequireStickCenter && DrivingInputSubsystem.IsValid())
	{
		DrivingInputSubsystem->RemoveMappingContext(ScreenDriveContext);
	}
	bRequireStickCenter = false;
	if (bScreenContextActive) { PushInputCommand(); }
}

void ATestVehiclePawn::ComposeScreenDrive()
{
	FVehicleInputCmd& Cmd = CurrentInputCommand;
	Cmd.bScreenStick = !ScreenStick.IsNearlyZero();
	Cmd.ScreenStickSide = 0.f;
	Cmd.Steering = ManualSteering;
	Cmd.Throttle = ManualThrottle;
	Cmd.Brake = ManualBrake;
	if (!Cmd.bScreenStick)
	{
		bStickRequestsReverse = false;
		return;
	}
	const FVector Target = HALScreenDrive::GroundDirection(ScreenStick,DrivingView());
	const FVector Nose = CollisionRoot->GetForwardVector().GetSafeNormal2D();
	Cmd.ScreenStickSide = FVector::CrossProduct(Nose,Target).Z;
	if (HookThrow->BlocksActions()) { bRequireStickCenter = true; }
	if (bRequireStickCenter)
	{
		bStickRequestsReverse = false;
		Cmd.Steering = Cmd.Throttle = Cmd.ScreenStickSide = 0.f;
		return;
	}
	bStickRequestsReverse = HALScreenDrive::WantsStickReverse(Nose, Target, bStickRequestsReverse);
	const float StickStrength = float(ScreenStick.Size());
	if (bStickRequestsReverse) { Cmd.Brake = FMath::Max(ManualBrake, StickStrength); }
	Cmd.Throttle = Cmd.Brake > 0.f ? 0.f : FMath::Max(ManualThrottle, StickStrength);

	const float Speed = CollisionRoot->GetPhysicsLinearVelocity().Dot(Nose);
	// Aim the tail from the first braking frame. The movement component selects braking or reverse thrust by speed.
	const bool bAimWithTail = bStickRequestsReverse || (ManualBrake > 0.f && ArcadeMovement->BrakeEngagesReverse(Speed));
	const float YawRate = CollisionRoot->GetPhysicsAngularVelocityInDegrees().Z;
	const float DesiredTurn = HALScreenDrive::Steering(Nose,bAimWithTail ? -Target : Target,YawRate,Cmd.bHandbrake,LastScreenTurnSide);
	Cmd.Steering = DesiredTurn * ArcadeMovement->SteeringTravelSign(Speed,Cmd.bHandbrake);
}

float ATestVehiclePawn::SkillSide(const FVehicleInputCmd& Request) const
{
	if (bScreenContextActive)
	{
		// Actions triggered on the same input frame may dispatch in either order.
		const auto* PC = Cast<APlayerController>(GetController());
		const auto* Input = PC ? Cast<UEnhancedPlayerInput>(PC->PlayerInput) : nullptr;
		const FVector2D Stick = Input ? FilterStick(Input->GetActionValue(ScreenDriveAction).Get<FVector2D>()) : ScreenStick;
		if (!Stick.IsNearlyZero())
		{
			return FVector::CrossProduct(CollisionRoot->GetForwardVector().GetSafeNormal2D(),HALScreenDrive::GroundDirection(Stick,DrivingView())).Z;
		}
		return ManualSteering;
	}
	return Request.Steering;
}

bool ATestVehiclePawn::GetScreenHookAxis(FVector2D& OutAxis) const
{
	const auto* Hook = HookThrow->GetOwnedHook();
	if (!bScreenContextActive || !Hook) { return false; }
	OutAxis = HALScreenDrive::ScreenAxes(Hook->GetChoiceRight(),DrivingView());
	return !OutAxis.IsNearlyZero();
}

void ATestVehiclePawn::PollHookSelection()
{
	auto* Hook = HookThrow->GetOwnedHook();
	if (!IsLocallyControlled() || !Hook || Hook->GetPhase()!=EHALHookPhase::Choosing) { return; }
	FVector2D Axis;
	if (!ScreenStick.IsNearlyZero() && GetScreenHookAxis(Axis))
	{
		const float Side = ScreenStick.Dot(Axis);
		// Pushing along the chain does not mean the player released the stick to arm the hook.
		if (FMath::Abs(Side) >= Hook->GetChoiceThreshold()) { HookThrow->ObserveSteering(Side); }
	}
	else { HookThrow->ObserveSteering(bScreenContextActive ? ManualSteering : CurrentInputCommand.Steering); }
}
