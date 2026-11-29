#include "Modules/ModuleManager.h"

#include "SHALVehicleCollisionGenerator.h"
#include "SHALVehicleAlignment.h"
#include "HALVehicleInputDetails.h"
#include "HALHealingAreaGizmoVisualizer.h"
#include "HALHealingAreaGizmoComponent.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "PropertyEditorModule.h"
#include "TestVehiclePawn.h"
#include "VehicleAssetGenerator/HALVehicleAssetGenerator.h"
#include "Framework/Docking/TabManager.h"
#include "ToolMenus.h"
#include "CameraTuning/SHALCameraTuner.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "HALFutureCreationEditor"

class FHALFutureCreationEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (IsRunningCommandlet() || IsRunningGame()) { return; }
		if (GUnrealEd)
		{
			auto Visualizer = MakeHALHealingAreaGizmoVisualizer();
			GUnrealEd->RegisterComponentVisualizer(UHALHealingAreaGizmoComponent::StaticClass()->GetFName(), Visualizer);
			Visualizer->OnRegister();
			bRegisteredHealingGizmo = true;
		}
		auto& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		PropertyEditor.RegisterCustomClassLayout(ATestVehiclePawn::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FHALVehicleInputDetails::MakeInstance));
		PropertyEditor.NotifyCustomizationModuleChanged();
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TEXT("HALCameraTuner"),
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&) {
				auto Tab = SNew(SDockTab).TabRole(ETabRole::NomadTab);
				TWeakPtr<SDockTab> WeakTab = Tab;
				Tab->SetContent(HALCameraTuning::MakePanel(HALCameraTuning::DefaultProfile(), nullptr, FVector2D(1920,1080),
					FSimpleDelegate::CreateLambda([WeakTab]{ if (auto Open = WeakTab.Pin()) { Open->RequestCloseTab(); } })));
				return Tab;
			})).SetDisplayName(LOCTEXT("CameraTunerTab", "HAL Camera Tuner")).SetMenuType(ETabSpawnerMenuType::Hidden);
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TEXT("HALVehicleCollisionGenerator"),
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&) {
				return SNew(SDockTab).TabRole(ETabRole::NomadTab) [ MakeHALVehicleCollisionGenerator() ];
			}))
			.SetDisplayName(LOCTEXT("Tab", "HAL Vehicle Collision Generator"))
			.SetMenuType(ETabSpawnerMenuType::Hidden);
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TEXT("HALVehicleAlignment"),
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&) {
				return SNew(SDockTab).TabRole(ETabRole::NomadTab) [ MakeHALVehicleAlignment() ];
			}))
			.SetDisplayName(LOCTEXT("AlignmentTab", "HAL Vehicle Visual Alignment"))
			.SetMenuType(ETabSpawnerMenuType::Hidden);
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TEXT("HALVehicleAssetGenerator"),
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&) {
				return SNew(SDockTab).TabRole(ETabRole::NomadTab) [ HALVehicleAssets::MakePanel() ];
			}))
			.SetDisplayName(LOCTEXT("AssetTab", "HAL Vehicle Asset Generator"))
			.SetMenuType(ETabSpawnerMenuType::Hidden);
		bRegisteredUI = true;
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FHALFutureCreationEditorModule::RegisterMenus));
	}
	virtual void ShutdownModule() override
	{
		if (bRegisteredHealingGizmo && GUnrealEd)
		{ GUnrealEd->UnregisterComponentVisualizer(UHALHealingAreaGizmoComponent::StaticClass()->GetFName()); }
		if (!bRegisteredUI) { return; }
		if (auto* PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
		{
			PropertyEditor->UnregisterCustomClassLayout(ATestVehiclePawn::StaticClass()->GetFName());
			PropertyEditor->NotifyCustomizationModuleChanged();
		}
		UToolMenus::UnRegisterStartupCallback(this);
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TEXT("HALCameraTuner"));
		if (UToolMenus::IsToolMenuUIEnabled()) { UToolMenus::UnregisterOwner(this); }
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TEXT("HALVehicleCollisionGenerator"));
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TEXT("HALVehicleAlignment"));
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TEXT("HALVehicleAssetGenerator"));
	}
private:
	bool bRegisteredUI = false;
	bool bRegisteredHealingGizmo = false;
	void RegisterMenus()
	{
		FToolMenuOwnerScoped Owner(this);
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
		Menu->FindOrAddSection(TEXT("HALTools"), LOCTEXT("Section", "HAL Tools")).AddMenuEntry(
			TEXT("HALCameraTuner"), LOCTEXT("CameraTunerEntry", "HAL Camera Tuner"),
			LOCTEXT("CameraTunerHint", "Rehearse five match camera scenarios and compare a tuning draft with the camera asset."),
			FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([] { FGlobalTabmanager::Get()->TryInvokeTab(FName(TEXT("HALCameraTuner"))); })));
		Menu->FindOrAddSection(TEXT("HALTools"), LOCTEXT("Section", "HAL Tools")).AddMenuEntry(
			TEXT("HALVehicleCollisionGenerator"), LOCTEXT("Entry", "HAL Vehicle Collision Generator"),
			LOCTEXT("Hint", "Generate or update a convex collision mesh with its bottom fitted to the selected vehicle's tires."), FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([] { FGlobalTabmanager::Get()->TryInvokeTab(FName(TEXT("HALVehicleCollisionGenerator"))); })));
		Menu->FindOrAddSection(TEXT("HALTools")).AddMenuEntry(
			TEXT("HALVehicleAlignment"), LOCTEXT("AlignmentEntry", "HAL Vehicle Visual Alignment"),
			LOCTEXT("AlignmentHint", "Measure reference wheel geometry and preview an undoable visual height alignment."), FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([] { FGlobalTabmanager::Get()->TryInvokeTab(FName(TEXT("HALVehicleAlignment"))); })));
		Menu->FindOrAddSection(TEXT("HALTools")).AddMenuEntry(
			TEXT("HALVehicleAssetGenerator"), LOCTEXT("AssetEntry", "HAL Vehicle Asset Generator"),
			LOCTEXT("AssetHint", "Create the vehicle Definition, Presentation, empty AnimBP and vehicle Blueprint for SKM_<model>."), FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([] { FGlobalTabmanager::Get()->TryInvokeTab(FName(TEXT("HALVehicleAssetGenerator"))); })));
	}
};

IMPLEMENT_MODULE(FHALFutureCreationEditorModule, HAL_Future_CreationEditor)

#undef LOCTEXT_NAMESPACE
