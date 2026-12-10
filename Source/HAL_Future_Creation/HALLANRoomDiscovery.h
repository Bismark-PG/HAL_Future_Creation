#pragma once

#include "CoreMinimal.h"
#include "SocketSubsystem.h"

class UHALRoomComponent;

struct FHALLANRoom
{
	FGuid Id;
	FString HostName, Address;
	int32 Port = 0, Occupied = 0, Capacity = 0;
};

/** A listen world's responder and a title widget's search own independent UDP sockets. */
class FHALLANRoomBeacon
{
public:
	bool Open();
	void Answer(const UHALRoomComponent& Room);
private:
	FUniqueSocket Socket;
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
