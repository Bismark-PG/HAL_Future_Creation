#include "HALRoomComponent.h"
#include "HALMusic.h"
#include "Engine/GameInstance.h"
#include "HALRoomConfig.h"
#include "HALMatchFeverDefinition.h"
#include "HALStageSparkFountain.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "HALPlayerIdentitySettings.h"
#include "HALMatchGameState.h"
#include "HALVehicleCatalog.h"
#include "HALPlayerController.h"
#include "HALPlayerState.h"
#include "HALRoundTravelTypes.h"
#include "HALAbilitySystemComponent.h"
#include "TestVehiclePawn.h"
#include "VehicleHealthComponent.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"

UHALRoomComponent::UHALRoomComponent() { PrimaryComponentTick.bCanEverTick = false; SetIsReplicatedByDefault(true); }
void UHALRoomComponent::BeginPlay()
{
	Super::BeginPlay();
	if (auto* Music = UGameInstance::GetSubsystem<UHALMusicPlayer>(GetWorld()->GetGameInstance())) { Music->FollowRoom(this); }
}
void UHALRoomComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (auto* Music = UGameInstance::GetSubsystem<UHALMusicPlayer>(GetWorld()->GetGameInstance())) { Music->LeaveRoom(this); }
	Super::EndPlay(Reason);
}
void UHALRoomComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{ Super::GetLifetimeReplicatedProps(OutLifetimeProps); DOREPLIFETIME(UHALRoomComponent,Data); }
const UHALMatchFeverDefinition* UHALRoomComponent::GetActiveFever() const
{
	return Data.Phase == EHALRoomPhase::Playing && Data.Match.IsFeverActive() ? Data.Match.FeverDefinition.Get() : nullptr;
}

