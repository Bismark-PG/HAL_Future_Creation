#pragma once

#include "Blueprint/UserWidget.h"
#include "HALInputHintSubsystem.h"
#include "HALDrivingModeSelectWidget.generated.h"

class UBorder;
class UButton;
class UTextBlock;

/** Local selection only. The room decides when it is valid to submit the vehicle. */
UCLASS(Abstract, Blueprintable)
class HAL_FUTURE_CREATION_API UHALDrivingModeSelectWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	/** An unset choice returns to the same vehicle without committing a preference. */
	DECLARE_DELEGATE_OneParam(FDecision, TOptional<bool>);
	FDecision OnDecision;

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply NativeOnKeyUp(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply NativeOnAnalogValueChanged(const FGeometry& Geometry, const FAnalogInputEvent& Event) override;
	virtual FNavigationReply NativeOnNavigation(const FGeometry& Geometry, const FNavigationEvent& Event, const FNavigationReply& Default) override;
	virtual FReply NativeOnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void NativeOnFocusLost(const FFocusEvent& Event) override;

	UPROPERTY(meta=(BindWidget)) TObjectPtr<UButton> WheelCard;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UButton> ScreenCard;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UButton> AcceptButton;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UButton> BackButton;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UBorder> WheelFrame;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UBorder> ScreenFrame;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UWidget> WheelMark;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UWidget> ScreenMark;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> AcceptKey;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> BackKey;
	UPROPERTY(Transient, meta=(BindWidgetAnim)) TObjectPtr<UWidgetAnimation> DrivingDemo;

	UPROPERTY(EditDefaultsOnly, Category="Mode Cards|Colors") FLinearColor SelectedBorder = FLinearColor(FColor(255,70,153));
	UPROPERTY(EditDefaultsOnly, Category="Mode Cards|Colors") FLinearColor IdleBorder = FLinearColor(FColor(72,83,110));

private:
	UFUNCTION() void PickWheel();
	UFUNCTION() void PickScreen();
	UFUNCTION() void Accept();
	UFUNCTION() void Back();
	void Preview(bool bScreen);
	void UpdateKeyHints(EHALInputHintDevice Device);
	bool bPreviewScreen = false;
	FKey PressedAction;
};
