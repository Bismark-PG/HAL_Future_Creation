#pragma once

#include "Blueprint/UserWidget.h"
#include "HALInputHintSubsystem.h"
#include "HALSkillIconWidget.generated.h"

class UTextBlock;

/** Device-aware skill key text; the Designer still owns the icon, colour and energy presentation. */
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
