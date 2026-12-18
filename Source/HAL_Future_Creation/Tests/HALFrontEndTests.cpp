#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "HALRoomTestSupport.h"
#include "../HALFrontEndConfig.h"
#include "../HALMenuFeedback.h"
#include "../HALNetworkGameInstance.h"
#include "../HALVehicleCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFrontEndMetadataTest,"HAL.FutureCreation.GameFlow.GF5.CosmeticsDoNotChangeVehicleAllowlist",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALFrontEndMetadataTest::RunTest(const FString&)
{
	auto* C=FHALRoomTestAccess::Config(GetTransientPackage(),EHALRoomProfile::Development);
	FString Error; auto* Catalog=C->Catalog.Get();
	UClass* Class=Catalog->Resolve(TEXT("Car_01"),Error); TestNotNull(TEXT("Existing authored driving vehicle"),Class);
	Catalog->Vehicles[0].Icon=TSoftObjectPtr<UTexture2D>(FSoftObjectPath(TEXT("/Game/Missing_Optional_Icon.Missing_Optional_Icon")));
	Catalog->Vehicles[0].PreviewImage=TSoftObjectPtr<UTexture2D>(FSoftObjectPath(TEXT("/Game/Missing_Optional_Preview.Missing_Optional_Preview")));
	Catalog->Vehicles[0].DisplayName=FText::GetEmpty();
	TestTrue(TEXT("Absent cosmetics must not invalidate authoritative vehicle config"),Catalog->Validate(Error));
	TestEqual(TEXT("Artwork cannot select or replace the driving class"),Catalog->Resolve(TEXT("Car_01"),Error),Class);
	TestNull(TEXT("Presentation never allows unknown IDs"),Catalog->Resolve(TEXT("Unlisted"),Error));
	const auto* Front=GetDefault<UHALFrontEndConfig>();
	TestFalse(TEXT("Native title works without a DA"),Front->Title.IsEmpty());
	TestTrue(TEXT("No mandatory artwork"),!Front->Background && !Front->Logo);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFrontEndFeedbackTest,"HAL.FutureCreation.GameFlow.GF5.ActionableConnectionErrors",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALFrontEndFeedbackTest::RunTest(const FString&)
{
	for (const auto* Raw:{TEXT("Room is full"),TEXT("Match already started"),TEXT("Host closed the room"),TEXT("ConnectionTimeout: /Script/Engine.PendingNetGame"),TEXT("Enter a numeric host IPv4 address")})
	{
		const auto Message=HALMenuFeedback::Connection(FText::FromString(Raw)).ToString();
		TestFalse(TEXT("Readable nonempty recovery instruction"),Message.IsEmpty());
		TestFalse(TEXT("No engine type or asset path in player feedback"),Message.Contains(TEXT("/Script/")));
	}
	TestTrue(TEXT("Full room invites alternate host"),HALMenuFeedback::Connection(FText::FromString(TEXT("Room full"))).ToString().Contains(TEXT("another host")));
	TestTrue(TEXT("Timeout explains that the host did not respond"),HALMenuFeedback::Connection(FText::FromString(TEXT("UNetConnection::Tick: Connection TIMED OUT."))).ToString().Contains(TEXT("did not respond")));
	TestTrue(TEXT("Started room explains next round"),HALMenuFeedback::Connection(FText::FromString(TEXT("Room locked"))).ToString().Contains(TEXT("next round")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALRoomNoticeTest,"HAL.FutureCreation.GameFlow.GF5.RoomStatusNotices",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALRoomNoticeTest::RunTest(const FString&)
{
	auto* GI = NewObject<UHALNetworkGameInstance>();
	TestTrue(TEXT("Idle has no notice"), HALMenuFeedback::RoomStatus(GI->TakeRoomNotice()).IsEmpty());
	TestFalse(TEXT("Invalid address is handled by the browser"), GI->JoinMatch(TEXT("invalid")));
	TestTrue(TEXT("No duplicate address warning"), GI->TakeRoomNotice() == EHALRoomNotice::None);
	for (int32 Attempt = 0; Attempt < 2; ++Attempt)
	{
		TestFalse(TEXT("No world to host in"), GI->HostMatch());
		TestTrue(TEXT("Each failed creation has its own notice"), GI->TakeRoomNotice() == EHALRoomNotice::CreateFailed);
		TestTrue(TEXT("Polling cannot replay a consumed notice"), GI->TakeRoomNotice() == EHALRoomNotice::None);
	}
	TestEqual(TEXT("Host shutdown"), HALMenuFeedback::RoomStatus(EHALRoomNotice::HostClosed).ToString(), FString(TEXT("ホストがルームを閉じました。")));
	TestEqual(TEXT("Lost connection"), HALMenuFeedback::RoomStatus(EHALRoomNotice::Disconnected).ToString(), FString(TEXT("ルームとの接続が切れました。")));
	return true;
}
#endif
