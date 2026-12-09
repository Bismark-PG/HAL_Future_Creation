#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "HALDrivingControls.generated.h"

UCLASS()
class UHALDrivingControlSave : public ULocalPlayerSaveGame
{
	GENERATED_BODY()
public:
	UPROPERTY(SaveGame) bool bScreenDriving = false;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FHALDrivingModeChanged, bool);

/** One preference per local driver, independent of the selected vehicle and the listen server. */
UCLASS()
class UHALDrivingControls : public ULocalPlayerSubsystem
{
	GENERATED_BODY()
public:
	static UHALDrivingControls* For(const APlayerController* Player);
	UFUNCTION(BlueprintPure, Category="Input|Driving")
	bool UsesScreenDriving();
	UFUNCTION(BlueprintPure, Category="Input|Driving")
	bool CanChangeMode() const;
	UFUNCTION(BlueprintCallable, Category="Input|Driving")
	void SetScreenDriving(bool bEnabled);
	void Toggle() { SetScreenDriving(!UsesScreenDriving()); }
	FHALDrivingModeChanged OnModeChanged;
	FText OptionLabel();
private:
	UHALDrivingControlSave* GetProfile();
	UPROPERTY(Transient) TObjectPtr<UHALDrivingControlSave> Save;
};

namespace HALScreenDrive
{
	/** Positive X is screen right, positive Y is screen up. */
	FVector GroundDirection(FVector2D Stick, const FQuat& View);
	FVector2D ScreenAxes(const FVector& WorldDirection, const FQuat& View);
	bool WantsStickReverse(const FVector& UnitNose, const FVector& StickTarget, bool bWasReversing);
	float Steering(const FVector& Nose, const FVector& Target, float YawRateDegrees,
		bool bHandbrake, float& InOutTurnSide);
}
