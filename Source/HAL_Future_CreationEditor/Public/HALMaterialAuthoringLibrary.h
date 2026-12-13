#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "HALMaterialAuthoringLibrary.generated.h"

class UMaterial;

/** Narrow Editor scripting support for material input flags protected from Python reflection. */
UCLASS()
class HAL_FUTURE_CREATIONEDITOR_API UHALMaterialAuthoringLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** Enable an existing opacity connection. The caller recompiles and saves the material. */
	UFUNCTION(BlueprintCallable, Category="HAL|Material Authoring")
	static bool EnableConnectedOpacity(UMaterial* Material);
};
