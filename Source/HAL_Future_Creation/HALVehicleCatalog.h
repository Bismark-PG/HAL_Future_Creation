#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "HALVehicleCatalog.generated.h"

class ATestVehiclePawn;
class UTexture2D;
class USkeletalMesh;

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALVehicleCatalogEntry
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Vehicle") FName VehicleId;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Vehicle") TSoftClassPtr<ATestVehiclePawn> VehicleClass;
	/** Optional presentation metadata; it does not decide driving/config validity. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display") FText DisplayName;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display") TSoftObjectPtr<UTexture2D> Icon;
	/** Optional primary-skill artwork. Presentation only; does not grant or select an ability. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display|Skill") TSoftObjectPtr<UTexture2D> SkillIcon;
	/** Localized skill name shared by vehicle selection and the practice guide. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display|Skill") FText PrimarySkillName;
	/** Short player-facing explanation shown in this vehicle's skill details during selection. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display|Skill", meta=(MultiLine=true)) FText PrimarySkillDescription;
	/** Optional short instruction for skills with a direction choice or a second press. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display|Skill") FText PrimarySkillInputHint;
	/** Optional static selection artwork, loaded locally. Never spawns a preview Pawn. Icon is the fallback. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display") TSoftObjectPtr<UTexture2D> PreviewImage;
	/** Request full texture detail on this vehicle's rotating selection preview while it is visible. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display|Preview") bool bFullDetailSelectionPreview = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Display", meta=(MultiLine=true)) FText Description;
	/** Editor-baked, surface-area-weighted LOD0 Base Color. Rebuild after changing the mesh/materials. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Display|HUD") FLinearColor HUDDominantColor = FLinearColor::White;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Display|HUD") bool bHasHUDDominantColor = false;
	/** Provenance only; runtime HUD does not load the mesh to choose an outline colour. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Display|HUD") TSoftObjectPtr<USkeletalMesh> HUDColorSource;
};

/** Server allowlist. Entries refer to existing BP->Definition; no copied vehicle tuning. */
UCLASS(BlueprintType)
class HAL_FUTURE_CREATION_API UHALVehicleCatalog : public UDataAsset
{
	GENERATED_BODY()
public:
	/** Selection order. New players preview the first entry until they change or confirm it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Vehicles", meta=(TitleProperty="VehicleId")) TArray<FHALVehicleCatalogEntry> Vehicles;
	bool Validate(FString& Error) const;
	UClass* Resolve(FName VehicleId, FString& Error) const;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
