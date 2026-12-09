#include "HALDrivingControls.h"

#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HALMatchGameState.h"
#include "HALPracticeRoomGameMode.h"
#include "HALRoomComponent.h"
#include "HALVehicleTestGameMode.h"
#include "TestVehiclePawn.h"

UHALDrivingControls* UHALDrivingControls::For(const APlayerController* Player)
{
	ULocalPlayer* Local = Player ? Player->GetLocalPlayer() : nullptr;
	return Local ? Local->GetSubsystem<UHALDrivingControls>() : nullptr;
}

UHALDrivingControlSave* UHALDrivingControls::GetProfile()
{
	if (!Save)
	{
		// Desktop save backends can share one directory across platform users.
		ULocalPlayer* Local = GetLocalPlayer();
		const FString Slot = FString::Printf(TEXT("HAL_DrivingControls_%d"), Local->GetPlatformUserIndex());
		Save = Cast<UHALDrivingControlSave>(ULocalPlayerSaveGame::LoadOrCreateSaveGameForLocalPlayer(
			UHALDrivingControlSave::StaticClass(), Local, Slot));
	}
	return Save;
}

bool UHALDrivingControls::UsesScreenDriving()
{
	const auto* Profile = GetProfile();
	return Profile && Profile->bScreenDriving;
}

bool UHALDrivingControls::CanChangeMode() const
{
	const UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || World->IsInSeamlessTravel()) { return false; }
	const auto* State = World->GetGameState<AHALMatchGameState>();
	if (!State || !State->GameModeClass) { return false; }
	const auto* Room = State->GetRoom();
	if (Room->IsEnabled()) { return Room->GetData().Phase == EHALRoomPhase::Open; }
	// A newly travelled client can receive the game mode class before the room snapshot.
	if (State->GameModeClass->IsChildOf(AHALPracticeRoomGameMode::StaticClass())) { return false; }
	return State->GameModeClass->IsChildOf(AHALVehicleTestGameMode::StaticClass())
		|| State->GetMatchPhase() == EHALMatchPhase::WaitingForPlayers;
}

void UHALDrivingControls::SetScreenDriving(bool bEnabled)
{
	if (!CanChangeMode() || !GetProfile() || Save->bScreenDriving == bEnabled) { return; }
	Save->bScreenDriving = bEnabled;
	if (!Save->SaveGameToSlotForLocalPlayer())
	{
		UE_LOG(LogTemp, Warning, TEXT("Could not save this player's gamepad driving preference."));
	}
	if (const auto* PC = GetLocalPlayer()->GetPlayerController(GetWorld()))
	{
		if (auto* Car = PC->GetPawn<ATestVehiclePawn>()) { Car->RefreshDrivingControls(); }
	}
	OnModeChanged.Broadcast(bEnabled);
}

FText UHALDrivingControls::OptionLabel()
{
	const FText Mode = UsesScreenDriving()
		? NSLOCTEXT("HALDrivingControls", "Screen", "パッド操作　画面方向")
		: NSLOCTEXT("HALDrivingControls", "Classic", "パッド操作　ハンドル");
	return CanChangeMode() ? Mode : FText::Format(NSLOCTEXT("HALDrivingControls","Locked","{0}（試合中は固定）"), Mode);
}

namespace
{
	void ViewAxes(const FQuat& View, FVector& Right, FVector& Up)
	{
		Right = View.GetRightVector().GetSafeNormal2D();
		Up = FVector::CrossProduct(Right, FVector::UpVector);
	}
}

FVector HALScreenDrive::GroundDirection(FVector2D Stick, const FQuat& View)
{
	FVector Right, Up;
	ViewAxes(View, Right, Up);
	return Right * Stick.X + Up * Stick.Y;
}

FVector2D HALScreenDrive::ScreenAxes(const FVector& WorldDirection, const FQuat& View)
{
	FVector Right, Up;
	ViewAxes(View, Right, Up);
	return FVector2D(WorldDirection.Dot(Right), WorldDirection.Dot(Up)).GetSafeNormal();
}

bool HALScreenDrive::WantsStickReverse(const FVector& UnitNose, const FVector& StickTarget, bool bWasReversing)
{
	// Enter within 45 degrees of the tail. Keep reversing out to 60 degrees so small corrections stay in gear.
	const double TailAlignment = -UnitNose.Dot(StickTarget.GetSafeNormal2D());
	const double MinAlignment = bWasReversing ? 0.5 : UE_DOUBLE_INV_SQRT_2;
	return TailAlignment + UE_DOUBLE_SMALL_NUMBER >= MinAlignment;
}

float HALScreenDrive::Steering(const FVector& Nose, const FVector& Target, float YawRateDegrees,
	bool bHandbrake, float& InOutTurnSide)
{
	const FVector Forward = Nose.GetSafeNormal2D();
	if (Forward.IsNearlyZero() || Target.IsNearlyZero()) { return 0.f; }
	const double Side = FVector::CrossProduct(Forward, Target).Z;
	double Angle = FMath::RadiansToDegrees(FMath::Atan2(Side, Forward.Dot(Target)));
	// Hold the chosen U-turn side through small stick noise directly behind the car.
	if (FMath::Abs(Angle) > 175.) { Angle = FMath::Abs(Angle) * InOutTurnSide; }
	else if (FMath::Abs(Angle) > 5.) { InOutTurnSide = FMath::Sign(Angle); }
	// Anticipate yaw only on gripping tires. The normal drift torque and slip remain available.
	const double Lead = bHandbrake ? 0. : FMath::Clamp(YawRateDegrees * .10, -22., 22.);
	return FMath::Clamp(float((Angle - Lead) / (bHandbrake ? 65. : 45.)), -1.f, 1.f);
}
