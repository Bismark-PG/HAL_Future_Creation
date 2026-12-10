#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../BasicBallActor.h"
#include "../HALArcadeEntryWidget.h"
#include "../HALGameFlowPermissions.h"
#include "../HALMatchGameState.h"
#include "../HALMatchHUDWidget.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALPracticeControlsWidget.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALRoomComponent.h"
#include "../TestVehiclePawn.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "EnhancedInputSubsystems.h"
#include "UObject/UnrealType.h"
#include "UnrealClient.h"

namespace
{
	template<class T> T* LocalScreen(UWorld* World)
	{
		TArray<UUserWidget*> Screens;
		UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Screens, T::StaticClass(), true);
		return Screens.IsEmpty() ? nullptr : Cast<T>(Screens[0]);
	}

	class FPracticeDrivingProbe : public IAutomationLatentCommand
	{
		enum class EStep { Entry, Select, Ready, ReleaseOldKey, Press, KeyUp, Spent, Recharged, OpenMenu, Menu, Resume, BallReturn, Start, Match };
		FAutomationTestBase& Test;
		const bool bClient = FParse::Param(FCommandLine::Get(), TEXT("HALPracticeClient"));
		const bool bSolo = FParse::Param(FCommandLine::Get(), TEXT("HALPracticeSolo"));
		double Deadline = FPlatformTime::Seconds()+150., Earliest = 0.;
		double NextStatusLog = 0.;
		EStep Step = EStep::Entry;
		float LowEnergy = 0.f;
		TWeakObjectPtr<ABasicBallActor> Original;
		const FName VehicleId = bClient ? TEXT("Car_09") : TEXT("Car_03");
	public:
		explicit FPracticeDrivingProbe(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			const double Now = FPlatformTime::Seconds();
			if (Now > Deadline) { Test.AddError(FString::Printf(TEXT("Practice driving timed out at step %d"),int32(Step))); return true; }
			if (Now < Earliest) { return false; }
			UWorld* World = nullptr;
			for (const auto& Context : GEngine->GetWorldContexts())
			{ if (auto* W = Context.World(); W && W->IsGameWorld()) { World=W; break; } }
			if (!World) { return false; }
			if (Step==EStep::Entry)
			{
				auto* Entry = LocalScreen<UHALArcadeEntryWidget>(World);
				if (!Entry) { return false; }
				Entry->OpenConnections();
				if (!Test.TestTrue(TEXT("Entry accepted the address or host action"),bClient ? Entry->JoinRoom(TEXT("127.0.0.1")) : Entry->HostRoom())) { return true; }
				Step=EStep::Select; return false;
			}
			auto* PC = Cast<AHALPlayerController>(World->GetFirstPlayerController());
			auto* PS = PC ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
			auto* State = World->GetGameState<AHALMatchGameState>();
			auto* Room = State ? State->GetRoom() : nullptr;
			auto* Screen = LocalScreen<UHALPracticeRoomWidget>(World);
			if (!PS || !Room || !Screen) { return false; }
			const auto View = Screen->GetRoomView();
			if (Now >= NextStatusLog)
			{
				UE_LOG(LogTemp,Log,TEXT("Practice input verification: step=%d phase=%d playerPhase=%d menu=%d vehicle=%s canSelect=%d canStart=%d energy=%.1f cost=%.1f ready=%d active=%d recharging=%d"),
					int32(Step),int32(View.Phase),int32(View.LocalPhase),View.bMenuVisible,*View.SelectedVehicleId.ToString(),View.bCanSelect,View.bCanStart,
					View.LocalUltimateEnergy.Energy,View.LocalUltimateEnergy.Cost,View.LocalUltimateEnergy.bCanActivate,View.LocalUltimateEnergy.bSkillActive,View.LocalUltimateEnergy.bRecharging);
				NextStatusLog = Now+8.;
			}
			if (Step==EStep::Select)
			{
				if (PC->IsRoomRequestPending() || !View.bCanSelect) { return false; }
				if (View.SelectedVehicleId!=VehicleId) { Screen->SelectVehicleById(VehicleId); return false; }
				if (View.bCanConfirm) { PC->ConfirmRoomVehicle(); Step=EStep::Ready; }
				return false;
			}
			auto* Practice = Cast<UUserWidget>(Screen->GetWidgetFromName(TEXT("PracticeHUDWidget")));
			auto* Guide = Practice ? Cast<UHALPracticeControlsWidget>(Practice->GetWidgetFromName(TEXT("DrivingGuide"))) : nullptr;
			auto* Status = Practice ? Cast<UUserWidget>(Practice->GetWidgetFromName(TEXT("PracticeLocalStatus"))) : nullptr;
			const auto* EnergyProperty = Status ? FindFProperty<FStructProperty>(Status->GetClass(),TEXT("CachedEnergyView")) : nullptr;
			const auto* Shown = EnergyProperty && EnergyProperty->Struct==FHALUltimateEnergyView::StaticStruct()
				? EnergyProperty->ContainerPtrToValuePtr<FHALUltimateEnergyView>(Status) : nullptr;
			const auto* Percent = Status ? Cast<UTextBlock>(Status->GetWidgetFromName(TEXT("TXT_EnergyValue"))) : nullptr;
			const auto Capture = [this](const TCHAR* Stage)
			{
				if (!FParse::Param(FCommandLine::Get(),TEXT("HALPracticeCapture"))) { return; }
				const FString Filename = FString(bClient ? TEXT("Client") : TEXT("Host"))+Stage+TEXT(".png");
				FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Diagnostics/PracticeRefresh")/Filename),true,false);
			};
			auto* Car = Cast<ATestVehiclePawn>(PC->GetPawn());
			if (Step==EStep::Match)
			{
				if (View.Phase!=EHALRoomPhase::Playing || !View.bShowUltimateEnergy) { return false; }
				TArray<UUserWidget*> MatchHUDs;
				UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, MatchHUDs, UHALMatchHUDWidget::StaticClass(), false);
				for (const auto* HUD : MatchHUDs)
				{
					if (HUD->GetOwningPlayer()!=PC || !HUD->IsVisible()) { continue; }
					const auto* LocalStatus = Cast<UUserWidget>(HUD->GetWidgetFromName(TEXT("LocalPlayerStatus")));
					const auto* Icon = LocalStatus ? Cast<UUserWidget>(LocalStatus->GetWidgetFromName(TEXT("SkillIconWidget"))) : nullptr;
					const auto* KeyText = Icon ? Cast<UTextBlock>(Icon->GetWidgetFromName(TEXT("TXT_InputKey"))) : nullptr;
					if (!Test.TestNotNull(TEXT("Match HUD has the local driver's skill prompt"),KeyText)) { return true; }
					Test.TestTrue(TEXT("Practice guide closed in the real match"),!Practice || !Practice->IsVisible());
					Test.TestTrue(TEXT("Formal round reset practice energy and skill"),View.LocalUltimateEnergy.Energy<35.f && !View.LocalUltimateEnergy.bSkillActive);
					Test.TestEqual(TEXT("Match HUD shows the right mouse button"),KeyText->GetText().ToString(),FString(TEXT("RMB")));
					Capture(TEXT("Match"));
					return true;
				}
				return false;
			}
			if (!Car || View.LocalPhase!=EHALRoomPlayerPhase::Ready) { return false; }
			auto* Viewport = World->GetGameViewport();
			auto SendKey = [&](FKey Key, EInputEvent Event)
			{
				Viewport->InputKey(FInputKeyEventArgs(Viewport->Viewport,FInputDeviceId::CreateFromInternalId(0),Key,Event,Event==IE_Pressed?1.f:0.f,false,FPlatformTime::Cycles64()));
			};
			if (Step==EStep::Ready)
			{
				if (View.bMenuVisible || !View.bShowUltimateEnergy || !View.LocalUltimateEnergy.bCanActivate || !Guide || !Status || !Status->IsVisible()
					|| !Shown || !Shown->bCanActivate || !Percent || !Percent->GetText().ToString().Contains(TEXT("100"))) { return false; }
				const auto* Skill = Cast<UTextBlock>(Guide->GetWidgetFromName(TEXT("SkillKeys")));
				const auto* Name = Cast<UTextBlock>(Guide->GetWidgetFromName(TEXT("SkillLabel")));
				if (!Skill || !Skill->GetText().ToString().Contains(TEXT("右クリック")) || !Name || Name->GetText().IsEmpty() || !Guide->IsVisible()) { return false; }
				const auto* Inputs = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer());
				if (!Test.TestNotNull(TEXT("Driver has an active Enhanced Input subsystem"),Inputs)) { return true; }
				const auto SkillBindings = Inputs->QueryKeysMappedToAction(Car->GetPrimarySkillAction());
				const auto LaunchBindings = Inputs->QueryKeysMappedToAction(Car->GetLaunchAction());
				Test.TestTrue(TEXT("Primary skill moved from Q to RMB and retains LT"),!SkillBindings.Contains(EKeys::Q)
					&& SkillBindings.Contains(EKeys::RightMouseButton) && SkillBindings.Contains(EKeys::Gamepad_LeftTrigger));
				Test.TestTrue(TEXT("Ball launch stays on LMB and RT"),LaunchBindings.Contains(EKeys::LeftMouseButton) && LaunchBindings.Contains(EKeys::Gamepad_RightTrigger));
				Test.TestEqual(TEXT("Driver starts full"),View.LocalUltimateEnergy.Energy,100.f);
				Test.TestTrue(TEXT("Live HP, own vehicle and practice damage policy"),View.PracticeDriver.MaxHP>0.f && View.PracticeDriver.HP==View.PracticeDriver.MaxHP
					&& View.PracticeDriver.VehicleId==VehicleId && !HALGameFlow::Permissions(World,Car).bDamage);
				UE_LOG(LogTemp,Display,TEXT("Practice driver %s: %s HP=%.0f Energy=%.0f SkillKey=%s"),*VehicleId.ToString(),*Name->GetText().ToString(),View.PracticeDriver.HP,View.LocalUltimateEnergy.Energy,*Skill->GetText().ToString());
				Capture(TEXT("Driving"));
				SendKey(EKeys::Q, IE_Pressed); Earliest=Now+.12; Step=EStep::ReleaseOldKey; return false;
			}
			if (Step==EStep::ReleaseOldKey)
			{
				SendKey(EKeys::Q, IE_Released); Earliest=Now+.4; Step=EStep::Press; return false;
			}
			if (Step==EStep::Press)
			{
				Test.TestTrue(TEXT("Pressing Q leaves a ready skill and its full energy available"),View.LocalUltimateEnergy.bCanActivate && !View.LocalUltimateEnergy.bSkillActive && View.LocalUltimateEnergy.Energy==100.f);
				SendKey(EKeys::RightMouseButton, IE_Pressed); Earliest=Now+.12; Step=EStep::KeyUp; return false;
			}
			if (Step==EStep::KeyUp) { SendKey(EKeys::RightMouseButton, IE_Released); Step=EStep::Spent; return false; }
			if (Step==EStep::Spent)
			{
				if (View.LocalUltimateEnergy.Energy>=30.f || !View.LocalUltimateEnergy.bSkillActive || !Shown || !Shown->bSkillActive || Shown->Energy>=30.f) { return false; }
				LowEnergy=View.LocalUltimateEnergy.Energy; Step=EStep::Recharged; return false;
			}
			if (Step==EStep::Recharged)
			{
				if (View.LocalUltimateEnergy.Energy<LowEnergy+3.f || !View.LocalUltimateEnergy.bRecharging || !Shown || !Shown->bRecharging
					|| !Percent || Percent->GetText().ToString().Contains(TEXT("100"))) { return false; }
				UE_LOG(LogTemp,Display,TEXT("Practice cast %s: spent to %.2f, naturally recovered to %.2f"),*VehicleId.ToString(),LowEnergy,View.LocalUltimateEnergy.Energy);
				Capture(TEXT("Recharge")); Earliest=Now+.4; Step=EStep::OpenMenu; return false;
			}
			if (Step==EStep::OpenMenu)
			{
				PC->ToggleRoomMenu(); Step=EStep::Menu; return false;
			}
			if (Step==EStep::Menu)
			{
				if (!View.bMenuVisible || (Practice && Practice->IsVisible())) { return false; }
				Screen->ResumeDriving(); Step=EStep::Resume; return false;
			}
			if (Step==EStep::Resume || Step==EStep::BallReturn)
			{
				if (View.bMenuVisible || !Guide || !Guide->IsVisible() || !Practice->IsVisible()) { return false; }
				ABasicBallActor* Ball=nullptr; int32 Count=0;
				for (TActorIterator<ABasicBallActor> It(World); It; ++It)
				{ if (!It->IsActorBeingDestroyed()) { Ball=*It; ++Count; } }
				if (Count!=1 || !Ball->IsPrimaryMatchBall()) { return false; }
				if (Step==EStep::Resume)
				{
					if (bClient) { PC->SetName(TEXT("PracticeBallReady")); }
					else if (!bSolo && !Room->GetData().Members.ContainsByPredicate([](const auto& P){ return P && P->GetPlayerName()==TEXT("PracticeBallReady"); })) { return false; }
					Original=Ball;
					if (!bClient) { Ball->SetActorLocation(Ball->GetActorLocation()+FVector(20000,0,0),false,nullptr,ETeleportType::TeleportPhysics); }
					Step=EStep::BallReturn; return false;
				}
				if (Ball==Original.Get()) { return false; }
				PC->SetName(TEXT("PracticeHUDVerified")); Step=EStep::Start; return false;
			}
			if (Step==EStep::Start)
			{
				if (bClient) { Step=EStep::Match; return false; }
				for (const auto& Other : Room->GetData().Members)
				{ if (Other && Other!=PS && Other->GetPlayerName()!=TEXT("PracticeHUDVerified")) { return false; } }
				if (!View.bCanStart) { return false; }
				Screen->StartRoomMatch(); Step=EStep::Match;
			}
			return false;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPracticeDrivingNetworkTest,"HAL.NetworkSmoke.GameFlow.PracticeDriving",
	EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALPracticeDrivingNetworkTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPracticeDrivingProbe>(*this)); return true;
}
#endif
