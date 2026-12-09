#pragma once

#include "Blueprint/UserWidget.h"
#include "HALFrontEndViewTypes.h"
#include "HALInputHintSubsystem.h"
#include "HALPracticeControlsWidget.generated.h"

class ATestVehiclePawn;
class UTextBlock;
class UEnhancedInputLocalPlayerSubsystem;

/** Passive driving guide. The room supplies the local driver's view; Designer owns layout and styling. */
UCLASS(Abstract, Blueprintable)
class HAL_FUTURE_CREATION_API UHALPracticeControlsWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, BlueprintCosmetic, Category="Practice")
	void ApplyPracticeView(const FHALRoomView& View);
protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> GuideTitle;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> SteeringLabel;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> SteeringKeys;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> PedalKeys;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> DriftKeys;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> LaunchKeys;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> SkillLabel;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> SkillKeys;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> SkillHint;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> RecoveryKeys;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> RoomMenuKey;
private:
	UFUNCTION() void RefreshBindings();
	void DeviceChanged(EHALInputHintDevice Device);
	void DrivingModeChanged(bool bScreen);
	void EndModeHighlight();
	TWeakObjectPtr<ATestVehiclePawn> Driver;
	TWeakObjectPtr<UHALVehicleCatalog> Catalog;
	TWeakObjectPtr<UEnhancedInputLocalPlayerSubsystem> Inputs;
	TWeakObjectPtr<UHALInputHintSubsystem> HintSource;
	FDelegateHandle DeviceHandle;
	FText GuideTitleText;
	FSlateColor GuideTitleColor;
	FTimerHandle ModeHighlightTimer;
	FName VehicleId;
	bool bScreenDriving = false;
};
