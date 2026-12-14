#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALMenuButtonWidget.h"
#include "../HALPracticeRoomWidget.h"
#include "../HALNetworkGameInstance.h"
#include "Animation/WidgetAnimation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SVirtualWindow.h"

struct FHALMenuButtonTestAccess
{
	static void Build(UHALMenuButtonWidget* W)
	{
		W->Initialize();
		auto* Tree=W->WidgetTree.Get();
		W->BTN_ClickArea=Tree->ConstructWidget<UButton>(UButton::StaticClass(),TEXT("BTN_ClickArea"));
		Tree->RootWidget=W->BTN_ClickArea;
		auto* Root=Tree->ConstructWidget<UOverlay>(); W->BTN_ClickArea->AddChild(Root);
		W->IMG_NormalPlate=Tree->ConstructWidget<UImage>(); Root->AddChild(W->IMG_NormalPlate);
		W->IMG_SelectedPlate=Tree->ConstructWidget<UImage>(); Root->AddChild(W->IMG_SelectedPlate);
		W->IMG_SelectedAccent=Tree->ConstructWidget<UImage>(); Root->AddChild(W->IMG_SelectedAccent);
		W->IMG_SelectionMarker=Tree->ConstructWidget<UImage>(); Root->AddChild(W->IMG_SelectionMarker);
		W->HB_Content=Tree->ConstructWidget<UHorizontalBox>(); Root->AddChild(W->HB_Content);
		W->IMG_FunctionIcon=Tree->ConstructWidget<UImage>(); W->HB_Content->AddChild(W->IMG_FunctionIcon);
		W->TXT_ActionName=Tree->ConstructWidget<UTextBlock>(); W->HB_Content->AddChild(W->TXT_ActionName);
		auto Font=W->TXT_ActionName->GetFont(); Font.Size=37; W->TXT_ActionName->SetFont(Font);
		W->IMG_NormalPlate->SetColorAndOpacity(FLinearColor(.2f,.3f,.4f,1.f));
		auto IconBrush=W->IMG_FunctionIcon->GetBrush(); IconBrush.ImageSize=FVector2D(42,42); W->IMG_FunctionIcon->SetBrush(IconBrush);
		W->HB_Content->SetRenderOpacity(.8f);
		W->SynchronizeProperties();
	}
	static UButton* Button(UHALMenuButtonWidget* W) { return W->BTN_ClickArea; }
	static UImage* Icon(UHALMenuButtonWidget* W) { return W->IMG_FunctionIcon; }
	static UTextBlock* Label(UHALMenuButtonWidget* W) { return W->TXT_ActionName; }
	static UHorizontalBox* Content(UHALMenuButtonWidget* W) { return W->HB_Content; }
	static UImage* Normal(UHALMenuButtonWidget* W) { return W->IMG_NormalPlate; }
	static bool ShowsSelected(UHALMenuButtonWidget* W)
	{
		return W->IMG_NormalPlate->GetVisibility()==ESlateVisibility::Hidden
			&& W->IMG_SelectedPlate->GetVisibility()==ESlateVisibility::HitTestInvisible
			&& W->IMG_SelectedAccent->GetVisibility()==ESlateVisibility::HitTestInvisible
			&& W->IMG_SelectionMarker->GetVisibility()==ESlateVisibility::HitTestInvisible;
	}
	static void Construct(UHALMenuButtonWidget* W) { W->NativeConstruct(); }
	static void Destruct(UHALMenuButtonWidget* W) { W->NativeDestruct(); }
	static void Hover(UHALMenuButtonWidget* W,uint32 User=0) { W->HoverForUser(User); }
#if WITH_EDITOR
	static void Preview(UHALMenuButtonWidget* W,EHALMenuButtonPreviewState State)
	{ W->SetDesignerFlags(EWidgetDesignFlags::Designing); W->PreviewState=State; W->NativePreConstruct(); }
	static void RuntimePreviewSetting(UHALMenuButtonWidget* W,EHALMenuButtonPreviewState State)
	{ W->PreviewState=State; W->NativePreConstruct(); }
#endif
};

namespace
{
	void ApplyPracticeMenuView(UUserWidget* Menu,const FHALRoomView& View)
	{
		auto* Function=Menu->FindFunction(TEXT("ApplyView")); check(Function);
		FStructOnScope Args(Function);
		auto* Property=FindFProperty<FStructProperty>(Function,TEXT("View")); check(Property);
		Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(Args.GetStructMemory()),&View);
		Menu->ProcessEvent(Function,Args.GetStructMemory());
	}
}

