#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "HALMenuButtonWidget.generated.h"

class UButton;
class UHorizontalBox;
class UImage;
class UTextBlock;
class UTexture2D;

UENUM(BlueprintType)
enum class EHALMenuButtonPreviewState : uint8 { Normal, Selected, Disabled };

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FHALMenuButtonClicked);

/** Reusable presentation and interaction only; the containing menu owns the action. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API UHALMenuButtonWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintAssignable, Category="Menu Button|Events") FHALMenuButtonClicked OnClicked;
	FSimpleMulticastDelegate OnNativeClicked;
	UFUNCTION(BlueprintCallable, Category="Menu Button") void SetActionName(const FText& InActionName);
	UFUNCTION(BlueprintPure, Category="Menu Button") FText GetActionName() const { return ActionName; }
	/** Changes the resource without changing the authored icon size. Null hides the icon, retaining its space. */
	UFUNCTION(BlueprintCallable, Category="Menu Button") void SetFunctionIcon(UTexture2D* InIcon);
	UFUNCTION(BlueprintPure, Category="Menu Button") UTexture2D* GetFunctionIcon() const { return FunctionIcon; }
	/** Give this control to the existing menu focus API instead of focusing the UserWidget wrapper. */
	UFUNCTION(BlueprintPure, Category="Menu Button|Focus") UWidget* GetFocusTarget() const;
	UFUNCTION(BlueprintPure, Category="Menu Button|Focus") bool IsButtonSelected() const { return bSelected; }
	virtual void SetIsEnabled(bool bInIsEnabled) override;
	virtual void SetVisibility(ESlateVisibility InVisibility) override;
	virtual void SynchronizeProperties() override;

protected:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Menu Button|Content") FText ActionName;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Menu Button|Content") TObjectPtr<UTexture2D> FunctionIcon;
	/** Content colours affect only the label and function icon. Plate brushes and tints stay authored. */
	UPROPERTY(EditAnywhere, Category="Menu Button|Appearance") FLinearColor NormalContentColor=FLinearColor::White;
	UPROPERTY(EditAnywhere, Category="Menu Button|Appearance") FLinearColor SelectedContentColor=FLinearColor(FColor(45,36,63));
	/** Multiplier on the authored content opacity; disabled controls retain the normal plate. */
	UPROPERTY(EditAnywhere, Category="Menu Button|Appearance", meta=(ClampMin="0", ClampMax="1")) float DisabledContentOpacity=.45f;
	/** Designer only; runtime always uses actual focus, hover and enabled state. */
	UPROPERTY(EditAnywhere, Category="Menu Button|Preview") EHALMenuButtonPreviewState PreviewState=EHALMenuButtonPreviewState::Normal;

	UPROPERTY(meta=(BindWidget)) TObjectPtr<UButton> BTN_ClickArea;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> IMG_NormalPlate;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> IMG_SelectedPlate;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> IMG_SelectedAccent;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> IMG_SelectionMarker;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UHorizontalBox> HB_Content;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> IMG_FunctionIcon;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> TXT_ActionName;

	virtual void NativePreConstruct() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeOnAddedToFocusPath(const FFocusEvent& Event) override;
	virtual void NativeOnRemovedFromFocusPath(const FFocusEvent& Event) override;
	virtual void NativeOnMouseEnter(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void NativeOnMouseLeave(const FPointerEvent& Event) override;
	virtual FReply NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;

private:
	friend struct FHALMenuButtonTestAccess;
	void ConfigureControls();
	void ApplyContent();
	void RefreshAppearance();
	void HoverForUser(uint32 UserIndex);
	bool IsOwningSlateUser(uint32 UserIndex) const;
	bool IsInteractive() const;
	UFUNCTION() void HandleClicked();
	bool bFocused=false, bHovered=false, bSelected=false;
	bool bCapturedContentOpacity=false;
	float AuthoredContentOpacity=1.f;
};
