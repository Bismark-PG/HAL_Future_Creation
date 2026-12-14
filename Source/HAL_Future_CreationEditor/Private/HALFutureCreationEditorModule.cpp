#include "Modules/ModuleManager.h"

#include "SHALVehicleCollisionGenerator.h"
#include "SHALVehicleAlignment.h"
#include "HALVehicleInputDetails.h"
#include "HALHealingAreaGizmoVisualizer.h"
#include "HALHealingAreaGizmoComponent.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "TestVehiclePawn.h"
#include "VehicleDefinition.h"
#include "VehicleAssetGenerator/HALVehicleAssetGenerator.h"
#include "Framework/Docking/TabManager.h"
#include "ToolMenus.h"
#include "CameraTuning/SHALCameraTuner.h"
#include "Widgets/Docking/SDockTab.h"
#include "Editor.h"

#define LOCTEXT_NAMESPACE "HALFutureCreationEditor"

namespace
{
	/** Expose the actual Chaos override directly on the vehicle DA without duplicating its value. */
	class FHALVehicleDefinitionDetails final : public IDetailCustomization
	{
	public:
		virtual void CustomizeDetails(IDetailLayoutBuilder& Builder) override
		{
			const auto Physics = Builder.GetProperty(GET_MEMBER_NAME_CHECKED(UVehicleDefinition, Physics));
			const auto Body = Physics->GetChildHandle(GET_MEMBER_NAME_CHECKED(FVehicleBodyConfig, Body));
			if (!Body.IsValid()) { return; }
			const auto Mass = Body->GetChildHandle(TEXT("MassInKgOverride"));
			if (!Mass.IsValid() || !Mass->IsValidHandle()) { return; }

			Builder.EditCategory(TEXT("Physics"), FText::GetEmpty(), ECategoryPriority::Important)
				.AddProperty(Mass)
				.DisplayName(LOCTEXT("VehicleMass", "Vehicle Mass (kg)"))
				.ToolTip(LOCTEXT("VehicleMassHint", "Mass of the vehicle physics body in kilograms. Overrides the Pawn template when the vehicle spawns. Keep the mass override enabled."));
		}
	};
}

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
		PropertyEditor.RegisterCustomClassLayout(UVehicleDefinition::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FHALVehicleDefinitionDetails>(); }));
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
			PropertyEditor->UnregisterCustomClassLayout(UVehicleDefinition::StaticClass()->GetFName());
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
	/** Colour argument of the grandstand preview: empty is the view target's own colour. */
	FString StandShowTint;
	void AddStandShowMenu(UToolMenu* Menu)
	{
		// The cannons only play in a game world, so every entry waits for Play In Editor.
		const auto Fire = [this](const TCHAR* Mode)
		{
			return FUIAction(
				FExecuteAction::CreateLambda([this, Mode]
				{
					if (GEditor && GEditor->PlayWorld)
					{ GEditor->Exec(GEditor->PlayWorld, *FString::Printf(TEXT("hal.StandShow %s %s"), Mode, *StandShowTint)); }
				}),
				FCanExecuteAction::CreateLambda([] { return GEditor && GEditor->PlayWorld; }));
		};
		FToolMenuSection& Play = Menu->AddSection(TEXT("Play"), LOCTEXT("StandShowPlay", "Play (needs Play In Editor)"));
		Play.AddMenuEntry(TEXT("Confetti"), LOCTEXT("StandShowConfetti", "Confetti: Nearest Stand"),
			LOCTEXT("StandShowConfettiHint", "Fire the confetti cannon nearest to the camera's view target, as a ball hit there would."), FSlateIcon(), Fire(TEXT("confetti")));
		Play.AddMenuEntry(TEXT("ConfettiAll"), LOCTEXT("StandShowAll", "Confetti: All Stands"),
			LOCTEXT("StandShowAllHint", "Fire every confetti cannon at once to check each stand."), FSlateIcon(), Fire(TEXT("all")));
		Play.AddMenuEntry(TEXT("Knockout"), LOCTEXT("StandShowKnockout", "Knockout Fireworks"),
			LOCTEXT("StandShowKnockoutHint", "Play the staggered fireworks an elimination sets off."), FSlateIcon(), Fire(TEXT("ko")));

		FToolMenuSection& Colours = Menu->AddSection(TEXT("Colour"), LOCTEXT("StandShowColour", "Colour"));
		const auto Pick = [this, &Colours](FName Name, const FText& Label, const TCHAR* Tint)
		{
			Colours.AddMenuEntry(Name, Label, LOCTEXT("StandShowColourHint", "Colour used by the entries above."), FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([this, Tint] { StandShowTint = Tint; }), FCanExecuteAction(),
					FIsActionChecked::CreateLambda([this, Tint] { return StandShowTint == Tint; })),
				EUserInterfaceActionType::RadioButton);
		};
		Pick(TEXT("Own"), LOCTEXT("StandShowOwn", "View Target's Player Colour"), TEXT(""));
		Pick(TEXT("Seat1"), LOCTEXT("StandShowSeat1", "Player 1"), TEXT("1"));
		Pick(TEXT("Seat2"), LOCTEXT("StandShowSeat2", "Player 2"), TEXT("2"));
		Pick(TEXT("Seat3"), LOCTEXT("StandShowSeat3", "Player 3"), TEXT("3"));
		Pick(TEXT("Seat4"), LOCTEXT("StandShowSeat4", "Player 4"), TEXT("4"));
		Pick(TEXT("Neutral"), LOCTEXT("StandShowNeutral", "Neutral (No Credited Player)"), TEXT("neutral"));
	}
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
		Menu->FindOrAddSection(TEXT("HALTools")).AddSubMenu(
			TEXT("HALStandShow"), LOCTEXT("StandShowEntry", "HAL Grandstand Show Test"),
			LOCTEXT("StandShowHint", "Play the grandstand confetti and knockout fireworks in the running Play In Editor session."),
			FNewToolMenuDelegate::CreateRaw(this, &FHALFutureCreationEditorModule::AddStandShowMenu));
	}
};

IMPLEMENT_MODULE(FHALFutureCreationEditorModule, HAL_Future_CreationEditor)

#undef LOCTEXT_NAMESPACE
