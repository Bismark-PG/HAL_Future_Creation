// Copyright Epic Games, Inc. All Rights Reserved.

#include "HALNetworkGameInstance.h"
#include "HALMusic.h"

#include "Blueprint/UserWidget.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HALMatchLobbyWidget.h"
#include "HALNetworkMenuWidget.h"
#include "HALPracticeRoomWidget.h"
#include "HALArcadeEntryWidget.h"
#include "HALLANRoomDiscovery.h"
#include "HALFrontEndConfig.h"
#include "HALPlayerController.h"
#include "HALPlayerState.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "HALPracticeRoomGameMode.h"
#include "GameFramework/WorldSettings.h"
#include "TimerManager.h"
#include "Containers/Ticker.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALNetworkMenu, Log, All);

void UHALNetworkGameInstance::Init()
{
	Super::Init();
	RegisterTravelLoadingMovie();
	FCoreUObjectDelegates::PreLoadMapWithContext.AddUObject(this,&ThisClass::PrepareLoadingBeforeMap);
	if (GEngine)
	{
		GEngine->OnNetworkFailure().AddUObject(this, &UHALNetworkGameInstance::OnNetworkFailure);
		GEngine->OnTravelFailure().AddUObject(this, &UHALNetworkGameInstance::OnTravelFailure);
	}
}

void UHALNetworkGameInstance::Shutdown()
{
	FTSTicker::GetCoreTicker().RemoveTicker(LoadingStartupTicker); LoadingStartupTicker.Reset();
	FCoreUObjectDelegates::PreLoadMapWithContext.RemoveAll(this);
	ResetMatchResources();
	bReturnToEntryLoadingPending = false;
	FinishConnection(); EndTravelPresentation();
	UnregisterTravelLoadingMovie();
	if (GEngine)
	{
		GEngine->OnNetworkFailure().RemoveAll(this);
		GEngine->OnTravelFailure().RemoveAll(this);
	}
	ReplaceVisibleWidget(nullptr);
	PreparedLoadingSlate.Reset(); PreparedLoadingWidget=nullptr;
	LoadingTextAtlas.Reset(); LoadingTextAtlasTexture=nullptr;
	Super::Shutdown();
}

void UHALNetworkGameInstance::LoadComplete(const float LoadTime, const FString& MapName)
{
	Super::LoadComplete(LoadTime, MapName);
	if (!EntryMapPath.IsEmpty() && MapName.EndsWith(FPackageName::GetShortName(EntryMapPath)))
	{
		ResetMatchResources();
		bPracticeRoomActive = false; bReturningToEntry = false; bReturnToEntryLoadingPending = false;
		PracticeMapPath.Reset();
		PendingRoundTravel={};
		ShowEntryMenu();
	}
}

bool UHALNetworkGameInstance::HostMatch()
{
	if (bConnecting || bReturningToEntry || bPracticeRoomActive) { return false; }
	if (!EnsureLoadingPresentationReady())
	{
		PendingRoomNotice = bLoadingPresentationFailed ? EHALRoomNotice::LoadFailed : EHALRoomNotice::Preparing;
		return false;
	}
	if (!GetWorld() || MatchMapPath.IsEmpty() || !FPackageName::DoesPackageExist(MatchMapPath))
	{
		PendingRoomNotice = EHALRoomNotice::CreateFailed;
		SetConnectionMessage(TEXT("Match map is not configured."));
		return false;
	}
	PendingRoomNotice = EHALRoomNotice::None;
	SetConnectionMessage(TEXT("Opening Listen Server..."));
	bConnecting=true; BeginTravelPresentationWithClass(EntryToRoomLoadingClass,true);
	// Allow the local feedback to be presented before the blocking map open.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,[this](float)
	{ if (bConnecting) { GEngine->CancelPending(GetWorld()); UGameplayStatics::OpenLevel(this,FName(*MatchMapPath),true,TEXT("listen")); } return false; }),.1f);
	return true;
}

bool UHALNetworkGameInstance::JoinMatch(const FString& HostIPv4)
{
	return JoinRoomEndpoint(HostIPv4, MatchPort);
}

bool UHALNetworkGameInstance::JoinRoomEndpoint(const FString& HostIPv4, const uint16 Port)
{
	FHALLANRoom Target;
	Target.Address = HostIPv4;
	Target.Port = Port;
	return JoinFromRoomBrowser(Target, {});
}

