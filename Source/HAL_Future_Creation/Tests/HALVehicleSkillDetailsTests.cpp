#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALVehicleCatalog.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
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

			if (FitDeadline == 0.) { FitDeadline = FPlatformTime::Seconds() + 3.; }
			auto* Selection = Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("VehicleSelectionWidget")));
			auto* CardName = Selection ? Cast<UTextBlock>(Selection->GetWidgetFromName(TEXT("SkillNameText"))) : nullptr;
			auto* CardSummary = Selection ? Cast<UTextBlock>(Selection->GetWidgetFromName(TEXT("SkillSummaryText"))) : nullptr;
			auto* Image = Selection ? Cast<UImage>(Selection->GetWidgetFromName(TEXT("VehiclePreviewImage"))) : nullptr;
			if (!Test.TestTrue(TEXT("The inline skill card and vehicle preview are bound"), CardName && CardSummary && Image)) { return true; }
			// The selected ID can replicate before the local card has refreshed.
			if (!CardName->GetText().EqualTo(Entry.PrimarySkillName)) { return false; }

			const FString Id = Entry.VehicleId.ToString();
			Test.TestTrue(Id + TEXT(" has a skill description"), !Entry.PrimarySkillDescription.IsEmpty());
			Test.TestTrue(Id + TEXT(" shows the inline summary and preview"),
				Selection->IsVisible() && CardSummary->IsVisible() && Image->IsVisible());
			Test.TestEqual(Id + TEXT(" displays its catalog description directly on the card"),
				CardSummary->GetText().ToString(), Entry.PrimarySkillDescription.ToString());

			auto* Stage = Cast<UMaterialInstanceDynamic>(Image->GetBrush().GetResourceObject());
			if (!Test.TestNotNull(Id + TEXT(" has a local preview stage"), Stage)) { return true; }
			const FName StartParameter(TEXT("StageStartSeconds"));
			const float Start = Stage->K2_GetScalarParameterValue(StartParameter);
			// The catalog test establishes that the portrait source matches the preview mesh.
			// Allow the child widget its normal refresh, then verify the exact car, including long-to-short changes.
			const auto* ExpectedMesh = Entry.HUDColorSource.Get();
			const float HalfLength = Stage->K2_GetScalarParameterValue(TEXT("StageHalfLengthCm"));
			if (!ExpectedMesh || !FMath::IsNearlyEqual(HalfLength, float(ExpectedMesh->GetBounds().BoxExtent.X), 0.01f))
			{
				if (FPlatformTime::Seconds() < FitDeadline) { return false; }
				Test.AddError(Id + TEXT(" did not frame its own preview mesh"));
				return true;
			}
			Test.TestTrue(Id + TEXT(" starts the entrance on a new choice"), Start > LastStart);
			Room->RefreshFromRoomState();
			Test.TestEqual(Id + TEXT(" keeps the entrance time on refresh"), Stage->K2_GetScalarParameterValue(StartParameter), Start);
			LastStart = Start;

			FString Screenshot;
			if (Entry.VehicleId == TEXT("Car_03") && FParse::Value(FCommandLine::Get(), TEXT("SelectionSkillCardScreenshot="), Screenshot))
			{
				FScreenshotRequest::RequestScreenshot(Screenshot, true, false);
			}
			bRequested = false;
			FitDeadline = 0.;
			return ++Index == Vehicles.Num();
		}

	private:
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds() + 90.;
		int32 Index = 0;
		bool bRequested = false;
		double FitDeadline = 0.;
		float LastStart = 0.f;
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
