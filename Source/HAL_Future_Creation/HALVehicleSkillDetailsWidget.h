#pragma once

#include "Blueprint/UserWidget.h"
#include "HALVehicleSkillDetailsWidget.generated.h"

struct FHALVehicleCatalogEntry;
class UTextBlock;

UCLASS(Abstract, Blueprintable, meta=(DisableNativeTick))
class HAL_FUTURE_CREATION_API UHALVehicleSkillDetailsWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetSelectedVehicle(const FHALVehicleCatalogEntry* Entry);

private:
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> SkillTitleText;
	UPROPERTY(meta=(BindWidget)) TObjectPtr<UTextBlock> SkillDescriptionText;
};
