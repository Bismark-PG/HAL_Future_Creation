#pragma once

#include "HALGameFlowWidgets.h"
#include "HALMatchFinishWidget.generated.h"

class AHALChampionStudio;
class UButton;
class UFont;
class USoundBase;
class UMaterialInstanceDynamic;
struct FStreamableHandle;

/** The finish banner and final standings share a single, local presentation clock. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API UHALMatchFinishWidget : public UHALGameFlowScreenWidget
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, Category="Broadcast|Art") TObjectPtr<UFont> HeadlineFont;
	UPROPERTY(EditDefaultsOnly, Category="Broadcast|Art") TObjectPtr<UFont> LabelFont;
	UPROPERTY(EditDefaultsOnly, Category="Broadcast|Art") TObjectPtr<UFont> JapaneseFont;
	UPROPERTY(EditDefaultsOnly, Category="Broadcast|Art") TObjectPtr<class UMaterialInterface> PortraitMaterial;
	UPROPERTY(EditDefaultsOnly, Category="Broadcast|Sound") TObjectPtr<USoundBase> Whistle;
	UPROPERTY(EditDefaultsOnly, Category="Broadcast|Champion", meta=(Units="deg/s",ClampMin="0",ClampMax="30")) float TurntableDegreesPerSecond=8.f;
	static constexpr float HUDFadeSeconds=.24f;
	static constexpr float BannerAt=.66f;
	static constexpr float ChampionAt=1.32f;
	static constexpr float StandingsAt=1.83f;
	static constexpr float ControlsAt=2.08f;
	static FString DriverLabel(const FHALRoundParticipant& Driver);
	float Elapsed() const;
	bool IsChampionModelVisible() const { return bPortraitReady; }
	/** Bound only by the standalone rehearsal. An ordinary match uses the room's return action. */
	FSimpleDelegate OnExitPreview;
	virtual UWidget* GetDefaultFocusTarget_Implementation() const override;
protected:
	virtual bool UsesPanelPresentation() const override { return false; }
	virtual void OnRoomViewApplied(const FHALRoomView& View) override;
	virtual void OnScreenActiveChanged(bool bActive) override;
	virtual void NativeTick(const FGeometry& Geography,float Delta) override;
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual int32 NativePaint(const FPaintArgs& Args,const FGeometry& Geometry,const FSlateRect& Cull,FSlateWindowElementList& Out,
		int32 Layer,const FWidgetStyle& Style,bool bEnabled) const override;
private:
	void LoadLineup(const FHALRoomView& View);
	void PrepareStudio();
	void ReleaseLineup();
	UFUNCTION() void ReturnPressed();
	UPROPERTY(Transient) TObjectPtr<UButton> ReturnControl;
	UPROPERTY(Transient) TObjectPtr<AHALChampionStudio> Studio;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Portrait;
	UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> Icons;
	TSharedPtr<FStreamableHandle> Assets;
	TWeakObjectPtr<UHALVehicleCatalog> Catalog;
	int64 Round=INDEX_NONE, SoundRound=INDEX_NONE;
	double LastCapture=-1., SampleReal=0., SampleAge=0.;
	bool bWhistled=false, bCheered=false, bPortraitReady=false;
};
