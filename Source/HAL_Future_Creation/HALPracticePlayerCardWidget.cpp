#include "HALPracticePlayerCardWidget.h"

#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	const FName PreviewVehicleId(TEXT("Car_03"));
	const FColor Silver(0xD4, 0xD4, 0xD4);
	const FColor DarkAccent(0x24, 0x24, 0x24);
	const FColor EmptyAccent(0x64, 0x57, 0x73);

	// The card artwork has an sRGB palette independent of the vehicle HUD and tire marks.
	const TMap<FName, FColor> VehicleAccents = {
		{FName(TEXT("Car_01")), FColor(0xEC, 0x1C, 0xA4)},
		{FName(TEXT("Car_02")), FColor(0x2C, 0xBC, 0xA4)},
		{PreviewVehicleId, FColor(0xF4, 0xC4, 0x04)},
		{FName(TEXT("Car_04")), FColor(0x1C, 0xBC, 0xBC)},
		{FName(TEXT("Car_05")), FColor(0x14, 0xCC, 0xEC)},
		{FName(TEXT("Car_06")), Silver},
		{FName(TEXT("Car_07")), FColor(0xEC, 0x6C, 0x14)},
		{FName(TEXT("Car_08")), FColor(0x1C, 0x74, 0xD4)},
		{FName(TEXT("Car_09")), FColor(0xEC, 0x34, 0x64)},
		{FName(TEXT("Car_10")), FColor(0xD4, 0x24, 0x3C)},
		{FName(TEXT("Car_11")), FColor(0xAC, 0xCC, 0x5C)},
		{FName(TEXT("Car_12")), DarkAccent},
	};

	// Red lifts the grayscale shadows. Green biases the grayscale toward red or green in the original art.
	const TMap<FName, FLinearColor> IconGrayTones = {
		{FName(TEXT("T_Car_11_Icon")), FLinearColor(0.f, -.55f, 0.f, 0.f)},
		{FName(TEXT("T_Car_12_Icon")), FLinearColor(.31f, 0.f, 0.f, 0.f)},
	};
}

FLinearColor UHALPracticePlayerCardWidget::ResolveVehicleAccent(FName VehicleId)
{
	const FColor* Accent = VehicleAccents.Find(VehicleId);
	return FLinearColor::FromSRGBColor(Accent ? *Accent : EmptyAccent);
}