bool UHALNetworkGameInstance::JoinFromRoomBrowser(const FHALLANRoom& Target, const TArray<FHALLANRoom>& Rooms)
{
	if (bConnecting || bReturningToEntry || bPracticeRoomActive) { return false; }
	FIPv4Address Address;
	const FString Host = Target.Address.TrimStartAndEnd();
	const int32 Port = Target.Port;
	TArray<FString> Octets;
	Host.ParseIntoArray(Octets, TEXT("."), false);
	const bool bNumeric = Octets.Num() == 4 && !Octets.ContainsByPredicate([](const FString& Part)
	{
		if (Part.IsEmpty() || Part.Len() > 3) { return true; }
		for (TCHAR C : Part) { if (C < '0' || C > '9') { return true; } }
		return false;
	});
	if (Port <= 0 || Port > MAX_uint16 || !bNumeric || !FIPv4Address::Parse(Host, Address))
	{
		SetConnectionMessage(TEXT("Enter a numeric host IPv4 address, such as 192.168.1.10."));
		return false;
	}

	APlayerController* LocalController = GetFirstLocalPlayerController();
	if (!LocalController || !LocalController->IsLocalController())
	{
		SetConnectionMessage(TEXT("No local player is available to join the match."));
		return false;
	}
	if (!EnsureLoadingPresentationReady()) { return false; }

	PendingRoomNotice = EHALRoomNotice::None;
	SetConnectionMessage(FString::Printf(TEXT("Connecting to %s:%d..."), *Address.ToString(), Port));
	LastHostAddress=Address.ToString(); bConnecting=true;
	const float Timeout=GetFrontEndConfig()->ConnectionTimeoutSeconds;
	const double Deadline=FPlatformTime::Seconds()+(FMath::IsFinite(Timeout)?FMath::Clamp(Timeout,5.f,120.f):30.f);
	ConnectionTicker=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,[this,Deadline](float)
	{
		if (!bConnecting) { return false; }
		if (FPlatformTime::Seconds()<Deadline) { return true; }
		ReturnToEntry(FText::FromString(TEXT("Could not reach the room. Check the host address and try again."))); return false;
	}),.25f);
	// All join paths capture value data before travel can tear down the current widget.
	BrowserJoinAttempt = MakeShared<FHALLANJoinAttempt>();
	BrowserJoinAttempt->Rooms = Rooms;
	BrowserJoinAttempt->Target = Target;
	BrowserJoinAttempt->Target.Address = LastHostAddress;
	LocalController->ClientTravel(FString::Printf(TEXT("%s:%d"), *LastHostAddress, Port), TRAVEL_Absolute);
	return true;
}

void UHALNetworkGameInstance::ShowMatchLobby(APlayerController* LocalController)
{
	// Map-authored GameMode metadata is available before the first room replication on a joining client.
	// Keep the old lobby and its configured references for legacy test maps only.
	const auto* World=LocalController?LocalController->GetWorld():nullptr;
	const auto* Settings=World?World->GetWorldSettings():nullptr;
	const auto* State=World?World->GetGameState<AHALMatchGameState>():nullptr;
	if (bPracticeRoomActive || (Settings && Settings->DefaultGameMode && Settings->DefaultGameMode->IsChildOf(AHALPracticeRoomGameMode::StaticClass()))
		|| (State && State->GetRoom()->GetData().bPracticeRoom)) { return; }
	if (!LocalController || !LocalController->IsLocalController() || !LocalController->GetLocalPlayer() || !MatchLobbyWidgetClass)
	{
		return;
	}
	if (UHALMatchLobbyWidget* Lobby = CreateWidget<UHALMatchLobbyWidget>(LocalController, MatchLobbyWidgetClass))
	{
		BrowserJoinAttempt.Reset();
		FinishConnection(); RequestFinishTravelPresentation();
		ReplaceVisibleWidget(Lobby);
	}
}

