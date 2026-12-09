#pragma once

#include "Commandlets/Commandlet.h"
#include "HALBuildMapLoadingTextCommandlet.generated.h"

/** Creates new MAP outline/progress textures and a UI material from a saved font reference. Never edits the WBP. */
UCLASS()
class UHALBuildMapLoadingTextCommandlet : public UCommandlet
{
	GENERATED_BODY()
public:
	UHALBuildMapLoadingTextCommandlet();
	virtual int32 Main(const FString& Params) override;
	/** Same recipe for an initialized Editor/Slate session, including headless Python authoring. */
	UFUNCTION(BlueprintCallable, Category="Map Loading|Authoring")
	bool BuildAssets(const FString& WidgetAsset,const FString& DestinationFolder,const FString& SourceDirectory);
};
