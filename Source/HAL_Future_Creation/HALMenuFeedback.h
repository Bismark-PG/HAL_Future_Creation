#pragma once
#include "CoreMinimal.h"

/** One-shot feedback for the main menu, independent of the browser and connecting panel. */
enum class EHALRoomNotice : uint8
{
	None,
	HostClosed,
	Disconnected,
	CreateFailed,
	Preparing,
	LoadFailed
};

namespace HALMenuFeedback
{
	// The engine's client return RPC carries a text reason. Keep its wire value stable.
	inline constexpr TCHAR HostClosedReason[] = TEXT("Host closed the room.");
	FText RoomStatus(EHALRoomNotice Notice);

	/** Internal connection diagnostics stay in the log; the screen offers an actionable message. */
	FText Connection(const FText& Detail);
}