namespace
{
	UClass* ValidScreenOrFallback(UClass* Configured,UClass* RequiredBase,UClass* Fallback=nullptr)
	{ return Configured && Configured->IsChildOf(RequiredBase) && !Configured->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists)?Configured:(Fallback?Fallback:RequiredBase); }
}
UClass* UHALNetworkGameInstance::ResolveEntryScreen() const
{ return ValidScreenOrFallback(EntryScreenClass.Get(),UHALArcadeEntryWidget::StaticClass()); }
UClass* UHALNetworkGameInstance::ResolveRoomScreen(APlayerController* LocalController) const
{
	const auto* PC=Cast<AHALPlayerController>(LocalController); const auto* PS=PC?PC->GetPlayerState<AHALPlayerState>():nullptr;
	const auto* State=PC && PC->GetWorld()?PC->GetWorld()->GetGameState<AHALMatchGameState>():nullptr;
	const bool Paused=PC && PS && State && PC->WantsRoomMenu() && PS->GetRoomData().Phase==EHALRoomPlayerPhase::Ready
		&& (State->GetRoom()->GetData().Phase==EHALRoomPhase::Open || State->GetRoom()->GetData().Phase==EHALRoomPhase::Playing);
	UClass* Native=UHALPracticeRoomWidget::StaticClass();
	UClass* RoomClass=ValidScreenOrFallback(RoomScreenClass.Get(),Native);
	return Paused && PauseScreenClass?ValidScreenOrFallback(PauseScreenClass.Get(),Native,RoomClass):RoomClass;
}
void UHALNetworkGameInstance::ShowEntryMenu()
{
	if (auto* Music = GetSubsystem<UHALMusicPlayer>()) { Music->ShowTitle(); }
	APlayerController* LocalController = GetFirstLocalPlayerController();
	if (!LocalController || !LocalController->IsLocalController() || !LocalController->GetLocalPlayer())
	{
		UE_LOG(LogHALNetworkMenu, Warning, TEXT("Entry menu unavailable: local player is not attached."));
		return;
	}
	UClass* EntryClass=ResolveEntryScreen();
	if (auto* Menu = CreateWidget<UHALArcadeEntryWidget>(LocalController, EntryClass))
	{
		FinishConnection(); RequestFinishTravelPresentation();
		Menu->SetIsFocusable(true);
		ReplaceVisibleWidget(Menu);
		LocalController->bShowMouseCursor = true;
		FInputModeUIOnly InputMode;
		if (!BrowserJoinAttempt) { InputMode.SetWidgetToFocus(Menu->TakeWidget()); }
		LocalController->SetInputMode(InputMode);
		if (BrowserJoinAttempt)
		{
			Menu->RestoreRoomBrowser(*BrowserJoinAttempt);
			BrowserJoinAttempt.Reset();
		}
	}
}
void UHALNetworkGameInstance::ShowPracticeRoom(APlayerController* PC)
{
	if (bReturningToEntry || bReturnToEntryLoadingPending || !GetWorld() || GetWorld()->bIsTearingDown || !PC || PC->IsActorBeingDestroyed() || !PC->IsLocalController() || !PC->GetLocalPlayer()) { return; }
	if (!EnsureLoadingPresentationReady()) { return; }
	bPracticeRoomActive = true;
	BrowserJoinAttempt.Reset();
	if (const auto* State=PC->GetWorld()->GetGameState<AHALMatchGameState>(); State && State->GetRoom()->GetData().Phase==EHALRoomPhase::Open)
	{ PracticeMapPath=UWorld::RemovePIEPrefix(PC->GetWorld()->GetOutermost()->GetName()); }
	FinishConnection();
	if (!bMatchResourcesActive || bMatchResourcesReady) { RequestFinishTravelPresentation(); }
	UClass* Desired=ResolveRoomScreen(PC);
	if (!VisibleWidget || VisibleWidget->GetClass()!=Desired || VisibleWidget->GetWorld()!=PC->GetWorld() || VisibleWidget->GetOwningPlayer()!=PC)
	{ ReplaceVisibleWidget(CreateWidget<UHALPracticeRoomWidget>(PC,Desired)); }
	else if (!VisibleWidget->IsInViewport())
	{
		// Seamless travel may remove the viewport slot while retaining this local widget/controller.
		VisibleWidget->AddToViewport();
		UE_LOG(LogHALNetworkMenu,Display,TEXT("Reattached Room widget after travel: %s Mounted=%d"),*GetNameSafe(VisibleWidget),VisibleWidget->IsInViewport());
	}
	if (auto* Screen=Cast<UHALPracticeRoomWidget>(VisibleWidget)) { Screen->RefreshFromRoomState(); }
}
bool UHALNetworkGameInstance::RoomOwnsMatchHUD(const APlayerController* PC) const
{
	const auto* Screen=Cast<UHALPracticeRoomWidget>(VisibleWidget);
	return PC && Screen && Screen->GetWorld()==PC->GetWorld() && Screen->GetOwningPlayer()==PC && Screen->ManagesMatchHUD();
}
void UHALNetworkGameInstance::ReturnToEntry(const FText& Reason, EHALRoomNotice Notice)
{
	if (bReturningToEntry || !GetWorld()) { return; }
	// A failed join restores the browser with its own message and retry action.
	PendingRoomNotice = (BrowserJoinAttempt || Reason.IsEmpty()) ? EHALRoomNotice::None : Notice;
	SetConnectionMessage(Reason.ToString()); bReturningToEntry = true; bReturnToEntryLoadingPending = false;
	ResetMatchResources();
	const bool bHasReturnLoading = RoomToEntryLoadingClass && !RoomToEntryLoadingClass->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists);
	const bool bAlreadyShowingReturnLoading = bHasReturnLoading && TravelOverlay && TravelLoadingWidget && TravelLoadingWidget->GetClass() == RoomToEntryLoadingClass;
	FinishConnection();
	if (!bAlreadyShowingReturnLoading) { EndTravelPresentation(); }
	bPracticeRoomActive=false;
	PracticeMapPath.Reset();
	PendingRoundTravel={};
	ReplaceVisibleWidget(nullptr);
	if (bHasReturnLoading && !bAlreadyShowingReturnLoading) { BeginTravelPresentationWithClass(RoomToEntryLoadingClass,false); }
	// Defer out of network failure / RPC callbacks; OpenLevel closes the old NetDriver.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,[this](float)
	{ OpenEntryAfterDisconnect(); return false; }), (bHasReturnLoading && !bAlreadyShowingReturnLoading) ? .1f : 0.f);
}
bool UHALNetworkGameInstance::TakeRoundTravel(const FString& Map, FHALRoundTravel& Out)
{
	if (!PendingRoundTravel.IsValid() || PendingRoundTravel.Destination!=Map) { return false; }
	Out=PendingRoundTravel; PendingRoundTravel={}; return true;
}
void UHALNetworkGameInstance::OpenEntryAfterDisconnect()
{
	// On network loss the engine may already have opened the entry map with ?closed.
	// LoadComplete clears this flag. Reopening would discard the restored menu and its feedback.
	if (!bReturningToEntry) { return; }
	// A cancelled Join can still have a PendingNetGame. A local LoadMap must not inherit it as client state.
	if (GEngine && GetWorld()) { GEngine->CancelPending(GetWorld()); }
	if (!EntryMapPath.IsEmpty()) { UGameplayStatics::OpenLevel(this,FName(*EntryMapPath),true); }
}