struct FHALPracticeMenuTestAccess
{
	static void Bind(UHALPracticeRoomWidget* Room) { Room->AddDrivingOptionToMenu(); }
	static void Clear(UHALPracticeRoomWidget* Room) { Room->ClearDrivingOptionBindings(); }
	static void Present(UHALPracticeRoomWidget* Room,const FHALRoomView& View) { Room->DeliverRoomView(View); }
	static UHALMenuButtonWidget* Option(UHALPracticeRoomWidget* Room) { return Room->DrivingOptionWidget; }
	static UButton* Resume(UHALPracticeRoomWidget* Room) { return Room->DrivingMenuResumeButton; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPracticeMenuContractTest,"HAL.FutureCreation.GameFlow.PracticeMenu.ViewAndDispatchers",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPracticeMenuContractTest::RunTest(const FString&)
{
	auto* Class=LoadClass<UUserWidget>(nullptr,TEXT("/Game/UI/GameFlow/Screens/PreMatchFlow/WBP_GF_PracticeMenu.WBP_GF_PracticeMenu_C"));
	if (!TestNotNull(TEXT("Authored practice menu"),Class)) { return false; }
	auto* GI=NewObject<UHALNetworkGameInstance>(GEngine); GI->InitializeStandalone(); auto* World=GI->GetWorld();
	auto* Menu=CreateWidget<UUserWidget>(GI,Class);
	TSharedPtr<SWidget> Slate=Menu->TakeWidget();
	const FName Names[]={TEXT("BTN_StartMatch"),TEXT("BTN_Resume"),TEXT("BTN_ChangeVehicle"),TEXT("BTN_LeaveRoom")};
	const FName Dispatchers[]={TEXT("OnStartMatchRequested"),TEXT("OnResumeRequested"),TEXT("OnChangeVehicleRequested"),TEXT("OnLeaveRequested")};
	TArray<TStrongObjectPtr<UHALMenuButtonWidget>> Listeners;
	int32 Counts[4]={};
	for (int32 I=0;I<4;++I)
	{
		auto& Listener=Listeners.Emplace_GetRef(NewObject<UHALMenuButtonWidget>());
		FHALMenuButtonTestAccess::Build(Listener.Get());
		Listener->OnNativeClicked.AddLambda([&Counts,I]{ ++Counts[I]; });
		auto* Property=FindFProperty<FMulticastDelegateProperty>(Class,Dispatchers[I]);
		if (TestNotNull(TEXT("Public dispatcher remains available"),Property))
		{ FScriptDelegate Delegate; Delegate.BindUFunction(Listener.Get(),TEXT("HandleClicked")); Property->AddDelegate(Delegate,Menu); }
	}
	FHALRoomView View; View.bHost=true; View.bCanStart=true; View.bCanResume=true; View.bCanCancel=true; View.bCanLeave=true;
	ApplyPracticeMenuView(Menu,View);
	for (int32 I=0;I<4;++I)
	{
		auto* Button=Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(Names[I]));
		if (!TestNotNull(TEXT("Action uses reusable button"),Button)) { continue; }
		auto* Inner=Cast<UButton>(Button->GetFocusTarget());
		if (!TestNotNull(TEXT("Action focuses its click area"),Inner)) { continue; }
		TestEqual(TEXT("Focus target is BTN_ClickArea"),Inner->GetFName(),FName(TEXT("BTN_ClickArea")));
		TestTrue(TEXT("Allowed view enables outer and inner"),Button->GetIsEnabled() && Inner->GetIsEnabled());
		Inner->OnClicked.Broadcast();
		TestEqual(TEXT("Each click invokes its original dispatcher exactly once"),Counts[I],1);
	}
	for (const int32 Count:Counts) { TestEqual(TEXT("No action invokes another dispatcher"),Count,1); }
	auto* FocusFunction=Menu->FindFunction(TEXT("GetDefaultFocusTarget"));
	if (TestNotNull(TEXT("Public focus function remains available"),FocusFunction))
	{
		FStructOnScope Args(FocusFunction); Menu->ProcessEvent(FocusFunction,Args.GetStructMemory());
		auto* Return=FindFProperty<FObjectProperty>(FocusFunction,TEXT("FocusTarget"));
		auto* Resume=Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_Resume")));
		TestTrue(TEXT("Default focus resolves to the new Resume click area"),Return && Resume && Return->GetObjectPropertyValue_InContainer(Args.GetStructMemory())==Resume->GetFocusTarget());
	}
	View.bHost=false; View.bCanStart=false; View.bCanResume=false; View.bCanCancel=false; View.bCanLeave=false;
	ApplyPracticeMenuView(Menu,View);
	for (int32 I=0;I<4;++I)
	{
		if (auto* Button=Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(Names[I])))
		{
			TestFalse(TEXT("Disallowed view disables new action"),Button->GetIsEnabled());
			CastChecked<UButton>(Button->GetFocusTarget())->OnClicked.Broadcast();
			TestEqual(TEXT("Disabled actions do not dispatch"),Counts[I],1);
			if (I==0) { TestEqual(TEXT("Non-host start remains collapsed"),Button->GetVisibility(),ESlateVisibility::Collapsed); }
		}
	}
	Slate.Reset(); GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPracticeMenuDrivingOptionTest,"HAL.FutureCreation.GameFlow.PracticeMenu.DrivingOptionAndLegacyRemoval",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPracticeMenuDrivingOptionTest::RunTest(const FString&)
{
	auto* Class=LoadClass<UHALPracticeRoomWidget>(nullptr,TEXT("/Game/UI/GameFlow/WBP_GF_Room.WBP_GF_Room_C"));
	if (!TestNotNull(TEXT("Authored room"),Class)) { return false; }
	auto* GI=NewObject<UHALNetworkGameInstance>(GEngine); GI->InitializeStandalone(); auto* World=GI->GetWorld();
	auto* Room=CreateWidget<UHALPracticeRoomWidget>(GI,Class);
	auto* Menu=Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("PracticeMenuWidget")));
	if (TestNotNull(TEXT("Authored practice menu child"),Menu))
	{
		auto* Option=Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_PadSettings")));
		auto* Resume=Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_Resume")));
		FHALPracticeMenuTestAccess::Bind(Room); FHALPracticeMenuTestAccess::Bind(Room);
		TestTrue(TEXT("Driving option reuses authored PadSettings"),Option && FHALPracticeMenuTestAccess::Option(Room)==Option);
		TestTrue(TEXT("Resume cache contains the inner focus target"),Resume && FHALPracticeMenuTestAccess::Resume(Room)==Resume->GetFocusTarget());
		TestNull(TEXT("No legacy driving button is auto-inserted"),Menu->GetWidgetFromName(TEXT("DrivingModeButton")));
		if (Option)
		{
			TestTrue(TEXT("Driving action is bound to the room"),Option->OnClicked.IsAlreadyBound(Room,&UHALPracticeRoomWidget::ToggleDrivingOption));
			TestFalse(TEXT("No owning controller keeps driving option unavailable"),Option->GetIsEnabled());
		}
		for (const FName Name:{FName(TEXT("StartMatchButton")),FName(TEXT("ResumeButton")),FName(TEXT("ChangeVehicleButton")),FName(TEXT("LeaveButton")),FName(TEXT("練習に戻るテキスト"))})
		{
			if (auto* Legacy=Menu->GetWidgetFromName(Name))
			{
				TestEqual(TEXT("Retained legacy widgets are excluded from layout and navigation"),Legacy->GetVisibility(),ESlateVisibility::Collapsed);
				Legacy->RemoveFromParent();
			}
		}
		FHALPracticeMenuTestAccess::Bind(Room);
		FHALRoomView View; View.bHost=true; View.bCanResume=true; ApplyPracticeMenuView(Menu,View);
		TestTrue(TEXT("Driving option still binds after legacy widgets are removed in memory"),Option && FHALPracticeMenuTestAccess::Option(Room)==Option);
		Room->SetMenuFocusTarget(Resume);
		auto* FocusProperty=FindFProperty<FObjectProperty>(Room->GetClass(),TEXT("DesignerFocusTarget"));
		TestTrue(TEXT("Menu focus API normalizes reusable buttons to their inner click areas"),FocusProperty && Resume && FocusProperty->GetObjectPropertyValue_InContainer(Room)==Resume->GetFocusTarget());
		FHALPracticeMenuTestAccess::Clear(Room);
		if (Option) { TestFalse(TEXT("Teardown removes the driving binding"),Option->OnClicked.IsAlreadyBound(Room,&UHALPracticeRoomWidget::ToggleDrivingOption)); }
	}
	GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPracticeMenuPhaseTest,"HAL.FutureCreation.GameFlow.PracticeMenu.PracticeAndMatchPresentation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPracticeMenuPhaseTest::RunTest(const FString&)
{
	auto* Class=LoadClass<UHALPracticeRoomWidget>(nullptr,TEXT("/Game/UI/GameFlow/WBP_GF_Room.WBP_GF_Room_C"));
	if (!TestNotNull(TEXT("Authored room"),Class)) { return false; }
	auto* GI=NewObject<UHALNetworkGameInstance>(GEngine); GI->InitializeStandalone(); auto* World=GI->GetWorld();
	auto* Room=CreateWidget<UHALPracticeRoomWidget>(GI,Class);
	auto* Menu=Cast<UUserWidget>(Room->GetWidgetFromName(TEXT("PracticeMenuWidget")));
	auto* Start=Menu?Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_StartMatch"))):nullptr;
	auto* Resume=Menu?Cast<UHALMenuButtonWidget>(Menu->GetWidgetFromName(TEXT("BTN_Resume"))):nullptr;
	auto* RoomType=Menu?Cast<UTextBlock>(Menu->GetWidgetFromName(TEXT("TXT_RoomType"))):nullptr;
	if (!TestNotNull(TEXT("Start action"),Start) || !TestNotNull(TEXT("Resume action"),Resume) || !TestNotNull(TEXT("Room type label"),RoomType))
	{ GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); return false; }
	TSharedPtr<SWidget> Slate=Menu->TakeWidget();
	auto* StartSlot=Start->Slot.Get(); auto* ResumeSlot=Resume->Slot.Get();
	const auto Font=RoomType->GetFont();
	const auto ResumeFont=FHALMenuButtonTestAccess::Label(Resume)->GetFont();
	auto* Icon=Resume->GetFunctionIcon();
	auto* FocusTarget=Resume->GetFocusTarget();
	int32 ResumeClicks=0;
	TStrongObjectPtr<UHALMenuButtonWidget> Listener(NewObject<UHALMenuButtonWidget>());
	FHALMenuButtonTestAccess::Build(Listener.Get());
	Listener->OnNativeClicked.AddLambda([&ResumeClicks]{ ++ResumeClicks; });
	if (auto* Property=FindFProperty<FMulticastDelegateProperty>(Menu->GetClass(),TEXT("OnResumeRequested")))
	{ FScriptDelegate Delegate; Delegate.BindUFunction(Listener.Get(),TEXT("HandleClicked")); Property->AddDelegate(Delegate,Menu); }
	else { AddError(TEXT("Existing Resume dispatcher missing")); }
	FHALRoomView View; View.bRoomAvailable=true; View.bMenuVisible=true;
	View.LocalPhase=EHALRoomPlayerPhase::Ready; View.bCanResume=true; View.bCanLeave=true;
	for (const bool Host:{true,false})
	{
		View.bHost=Host; View.Phase=EHALRoomPhase::Open; View.bCanStart=Host;
		FHALPracticeMenuTestAccess::Present(Room,View);
		TestEqual(TEXT("Practice shows Start only for host"),Start->GetVisibility(),Host?ESlateVisibility::Visible:ESlateVisibility::Collapsed);
		TestEqual(TEXT("Practice Start retains availability"),Start->GetIsEnabled(),Host);
		TestEqual(TEXT("Practice Resume text"),Resume->GetActionName().ToString(),FString(TEXT("練習に戻る")));
		TestEqual(TEXT("Practice header"),RoomType->GetText().ToString(),FString(TEXT("PRACTICE ROOM")));
		View.Phase=EHALRoomPhase::Playing; View.bCanStart=false;
		for (const bool Open:{true,false,true})
		{
			View.bMenuVisible=Open;
			// An older Blueprint may temporarily re-show the host action before the native final view.
			Start->SetVisibility(ESlateVisibility::Visible); Start->SetIsEnabled(true);
			FHALPracticeMenuTestAccess::Present(Room,View);
			TestEqual(TEXT("Match Start stays collapsed for both identities and reopen"),Start->GetVisibility(),ESlateVisibility::Collapsed);
			TestFalse(TEXT("Match Start cannot receive activation or navigation"),CastChecked<UButton>(Start->GetFocusTarget())->GetIsEnabled());
			TestEqual(TEXT("Match Resume text"),Resume->GetActionName().ToString(),FString(TEXT("試合に戻る")));
			TestEqual(TEXT("Match header"),RoomType->GetText().ToString(),FString(TEXT("IN MATCH")));
		}
		CastChecked<UButton>(Resume->GetFocusTarget())->OnClicked.Broadcast();
		TestEqual(TEXT("Resume keeps its original dispatcher after text changes"),ResumeClicks,Host?1:2);
		TestTrue(TEXT("Stage changes keep the inner focus target"),Resume->GetFocusTarget()==FocusTarget);
		View.Phase=EHALRoomPhase::Open; View.bCanStart=Host;
		FHALPracticeMenuTestAccess::Present(Room,View);
		TestEqual(TEXT("Returning restores host visibility"),Start->GetVisibility(),Host?ESlateVisibility::Visible:ESlateVisibility::Collapsed);
		TestEqual(TEXT("Returning restores practice Resume text"),Resume->GetActionName().ToString(),FString(TEXT("練習に戻る")));
		TestEqual(TEXT("Returning restores practice header"),RoomType->GetText().ToString(),FString(TEXT("PRACTICE ROOM")));
	}
	View.bHost=true; View.bCanStart=false;
	FHALPracticeMenuTestAccess::Present(Room,View);
	TestEqual(TEXT("Unready host still sees practice Start"),Start->GetVisibility(),ESlateVisibility::Visible);
	TestFalse(TEXT("Unready host cannot start"),Start->GetIsEnabled());
	View.bCanStart=true;
	for (const auto Phase:{EHALRoomPhase::Locked,EHALRoomPhase::Loading,EHALRoomPhase::Countdown,EHALRoomPhase::Results,EHALRoomPhase::Returning})
	{
		View.Phase=Phase;
		FHALPracticeMenuTestAccess::Present(Room,View);
		TestEqual(TEXT("Start is excluded throughout non-practice phases"),Start->GetVisibility(),ESlateVisibility::Collapsed);
	}
	View.Phase=EHALRoomPhase::Playing;
	FHALPracticeMenuTestAccess::Clear(Room); FHALPracticeMenuTestAccess::Bind(Room);
	FHALPracticeMenuTestAccess::Present(Room,View);
	TestEqual(TEXT("Rebinding a retained match menu restores match text"),Resume->GetActionName().ToString(),FString(TEXT("試合に戻る")));
	TestTrue(TEXT("Start layout slot preserved"),Start->Slot==StartSlot);
	TestTrue(TEXT("Resume layout slot preserved"),Resume->Slot==ResumeSlot);
	TestTrue(TEXT("Header font preserved"),RoomType->GetFont()==Font);
	TestTrue(TEXT("Resume font preserved"),FHALMenuButtonTestAccess::Label(Resume)->GetFont()==ResumeFont);
	TestTrue(TEXT("Resume icon preserved"),Resume->GetFunctionIcon()==Icon);
	auto* RecreatedRoom=CreateWidget<UHALPracticeRoomWidget>(GI,Class);
	auto* RecreatedMenu=CastChecked<UUserWidget>(RecreatedRoom->GetWidgetFromName(TEXT("PracticeMenuWidget")));
	TSharedPtr<SWidget> RecreatedSlate=RecreatedMenu->TakeWidget();
	FHALPracticeMenuTestAccess::Present(RecreatedRoom,View);
	TestEqual(TEXT("A new menu opened during Playing uses match Resume text"),
		CastChecked<UHALMenuButtonWidget>(RecreatedMenu->GetWidgetFromName(TEXT("BTN_Resume")))->GetActionName().ToString(),FString(TEXT("試合に戻る")));
	TestEqual(TEXT("A new match menu uses the match header"),
		CastChecked<UTextBlock>(RecreatedMenu->GetWidgetFromName(TEXT("TXT_RoomType")))->GetText().ToString(),FString(TEXT("IN MATCH")));
	TestEqual(TEXT("A new match menu has no Start row"),RecreatedMenu->GetWidgetFromName(TEXT("BTN_StartMatch"))->GetVisibility(),ESlateVisibility::Collapsed);
	FHALPracticeMenuTestAccess::Clear(RecreatedRoom); RecreatedSlate.Reset();
	FHALPracticeMenuTestAccess::Clear(Room);
	Slate.Reset(); GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPracticeMenuOpenAnimationTest,"HAL.FutureCreation.GameFlow.PracticeMenu.OpenAnimation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALPracticeMenuOpenAnimationTest::RunTest(const FString&)
{
	auto* RoomClass = LoadClass<UHALPracticeRoomWidget>(nullptr, TEXT("/Game/UI/GameFlow/WBP_GF_Room.WBP_GF_Room_C"));
	if (!TestNotNull(TEXT("Authored room"), RoomClass)) { return false; }
	auto* GI = NewObject<UHALNetworkGameInstance>(GEngine);
	GI->InitializeStandalone();
	auto* World = GI->GetWorld();
	auto* Room = CreateWidget<UHALPracticeRoomWidget>(GI, RoomClass);
	auto* Menu = CastChecked<UUserWidget>(Room->GetWidgetFromName(TEXT("PracticeMenuWidget")));
	TSharedPtr<SWidget> Slate = Menu->TakeWidget();
	const auto* Property = FindFProperty<FObjectPropertyBase>(Menu->GetClass(), TEXT("ANIM_PracticeMenu_Open"));
	auto* Animation = Property ? Cast<UWidgetAnimation>(Property->GetObjectPropertyValue_InContainer(Menu)) : nullptr;
	auto* Content = Menu->GetWidgetFromName(TEXT("CP_MenuContent"));
	auto* Dim = Menu->GetWidgetFromName(TEXT("IMG_ScreenDim"));
	auto* Plate = Menu->GetWidgetFromName(TEXT("IMG_MenuPlate"));
	if (TestNotNull(TEXT("Authored animation"), Animation) && TestNotNull(TEXT("Menu content"), Content)
		&& TestNotNull(TEXT("Screen dim"), Dim) && TestNotNull(TEXT("Menu plate"), Plate))
	{
		const auto RestingPlateTransform = Plate->GetRenderTransform();
		FHALRoomView View;
		View.bRoomAvailable = true;
		View.LocalPhase = EHALRoomPlayerPhase::Ready;
		View.bCanResume = true;
		View.bMenuVisible = true;
		View.Phase = EHALRoomPhase::Playing;
		FHALPracticeMenuTestAccess::Present(Room, View);
		TestFalse(TEXT("A fresh match menu never starts the animation"), Menu->IsAnimationPlaying(Animation));
		TestEqual(TEXT("A fresh match menu shows its content immediately"), Content->GetRenderOpacity(), 1.f);
		TestTrue(TEXT("A fresh match menu uses the authored final dim"), FMath::IsNearlyEqual(Dim->GetRenderOpacity(), .55f));

		View.Phase = EHALRoomPhase::Open;
		FHALPracticeMenuTestAccess::Present(Room, View);
		TestTrue(TEXT("Opening in practice starts the authored animation"), Menu->IsAnimationPlaying(Animation));
		TestEqual(TEXT("The first frame keeps the delayed content hidden"), Content->GetRenderOpacity(), 0.f);
		Menu->SetAnimationCurrentTime(Animation, .25f);
		const float Time = Menu->GetAnimationCurrentTime(Animation);
		TestTrue(TEXT("The test moved the playhead off the opening frame"), Time > 0.f);
		TestTrue(TEXT("The practice opener moves the plate"), Plate->GetRenderTransform() != RestingPlateTransform);
		View.bHost = true;
		FHALPracticeMenuTestAccess::Present(Room, View);
		TestEqual(TEXT("Room updates do not rewind an open menu"), Menu->GetAnimationCurrentTime(Animation), Time);

		View.Phase = EHALRoomPhase::Playing;
		FHALPracticeMenuTestAccess::Present(Room, View);
		TestFalse(TEXT("Entering the match stops a practice opening in progress"), Menu->IsAnimationPlaying(Animation));
		TestEqual(TEXT("Interrupted animation restores content opacity"), Content->GetRenderOpacity(), 1.f);
		TestTrue(TEXT("Interrupted animation restores the authored dim"), FMath::IsNearlyEqual(Dim->GetRenderOpacity(), .55f));
		TestTrue(TEXT("Interrupted animation restores the layout"), Plate->GetRenderTransform() == RestingPlateTransform);
		View.bMenuVisible = false;
		FHALPracticeMenuTestAccess::Present(Room, View);
		View.bMenuVisible = true;
		FHALPracticeMenuTestAccess::Present(Room, View);
		TestFalse(TEXT("Reopening during the match still skips playback"), Menu->IsAnimationPlaying(Animation));

		View.Phase = EHALRoomPhase::Open;
		FHALPracticeMenuTestAccess::Present(Room, View);
		TestTrue(TEXT("Returning to practice restores playback"), Menu->IsAnimationPlaying(Animation));
		View.bMenuVisible = false;
		FHALPracticeMenuTestAccess::Present(Room, View);
		View.bMenuVisible = true;
		FHALPracticeMenuTestAccess::Present(Room, View);
		TestTrue(TEXT("Reopening in practice plays again"), Menu->IsAnimationPlaying(Animation));
		View.bMenuVisible = false;
		FHALPracticeMenuTestAccess::Present(Room, View);
		TestFalse(TEXT("Closing practice cancels active playback"), Menu->IsAnimationPlaying(Animation));
	}
	FHALPracticeMenuTestAccess::Clear(Room);
	Slate.Reset();
	GI->Shutdown();
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMenuButtonContentTest,"HAL.FutureCreation.GameFlow.MenuButton.ContentAndLifecycle",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMenuButtonContentTest::RunTest(const FString&)
{
	TStrongObjectPtr<UHALMenuButtonWidget> W(NewObject<UHALMenuButtonWidget>());
	FHALMenuButtonTestAccess::Build(W.Get());
	TStrongObjectPtr<UTexture2D> Icon(NewObject<UTexture2D>());
	W->SetActionName(FText::FromString(TEXT("Resume"))); W->SetFunctionIcon(Icon.Get());
	TestEqual(TEXT("Runtime label update"),FHALMenuButtonTestAccess::Label(W.Get())->GetText().ToString(),FString(TEXT("Resume")));
	TestEqual(TEXT("Configured icon reaches the image brush"),FHALMenuButtonTestAccess::Icon(W.Get())->GetBrush().GetResourceObject(),static_cast<UObject*>(Icon.Get()));
	TestEqual(TEXT("Icon update keeps authored size"),FVector2D(FHALMenuButtonTestAccess::Icon(W.Get())->GetBrush().ImageSize),FVector2D(42,42));
	TestEqual(TEXT("Font size stays authored"),FHALMenuButtonTestAccess::Label(W.Get())->GetFont().Size,37.f);
	TestEqual(TEXT("Plate tint stays authored"),FHALMenuButtonTestAccess::Normal(W.Get())->GetColorAndOpacity(),FLinearColor(.2f,.3f,.4f,1.f));
	TestTrue(TEXT("Menu receives the inner button as its focus target"),W->GetFocusTarget()==FHALMenuButtonTestAccess::Button(W.Get()));
	int32 Clicks=0; W->OnNativeClicked.AddLambda([&Clicks]{ ++Clicks; });
	FHALMenuButtonTestAccess::Construct(W.Get()); FHALMenuButtonTestAccess::Construct(W.Get());
	FHALMenuButtonTestAccess::Button(W.Get())->OnClicked.Broadcast();
	TestEqual(TEXT("Repeated construction does not duplicate activation"),Clicks,1);
	W->SetIsEnabled(false); FHALMenuButtonTestAccess::Button(W.Get())->OnClicked.Broadcast();
	TestEqual(TEXT("Disabled action cannot be forwarded"),Clicks,1);
	TestFalse(TEXT("Disabled inner button is excluded from native navigation"),FHALMenuButtonTestAccess::Button(W.Get())->GetIsEnabled());
	TestTrue(TEXT("Disabled opacity multiplies the authored opacity"),FMath::IsNearlyEqual(FHALMenuButtonTestAccess::Content(W.Get())->GetRenderOpacity(),.8f*.45f));
	W->SetIsEnabled(true);
	TestTrue(TEXT("Enabling restores authored content opacity"),FMath::IsNearlyEqual(FHALMenuButtonTestAccess::Content(W.Get())->GetRenderOpacity(),.8f));
	W->SetVisibility(ESlateVisibility::Collapsed); FHALMenuButtonTestAccess::Button(W.Get())->OnClicked.Broadcast();
	TestEqual(TEXT("Hidden menu action cannot be forwarded"),Clicks,1);
	W->SetVisibility(ESlateVisibility::Visible);
	FHALMenuButtonTestAccess::Destruct(W.Get()); FHALMenuButtonTestAccess::Button(W.Get())->OnClicked.Broadcast();
	TestEqual(TEXT("Destruction removes the inner button binding"),Clicks,1);
	FHALMenuButtonTestAccess::Construct(W.Get()); FHALMenuButtonTestAccess::Button(W.Get())->OnClicked.Broadcast();
	TestEqual(TEXT("Reconstruction restores one binding"),Clicks,2);
	W->SetFunctionIcon(nullptr);
	TestEqual(TEXT("Null icon retains layout space"),FHALMenuButtonTestAccess::Icon(W.Get())->GetVisibility(),ESlateVisibility::Hidden);
	FHALMenuButtonTestAccess::Destruct(W.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMenuButtonFocusTest,"HAL.FutureCreation.GameFlow.MenuButton.FiveButtonFocusAndActivation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMenuButtonFocusTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate is initialized"),FSlateApplication::IsInitialized())) { return false; }
	auto& Slate=FSlateApplication::Get();
	const auto Previous=Slate.GetUserFocusedWidget(0);
	TArray<TStrongObjectPtr<UHALMenuButtonWidget>> Buttons;
	auto Stack=SNew(SVerticalBox);
	int32 Clicks=0;
	for (int32 I=0;I<5;++I)
	{
		auto& W=Buttons.Emplace_GetRef(NewObject<UHALMenuButtonWidget>());
		FHALMenuButtonTestAccess::Build(W.Get()); W->SetActionName(FText::AsNumber(I));
		W->OnNativeClicked.AddLambda([&Clicks]{ ++Clicks; });
		Stack->AddSlot().AutoHeight()[SNew(SBox).HeightOverride(82).WidthOverride(876)[W->TakeWidget()]];
	}
	auto Window=SNew(SVirtualWindow).Size(FVector2D(1000,500));
	Window->SetContent(Stack);
	Slate.RegisterVirtualWindow(Window);
	for (int32 I=0;I<Buttons.Num();++I)
	{
		auto* W=Buttons[I].Get();
		Slate.SetUserFocus(0,FHALMenuButtonTestAccess::Button(W)->TakeWidget(),EFocusCause::Navigation);
		for (int32 J=0;J<Buttons.Num();++J)
		{ TestEqual(TEXT("Only the owning row is selected after navigation"),Buttons[J]->IsButtonSelected(),J==I); }
		TestTrue(TEXT("All three decorations follow focus"),FHALMenuButtonTestAccess::ShowsSelected(W));
	}
	Slate.SetUserFocus(0,FHALMenuButtonTestAccess::Button(Buttons[0].Get())->TakeWidget(),EFocusCause::Mouse);
	FHALMenuButtonTestAccess::Hover(Buttons[0].Get());
	// Focus removal must clear a stationary pointer's former selection.
	Slate.SetUserFocus(0,FHALMenuButtonTestAccess::Button(Buttons[1].Get())->TakeWidget(),EFocusCause::Navigation);
	TestFalse(TEXT("Stationary mouse cannot keep the previous row highlighted"),Buttons[0]->IsButtonSelected());
	TestTrue(TEXT("Navigation owns the new highlight"),Buttons[1]->IsButtonSelected());
	FHALMenuButtonTestAccess::Hover(Buttons[2].Get(),1);
	TestFalse(TEXT("A foreign pointer user cannot select this player's row"),Buttons[2]->IsButtonSelected());
	auto Button=StaticCastSharedRef<SButton>(FHALMenuButtonTestAccess::Button(Buttons[1].Get())->TakeWidget());
	for (const auto Key:{EKeys::Enter,EKeys::Gamepad_FaceButton_Bottom})
	{
		Button->OnKeyDown(FGeometry(),FKeyEvent(Key,FModifierKeysState(),0,false,0,0));
		Button->OnKeyUp(FGeometry(),FKeyEvent(Key,FModifierKeysState(),0,false,0,0));
	}
	TestEqual(TEXT("Native Enter and gamepad A each forward one click"),Clicks,2);
	Buttons[1]->SetIsEnabled(false);
	TestFalse(TEXT("Disabling clears selection"),Buttons[1]->IsButtonSelected());
	FHALMenuButtonTestAccess::Hover(Buttons[1].Get());
	TestFalse(TEXT("Disabled buttons cannot be hovered into selection"),Buttons[1]->IsButtonSelected());
	for (auto& W:Buttons) { FHALMenuButtonTestAccess::Destruct(W.Get()); }
	Slate.UnregisterVirtualWindow(Window);
	if (Previous) { Slate.SetUserFocus(0,Previous,EFocusCause::SetDirectly); }
	else { Slate.ClearUserFocus(0,EFocusCause::SetDirectly); }
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMenuButtonPreviewTest,"HAL.FutureCreation.GameFlow.MenuButton.DesignerPreview",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALMenuButtonPreviewTest::RunTest(const FString&)
{
	TStrongObjectPtr<UHALMenuButtonWidget> W(NewObject<UHALMenuButtonWidget>());
	FHALMenuButtonTestAccess::Build(W.Get());
	FHALMenuButtonTestAccess::Preview(W.Get(),EHALMenuButtonPreviewState::Selected);
	TestTrue(TEXT("Selected preview shows selected plates"),FHALMenuButtonTestAccess::ShowsSelected(W.Get()));
	FHALMenuButtonTestAccess::Preview(W.Get(),EHALMenuButtonPreviewState::Disabled);
	TestFalse(TEXT("Disabled preview clears selected state"),W->IsButtonSelected());
	TestTrue(TEXT("Disabled preview does not disable the runtime control"),W->GetIsEnabled());
	FHALMenuButtonTestAccess::Preview(W.Get(),EHALMenuButtonPreviewState::Normal);
	TestTrue(TEXT("Normal preview restores content opacity"),FMath::IsNearlyEqual(FHALMenuButtonTestAccess::Content(W.Get())->GetRenderOpacity(),.8f));
	// UE designer flags are additive. A game creates a new instance instead of clearing a preview's flags.
	TStrongObjectPtr<UHALMenuButtonWidget> Runtime(NewObject<UHALMenuButtonWidget>());
	FHALMenuButtonTestAccess::Build(Runtime.Get());
	FHALMenuButtonTestAccess::RuntimePreviewSetting(Runtime.Get(),EHALMenuButtonPreviewState::Selected);
	TestFalse(TEXT("Runtime ignores saved selected preview"),Runtime->IsButtonSelected());
	FHALMenuButtonTestAccess::RuntimePreviewSetting(Runtime.Get(),EHALMenuButtonPreviewState::Disabled);
	TestTrue(TEXT("Runtime ignores saved disabled preview opacity"),FMath::IsNearlyEqual(FHALMenuButtonTestAccess::Content(Runtime.Get())->GetRenderOpacity(),.8f));
	return true;
}
#endif
#endif
