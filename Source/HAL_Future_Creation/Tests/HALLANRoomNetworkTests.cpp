#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "../HALArcadeEntryWidget.h"
#include "../HALLANRoomBrowserWidget.h"
#include "../HALMatchGameState.h"
#include "../HALNetworkGameInstance.h"
#include "../HALPlayerState.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALRoomComponent.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/Button.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "HAL/FileManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"

/** Independent -game processes start at the project's title map. Only the manual fallback supplies an IP. */
class FHALLANEntryProbe : public IAutomationLatentCommand
{
	using EPage = UHALLANRoomBrowserWidget::EPage;
	FAutomationTestBase& Test;
	FString Role, Signal, ExpectedAddress;
	int32 Step = 0, Expected = 4;
	FGuid Selected;
	double Deadline = FPlatformTime::Seconds() + 175, Next = 0;

	template<class T>
	static T* Visible(UWorld* W)
	{
		TArray<UUserWidget*> Widgets;
		UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W, Widgets, T::StaticClass(), true);
		return Widgets.IsEmpty() ? nullptr : Cast<T>(Widgets[0]);
	}
	bool Click(UUserWidget& Screen, FName Name)
	{
		const UButton* Button = Cast<UButton>(Screen.GetWidgetFromName(Name));
		if (!Button || !Button->GetCachedWidget() || !Button->GetIsEnabled())
		{
			Test.AddError(TEXT("Missing enabled title control: ") + Name.ToString());
			return false;
		}
		StaticCastSharedPtr<SButton>(Button->GetCachedWidget())->SimulateClick();
		return true;
	}
	void Key(const UUserWidget& Screen, FKey K)
	{
		const auto User = Screen.GetOwningLocalPlayer()->GetSlateUser();
		const FKeyEvent Event(K, FModifierKeysState(), User->GetUserIndex(), false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event);
		FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}
	bool CheckRoom(UWorld* W, double Now)
	{
		const auto* State = W->GetGameState<AHALMatchGameState>();
		if (!State || !Visible<UHALPracticeRoomWidget>(W)) { return false; }
		const auto& Data = State->GetRoom()->GetData();
		if (!Data.bPracticeRoom || Data.Phase != EHALRoomPhase::Open || !Data.FlowId.IsValid() || !Data.Host) { return false; }
		if (Role != TEXT("Host") && Step != 9 && Step != 20)
		{
			Test.AddError(TEXT("Client entered a room without confirming a join."));
			return true;
		}
		if (Step != 20)
		{
			UE_LOG(LogTemp, Display, TEXT("HAL LAN test room ready %s"), *Role);
			Step = 20;
		}
		if (Role == TEXT("Host") && !Signal.IsEmpty() && !IFileManager::Get().FileExists(*Signal)) { return false; }
		const int32 RequiredSeats = Expected ? Expected : Data.Members.Num();
		if (Data.Members.Num() != RequiredSeats || !RequiredSeats) { return false; }
		TSet<FGuid> Keys;
		TSet<int32> Seats;
		for (const auto& Member : Data.Members)
		{
			if (!Member || !Member->GetRoomData().PlayerKey.IsValid() || Member->GetRoomData().Seat == INDEX_NONE) { return false; }
			Keys.Add(Member->GetRoomData().PlayerKey);
			Seats.Add(Member->GetRoomData().Seat);
		}
		Test.TestEqual(TEXT("Distinct replicated player identities"), Keys.Num(), RequiredSeats);
		Test.TestEqual(TEXT("Distinct replicated seats"), Seats.Num(), RequiredSeats);
		Test.TestTrue(TEXT("Expected network role"), W->GetNetMode() == (Role == TEXT("Host") ? NM_ListenServer : NM_Client));
		if (Selected.IsValid()) { Test.TestEqual(TEXT("Travel reached the room selected from the list"), Data.FlowId, Selected); }
		UE_LOG(LogTemp, Display, TEXT("HAL LAN verified role=%s room=%s seats=%d"), *Role, *Data.FlowId.ToString(), Seats.Num());
		Step = 21;
		Next = Now + (Role == TEXT("Host") ? 9 : 6);
		return false;
	}
