#pragma once

#include "CoreMinimal.h"
#include "SocketSubsystem.h"

class UHALRoomComponent;
class UNetDriver;

struct FHALLANRoom
{
	FGuid Id;
	FString HostName, Address;
	int32 Port = 0, Occupied = 0, Capacity = 0;
};

/** Local menu state that can survive a failed ClientTravel and the Entry map reload. */
struct FHALLANJoinAttempt
{
	TArray<FHALLANRoom> Rooms;
	FHALLANRoom Target;
};

/** A listen world's responder and a title widget's search own independent UDP sockets. */
class FHALLANRoomBeacon
{
public:
	bool Open(UNetDriver* Driver);
	void Answer(const UHALRoomComponent& Room);
private:
	FUniqueSocket Socket;
	FUniqueSocket ReplySocket;
	uint32 BoundIPv4 = 0;
};

class FHALLANRoomSearch
{
public:
	bool Start();
	/** Returns the complete, deduplicated result once the discovery window closes. */
	bool Poll(TArray<FHALLANRoom>& Results);
private:
	void SendQuery();
	FUniqueSocket Socket;
	TArray<TSharedPtr<FInternetAddr>> Interfaces;
	FString Query;
	double Deadline = 0, NextQuery = 0;
	TMap<FGuid, FHALLANRoom> Rooms;
};
