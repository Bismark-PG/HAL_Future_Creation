#pragma once
#include "CoreMinimal.h"
#include "HALMenuWidgetBase.h"
#include "HALFrontEndViewTypes.h"
#include "HALArcadeEntryWidget.generated.h"

class UHALLANRoomBrowserWidget;
class UButton;
class UImage;
class UTextBlock;
struct FHALLANJoinAttempt;

/** Native fallback is complete without Widget Blueprint or artwork. */
UCLASS(Blueprintable)
class HAL_FUTURE_CREATION_API UHALArcadeEntryWidget : public UHALMenuWidgetBase
{
	GENERATED_BODY()
public:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void BackMenu() override;
	UFUNCTION(BlueprintPure, Category="UI|Entry") FHALEntryView GetEntryView() const;
	UFUNCTION(BlueprintCallable, Category="UI|Entry") void OpenConnections();
	UFUNCTION(BlueprintCallable, Category="UI|Entry") bool HostRoom();
	UFUNCTION(BlueprintCallable, Category="UI|Entry") bool SearchLocalRooms();
	UFUNCTION(BlueprintCallable, Category="UI|Entry") void OpenManualAddress();
	UFUNCTION(BlueprintCallable, Category="UI|Entry") bool JoinRoom(const FString& HostIPv4);
	void CloseRoomBrowser(bool bFocusManual = false);
	void RestoreRoomBrowser(const FHALLANJoinAttempt& Attempt);
	UFUNCTION(BlueprintCallable, Category="UI|Entry") void CancelConnection();
	UFUNCTION(BlueprintNativeEvent, Category="UI|Entry") void ReceiveEntryView(const FHALEntryView& View);
	virtual void ReceiveEntryView_Implementation(const FHALEntryView& View) {}
private:
	friend struct FHALFrontEndTestAccess;
	bool MountRoomBrowser();
	void PublishEntryView();
	void RefreshEntry();
	void SetupRoomStatus();
	void HideRoomStatus();
	// Owned by the current designer tree, like the row controls below.
	UTextBlock* StatusLabel = nullptr;
	double RoomStatusUntil = 0.;
	/** Visible duration after the loading overlay has cleared, in seconds. */
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Feedback", meta=(Units="s",ClampMin="0.5",ClampMax="15"))
	float RoomStatusSeconds = 4.f;
	bool bLastBusy=false;
	bool bHasPublishedView=false;
	UPROPERTY(Transient) FHALEntryView PublishedView;
	UPROPERTY(Transient) TObjectPtr<UHALLANRoomBrowserWidget> RoomBrowser;
	// Retain the inherited Designer binding until the legacy panel is removed.
	UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UButton> ManualIPButton;
	UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<class UVerticalBox> MenuButtonColumn;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Animation", meta=(ClampMin="0"))
	float SelectedScale = 1.045f;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Animation")
	float SelectedOffsetX = -22.f;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Animation")
	float PressedOffsetY = 6.f;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Animation", meta=(ClampMin="0"))
	float SelectSeconds = .16f;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Animation", meta=(ClampMin="0"))
	float DeselectSeconds = .16f;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Animation", meta=(ClampMin="0"))
	float PressSeconds = .055f;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Animation", meta=(ClampMin="0"))
	float ReleaseSeconds = .10f;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Animation", meta=(ClampMin="1"))
	float EaseExponent = 3.f;

	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Colors")
	FLinearColor NormalBackground = FLinearColor::White;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Colors")
	FLinearColor SelectedBackground = FLinearColor::FromSRGBColor(FColor(255, 0, 132));
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Colors")
	FLinearColor PressedBackground = FLinearColor::FromSRGBColor(FColor(197, 0, 100));
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Colors")
	FLinearColor SelectedTextColor = FLinearColor::White;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Colors")
	FLinearColor PressedTextColor = FLinearColor::White;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Colors")
	FLinearColor SelectedIconColor = FLinearColor::White;
	UPROPERTY(EditDefaultsOnly, Category="Main Menu|Colors")
	FLinearColor PressedIconColor = FLinearColor::White;

	enum class EMainState : uint8 { Normal, Selected, Pressed, Disabled };
	struct FVisual
	{
		FVector2D Translation = FVector2D::ZeroVector;
		float Scale = 1.f;
		FLinearColor Background, Text, Icon;
	};
	// WidgetTree owns the controls for the lifetime of this constructed screen.
	struct FRow
	{
		UButton* Button = nullptr;
		UImage* Icon = nullptr;
		UTextBlock* Text = nullptr;
		FSlateColor NormalText;
		FLinearColor NormalIcon;
		EMainState State = EMainState::Disabled;
		FVisual From, Current, Target;
		float Elapsed = 0.f, Duration = 0.f;
	};
	TArray<FRow> Rows;
	int32 SelectedIndex = 0;
	bool bMenuEnabled = false;
	bool bInactive = false;
	void SetupMainMenu();
	void UpdateMainMenu();
	void SelectRow(int32 Index);
	int32 FocusedRow() const;
	bool CanUseMainMenu() const;
	void SetRowState(FRow& Row, EMainState State, bool bImmediate = false);
	void AnimateRow(FRow& Row, float DeltaTime);
	void ActivationChanged(bool bActive);
	UFUNCTION() void MainPressed();
	UFUNCTION() void MainReleased();
	UFUNCTION() void ClickMainHost();
	UFUNCTION() void ClickSearch();
	UFUNCTION() void ClickDirect();
	UFUNCTION() void ClickQuit();
	FSlateBrush BackgroundBrush,LogoBrush;
	FTimerHandle RefreshTimer;
};
