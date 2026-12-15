#pragma once
#include "CoreMinimal.h"
#include "HALMenuWidgetBase.h"
#include "HALFrontEndViewTypes.h"
#include "HALPracticeRoomWidget.generated.h"

/** Native greybox controls. Only submits local Controller intents; no spawning or gameplay state. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API UHALPracticeRoomWidget : public UHALMenuWidgetBase
{
	GENERATED_BODY()
public:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void BackMenu() override;
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply NativeOnAnalogValueChanged(const FGeometry& Geometry, const FAnalogInputEvent& Event) override;
	virtual FReply NativeOnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual bool HorizontalMenu(int32 Direction) override;
	/** GameInstance calls this on replicated room changes; the timer still handles late assets/input binding. */
	void RefreshFromRoomState();
	FText DrivingOptionLabel() const;
	UFUNCTION() void ToggleDrivingOption();
	UFUNCTION(BlueprintPure, Category="UI|Room") FHALRoomView GetRoomView() const;
	UFUNCTION(BlueprintPure, Category="UI|Room") static FHALRoomPresentation ResolvePresentation(const FHALRoomView& View);
	/** Register existing Designer children once in Construct. Re-registering the same child is idempotent. */
	UFUNCTION(BlueprintCallable, Category="UI|Room") bool RegisterRoomScreen(EHALRoomScreen Screen, UUserWidget* Child);
	UFUNCTION(BlueprintCallable, Category="UI|Room") bool RegisterLocalMenu(UUserWidget* Child);
	bool ManagesMatchHUD() const;
	UFUNCTION(BlueprintCallable, Category="UI|Room") void SelectVehicleById(FName VehicleId);
	UFUNCTION(BlueprintCallable, Category="UI|Room") void CycleVehicle(int32 Direction);
	UFUNCTION(BlueprintCallable, Category="UI|Room") void ConfirmSelection();
	UFUNCTION(BlueprintCallable, Category="UI|Room") void CancelSelection();
	UFUNCTION(BlueprintCallable, Category="UI|Room") void StartRoomMatch();
	UFUNCTION(BlueprintCallable, Category="UI|Room") void ResumeDriving();
	UFUNCTION(BlueprintCallable, Category="UI|Room") void LeaveCurrentRoom();
	UFUNCTION(BlueprintCallable, Category="UI|Room") void ReturnToRoom();
	UFUNCTION(BlueprintCallable, Category="UI|Match") void CycleSpectator(int32 Direction);
	UFUNCTION(BlueprintNativeEvent, Category="UI|Room") void ReceiveRoomView(const FHALRoomView& View);
	virtual void ReceiveRoomView_Implementation(const FHALRoomView& View) {}
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bParentEnabled) const override;
private:
	friend struct FHALRoomScreenTestAccess;
	friend struct FHALPracticeMenuTestAccess;
	bool IsRoomChild(const UUserWidget* Child) const;
	void ApplyRoomPresentation(const FHALRoomView& View);
	void DeliverRoomView(const FHALRoomView& View);
	void UpdateSelectionPresentation(const FHALRoomView& View);
	void UpdatePreviewStage(const struct FHALVehicleCatalogEntry* Entry);
	void OnSkillDetailsVisibilityChanged(ESlateVisibility NewVisibility);
	void SetFullDetailPreviewMesh(class USkeletalMeshComponent* Mesh);
	void HideResultsSiblings();
	void RestoreResultsSiblings();
	void ClearRoomScreens();
	void RegisterDesignerScreens();
	void AddDrivingOptionToMenu();
	void ClearDrivingOptionBindings();
	bool CanChangeDrivingOption() const;
	void RefreshDrivingOption();
	void RefreshPracticeMenuPresentation(const FHALRoomView& View);
	void UpdatePracticeMenuOpenAnimation(const FHALRoomView& View);
	void StopPracticeMenuOpenAnimation();
	/** Optional local modal shown after vehicle selection and before submitting readiness. */
	UPROPERTY(EditDefaultsOnly, Category="UI|Room") TSubclassOf<class UHALDrivingModeSelectWidget> DrivingModeSelectClass;
	UPROPERTY(Transient) TObjectPtr<UHALDrivingModeSelectWidget> DrivingModeDialog;
	uint32 DialogSelectionRevision = 0;
	bool IsDrivingModeSelectionCurrent() const;
	void FinishDrivingModeSelection(TOptional<bool> Choice);
	void DismissDrivingModeDialog();
	UPROPERTY(Transient) TObjectPtr<class UButton> DrivingMenuResumeButton;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> DrivingOptionMenu;
	UPROPERTY(Transient) TObjectPtr<class UWidgetAnimation> PracticeMenuOpenAnimation;
	bool bPracticeMenuWasOpen = false;
	UPROPERTY(Transient) TObjectPtr<class UButton> DrivingOptionButton;
	UPROPERTY(Transient) TObjectPtr<class UHALMenuButtonWidget> DrivingOptionWidget;
	UPROPERTY(Transient) TObjectPtr<class UTextBlock> DrivingOptionText;
	UPROPERTY(Transient) TMap<EHALRoomScreen, TObjectPtr<UUserWidget>> RoomScreens;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> LocalMenuScreen;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> ActiveRoomScreen;
	UPROPERTY(Transient) TObjectPtr<class UTextBlock> SelectionSkillSummary;
	UPROPERTY(Transient) TObjectPtr<class UHALVehicleSkillDetailsWidget> SkillDetailsPopup;
	TWeakObjectPtr<class USkeletalMeshComponent> FullDetailPreviewMesh;
	/** Last displayed car, independent of other players' room updates. None hides the entrance lights. */
	FName StageVehicleId = NAME_None;
	UPROPERTY(Transient) TObjectPtr<class UHALGameFlowScreenWidget> MatchFlowScreen;
	UPROPERTY(Transient) TMap<TObjectPtr<UWidget>,ESlateVisibility> ResultsHiddenSiblings;
	FHALRoomPresentation Presentation;
	bool bPresentationApplied=false;
	void PublishRoomView();
	bool CanCancel() const;
	bool CanResume() const;
	bool CanReturnToRoom() const;
	void RefreshInput();
	/** UI ownership depends on lifecycle initialization, not a transient physics recovery. */
	bool ShouldUseMenuInput();
	void RefreshPresentation();
	FText VehicleText() const;
	FText DescriptionText() const;
	FText StatusText() const;
	FText MatchResultText() const;
	FText DrivingText() const;
	FText SeatText(int32 Seat) const;
	FSlateColor SeatColor(int32 Seat) const;
	bool CanSelect() const;
	bool CanConfirm() const;
	bool CanStart() const;
	bool MenuVisible() const;
	bool bInputModeKnown = false, bUsingMenu = false;
	bool bRefreshingView=false;
	bool bHasPublishedView=false;
	uint8 LastInputDiagnostic=MAX_uint8;
	UPROPERTY(Transient) FHALRoomView PublishedView;
	TWeakObjectPtr<APawn> InputAvatar;
	UPROPERTY(Transient) TObjectPtr<class UHALVehicleCatalog> LoadedCatalog;
	UPROPERTY(Transient) TObjectPtr<class UTexture2D> LoadedPreview;
	FSlateBrush PreviewBrush;
	FSoftObjectPath CatalogPath,ImagePath;
	TSharedPtr<struct FStreamableHandle> CatalogLoad,ImageLoad;
	FTimerHandle InputRefreshTimer;
};
