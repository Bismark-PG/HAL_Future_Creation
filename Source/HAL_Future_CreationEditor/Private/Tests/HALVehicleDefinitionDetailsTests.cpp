#if WITH_DEV_AUTOMATION_TESTS

#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "VehicleDefinition.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALVehicleMassDetailsTest, "HAL.Editor.VehicleDefinition.MassRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALVehicleMassDetailsTest::RunTest(const FString&)
{
	TStrongObjectPtr<UVehicleDefinition> Definition(NewObject<UVehicleDefinition>());
	Definition->Physics.Body.SetMassOverride(1375.f, true);
	auto Rows = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	Rows->SetObjects({ Definition.Get() });

	TSharedPtr<IPropertyHandle> Mass;
	for (const auto& Category : Rows->GetRootTreeNodes())
	{
		if (Category->GetNodeName() != TEXT("Physics")) { continue; }
		TArray<TSharedRef<IDetailTreeNode>> Children;
		Category->GetChildren(Children);
		for (const auto& Row : Children)
		{
			const auto Handle = Row->CreatePropertyHandle();
			if (Handle && Handle->GetProperty() && Handle->GetProperty()->GetFName() == TEXT("MassInKgOverride"))
			{
				Mass = Handle;
				TestTrue(TEXT("Mass row has a value editor"), Row->CreateNodeWidgets().ValueWidget.IsValid());
			}
		}
	}
	if (!TestTrue(TEXT("Mass is directly visible under Physics"), Mass.IsValid())) { return false; }
	float Value = 0.f;
	TestTrue(TEXT("Current override is shown"), Mass->GetValue(Value) == FPropertyAccess::Success && Value == 1375.f);
	TestTrue(TEXT("Row accepts edits"), Mass->SetValue(1125.f) == FPropertyAccess::Success);
	TestTrue(TEXT("Edits change the active body override"), Definition->Physics.Body.bOverrideMass && Definition->Physics.Body.GetMassOverride() == 1125.f);
	return true;
}

#endif