void UHALPracticePlayerCardWidget::SetHostIndicator(bool bIsHost)
{
	bCardHost = bIsHost;
	if (TXT_Host)
	{
		TXT_Host->SetVisibility(bCardOccupied && bCardHost ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

void UHALPracticePlayerCardWidget::NativePreConstruct()
{
	Super::NativePreConstruct();
	UpdateCardPresentation();
	UpdateVehicleIcon();
}

void UHALPracticePlayerCardWidget::SetPlayerCardData(int32 PlayerIndex, const FText& VehicleName, UTexture2D* VehicleIcon,
	FLinearColor AccentColor, bool bIsOccupied)
{
	ApplyCardData(PlayerIndex, VehicleName, TSoftObjectPtr<UTexture2D>(VehicleIcon), AccentColor, bIsOccupied);
}

void UHALPracticePlayerCardWidget::ApplySeatVehicle(const FHALRoomSeatView& Seat, const TArray<FHALVehicleDisplayView>& Vehicles)
{
	const FName VehicleId = Seat.bOccupied ? Seat.VehicleId : NAME_None;
	const FHALVehicleDisplayView* Vehicle = !VehicleId.IsNone()
		? Vehicles.FindByPredicate([VehicleId](const FHALVehicleDisplayView& Entry) { return Entry.VehicleId == VehicleId; })
		: nullptr;
	const FText VehicleName = Vehicle && !Vehicle->DisplayName.IsEmpty() ? Vehicle->DisplayName
		: (VehicleId.IsNone() ? FText::GetEmpty() : FText::FromName(VehicleId));
	const int32 PlayerIndex = Seat.Number > 0 ? Seat.Number : Seat.Seat + 1;
	ApplyCardData(PlayerIndex, VehicleName, Vehicle ? Vehicle->Icon : TSoftObjectPtr<UTexture2D>(),
		ResolveVehicleAccent(VehicleId), Seat.bOccupied);
	SetHostIndicator(Seat.bOccupied && Seat.bHost);
}

void UHALPracticePlayerCardWidget::ApplyCardData(int32 PlayerIndex, const FText& VehicleName,
	TSoftObjectPtr<UTexture2D> VehicleIcon, FLinearColor AccentColor, bool bIsOccupied)
{
	CardPlayerIndex = FMath::Clamp(PlayerIndex, 1, 4);
	CardVehicleName = VehicleName;
	CardAccentColor = AccentColor;
	bCardOccupied = bIsOccupied;
	bHasCardData = true;
	UpdateCardPresentation();
	SetVehicleIcon(bCardOccupied ? VehicleIcon : TSoftObjectPtr<UTexture2D>());
}

void UHALPracticePlayerCardWidget::UpdateCardPresentation()
{
	const bool bDesignerPreview = IsDesignTime() && !bHasCardData;
	const bool bOccupied = bCardOccupied || bDesignerPreview;
	const FLinearColor Accent = bDesignerPreview ? ResolveVehicleAccent(PreviewVehicleId)
		: (bCardOccupied ? CardAccentColor : FLinearColor::FromSRGBColor(EmptyAccent));
	if (IMG_CardBase)
	{
		IMG_CardBase->SetVisibility(ESlateVisibility::Visible);
	}
	if (IMG_BackgroundStripe)
	{
		IMG_BackgroundStripe->SetVisibility(ESlateVisibility::Visible);
	}
	if (IMG_AccentDiamond)
	{
		IMG_AccentDiamond->SetColorAndOpacity(Accent);
	}
	if (IMG_TopAccent)
	{
		IMG_TopAccent->SetColorAndOpacity(Accent);
	}
	if (TXT_PlayerNumber)
	{
		// The direct data API identifies the Car 12 treatment by its reserved dark accent.
		const FLinearColor NumberColor = Accent.Equals(FLinearColor::FromSRGBColor(DarkAccent))
			? FLinearColor::FromSRGBColor(Silver) : Accent;
		TXT_PlayerNumber->SetText(FText::Format(NSLOCTEXT("HALPracticeCard", "PlayerNumber", "P{0}"), CardPlayerIndex));
		TXT_PlayerNumber->SetColorAndOpacity(FSlateColor(NumberColor));
	}
	if (TXT_VehicleName)
	{
		const FText Name = bDesignerPreview ? FText::FromString(TEXT("Car03")) : CardVehicleName;
		TXT_VehicleName->SetText(bOccupied ? Name : NSLOCTEXT("HALPracticeCard", "EmptySeat", "EMPTY"));
	}
	if (TXT_EmptyMark)
	{
		TXT_EmptyMark->SetVisibility(bOccupied ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	}
	SetHostIndicator(bCardOccupied && bCardHost);
}

void UHALPracticePlayerCardWidget::SetVehicleIcon(TSoftObjectPtr<UTexture2D> Icon)
{
	const FSoftObjectPath Path = Icon.ToSoftObjectPath();
	if (Path == RequestedIcon)
	{
		UpdateVehicleIcon();
		return;
	}
	RequestedIcon = Path;
	if (IconLoad)
	{
		IconLoad->CancelHandle();
		IconLoad.Reset();
	}

	LoadedIcon = Icon.Get();
	UpdateVehicleIcon();
	if (!LoadedIcon && Path.IsValid())
	{
		IconLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Path,
			FStreamableDelegate::CreateWeakLambda(this, [this, Icon, Path]()
			{
				if (RequestedIcon == Path)
				{
					LoadedIcon = Icon.Get();
					UpdateVehicleIcon();
				}
			}));
	}
}

void UHALPracticePlayerCardWidget::SetVehicleIconAppearance(float InSaturation, float InBrightness, FVector2D InScale, FVector2D InOffset)
{
	Saturation = FMath::Clamp(InSaturation, 0.f, 1.f);
	IconBrightness = FMath::Max(0.f, InBrightness);
	IconScale = InScale;
	IconOffset = InOffset;
	UpdateVehicleIcon();
}

void UHALPracticePlayerCardWidget::UpdateVehicleIcon()
{
	if (!IMG_VehicleIcon)
	{
		return;
	}
	UMaterialInstanceDynamic* Material = IMG_VehicleIcon->GetDynamicMaterial();
	const bool bDesignerPreview = IsDesignTime() && !bHasCardData;
	const bool bShowIcon = bCardOccupied || bDesignerPreview || (!bHasCardData && LoadedIcon);
	IMG_VehicleIcon->SetVisibility(bShowIcon ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	IMG_VehicleIcon->SetRenderOpacity(Material && bShowIcon && (LoadedIcon || bDesignerPreview) ? 1.f : 0.f);
	if (!Material)
	{
		return;
	}

	static const FName VehicleTextureName(TEXT("VehicleTexture"));
	static const FName SaturationName(TEXT("Saturation"));
	static const FName BrightnessName(TEXT("IconBrightness"));
	static const FName GrayToneName(TEXT("IconGrayTone"));
	static const FName ScaleName(TEXT("IconScale"));
	static const FName OffsetName(TEXT("IconOffset"));
	if (LoadedIcon)
	{
		Material->SetTextureParameterValue(VehicleTextureName, LoadedIcon);
	}
	Material->SetScalarParameterValue(SaturationName, Saturation);
	Material->SetScalarParameterValue(BrightnessName, IconBrightness);
	const FLinearColor* GrayTone = LoadedIcon ? IconGrayTones.Find(LoadedIcon->GetFName()) : nullptr;
	Material->SetVectorParameterValue(GrayToneName, GrayTone ? *GrayTone : FLinearColor::Transparent);
	Material->SetVectorParameterValue(ScaleName, FLinearColor(IconScale.X, IconScale.Y, 0.f, 1.f));
	Material->SetVectorParameterValue(OffsetName, FLinearColor(IconOffset.X, IconOffset.Y, 0.f, 1.f));
}
