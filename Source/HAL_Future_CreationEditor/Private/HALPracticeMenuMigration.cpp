#include "HAL/IConsoleManager.h"
#include "HALMenuButtonWidget.h"
#include "Blueprint/WidgetTree.h"
#include "WidgetBlueprint.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

namespace HALPracticeMenuAuthoring
{
	// This migration changes interaction connections only; the authored widget tree stays intact.
	const FName OldNames[]={TEXT("StartMatchButton"),TEXT("ResumeButton"),TEXT("ChangeVehicleButton"),TEXT("LeaveButton")};
	const FName NewNames[]={TEXT("BTN_StartMatch"),TEXT("BTN_Resume"),TEXT("BTN_ChangeVehicle"),TEXT("BTN_LeaveRoom")};

	bool Migrate(FString& Detail)
	{
		auto Fail=[&](const FString& Reason) { Detail=Reason; return false; };
		auto* BP=LoadObject<UWidgetBlueprint>(nullptr,TEXT("/Game/UI/GameFlow/Screens/PreMatchFlow/WBP_GF_PracticeMenu.WBP_GF_PracticeMenu"));
		if (!BP || !BP->WidgetTree || !BP->GeneratedClass || BP->GetPackage()->IsDirty())
		{ return Fail(TEXT("Missing or unsaved PracticeMenu; save it before migration.")); }
		for (const auto Name:NewNames)
		{
			if (!BP->WidgetTree->FindWidget<UHALMenuButtonWidget>(Name))
			{ return Fail(TEXT("Missing variable menu button: ")+Name.ToString()); }
		}
		if (!BP->WidgetTree->FindWidget<UHALMenuButtonWidget>(TEXT("BTN_PadSettings")))
		{ return Fail(TEXT("Missing BTN_PadSettings.")); }
		TArray<UEdGraph*> Graphs; BP->GetAllGraphs(Graphs);
		TArray<UK2Node_ComponentBoundEvent*> Events;
		TArray<UK2Node_VariableGet*> Getters;
		UK2Node_VariableGet* FocusGetter=nullptr;
		int32 EventCounts[UE_ARRAY_COUNT(OldNames)]={};
		for (auto* Graph:Graphs)
		{
			for (const auto& Node:Graph->Nodes)
			{
				if (auto* Event=Cast<UK2Node_ComponentBoundEvent>(Node))
				{
					for (int32 I=0;I<UE_ARRAY_COUNT(OldNames);++I)
					{ if (Event->ComponentPropertyName==OldNames[I] && Event->DelegatePropertyName==TEXT("OnClicked")) { Events.Add(Event); ++EventCounts[I]; } }
				}
				if (auto* Getter=Cast<UK2Node_VariableGet>(Node))
				{
					for (const auto Name:OldNames)
					{ if (Getter->GetVarName()==Name) { Getters.Add(Getter); } }
					if (Graph->GetFName()==TEXT("GetDefaultFocusTarget") && Getter->GetVarName()==TEXT("ResumeButton")) { FocusGetter=Getter; }
				}
			}
		}
		for (const int32 Count:EventCounts) { if (Count!=1) { return Fail(TEXT("Expected exactly one legacy click entry per action; no changes made.")); } }
		if (!FocusGetter || !FocusGetter->GetValuePin() || FocusGetter->GetValuePin()->LinkedTo.Num()!=1
			|| !Cast<UK2Node_FunctionResult>(FocusGetter->GetValuePin()->LinkedTo[0]->GetOwningNode()))
		{ return Fail(TEXT("Unexpected default-focus graph; no changes made.")); }
		const auto* Schema=GetDefault<UEdGraphSchema_K2>();
		BP->Modify();
		for (const auto Name:NewNames)
		{ auto* Widget=BP->WidgetTree->FindWidget(Name); Widget->Modify(); Widget->bIsVariable=true; }
		auto* Pad=BP->WidgetTree->FindWidget(TEXT("BTN_PadSettings")); Pad->Modify(); Pad->bIsVariable=true;
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
		FCompilerResultsLog VariableLog;
		FKismetEditorUtilities::CompileBlueprint(BP,EBlueprintCompileOptions::None,&VariableLog);
		if (VariableLog.NumErrors || VariableLog.NumWarnings || BP->Status!=BS_UpToDate)
		{ return Fail(TEXT("Unable to expose menu button variables; asset not saved.")); }
		for (auto* Event:Events)
		{
			for (int32 I=0;I<UE_ARRAY_COUNT(OldNames);++I)
			{
				if (Event->ComponentPropertyName!=OldNames[I]) { continue; }
				Event->Modify();
				Event->InitializeComponentBoundEventParams(FindFProperty<FObjectProperty>(BP->GeneratedClass,NewNames[I]),
					FindFProperty<FMulticastDelegateProperty>(UHALMenuButtonWidget::StaticClass(),TEXT("OnClicked")));
				Event->ReconstructNode();
				break;
			}
		}
		for (auto* Getter:Getters)
		{
			const FName OldName=Getter->GetVarName();
			for (int32 I=0;I<UE_ARRAY_COUNT(OldNames);++I)
			{
				if (OldName!=OldNames[I]) { continue; }
				const auto Links=Getter->GetValuePin()->LinkedTo;
				Getter->Modify(); Getter->GetValuePin()->BreakAllPinLinks();
				// Clear the old widget GUID; otherwise reconstruction resolves it back to the legacy name.
				Getter->VariableReference.SetSelfMember(NewNames[I],FGuid()); Getter->ReconstructNode();
				if (Getter==FocusGetter)
				{
					FGraphNodeCreator<UK2Node_CallFunction> Creator(*Getter->GetGraph());
					auto* Call=Creator.CreateNode();
					Call->SetFromFunction(UHALMenuButtonWidget::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UHALMenuButtonWidget,GetFocusTarget)));
					Call->NodePosX=Getter->NodePosX+220; Call->NodePosY=Getter->NodePosY; Creator.Finalize();
					if (!Schema->TryCreateConnection(Getter->GetValuePin(),Call->FindPinChecked(UEdGraphSchema_K2::PN_Self))
						|| !Schema->TryCreateConnection(Call->GetReturnValuePin(),Links[0]))
					{ return Fail(TEXT("Unable to reconnect inner focus target; asset not saved.")); }
				}
				else
				{
					for (auto* Link:Links)
					{ if (!Schema->TryCreateConnection(Getter->GetValuePin(),Link)) { return Fail(TEXT("Unable to reconnect view target; asset not saved.")); } }
				}
				break;
			}
		}
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
		FCompilerResultsLog Log;
		FKismetEditorUtilities::CompileBlueprint(BP,EBlueprintCompileOptions::None,&Log);
		if (Log.NumErrors || Log.NumWarnings || BP->Status!=BS_UpToDate)
		{ return Fail(FString::Printf(TEXT("Compile errors=%d warnings=%d; asset not saved."),Log.NumErrors,Log.NumWarnings)); }
		FSavePackageArgs Args; Args.TopLevelFlags=RF_Public|RF_Standalone; Args.SaveFlags=SAVE_NoError;
		if (!UPackage::SavePackage(BP->GetPackage(),BP,
			*FPackageName::LongPackageNameToFilename(BP->GetPackage()->GetName(),FPackageName::GetAssetPackageExtension()),Args))
		{ return Fail(TEXT("Save failed.")); }
		Detail=FString::Printf(TEXT("Migrated four click entries and %d variable getters, including the inner Resume focus target. Layout and public dispatchers preserved."),Getters.Num());
		return true;
	}
	void Run(const TArray<FString>& Args)
	{
		if (Args.Num()!=1 || Args[0]!=TEXT("Migrate")) { UE_LOG(LogTemp,Display,TEXT("HAL.PracticeMenu Migrate")); return; }
		FString Detail; const bool Success=Migrate(Detail);
		const FString Result=(Success?TEXT("SUCCESS\n"):TEXT("FAILED\n"))+Detail;
		FFileHelper::SaveStringToFile(Result,*(FPaths::ProjectSavedDir()/TEXT("Diagnostics/PracticeMenuMigration_20261213/Migration.txt")));
		UE_LOG(LogTemp,Display,TEXT("HAL_PRACTICE_MENU_MIGRATION %s"),*Result);
	}
	FAutoConsoleCommand Command(TEXT("HAL.PracticeMenu"),TEXT("Explicitly migrate the saved PracticeMenu interaction connections to its authored menu buttons."),FConsoleCommandWithArgsDelegate::CreateStatic(&Run));
}
