#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "../HALNetworkGameInstance.h"
#include "Engine/World.h"
#include "HALWidgetExtensionTestWidgets.h"
struct FHALWidgetExtensionTestAccess
{
	static void Configure(UHALNetworkGameInstance* GI,bool Custom)
	{ GI->EntryScreenClass=Custom?UHALContractEntryWidget::StaticClass():nullptr;
		GI->RoomScreenClass=Custom?UHALContractSelectionWidget::StaticClass():nullptr;
		GI->PauseScreenClass=Custom?UHALContractPauseWidget::StaticClass():nullptr; }
	static UClass* Entry(UHALNetworkGameInstance* GI) { return GI->ResolveEntryScreen(); }
	static UClass* ReturnLoadingClass(const UHALNetworkGameInstance* GI) { return GI ? GI->RoomToEntryLoadingClass.Get() : nullptr; }
	static bool IsEntryWorld(UWorld* World)
	{
		const auto* GI=World->GetGameInstance<UHALNetworkGameInstance>();
		return GI && UWorld::RemovePIEPrefix(World->GetOutermost()->GetName())==GI->EntryMapPath;
	}
	static UClass* Room(UHALNetworkGameInstance* GI,APlayerController* PC) { return GI->ResolveRoomScreen(PC); }
	static void ShowEntry(UHALNetworkGameInstance* GI) { GI->ShowEntryMenu(); }
	static void ConfigureTravel(UHALNetworkGameInstance* GI,UClass* LoadingClass,const FString& PracticeMap)
	{ GI->MatchTravelLoadingClass=LoadingClass; GI->PracticeMapPath=PracticeMap; GI->bPracticeRoomActive=!PracticeMap.IsEmpty(); }
	static bool MatchTravel(UHALNetworkGameInstance* GI,const FString& Source,const FString& Destination,bool Seamless=true)
	{ return GI->IsMatchTravel(Source,Destination,Seamless); }
	static UUserWidget* TravelWidget(UHALNetworkGameInstance* GI) { return GI->TravelLoadingWidget; }
	static void SetTravelRoster(UHALNetworkGameInstance* GI,const TArray<FHALTravelRosterSlot>& Seats) { GI->TravelRosterSnapshot=Seats; }
	static UUserWidget* PreparedLoadingWidget(UHALNetworkGameInstance* GI) { return GI->PreparedLoadingWidget; }
	static UTextureRenderTarget2D* LoadingAtlas(UHALNetworkGameInstance* GI) { return GI->LoadingTextAtlasTexture; }
	static UTextureRenderTarget2D* TravelForeground(UHALNetworkGameInstance* GI) { return GI->TravelLoadingForeground; }
	static bool LoadingReady(UHALNetworkGameInstance* GI) { return GI->bLoadingPresentationReady; }
	static bool EnsureLoadingReady(UHALNetworkGameInstance* GI) { return GI->EnsureLoadingPresentationReady(); }
	static bool ContinuousLoading(UHALNetworkGameInstance* GI) { return GI->ContinuousLoadingSlate.IsValid(); }
	static double LoadingPhase(UHALNetworkGameInstance* GI) { return GI->GetContinuousLoadingPhase(); }
	static const FHALLoadingFrameTiming& LoadingFrameTiming(UHALNetworkGameInstance* GI) { return GI->LastLoadingFrameTiming; }
	static void EndTravel(UHALNetworkGameInstance* GI) { GI->EndTravelPresentation(); }
	static bool FinishTravel(UHALNetworkGameInstance* GI) { return GI->RequestFinishTravelPresentation(); }
	static void SetResourcesReady(UHALNetworkGameInstance* GI) { GI->bMatchResourcesActive=true; GI->bMatchResourcesReady=true; }
	static void ResetResources(UHALNetworkGameInstance* GI) { GI->ResetMatchResources(); }
	static void CollectResources(UHALNetworkGameInstance* GI,const TArray<UObject*>& Roots) { GI->CollectMatchResources(Roots); }
	static bool ResourcesActive(UHALNetworkGameInstance* GI) { return GI->bMatchResourcesActive; }
	static bool ResourcesReady(UHALNetworkGameInstance* GI) { return GI->bMatchResourcesReady; }
	static const FString& ResourceError(UHALNetworkGameInstance* GI) { return GI->MatchResourceError; }
	static const TArray<FSoftObjectPath>& ResourcePaths(UHALNetworkGameInstance* GI) { return GI->MatchResourcePaths; }
	static int32 ResidentCount(UHALNetworkGameInstance* GI) { return GI->MatchResidentTextures.Num(); }
	static bool HasResidentTexture(UHALNetworkGameInstance* GI,UTexture2D* Texture) { return GI->MatchResidentTextures.Contains(Texture); }
	static void StartResourceFixture(UHALNetworkGameInstance* GI,const TArray<FSoftObjectPath>& Paths)
	{
		GI->ResetMatchResources(); GI->bMatchResourcesActive=true;
		GI->MatchResourceMap=UWorld::RemovePIEPrefix(GI->GetWorld()->GetOutermost()->GetName());
		GI->bMatchRosterCollected=true; GI->bMatchWorldCollected=true;
		for (const auto& Path:Paths) { GI->AddMatchResourcePath(Path); }
	}
	static void SetResourceRoster(UHALNetworkGameInstance* GI,UObject* Catalog,const TArray<FName>& Vehicles)
	{ GI->bMatchRosterCollected=false; GI->MatchCatalogPath=FSoftObjectPath(Catalog); GI->MatchVehicleIds=Vehicles; GI->MatchResourceAssets.Add(Catalog); }
};
#endif
