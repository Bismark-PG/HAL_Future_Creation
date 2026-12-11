#include "HALVehicleSkillDetailsWidget.h"

#include "HALVehicleCatalog.h"
#include "Components/TextBlock.h"

void UHALVehicleSkillDetailsWidget::SetSelectedVehicle(const FHALVehicleCatalogEntry* Entry)
{
	const FText Title = Entry && !Entry->PrimarySkillName.IsEmpty()
		? Entry->PrimarySkillName : NSLOCTEXT("HALSelection", "SkillDetailsTitle", "スキル詳細");
	const FText& Description = Entry ? Entry->PrimarySkillDescription : FText::GetEmpty();
	if (SkillTitleText && !SkillTitleText->GetText().IdenticalTo(Title))
	{
		SkillTitleText->SetText(Title);
	}
	if (SkillDescriptionText && !SkillDescriptionText->GetText().IdenticalTo(Description))
	{
		SkillDescriptionText->SetText(Description);
	}
}
