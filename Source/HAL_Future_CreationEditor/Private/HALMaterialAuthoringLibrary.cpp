#include "HALMaterialAuthoringLibrary.h"
#include "Materials/Material.h"

bool UHALMaterialAuthoringLibrary::EnableConnectedOpacity(UMaterial* Material)
{
	auto* Data=Material?Material->GetEditorOnlyData():nullptr;
	if (!Data || !Data->Opacity.Expression) { return false; }
	Material->Modify(); Data->Modify();
	Data->Opacity.UseConstant=false;
	Material->MarkPackageDirty();
	return true;
}
