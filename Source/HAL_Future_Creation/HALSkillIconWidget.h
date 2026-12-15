#pragma once

#include "Blueprint/UserWidget.h"
#include "HALFrontEndViewTypes.h"
#include "HALInputHintSubsystem.h"
#include "HALSkillIconWidget.generated.h"

class UImage;
class UOverlay;
class UTextBlock;

/** Device-aware skill key text and Car 07's stored-use display. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API UHALSkillIconWidget : public UUserWidget
{
	GENERATED_BODY()
protected:
	UPROPERTY(BlueprintReadOnly, Category="Skill|Input Hints", meta=(BindWidget)) TObjectPtr<UTextBlock> TXT_InputKey;
	UPROPERTY(EditAnywhere, Category="Skill|Input Hints")
	FText KeyboardInputText=FText::AsCultureInvariant(TEXT("RMB"));
	UPROPERTY(EditAnywhere, Category="Skill|Input Hints")
	FText GamepadInputText=FText::AsCultureInvariant(TEXT("LT"));
	/** Designer only; runtime immediately uses the owning local player's latest device. */
	UPROPERTY(EditAnywhere, Category="Skill|Input Hints|Preview")
	EHALInputHintDevice PreviewInputDevice=EHALInputHintDevice::KeyboardMouse;

	UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UOverlay> OV_ChargeCount;
	UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UImage> IMG_ChargePlate;
	UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UTextBlock> TXT_ChargeCount;
	UPROPERTY(EditDefaultsOnly, Category="Skill|Charge Count")
	FLinearColor ReadyChargePlateTint = FLinearColor::FromSRGBColor(FColor(0xff, 0xf5, 0xe3));
	UPROPERTY(EditDefaultsOnly, Category="Skill|Charge Count")
	FLinearColor UnavailableChargePlateTint = FLinearColor::FromSRGBColor(FColor(0x50, 0x46, 0x5f));
	UPROPERTY(EditDefaultsOnly, Category="Skill|Charge Count")
	FLinearColor ReadyChargeTextTint = FLinearColor::FromSRGBColor(FColor(0x30, 0x24, 0x3f));
	UPROPERTY(EditDefaultsOnly, Category="Skill|Charge Count")
	FLinearColor UnavailableChargeTextTint = FLinearColor::FromSRGBColor(FColor(0xa8, 0x9b, 0xb9));

	UFUNCTION(BlueprintCallable, Category="Skill|Charge Count", meta=(BlueprintProtected))
	void ApplyChargeCount(const FHALRoomView& View);

	virtual void NativePreConstruct() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
private:
	friend struct FHALSkillIconTestAccess;
	void BindInputSource(UHALInputHintSubsystem* Source);
	void UnbindInputSource();
	void ApplyInputDevice(EHALInputHintDevice Device);
	TWeakObjectPtr<UHALInputHintSubsystem> BoundInputSource;
	FDelegateHandle DeviceChangedHandle;
	EHALInputHintDevice CurrentDevice=EHALInputHintDevice::KeyboardMouse;
};