void UHALNetworkGameInstance::ReplaceVisibleWidget(UUserWidget* NewWidget)
{
	if (VisibleWidget)
	{
		VisibleWidget->RemoveFromParent();
	}
	VisibleWidget = NewWidget;
	if (VisibleWidget)
	{
		VisibleWidget->AddToViewport();
	}
}

void UHALNetworkGameInstance::SetConnectionMessage(const FString& Message)
{
	ConnectionMessage = FText::FromString(Message);
	UE_LOG(LogHALNetworkMenu, Display, TEXT("%s"), *Message);
}

void UHALNetworkGameInstance::OnNetworkFailure(UWorld* World, UNetDriver*, const ENetworkFailure::Type FailureType, const FString& ErrorString)
{
	if (bReturningToEntry) { return; }
	if (World && World->GetGameInstance() != this)
	{
		return;
	}
	const FString Reason = !ErrorString.IsEmpty() ? ErrorString
		: FString::Printf(TEXT("Network connection failed (%s)."), ENetworkFailure::ToString(FailureType));
	if (bPracticeRoomActive || bConnecting)
	{
		ReturnToEntry(FText::FromString(Reason), bConnecting ? EHALRoomNotice::CreateFailed : EHALRoomNotice::Disconnected);
	}
	else { SetConnectionMessage(Reason); }
}

void UHALNetworkGameInstance::OnTravelFailure(UWorld* World, const ETravelFailure::Type FailureType, const FString& ErrorString)
{
	if (bReturningToEntry) { return; }
	if (World && World->GetGameInstance() != this)
	{
		return;
	}
	const FString Reason = !ErrorString.IsEmpty() ? ErrorString
		: FString::Printf(TEXT("Could not open the destination (%s)."), ETravelFailure::ToString(FailureType));
	if (bPracticeRoomActive || bConnecting)
	{
		ReturnToEntry(FText::FromString(Reason), bConnecting ? EHALRoomNotice::CreateFailed : EHALRoomNotice::LoadFailed);
	}
	else { SetConnectionMessage(Reason); }
}
