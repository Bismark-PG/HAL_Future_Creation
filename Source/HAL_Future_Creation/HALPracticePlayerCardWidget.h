#pragma once

#include "Blueprint/UserWidget.h"
#include "HALFrontEndViewTypes.h"
#include "HALPracticePlayerCardWidget.generated.h"

class UImage;
class UTextBlock;
struct FStreamableHandle;

/** Local presentation of a single player seat. */
UCLASS(Abstract, Blueprintable)
class HAL_FUTURE_CREATION_API UHALPracticePlayerCardWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** PlayerIndex is one-based (1 to 4). Empty seats use their own label, visibility and accent. */
	UFUNCTION(BlueprintCallable, Category="Practice Card")
	void SetPlayerCardData(int32 PlayerIndex, const FText& VehicleName, UTexture2D* VehicleIcon,
		FLinearColor AccentColor, bool bIsOccupied);

	static FLinearColor ResolveVehicleAccent(FName VehicleId);
	void SetHostIndicator(bool bIsHost);

	/** Resolve the occupied seat's presentation from the room view. */
	UFUNCTION(BlueprintCallable, Category="Practice Card|Vehicle Icon")
	void ApplySeatVehicle(const FHALRoomSeatView& Seat, const TArray<FHALVehicleDisplayView>& Vehicles);

	/** Set an original icon directly. A null icon clears this card's vehicle artwork. */
	UFUNCTION(BlueprintCallable, Category="Practice Card|Vehicle Icon")
	void SetVehicleIcon(TSoftObjectPtr<UTexture2D> Icon);

	UFUNCTION(BlueprintCallable, Category="Practice Card|Vehicle Icon")
	void SetVehicleIconAppearance(float InSaturation, float InBrightness, FVector2D InScale, FVector2D InOffset);

protected:
	virtual void NativePreConstruct() override;

	UPROPERTY(EditAnywhere, Category="Practice Card|Vehicle Icon", meta=(ClampMin="0", ClampMax="1"))
	float Saturation = 0.f;

	UPROPERTY(EditAnywhere, Category="Practice Card|Vehicle Icon", meta=(ClampMin="0"))
	float IconBrightness = 1.f;

	UPROPERTY(EditAnywhere, Category="Practice Card|Vehicle Icon")
	FVector2D IconScale = FVector2D(1.0, 1.0);

	/** In UV units. Positive X and Y move right and down. */
	UPROPERTY(EditAnywhere, Category="Practice Card|Vehicle Icon")
	FVector2D IconOffset = FVector2D::ZeroVector;

private:
	void ApplyCardData(int32 PlayerIndex, const FText& VehicleName, TSoftObjectPtr<UTexture2D> VehicleIcon,
		FLinearColor AccentColor, bool bIsOccupied);
	void UpdateCardPresentation();
	void UpdateVehicleIcon();

	UPROPERTY(meta=(BindWidget))
	TObjectPtr<UImage> IMG_CardBase;

	UPROPERTY(meta=(BindWidget))
	TObjectPtr<UImage> IMG_BackgroundStripe;

	UPROPERTY(meta=(BindWidget))
	TObjectPtr<UImage> IMG_VehicleIcon;

	UPROPERTY(meta=(BindWidget))
	TObjectPtr<UImage> IMG_AccentDiamond;

	UPROPERTY(meta=(BindWidget))
	TObjectPtr<UImage> IMG_TopAccent;

	UPROPERTY(meta=(BindWidget))
	TObjectPtr<UTextBlock> TXT_PlayerNumber;

	UPROPERTY(meta=(BindWidget))
	TObjectPtr<UTextBlock> TXT_VehicleName;

	UPROPERTY(meta=(BindWidget))
	TObjectPtr<UTextBlock> TXT_EmptyMark;

	UPROPERTY(meta=(BindWidgetOptional))
	TObjectPtr<UTextBlock> TXT_Host;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> LoadedIcon;
	int32 CardPlayerIndex = 1;
	FText CardVehicleName;
	FLinearColor CardAccentColor = FLinearColor::White;
	bool bCardOccupied = false;
	bool bCardHost = false;
	bool bHasCardData = false;
	FSoftObjectPath RequestedIcon;
	TSharedPtr<FStreamableHandle> IconLoad;
};
