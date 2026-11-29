#pragma once
#if WITH_EDITOR
#include "CoreMinimal.h"
#include "Misc/SecureHash.h"

/** Version stamp and recoverable, cross-process package replacement for the in-game tuning panels. */
class FHALTuningAssetWriter
{
public:
	explicit FHALTuningAssetWriter(UObject& Asset);
	bool Save(UObject& Asset, TFunctionRef<void()> Apply, TFunctionRef<void()> Rollback, FString& Message);
private:
	FString Filename;
	FMD5Hash Fingerprint;
};
#endif
