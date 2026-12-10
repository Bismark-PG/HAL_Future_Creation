#include "HALLANRoomDiscovery.h"
#include "HALRoomComponent.h"
#include "HALPlayerState.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "IPAddress.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Misc/NetworkVersion.h"
#include "Sockets.h"

namespace HALLAN
{
	constexpr int32 DiscoveryPort = 47777;
	constexpr int32 MaxPacketBytes = 640;
	constexpr double SearchSeconds = 1.8, RetrySeconds = .45;

	ISocketSubsystem* System() { return ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM); }

	TSharedRef<FInternetAddr> Group()
	{
		auto Result = System()->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		bool bValid;
		Result->SetIp(TEXT("239.255.77.77"), bValid);
		Result->SetPort(DiscoveryPort);
		return Result;
	}

	TArray<TSharedPtr<FInternetAddr>> LocalInterfaces()
	{
		TArray<TSharedPtr<FInternetAddr>> Addresses;
		System()->GetLocalAdapterAddresses(Addresses);
		Addresses.RemoveAll([](const auto& Address)
		{
			return !Address || Address->GetProtocolType() != FNetworkProtocolTypes::IPv4;
		});
		return Addresses;
	}

	// The desktop IP driver uses dual-stack sockets for an unspecified IPv6 bind.
	// GetIp also extracts IPv4-mapped addresses, but returns zero for native IPv6.
	bool GameListener(UNetDriver* Driver, uint32& IP, int32& Port)
	{
		const auto Bound = Driver ? Driver->GetLocalAddr() : nullptr;
		if (!Bound) { return false; }
		Port = Bound->GetPort();
		if (Port <= 0 || Port > MAX_uint16) { return false; }
		Bound->GetIp(IP);
		if (Bound->GetProtocolType() != FNetworkProtocolTypes::IPv4)
		{
			if (Bound->GetProtocolType() != FNetworkProtocolTypes::IPv6) { return false; }
			if (IP == 0 && Bound->GetRawIp().ContainsByPredicate([](uint8 Byte){ return Byte != 0; })) { return false; }
		}
		return !FIPv4Address(IP).IsLoopbackAddress();
	}

	FUniqueSocket OpenSocket(int32 Port, uint32 IP = 0)
	{
		auto* Sockets = System();
		if (!Sockets) { return {}; }
		auto Socket = Sockets->CreateUniqueSocket(NAME_DGram, TEXT("HAL LAN room discovery"), FNetworkProtocolTypes::IPv4);
		auto BindAddress = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		BindAddress->SetIp(IP);
		BindAddress->SetPort(Port);
		if (!Socket || !Socket->SetNonBlocking() || (Port && !Socket->SetReuseAddr()) || !Socket->Bind(*BindAddress))
		{
			return {};
		}
		return Socket;
	}

	FString Prefix()
	{
		return FString::Printf(TEXT("HALROOM1|%u|"), FNetworkVersion::GetLocalNetworkVersion());
	}

	bool Send(FSocket& Socket, const FInternetAddr& Address, const FString& Text)
	{
		FTCHARToUTF8 Bytes(*Text);
		int32 Sent = 0;
		return Bytes.Length() <= MaxPacketBytes && Socket.SendTo(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length(), Sent, Address)
			&& Sent == Bytes.Length();
	}

	template<typename Func>
	void Receive(FSocket& Socket, Func&& Handle)
	{
		auto Sender = System()->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		uint8 Buffer[MaxPacketBytes + 1];
		for (int32 Index = 0; Index < 64; ++Index)
		{
			int32 Size = 0;
			if (!Socket.RecvFrom(Buffer, sizeof(Buffer), Size, *Sender)) { break; }
			if (Size <= 0 || Size > MaxPacketBytes || MakeArrayView(Buffer, Size).Contains(uint8(0))) { continue; }
			FUTF8ToTCHAR Decoded(reinterpret_cast<const UTF8CHAR*>(Buffer), Size);
			Handle(FString(Decoded.Length(), Decoded.Get()), *Sender);
		}
	}

	bool ReadNumber(const FString& Text, int32 Max, int32& Out)
	{
		if (Text.IsEmpty() || Text.Len() > 5) { return false; }
		Out = 0;
		for (TCHAR C : Text)
		{
			if (C < '0' || C > '9') { return false; }
			Out = Out * 10 + C - '0';
		}
		return Out > 0 && Out <= Max;
	}
}

bool FHALLANRoomBeacon::Open(UNetDriver* Driver)
{
	int32 Port;
	if (!HALLAN::GameListener(Driver, BoundIPv4, Port)) { return false; }
	if (BoundIPv4)
	{
		// Clients use the datagram source as the game address. A wildcard reply
		// socket could send from another NIC when the game is bound to just one.
		ReplySocket = HALLAN::OpenSocket(0, BoundIPv4);
		if (!ReplySocket) { return false; }
	}
	Socket = HALLAN::OpenSocket(HALLAN::DiscoveryPort);
	if (!Socket) { return false; }
	const auto Group = HALLAN::Group();
	if (BoundIPv4)
	{
		auto Interface = HALLAN::System()->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Interface->SetIp(BoundIPv4);
		Socket->JoinMulticastGroup(*Group, *Interface);
	}
	else
	{
		bool bJoined = false;
		for (const auto& Address : HALLAN::LocalInterfaces())
		{
			bJoined |= Socket->JoinMulticastGroup(*Group, *Address);
		}
		if (!bJoined) { Socket->JoinMulticastGroup(*Group); }
	}
	// Limited broadcast queries are also received by this wildcard-bound socket.
	return true;
}

