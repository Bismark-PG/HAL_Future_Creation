#pragma once

#if WITH_EDITOR
#include "../HALCameraConfig.h"
#include "../Tuning/HALTuningAssetWriter.h"
#include "UObject/StrongObjectPtr.h"

struct FHALCameraField
{
	const TCHAR* Group;
	const TCHAR* Label;
	double Min, Max, Step;
	double (*Read)(const UHALCameraConfig&);
	void (*Write)(UHALCameraConfig&, double);
};

class FHALCameraTuningSession
{
public:
	explicit FHALCameraTuningSession(UHALCameraConfig* InSource);
	static TConstArrayView<FHALCameraField> Fields();
	static UHALCameraConfig* ProfileFor(const class APlayerController* Controller);
	UHALCameraConfig& Source() const { return *Asset; }
	UHALCameraConfig& Trial() const { return *Draft; }
	bool HasEdits() const;
	void Discard();
	bool Save(FString& Message);
private:
	TStrongObjectPtr<UHALCameraConfig> Asset, Baseline, Draft;
	FHALTuningAssetWriter Writer;
};
#endif