public:
	FHALLANEntryProbe(FAutomationTestBase& T, FString InRole) : Test(T), Role(MoveTemp(InRole))
	{
		FParse::Value(FCommandLine::Get(), TEXT("HALLANExpected="), Expected);
		FParse::Value(FCommandLine::Get(), TEXT("HALLANSignal="), Signal);
		FParse::Value(FCommandLine::Get(), TEXT("HALLANAddress="), ExpectedAddress);
	}
	virtual bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now > Deadline) { Test.AddError(FString::Printf(TEXT("LAN title flow timed out: %s step %d"), *Role, Step)); return true; }
		if (Now < Next) { return false; }
		if (Step == 21) { return true; }
		UWorld* W = nullptr;
		for (const auto& C : GEngine->GetWorldContexts()) { if (C.World() && C.World()->IsGameWorld()) { W = C.World(); break; } }
		if (!W) { return false; }
		auto* GI = W->GetGameInstance<UHALNetworkGameInstance>();
		auto* Entry = Visible<UHALArcadeEntryWidget>(W);
		if (!Entry) { return GI && CheckRoom(W, Now); }
		if (Step == 0)
		{
			if (!Test.TestEqual(TEXT("Formal title widget"), Entry->GetClass()->GetName(), FString(TEXT("WBP_GF_Entry_C")))) { return true; }
			Step = 1; Next = Now + 1; return false;
		}
		if (Step == 1)
		{
			const auto* Host = Entry->GetWidgetFromName(TEXT("MainHostButton"));
			if (!Test.TestTrue(TEXT("Direct main menu entry"), Host && Host->HasUserFocus(Entry->GetOwningPlayer()))) { return true; }
			if (Role != TEXT("Host"))
			{
				if (!Click(*Entry, TEXT("MainDirectJoinButton"))) { return true; }
				auto* Manual = Visible<UHALLANRoomBrowserWidget>(W);
				if (!Test.TestTrue(TEXT("Title offers manual IPv4 before any search"), Manual && Manual->Page == EPage::Manual && Manual->Address)) { return true; }
				if (Role == TEXT("Retry"))
				{
					Manual->Address->SetText(FText::FromString(TEXT("127.0.0.1")));
					Key(*Manual, EKeys::Enter);
					if (!Test.TestTrue(TEXT("Manual join issued"), GI->IsConnecting())) { return true; }
					Step = 7; return false;
				}
				Key(*Manual, EKeys::Escape);
			}
			if (!Click(*Entry, Role == TEXT("Host") ? TEXT("MainHostButton") : TEXT("MainSearchButton"))) { return true; }
			Step = Role == TEXT("Host") ? 9 : 2;
			return false;
		}
		auto* Browser = Visible<UHALLANRoomBrowserWidget>(W);
		if (Step == 2)
		{
			if (!Test.TestTrue(TEXT("Join started LAN search"), Browser && Browser->Page == EPage::Searching && !GI->IsConnecting())) { return true; }
			if (Role == TEXT("Manual"))
			{
				Key(*Browser, EKeys::Enter);
				if (!Test.TestTrue(TEXT("IPv4 entry opens during discovery"), Browser->Page == EPage::Manual)) { return true; }
				Key(*Browser, EKeys::Escape);
				if (!Test.TestTrue(TEXT("Back resumes interrupted search"), Browser->Page == EPage::Searching)) { return true; }
				Key(*Browser, EKeys::Escape);
				Step = 3; Next = Now + 2.2;
			}
			else { Step = 4; }
			return false;
		}
		if (Step == 3)
		{
			if (!Test.TestTrue(TEXT("Cancelled search stays on title"), !Browser && !GI->IsConnecting())) { return true; }
			if (!Click(*Entry, TEXT("MainSearchButton"))) { return true; }
			Step = 4; return false;
		}
		if (!Browser || Browser->Page == EPage::Searching) { return false; }
		// Older multi-process launchers call the single-room fixture "Auto".
		if (Step == 4 && (Role == TEXT("Confirm") || Role == TEXT("Auto") || Role == TEXT("ListedRetry")))
		{
			if (!Test.TestTrue(TEXT("One room awaits explicit confirmation"), Browser->Page == EPage::Results && Browser->Rooms.Num() == 1 && !GI->IsConnecting())) { return true; }
			const auto& Room = Browser->Rooms[0];
			if (!ExpectedAddress.IsEmpty()) { Test.TestEqual(TEXT("Only the game's bound NIC is advertised"), Room.Address, ExpectedAddress); }
			Selected = Room.Id;
			UE_LOG(LogTemp, Display, TEXT("HAL LAN selection ready %s:%d"), *Room.Address, Room.Port);
			Step = 10; Next = Now + 1.5; return false;
		}
		if (Step == 10)
		{
			if (Role == TEXT("ListedRetry") && !IFileManager::Get().FileExists(*(Signal + TEXT(".select")))) { return false; }
			if (!Test.TestTrue(TEXT("Idle list stays open and focuses the room"), Browser->Page == EPage::Results && Browser->Controls[0]->HasAnyUserFocus().IsSet() && !GI->IsConnecting())) { return true; }
			Key(*Browser, EKeys::Gamepad_FaceButton_Bottom);
			if (!Test.TestTrue(TEXT("Confirm starts the join"), GI->IsConnecting())) { return true; }
			Step = Role == TEXT("ListedRetry") ? 7 : 9;
			return false;
		}
		if (Step == 7)
		{
			if (!Test.TestTrue(TEXT("Failed network travel restores the selection page"), Browser->Page == EPage::Results)) { return true; }
			const auto* Column = Entry->GetWidgetFromName(TEXT("MenuButtonColumn"));
			if (!Test.TestFalse(TEXT("No automatic retry"), GI->IsConnecting()) || !Test.TestTrue(TEXT("Restored browser blocks main menu"), Column && !Column->GetIsEnabled())) { return true; }
			Step = 11; Next = Now + .35; return false;
		}
		if (Step == 11)
		{
			const bool Listed = Role == TEXT("ListedRetry");
			if (!Test.TestTrue(TEXT("Restored retry action receives keyboard focus"), Browser->Controls[0]->HasAnyUserFocus().IsSet())) { return true; }
			if (!Test.TestTrue(TEXT("Retry retains the exact previous endpoint"), Browser->LastTarget.Port > 0
				&& Browser->LastTarget.Address == GI->GetLastHostAddress() && Browser->Message.ToString().Contains(FString::Printf(TEXT("%s:%d"), *Browser->LastTarget.Address, Browser->LastTarget.Port))
				&& (Listed ? (Browser->Rooms.Num() == 1 && Browser->LastTarget.Id == Selected && Browser->LastTarget.Port != GI->MatchPort) : Browser->Rooms.IsEmpty()))) { return true; }
			UE_LOG(LogTemp, Display, TEXT("HAL LAN retry ready %s:%d"), *Browser->LastTarget.Address, Browser->LastTarget.Port);
			Step = 8; return false;
		}
		if (Step == 8 && IFileManager::Get().FileExists(*Signal))
		{
			// The listed-room fixture restarts its host on the same non-default endpoint.
			Selected.Invalidate();
			Key(*Browser, EKeys::Enter);
			if (!Test.TestTrue(TEXT("Retry from the restored page starts a new join"), GI->IsConnecting())) { return true; }
			Step = 9; return false;
		}
		if (Step == 4 && Role == TEXT("List"))
		{
			if (!Test.TestTrue(TEXT("Two distinct available rooms; no automatic join"), Browser->Page == EPage::Results && Browser->Rooms.Num() == 2 && !GI->IsConnecting())) { return true; }
			Selected = Browser->Rooms[1].Id;
			for (const auto& Room : Browser->Rooms) { Test.TestTrue(TEXT("Host name and seat count visible"), !Room.HostName.IsEmpty() && Room.Occupied == 1 && Room.Capacity == 4); }
			Key(*Browser, EKeys::Gamepad_DPad_Down);
			if (!Test.TestTrue(TEXT("D-pad focuses the second host"), Browser->Controls[1]->HasAnyUserFocus().IsSet())) { return true; }
			Key(*Browser, EKeys::Gamepad_FaceButton_Bottom);
			Step = 9; return false;
		}
		if (Step == 4 && Role == TEXT("Manual"))
		{
			if (!Test.TestTrue(TEXT("No hosts offers recovery"), Browser->Page == EPage::Empty && Browser->Controls.Num() == 3)) { return true; }
			Key(*Browser, EKeys::Enter);
			if (!Test.TestTrue(TEXT("Retry performs a fresh search"), Browser->Page == EPage::Searching)) { return true; }
			Step = 5; return false;
		}
		if (Step == 5 && Browser->Page == EPage::Empty)
		{
			Key(*Browser, EKeys::Down); Key(*Browser, EKeys::Enter);
			if (!Test.TestTrue(TEXT("Manual input opens"), Browser->Page == EPage::Manual && Browser->Address.IsValid())) { return true; }
			Browser->Address->SetText(FText::FromString(TEXT("192.168.x.10")));
			Key(*Browser, EKeys::Enter);
			if (!Test.TestTrue(TEXT("Invalid IPv4 keeps manual entry open"), !GI->IsConnecting() && !Browser->Message.IsEmpty())) { return true; }
			UE_LOG(LogTemp, Display, TEXT("HAL LAN test manual ready"));
			Step = 6; return false;
		}
		if (Step == 6 && IFileManager::Get().FileExists(*Signal))
		{
			Browser->Address->SetText(FText::FromString(TEXT("127.0.0.1")));
			Key(*Browser, EKeys::Enter);
			Step = 9;
		}
		return false;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLANRoomNetworkTest, "HAL.NetworkSmoke.GameFlow.LANRoomDiscovery", EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FHALLANRoomNetworkTest::RunTest(const FString&)
{
	FString Role;
	if (!FParse::Value(FCommandLine::Get(), TEXT("HALLANRole="), Role))
	{
		AddInfo(TEXT("Multi-process scenario requires -HALLANRole=Host, Confirm, List, Manual, Retry, or ListedRetry."));
		return true;
	}
	if (Role == TEXT("Retry") || Role == TEXT("ListedRetry"))
	{
		AddExpectedMessagePlain(TEXT("UEngine::BroadcastNetworkFailure: FailureType = ConnectionTimeout"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedMessagePlain(TEXT("Network Failure: PendingNetDriver[ConnectionTimeout]"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedMessage(TEXT("(^|LogNet: )UNetConnection::Tick: Connection TIMED OUT"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	}
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALLANEntryProbe>(*this, MoveTemp(Role)));
	return true;
}
#endif