void FHALLANRoomBeacon::Answer(const UHALRoomComponent& Room)
{
	const auto& Data = Room.GetData();
	auto* World = Room.GetWorld();
	auto* Driver = World ? World->GetNetDriver() : nullptr;
	const bool bJoinable = Driver && Data.bPracticeRoom && Data.FlowId.IsValid() && Data.Host && Room.CanAdmitPlayer();
	const FString Prefix = HALLAN::Prefix();
	HALLAN::Receive(*Socket, [&](const FString& Query, const FInternetAddr& Sender)
	{
		FGuid Nonce;
		if (!bJoinable || Query.Len() != Prefix.Len() + 32 || !Query.StartsWith(Prefix, ESearchCase::CaseSensitive)
			|| !FGuid::ParseExact(Query.Right(32), EGuidFormats::Digits, Nonce) || !Nonce.IsValid()) { return; }
		uint32 IP;
		int32 Port;
		if (!HALLAN::GameListener(Driver, IP, Port) || IP != BoundIPv4) { return; }
		FString Name = Data.Host->GetPlayerName().Left(32).Replace(TEXT("|"), TEXT(" "));
		for (TCHAR& C : Name) { if (FChar::IsControl(C)) { C = ' '; } }
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty()) { Name = TEXT("Host"); }
		HALLAN::Send(ReplySocket ? *ReplySocket : *Socket, Sender, FString::Printf(TEXT("%s|%s|%d|%d|%d|%s"), *Query, *Data.FlowId.ToString(),
			Port, Room.GetOccupiedSeatCount(), Data.Rules.MaximumPlayers(), *Name));
	});
}

bool FHALLANRoomSearch::Start()
{
	Socket = HALLAN::OpenSocket(0);
	if (!Socket) { return false; }
	Interfaces = HALLAN::LocalInterfaces();
	Socket->SetMulticastTtl(1);
	Socket->SetMulticastLoopback(true);
	Socket->SetBroadcast(true);
	Query = HALLAN::Prefix() + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Deadline = FPlatformTime::Seconds() + HALLAN::SearchSeconds;
	SendQuery();
	return true;
}

void FHALLANRoomSearch::SendQuery()
{
	auto Group = HALLAN::Group();
	bool bSent = false;
	for (const auto& Address : Interfaces)
	{
		if (Socket->SetMulticastInterface(*Address)) { bSent |= HALLAN::Send(*Socket, *Group, Query); }
	}
	if (!bSent) { HALLAN::Send(*Socket, *Group, Query); }
	auto Broadcast = HALLAN::System()->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Broadcast->SetBroadcastAddress();
	Broadcast->SetPort(HALLAN::DiscoveryPort);
	HALLAN::Send(*Socket, *Broadcast, Query);
	NextQuery = FPlatformTime::Seconds() + HALLAN::RetrySeconds;
}

bool FHALLANRoomSearch::Poll(TArray<FHALLANRoom>& Results)
{
	const FString Prefix = Query + TEXT("|");
	HALLAN::Receive(*Socket, [&](const FString& Reply, const FInternetAddr& Sender)
	{
		if (!Reply.StartsWith(Prefix, ESearchCase::CaseSensitive)) { return; }
		TArray<FString> Parts;
		Reply.Mid(Prefix.Len()).ParseIntoArray(Parts, TEXT("|"), false);
		FHALLANRoom Room;
		if (Parts.Num() != 5 || !FGuid::ParseExact(Parts[0], EGuidFormats::Digits, Room.Id) || !Room.Id.IsValid()
			|| !HALLAN::ReadNumber(Parts[1], MAX_uint16, Room.Port) || !HALLAN::ReadNumber(Parts[2], 4, Room.Occupied)
			|| !HALLAN::ReadNumber(Parts[3], 4, Room.Capacity) || Room.Occupied >= Room.Capacity
			|| Parts[4].IsEmpty() || Parts[4].Len() > 32 || (Rooms.Num() >= 64 && !Rooms.Contains(Room.Id))) { return; }
		Room.Address = Sender.ToString(false);
		Room.HostName = MoveTemp(Parts[4]);
		Rooms.Add(Room.Id, MoveTemp(Room));
	});
	const double Now = FPlatformTime::Seconds();
	if (Now < Deadline)
	{
		if (Now >= NextQuery) { SendQuery(); }
		return false;
	}
	Rooms.GenerateValueArray(Results);
	Results.Sort([](const auto& A, const auto& B)
	{
		const int32 Order = A.HostName.Compare(B.HostName);
		return Order != 0 ? Order < 0 : A.Id < B.Id;
	});
	return true;
}
