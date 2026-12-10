#pragma once

#include "Blueprint/UserWidget.h"
#include "HALLANRoomDiscovery.h"
#include "HALLANRoomBrowserWidget.generated.h"

class UHALArcadeEntryWidget;
class SEditableTextBox;
class SVerticalBox;
/** Local title-page modal. The source entry remains mounted during browsing. */
UCLASS()
class UHALLANRoomBrowserWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	void Open(UHALArcadeEntryWidget& Owner);
	void Search();
	void Manual();
	void Restore(const FHALLANJoinAttempt& Attempt);
	void Poll();
	void Back();
protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeDestruct() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Key) override;
	virtual FNavigationReply NativeOnNavigation(const FGeometry& Geometry, const FNavigationEvent& Event, const FNavigationReply& Default) override;
private:
	friend class FHALLANEntryProbe;
	friend struct FHALFrontEndTestAccess;
	enum class EPage { Title, Searching, Results, Empty, Manual };
	void SubmitAddress();
	void Choose(FGuid Id);
	void Join(const FHALLANRoom& Target);
	void RetryTarget();
	void DrawPage();
	void AddAction(const FText& Label, FSimpleDelegate Action);
	void FocusControl(int32 Index);
	void MoveFocus(int32 Direction);
	TWeakObjectPtr<UHALArcadeEntryWidget> Entry;
	TUniquePtr<FHALLANRoomSearch> SearchRequest;
	TArray<FHALLANRoom> Rooms;
	EPage Page = EPage::Title, ManualReturnPage = EPage::Title;
	FHALLANRoom LastTarget;
	int32 PendingFocusIndex = INDEX_NONE;
	FText Message;
	FString TypedAddress;
	TSharedPtr<SVerticalBox> Content;
	TSharedPtr<class SScrollBox> Scroll;
	TArray<TSharedPtr<SWidget>> Controls;
	TSharedPtr<SEditableTextBox> Address;
};