void UHALRoomComponent::OnRep_Data()
{
	const auto* Fever = GetActiveFever();
	const int64 Round = Fever ? Data.Match.RoundId : INDEX_NONE;
	if (Round != ActiveFeverRound)
	{
		ActiveFeverRound = Round;
		OnFeverChanged.Broadcast(Fever);
		const auto* State = Cast<AHALMatchGameState>(GetOwner());
		if (Fever && State)
		{
			HALSound::Loop(GetOwner(),EHALMatchSound::CrowdLoop,1.f,1.f,true);
			AHALStageSparkFountain::Celebrate(GetWorld(),Data.Match.FeverStartedAt,AHALStageSparkFountain::ECue::Fever);
		}
		if (Fever && State && Fever->CrowdCheer && GetNetMode() != NM_DedicatedServer
			&& Data.Match.IsFeverBannerVisible(State->GetServerWorldTimeSeconds()))
		{
			UGameplayStatics::PlaySound2D(this, Fever->CrowdCheer);
		}
	}
	OnRoomChanged.Broadcast();
}
void UHALRoomComponent::Publish() { ++Data.Revision; OnRep_Data(); GetOwner()->ForceNetUpdate(); }
bool UHALRoomComponent::CanAdmitPlayer() const
{ return Data.Phase == EHALRoomPhase::Open && GetOccupiedSeatCount() < Data.Rules.MaximumPlayers(); }
EHALRoomResult UHALRoomComponent::Initialize(UHALRoomConfig* Config)
{
	if (!GetOwner()->HasAuthority()) { return EHALRoomResult::NotAuthority; }
	FString Error;
	if (IsEnabled() || !Config || !Config->Validate(Error) || GetNetMode() == NM_DedicatedServer)
	{ return EHALRoomResult::InvalidConfiguration; }
	ServerConfig = Config; Data.Rules = Config->Rules; Data.Phase = EHALRoomPhase::Open; Publish(); return EHALRoomResult::Accepted;
}
void UHALRoomComponent::EnablePracticeRoom()
{
	if (!GetOwner()->HasAuthority() || !ServerConfig || Data.Phase != EHALRoomPhase::Open) { return; }
	Data.bPracticeRoom = true; Data.Catalog = ServerConfig->Catalog; Data.FlowId=FGuid::NewGuid(); Publish();
}
void UHALRoomComponent::CloseForReturn()
{
	if (GetOwner()->HasAuthority() && IsEnabled() && Data.Phase != EHALRoomPhase::Returning)
	{ Data.Phase = EHALRoomPhase::Returning; Publish(); }
}
EHALRoomResult UHALRoomComponent::FailAvatar(AHALPlayerController* PC, uint32 Revision, EHALRoomResult Reason)
{
	if (!GetOwner()->HasAuthority()) { return EHALRoomResult::NotAuthority; }
	auto* PS = Member(PC); if (!PS) { return EHALRoomResult::NotMember; }
	auto P = PS->GetRoomData();
	if (Data.Phase != EHALRoomPhase::Open || P.Phase != EHALRoomPlayerPhase::PreparingAvatar) { return EHALRoomResult::WrongPhase; }
	if (P.SelectionRevision != Revision || Revision == MAX_uint32) { return EHALRoomResult::StaleSelection; }
	P.Phase = EHALRoomPlayerPhase::Selecting; P.ReadyAvatar = nullptr; P.AvatarResult = Reason;
	++P.SelectionRevision; PS->SetRoomData(P); Publish(); return Reason;
}
AHALPlayerState* UHALRoomComponent::Member(const AHALPlayerController* PC) const
{
	AHALPlayerState* PS = PC && PC->GetWorld() == GetWorld() ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
	return PS && !PS->IsActorBeingDestroyed() && PS->GetOwner() == PC && Data.Members.Contains(PS) ? PS : nullptr;
}
EHALRoomResult UHALRoomComponent::AddMember(AHALPlayerController* PC)
{
	if (!GetOwner()->HasAuthority()) { return EHALRoomResult::NotAuthority; }
	if (Member(PC)) { return EHALRoomResult::Accepted; }
	if (!CanAdmitPlayer()) { return Data.Phase == EHALRoomPhase::Open ? EHALRoomResult::Full : EHALRoomResult::WrongPhase; }
	auto* PS = PC && PC->GetWorld() == GetWorld() ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
	if (!PS || PS->GetOwner() != PC || PS->IsActorBeingDestroyed()) { return EHALRoomResult::NotMember; }
	if (!Data.Host && !PC->IsLocalController()) { return EHALRoomResult::NotHost; }
	bool Used[4] = {};
	for (const auto& Pending:PendingTravelSeats) { if (Pending.Value>=0 && Pending.Value<4) { Used[Pending.Value]=true; } }
	for (const auto& P : Data.Members) { if (P && P->GetRoomData().Seat >= 0 && P->GetRoomData().Seat < 4) { Used[P->GetRoomData().Seat] = true; } }
	int32 Seat = 0; while (Seat < 4 && Used[Seat]) { ++Seat; }
	if (Seat == 4) { return EHALRoomResult::Full; }
	FHALRoomPlayerData Player; Player.PlayerKey=FGuid::NewGuid(); Player.Seat = Seat; Player.Number = Seat+1; Player.Color = UHALPlayerIdentitySettings::SeatColor(Seat);
	Player.Phase = EHALRoomPlayerPhase::Selecting; Player.SelectionRevision = 1;
	// Seed the preview with the validated catalog order. Only confirmation creates a practice vehicle.
	if (Data.bPracticeRoom && ServerConfig && ServerConfig->Catalog && !ServerConfig->Catalog->Vehicles.IsEmpty())
	{
		Player.VehicleId = ServerConfig->Catalog->Vehicles[0].VehicleId;
	}
	PS->SetRoomData(Player); Data.Members.Add(PS); if (!Data.Host) { Data.Host = PS; }
	Publish(); return EHALRoomResult::Accepted;
}
void UHALRoomComponent::RemoveMember(AHALPlayerController* PC)
{
	if (!GetOwner()->HasAuthority()) { return; }
	// Cleanup must still remove the seat when PlayerState has already entered EndPlay.
	auto* PS = PC && PC->GetWorld() == GetWorld() ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
	if (!PS) { return; }
	const bool ReleasedPending=PendingTravelSeats.Remove(PS->GetRoomData().PlayerKey)>0;
	if (!Data.Members.Contains(PS)) { if (ReleasedPending) { Publish(); } return; }
	const bool SettledRound=Data.Match.bActive && (Data.Phase==EHALRoomPhase::Playing || Data.Phase==EHALRoomPhase::Results);
	if (PS == Data.Host || (Data.Phase != EHALRoomPhase::Open && !SettledRound)) { Data.Phase = EHALRoomPhase::Returning; }
	Data.Members.Remove(PS); if (!PS->IsActorBeingDestroyed()) { PS->SetRoomData({}); } Publish();
	// GF-3/4 own actual connection/map recovery. Never silently shrink a locked exhibition round.
}
bool UHALRoomComponent::AvatarReady(const AHALPlayerController* PC) const
{
	const auto* PS = Member(PC); const auto* Pawn = PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
	FString Error;
	UClass* Class = PS && ServerConfig && ServerConfig->Catalog ? ServerConfig->Catalog->Resolve(PS->GetRoomData().VehicleId,Error) : nullptr;
	const auto* ASC = PS ? PS->GetHALAbilitySystemComponent() : nullptr;
	const auto* Health = Pawn ? Pawn->FindComponentByClass<UVehicleHealthComponent>() : nullptr;
	return Class && Pawn && Pawn->GetClass() == Class && Pawn->GetController() == PC && Pawn->GetPlayerState() == PS
		&& Pawn->IsConfigurationValid() && ASC && Pawn->GetAbilitySystemComponent() == ASC
		&& ASC->GetOwnerActor() == PS && ASC->GetAvatarActor() == Pawn && ASC->IsHealthInitialized()
		&& ASC->IsCombatInitialized() && ASC->IsImpactInitialized() && PS->AreVehicleAbilitiesReady(Pawn)
		&& Health && Health->IsHealthReady() && Health->GetCurrentHP() > 0;
}
bool UHALRoomComponent::CanInitializeAvatar(const AHALPlayerController* PC, const APawn* Next) const
{
	const auto* PS = Member(PC); FString Error;
	if (!PS || !Next || Next->GetWorld() != GetWorld() || !ServerConfig || !ServerConfig->Catalog) { return false; }
	const auto& P = PS->GetRoomData();
	if (Data.Phase != EHALRoomPhase::Open && Data.Phase != EHALRoomPhase::Loading) { return false; }
	if (Data.Phase == EHALRoomPhase::Open && P.Phase != EHALRoomPlayerPhase::PreparingAvatar) { return false; }
	if (Data.Phase == EHALRoomPhase::Loading && !Data.LockedRoster.ContainsByPredicate([PS,&P](const FHALRoomRosterEntry& E)
	{ return E.Player == PS && E.VehicleId == P.VehicleId && E.SelectionRevision == P.SelectionRevision; })) { return false; }
	return Next->GetClass() == ServerConfig->Catalog->Resolve(P.VehicleId,Error);
}
void UHALRoomComponent::InvalidateAvatarForLifecycle(AHALPlayerController* PC)
{
	if (!GetOwner()->HasAuthority() || (Data.Phase != EHALRoomPhase::Open && Data.Phase != EHALRoomPhase::Loading)) { return; }
	auto* PS = Member(PC); if (!PS) { return; }
	auto Player = PS->GetRoomData();
	if (Player.Phase == EHALRoomPlayerPhase::PreparingAvatar && !Player.ReadyAvatar) { return; }
	Player.Phase = EHALRoomPlayerPhase::PreparingAvatar; Player.ReadyAvatar = nullptr; PS->SetRoomData(Player); Publish();
}
EHALRoomResult UHALRoomComponent::CompleteAvatar(AHALPlayerController* PC, uint32 Revision, uint32 ExpectedRound)
{
	if (!GetOwner()->HasAuthority()) { return EHALRoomResult::NotAuthority; }
	auto* PS = Member(PC); if (!PS) { return EHALRoomResult::NotMember; }
	auto Player = PS->GetRoomData();
	if ((Data.Phase != EHALRoomPhase::Open && Data.Phase != EHALRoomPhase::Loading) || Player.Phase != EHALRoomPlayerPhase::PreparingAvatar) { return EHALRoomResult::WrongPhase; }
	if (Data.Phase == EHALRoomPhase::Loading && (!ExpectedRound || ExpectedRound != Data.RoundId)) { return EHALRoomResult::StaleSelection; }
	if (Data.Phase == EHALRoomPhase::Loading && (PS->GetVehicleLifecycle().RoundId != ExpectedRound || PS->GetVehicleLifecycle().Avatar != PC->GetPawn())) { return EHALRoomResult::NotReady; }
	if (Player.SelectionRevision != Revision) { return EHALRoomResult::StaleSelection; }
	if (!AvatarReady(PC)) { return EHALRoomResult::NotReady; }
	Player.Phase = EHALRoomPlayerPhase::Ready; Player.ReadyAvatar = PC->GetPawn();
	if (ExpectedRound) { Player.LoadToken=FGuid::NewGuid(); Player.bClientLoaded=false; }
	PS->SetRoomData(Player); Publish(); return EHALRoomResult::Accepted;
}
void UHALRoomComponent::RestoreTravel(const FHALRoundTravel& T)
{
	if (!GetOwner()->HasAuthority() || !T.IsValid()) { return; }
	ServerConfig=T.Config; Data={}; Data.Rules=T.Config->Rules; Data.FlowId=T.FlowId; Data.RoundId=T.RoundId;
	Data.bPracticeRoom=true; Data.Catalog=T.Config->Catalog; Data.ExpectedPlayers=T.Players.Num(); Data.FlowMessage=T.Reason;
	PendingTravelSeats.Reset();
	for (const auto& P:T.Players) { PendingTravelSeats.Add(P.Identity.PlayerKey,P.Identity.Seat); }
	Data.Phase=T.bToPractice?EHALRoomPhase::Open:EHALRoomPhase::Loading; Publish();
	if (T.bToPractice) { Data.Match=T.PreviousMatch; Data.Match.bActive=false; Publish(); }
}
bool UHALRoomComponent::ImportTravelMember(AHALPlayerController* PC, const FHALTravelPlayer& T, FGuid Host)
{
	if (!GetOwner()->HasAuthority() || !PC || PC->GetWorld()!=GetWorld()) { return false; }
	auto* PS=PC->GetPlayerState<AHALPlayerState>();
	if (!PS || PS->GetRoomData().PlayerKey!=T.Identity.PlayerKey || !T.Identity.PlayerKey.IsValid()) { return false; }
	if (Data.Members.Contains(PS)) { return true; }
	for (const auto& M:Data.Members) { if (M && M->GetRoomData().Seat==T.Identity.Seat) { return false; } }
	auto P=T.Identity; P.ReadyAvatar=nullptr; P.LoadToken.Invalidate(); P.bClientLoaded=false;
	P.RoundLife=EHALRoundLife::None;
	P.Phase=Data.Phase==EHALRoomPhase::Open?EHALRoomPlayerPhase::Selecting:EHALRoomPlayerPhase::PreparingAvatar;
	if (P.Phase==EHALRoomPlayerPhase::Selecting) { ++P.SelectionRevision; }
	PS->RestoreTravelCounters(T.ChangeSerial,T.LifecycleRevision,T.PreviousRound); PS->SetRoomData(P);
	Data.Members.Add(PS); if (P.PlayerKey==Host) { Data.Host=PS; }
	PendingTravelSeats.Remove(P.PlayerKey);
	if (Data.Phase==EHALRoomPhase::Loading)
	{ FHALRoomRosterEntry R; R.Player=PS; R.Seat=P.Seat; R.VehicleId=P.VehicleId; R.SelectionRevision=P.SelectionRevision; Data.LockedRoster.Add(R); }
	Publish(); return true;
}
void UHALRoomComponent::PruneTravelReservations()
{
	if (!GetOwner()->HasAuthority() || PendingTravelSeats.IsEmpty()) { return; }
	TSet<FGuid> Present;
	for (auto It=GetWorld()->GetPlayerControllerIterator();It;++It)
	{
		const auto* PC=It->Get(); const auto* PS=PC?PC->GetPlayerState<AHALPlayerState>():nullptr;
		if (PC && !PC->IsActorBeingDestroyed() && PS && !PS->IsActorBeingDestroyed() && PS->GetOwner()==PC)
		{ Present.Add(PS->GetRoomData().PlayerKey); }
	}
	bool Changed=false;
	for (auto It=PendingTravelSeats.CreateIterator();It;++It)
	{ if (!Present.Contains(It.Key())) { It.RemoveCurrent(); Changed=true; } }
	if (Changed) { Publish(); }
}
EHALRoomResult UHALRoomComponent::AcknowledgeLoaded(AHALPlayerController* PC, FGuid Flow, uint32 Round, FGuid Token, APawn* Pawn)
{
	if (!GetOwner()->HasAuthority()) { return EHALRoomResult::NotAuthority; }
	auto* PS=Member(PC); if (!PS) { return EHALRoomResult::NotMember; }
	if (Data.Phase!=EHALRoomPhase::Loading || Data.FlowId!=Flow || Data.RoundId!=Round || !Round) { return EHALRoomResult::WrongPhase; }
	auto P=PS->GetRoomData();
	if (!Token.IsValid() || P.LoadToken!=Token || PC->GetPawn()!=Pawn || P.ReadyAvatar!=Pawn || !AvatarReady(PC)
		|| PS->GetVehicleLifecycle().RoundId!=Round || !PC->HasClientLoadedCurrentWorld()) { return EHALRoomResult::NotReady; }
	if (!P.bClientLoaded) { P.bClientLoaded=true; PS->SetRoomData(P); Publish(); }
	return EHALRoomResult::Accepted;
}
bool UHALRoomComponent::AllClientsLoaded() const
{
	if (Data.Phase!=EHALRoomPhase::Loading || Data.Members.Num()!=Data.ExpectedPlayers || !Data.Host) { return false; }
	for (const auto& P:Data.Members) { if (!P || !P->GetRoomData().bClientLoaded || !AvatarReady(Cast<AHALPlayerController>(P->GetOwner()))) { return false; } }
	return true;
}
void UHALRoomComponent::SetCountdown(double End)
{ if (GetOwner()->HasAuthority() && FMath::IsFinite(End) && End>=GetWorld()->GetTimeSeconds() && Data.Phase==EHALRoomPhase::Loading && AllClientsLoaded()) { Data.CountdownEndServerTime=End; AdvanceRound(Data.RoundId,EHALRoomPhase::Countdown); } }
EHALRoomResult UHALRoomComponent::CheckStart(const AHALPlayerController* PC) const
{
	if (!IsEnabled()) { return EHALRoomResult::Inactive; }
	if (Data.Phase != EHALRoomPhase::Open) { return EHALRoomResult::WrongPhase; }
	if (!Member(PC) || Member(PC) != Data.Host || !PC->IsLocalController()) { return EHALRoomResult::NotHost; }
	if (!PendingTravelSeats.IsEmpty() || Data.Members.Num() < Data.Rules.MinimumPlayers()) { return EHALRoomResult::NotReady; }
	for (const auto& PS : Data.Members)
	{
		const auto* P = PS ? Cast<AHALPlayerController>(PS->GetOwner()) : nullptr;
		if (!PS || PS->GetRoomData().Phase != EHALRoomPlayerPhase::Ready || !P
			|| PS->GetRoomData().ReadyAvatar != P->GetPawn() || !AvatarReady(P)) { return EHALRoomResult::NotReady; }
		// Reliable possession acknowledgement must arrive before its old World can be torn down.
		if (!P->IsLocalController() && P->GetNetConnection() && P->AcknowledgedPawn!=P->GetPawn()) { return EHALRoomResult::NotReady; }
	}
	return Data.RoundId == MAX_uint32 ? EHALRoomResult::InvalidRequest : EHALRoomResult::Accepted;
}
EHALRoomResult UHALRoomComponent::Request(AHALPlayerController* PC, EHALRoomAction Action, FName Id, uint32 Revision)
{
	if (!GetOwner()->HasAuthority()) { return EHALRoomResult::NotAuthority; }
	if (!IsEnabled()) { return EHALRoomResult::Inactive; }
	auto* PS = Member(PC); if (!PS) { return EHALRoomResult::NotMember; }
	if (Data.Phase != EHALRoomPhase::Open) { return EHALRoomResult::WrongPhase; }
	auto Player = PS->GetRoomData();
	if (Player.SelectionRevision != Revision) { return EHALRoomResult::StaleSelection; }
	if (Action != EHALRoomAction::SelectVehicle && !Id.IsNone()) { return EHALRoomResult::InvalidRequest; }
	FString Error;
	if (Action == EHALRoomAction::Start)
	{
		const auto Result = CheckStart(PC); if (Result != EHALRoomResult::Accepted) { return Result; }
		Data.LockedRoster.Reset();
		for (const auto& MemberPS : Data.Members)
		{
			const auto& M = MemberPS->GetRoomData(); FHALRoomRosterEntry E;
			E.Player = MemberPS; E.Seat = M.Seat; E.VehicleId = M.VehicleId; E.SelectionRevision = M.SelectionRevision; Data.LockedRoster.Add(E);
		}
		++Data.RoundId; Data.Phase = EHALRoomPhase::Locked; Publish(); return EHALRoomResult::Accepted;
	}
	if (Player.SelectionRevision == MAX_uint32) { return EHALRoomResult::InvalidRequest; }
	switch (Action)
	{
	case EHALRoomAction::SelectVehicle:
		if (Player.Phase != EHALRoomPlayerPhase::Selecting) { return EHALRoomResult::WrongPhase; }
		if (!ServerConfig || !ServerConfig->Catalog || !ServerConfig->Catalog->Resolve(Id,Error)) { return EHALRoomResult::InvalidVehicle; }
		if (Player.VehicleId == Id) { return EHALRoomResult::Accepted; }
		Player.VehicleId = Id; break;
	case EHALRoomAction::ConfirmVehicle:
		if (Player.Phase != EHALRoomPlayerPhase::Selecting) { return EHALRoomResult::WrongPhase; }
		if (!ServerConfig || !ServerConfig->Catalog || !ServerConfig->Catalog->Resolve(Player.VehicleId,Error)) { return EHALRoomResult::InvalidVehicle; }
		Player.Phase = EHALRoomPlayerPhase::PreparingAvatar; Player.ReadyAvatar = nullptr; Player.AvatarResult = EHALRoomResult::Accepted; break;
	case EHALRoomAction::CancelConfirmation:
		if (Player.Phase == EHALRoomPlayerPhase::Selecting) { return EHALRoomResult::Accepted; }
		Player.Phase = EHALRoomPlayerPhase::Selecting; Player.ReadyAvatar = nullptr; Player.AvatarResult = EHALRoomResult::Accepted; break;
	default: return EHALRoomResult::InvalidRequest;
	}
	++Player.SelectionRevision; PS->SetRoomData(Player); Publish(); return EHALRoomResult::Accepted;
}
EHALRoomResult UHALRoomComponent::AdvanceRound(uint32 ExpectedRound, EHALRoomPhase Next)
{
	if (!GetOwner()->HasAuthority()) { return EHALRoomResult::NotAuthority; }
	if (!ExpectedRound || ExpectedRound != Data.RoundId) { return EHALRoomResult::StaleSelection; }
	const bool bValid = (Data.Phase == EHALRoomPhase::Locked && Next == EHALRoomPhase::Loading)
		|| (Data.Phase == EHALRoomPhase::Loading && Next == EHALRoomPhase::Countdown)
		|| (Data.Phase == EHALRoomPhase::Countdown && Next == EHALRoomPhase::Playing)
		|| (Data.Phase == EHALRoomPhase::Playing && Next == EHALRoomPhase::Results && Data.Match.bComplete)
		|| (Data.Phase != EHALRoomPhase::Inactive && Next == EHALRoomPhase::Returning);
	if (!bValid) { return EHALRoomResult::WrongPhase; }
	Data.Phase = Next; Publish(); return EHALRoomResult::Accepted;
}
bool UHALRoomComponent::AllowsPlayerActions(const APawn* Pawn) const
{
	const auto* PS = Pawn ? Pawn->GetPlayerState<AHALPlayerState>() : nullptr;
	if (!PS || !Data.Members.Contains(PS) || !Pawn->GetController() || Pawn->GetController()->GetPawn() != Pawn
		|| PS->GetRoomData().Phase != EHALRoomPlayerPhase::Ready || PS->GetRoomData().ReadyAvatar != Pawn) { return false; }
	if (Data.Phase == EHALRoomPhase::Open) { return true; }
	if (Data.Match.bActive && (Data.Match.bComplete || PS->GetRoomData().RoundLife!=EHALRoundLife::Alive
		|| GetWorld()->GetGameState<AGameStateBase>()->GetServerWorldTimeSeconds()>=Data.Match.EndServerTime)) { return false; }
	return Data.Phase == EHALRoomPhase::Playing && Data.LockedRoster.ContainsByPredicate([PS](const FHALRoomRosterEntry& E)
	{ return E.Player == PS && E.VehicleId == PS->GetRoomData().VehicleId && E.SelectionRevision == PS->GetRoomData().SelectionRevision; });
}
bool UHALRoomComponent::SetMatchData(const FHALRoundMatchData& Match)
{
	if (!GetOwner()->HasAuthority() || !Data.bPracticeRoom || Match.RoundId!=Data.RoundId
		|| (Data.Phase!=EHALRoomPhase::Playing && Data.Phase!=EHALRoomPhase::Results)
		|| (Data.Match.bComplete && Data.Match.Reason!=EHALMatchEndReason::None)) { return false; }
	Data.Match=Match; Publish(); return true;
}
