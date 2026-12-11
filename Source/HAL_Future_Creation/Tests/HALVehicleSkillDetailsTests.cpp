#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALVehicleCatalog.h"
#include "../HALVehicleSkillDetailsWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UnrealClient.h"

namespace
{
	// Run in the practice room while the local player is choosing a vehicle.
	class FCheckSelectionSkillDetails : public IAutomationLatentCommand
	{
	public:
		explicit FCheckSelectionSkillDetails(FAutomationTestBase& InTest) : Test(InTest) {}

		bool Update() override
		{
			if (FPlatformTime::Seconds() > Deadline)
			{
				Test.AddError(FString::Printf(TEXT("Timed out waiting for selectable catalog row %d"), Index));
				return true;
			}
			auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
			if (!World) { return false; }
			TArray<UUserWidget*> Rooms;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Rooms, UHALPracticeRoomWidget::StaticClass(), true);
			if (Rooms.IsEmpty()) { return false; }
			auto* Room = CastChecked<UHALPracticeRoomWidget>(Rooms[0]);
			const FHALRoomView View = Room->GetRoomView();
			if (!View.bCanSelect || !View.LoadedCatalog || View.bRequestPending) { return false; }
			const auto& Vehicles = View.LoadedCatalog->Vehicles;
			if (!Test.TestTrue(TEXT("The official catalog includes selectable vehicles"), !Vehicles.IsEmpty())) { return true; }
			const FHALVehicleCatalogEntry& Entry = Vehicles[Index];
			if (View.SelectedVehicleId != Entry.VehicleId)
			{
				if (!bRequested) { Room->SelectVehicleById(Entry.VehicleId); bRequested = true; }
				return false;
			}

			auto* Selection = Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("VehicleSelectionWidget")));
			auto* Popup = Cast<UHALVehicleSkillDetailsWidget>(Room->GetWidgetFromName(TEXT("SkillDetailsWidget")));
			auto* Open = Selection ? Cast<UButton>(Selection->GetWidgetFromName(TEXT("SkillDetailsButton"))) : nullptr;
			auto* CardName = Selection ? Cast<UTextBlock>(Selection->GetWidgetFromName(TEXT("SkillNameText"))) : nullptr;
			auto* CardSummary = Selection ? Cast<UTextBlock>(Selection->GetWidgetFromName(TEXT("SkillSummaryText"))) : nullptr;
			auto* Close = Popup ? Cast<UButton>(Popup->GetWidgetFromName(TEXT("CloseButton"))) : nullptr;
			auto* Title = Popup ? Cast<UTextBlock>(Popup->GetWidgetFromName(TEXT("SkillTitleText"))) : nullptr;
			auto* Body = Popup ? Cast<UTextBlock>(Popup->GetWidgetFromName(TEXT("SkillDescriptionText"))) : nullptr;
			if (!Test.TestTrue(TEXT("The authored skill card and popup controls are bound"), CardName && CardSummary && Open && Close && Title && Body)) { return true; }
			const FString Id = Entry.VehicleId.ToString();
			Test.TestTrue(Id + TEXT(" has a skill description"), !Entry.PrimarySkillDescription.IsEmpty());
			if (bBrowseCards)
			{
				// Wait for the replicated choice to reach the card, then check its body in the same update.
				if (!CardName->GetText().EqualTo(Entry.PrimarySkillName)) { return false; }
				Test.TestTrue(Id + TEXT(" shows the inline summary with the popup closed"),
					Selection->IsVisible() && CardSummary->IsVisible() && !Popup->IsVisible());
				Test.TestEqual(Id + TEXT(" displays its catalog description directly on the card"),
					CardSummary->GetText().ToString(), Entry.PrimarySkillDescription.ToString());
				FString Screenshot;
				if (Entry.VehicleId == TEXT("Car_03") && FParse::Value(FCommandLine::Get(), TEXT("SelectionSkillCardScreenshot="), Screenshot))
				{
					FScreenshotRequest::RequestScreenshot(Screenshot, true, false);
				}
			}
			else
			{
				const FText VisibleSummary = CardSummary->GetText();
				Open->OnClicked.Broadcast();
				Test.TestTrue(Id + TEXT(" opens the skill details"), Popup->IsVisible());
				Test.TestEqual(Id + TEXT(" displays the selected skill name"), Title->GetText().ToString(), Entry.PrimarySkillName.ToString());
				Test.TestEqual(Id + TEXT(" displays its own catalog description"), Body->GetText().ToString(), Entry.PrimarySkillDescription.ToString());
				Close->OnClicked.Broadcast();
				Test.TestFalse(Id + TEXT(" closes the popup"), Popup->IsVisible());
				Test.TestEqual(Id + TEXT(" keeps the main card in sync with its own selection update"),
					CardSummary->GetText().ToString(), VisibleSummary.ToString());
			}
			bRequested = false;
			if (++Index < Vehicles.Num()) { return false; }
			if (!bBrowseCards) { return true; }
			bBrowseCards = false;
			Index = 0;
			return false;
		}

	private:
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds() + 90.;
		int32 Index = 0;
		bool bRequested = false;
		bool bBrowseCards = true;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALVehicleSkillDetailsTest, "HAL.NetworkSmoke.GameFlow.VehicleSkillDetails",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALVehicleSkillDetailsTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCheckSelectionSkillDetails>(*this));
	return true;
}
#endif
