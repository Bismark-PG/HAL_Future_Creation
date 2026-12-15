#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALInputHintSubsystem.h"
#include "../HALInputHintsWidget.h"
#include "../HALSkillIconWidget.h"
#include "Components/HorizontalBox.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"

struct FHALInputHintsTestAccess
{
	static void Key(UHALInputHintSubsystem* S,const FKey& K,bool Repeat=false) { S->RecordKey(K,Repeat); }
	static void Axis(UHALInputHintSubsystem* S,const FKey& K,float V) { S->RecordAnalog(K,V); }
	static void Mouse(UHALInputHintSubsystem* S,const FVector2D& Delta) { S->RecordMouseMovement(Delta); }
	static void ConfigurePanels(UHALInputHintsWidget* W)
	{
		W->KeyboardPanel=NewObject<UHorizontalBox>(W,TEXT("KeyboardPanel"));
		W->XboxPanel=NewObject<UHorizontalBox>(W,TEXT("XboxPanel"));
	}
	static void Bind(UHALInputHintsWidget* W,UHALInputHintSubsystem* S) { W->BindInputSource(S); }
	static void Destruct(UHALInputHintsWidget* W) { W->NativeDestruct(); }
	static bool Shows(UHALInputHintsWidget* W,EHALInputHintDevice Device)
	{
		return W->KeyboardPanel->GetVisibility()==(Device==EHALInputHintDevice::KeyboardMouse?ESlateVisibility::HitTestInvisible:ESlateVisibility::Collapsed)
			&& W->XboxPanel->GetVisibility()==(Device==EHALInputHintDevice::Gamepad?ESlateVisibility::HitTestInvisible:ESlateVisibility::Collapsed);
	}
};

namespace
{
	struct FInputHintFixture
	{
		TStrongObjectPtr<ULocalPlayer> Player{NewObject<ULocalPlayer>(GEngine)};
		TStrongObjectPtr<UHALInputHintSubsystem> Source{NewObject<UHALInputHintSubsystem>(Player.Get())};
	};
}

struct FHALSkillIconTestAccess
{
	static void Configure(UHALSkillIconWidget* W) { W->TXT_InputKey=NewObject<UTextBlock>(W,TEXT("TXT_InputKey")); }
	static void Bind(UHALSkillIconWidget* W,UHALInputHintSubsystem* S) { W->BindInputSource(S); }
	static void Destruct(UHALSkillIconWidget* W) { W->NativeDestruct(); }
	static FString Text(UHALSkillIconWidget* W) { return W->TXT_InputKey->GetText().ToString(); }
	static void Labels(UHALSkillIconWidget* W,const TCHAR* Keyboard,const TCHAR* Gamepad)
	{
		W->KeyboardInputText=FText::FromString(Keyboard); W->GamepadInputText=FText::FromString(Gamepad);
	}
#if WITH_EDITOR
	static void Preview(UHALSkillIconWidget* W,EHALInputHintDevice Device)
	{
		W->SetDesignerFlags(EWidgetDesignFlags::Designing); W->PreviewInputDevice=Device; W->NativePreConstruct();
	}
	static void LeaveDesigner(UHALSkillIconWidget* W) { W->SetDesignerFlags(EWidgetDesignFlags::None); }
#endif
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALInputHintSignalsTest,"HAL.FutureCreation.GameFlow.InputHints.SignalFiltering",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALInputHintSignalsTest::RunTest(const FString&)
{
	FInputHintFixture F; auto* S=F.Source.Get(); int32 Changes=0;
	const auto Handle=S->OnInputDeviceChanged.AddLambda([&Changes](EHALInputHintDevice) { ++Changes; });
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_LeftX,.1f);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_RightTriggerAxis,0);
	TestEqual(TEXT("Idle axes do not select gamepad"),S->GetCurrentInputDevice(),EHALInputHintDevice::KeyboardMouse);
	FHALInputHintsTestAccess::Key(S,EKeys::Gamepad_FaceButton_Bottom);
	FHALInputHintsTestAccess::Key(S,EKeys::Gamepad_FaceButton_Bottom);
	TestEqual(TEXT("One notification per device change, not per action"),Changes,1);
	FHALInputHintsTestAccess::Mouse(S,FVector2D(.5,.5));
	FHALInputHintsTestAccess::Mouse(S,FVector2D::ZeroVector);
	FHALInputHintsTestAccess::Key(S,EKeys::W,true);
	FHALInputHintsTestAccess::Key(S,FKey());
	TestEqual(TEXT("Jitter, invalid keys and held-key repeats leave Xbox hints intact"),S->GetCurrentInputDevice(),EHALInputHintDevice::Gamepad);
	FHALInputHintsTestAccess::Mouse(S,FVector2D(3,0));
	TestEqual(TEXT("Intentional mouse movement selects keyboard/mouse"),S->GetCurrentInputDevice(),EHALInputHintDevice::KeyboardMouse);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_RightTriggerAxis,.8f);
	TestEqual(TEXT("A real trigger actuation selects Xbox"),S->GetCurrentInputDevice(),EHALInputHintDevice::Gamepad);
	FHALInputHintsTestAccess::Key(S,EKeys::SpaceBar);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_RightTriggerAxis,.9f);
	TestEqual(TEXT("Holding a trigger cannot immediately steal keyboard hints back"),S->GetCurrentInputDevice(),EHALInputHintDevice::KeyboardMouse);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_RightTriggerAxis,.2f);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_RightTriggerAxis,.8f);
	TestEqual(TEXT("The hysteresis band does not rearm the trigger"),S->GetCurrentInputDevice(),EHALInputHintDevice::KeyboardMouse);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_RightTriggerAxis,.1f);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_RightTriggerAxis,.8f);
	TestEqual(TEXT("Release and actuate again selects Xbox"),S->GetCurrentInputDevice(),EHALInputHintDevice::Gamepad);
	FHALInputHintsTestAccess::Key(S,EKeys::LeftMouseButton);
	FHALInputHintsTestAccess::Axis(S,EKeys::MouseX,10);
	TestEqual(TEXT("Mouse axes are not misclassified as gamepad axes"),S->GetCurrentInputDevice(),EHALInputHintDevice::KeyboardMouse);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_LeftX,.7f);
	FHALInputHintsTestAccess::Key(S,EKeys::Enter);
	FHALInputHintsTestAccess::Axis(S,EKeys::Gamepad_LeftX,-.7f);
	TestEqual(TEXT("A deliberate stick reversal selects Xbox"),S->GetCurrentInputDevice(),EHALInputHintDevice::Gamepad);
	S->OnInputDeviceChanged.Remove(Handle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALInputHintIsolationTest,"HAL.FutureCreation.GameFlow.InputHints.LocalPlayerIsolation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALInputHintIsolationTest::RunTest(const FString&)
{
	FInputHintFixture First,Second;
	FHALInputHintsTestAccess::Key(First.Source.Get(),EKeys::Gamepad_FaceButton_Bottom);
	TestEqual(TEXT("The owning player switches to Xbox"),First.Source->GetCurrentInputDevice(),EHALInputHintDevice::Gamepad);
	TestEqual(TEXT("Another local player's presentation is independent"),Second.Source->GetCurrentInputDevice(),EHALInputHintDevice::KeyboardMouse);
	FHALInputHintsTestAccess::Key(Second.Source.Get(),EKeys::Gamepad_FaceButton_Right);
	FHALInputHintsTestAccess::Key(First.Source.Get(),EKeys::W);
	TestEqual(TEXT("Keyboard input cannot overwrite another player's Xbox state"),Second.Source->GetCurrentInputDevice(),EHALInputHintDevice::Gamepad);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALInputHintWidgetsTest,"HAL.FutureCreation.GameFlow.InputHints.SharedWidgetLifecycle",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALInputHintWidgetsTest::RunTest(const FString&)
{
	FInputHintFixture F;
	TStrongObjectPtr<UHALInputHintsWidget> PreMatch(NewObject<UHALInputHintsWidget>()),Match(NewObject<UHALInputHintsWidget>());
	FHALInputHintsTestAccess::ConfigurePanels(PreMatch.Get()); FHALInputHintsTestAccess::ConfigurePanels(Match.Get());
	FHALInputHintsTestAccess::Key(F.Source.Get(),EKeys::Gamepad_FaceButton_Bottom);
	FHALInputHintsTestAccess::Bind(PreMatch.Get(),F.Source.Get()); FHALInputHintsTestAccess::Bind(Match.Get(),F.Source.Get());
	TestTrue(TEXT("PreMatch created after an input change immediately uses Xbox"),FHALInputHintsTestAccess::Shows(PreMatch.Get(),EHALInputHintDevice::Gamepad));
	TestTrue(TEXT("Match shares the state without sharing the Widget instance"),FHALInputHintsTestAccess::Shows(Match.Get(),EHALInputHintDevice::Gamepad));
	PreMatch->SetVisibility(ESlateVisibility::Collapsed);
	FHALInputHintsTestAccess::Key(F.Source.Get(),EKeys::Enter);
	PreMatch->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	TestTrue(TEXT("A hidden screen is already correct when shown again"),FHALInputHintsTestAccess::Shows(PreMatch.Get(),EHALInputHintDevice::KeyboardMouse));
	FHALInputHintsTestAccess::Bind(PreMatch.Get(),F.Source.Get());
	FHALInputHintsTestAccess::Destruct(PreMatch.Get());
	TestFalse(TEXT("Rebinding then destroying a screen leaves no duplicate subscriptions"),F.Source->OnInputDeviceChanged.IsBoundToObject(PreMatch.Get()));
	FHALInputHintsTestAccess::Key(F.Source.Get(),EKeys::Gamepad_FaceButton_Right);
	TestTrue(TEXT("Destroying PreMatch does not disconnect the Match screen"),FHALInputHintsTestAccess::Shows(Match.Get(),EHALInputHintDevice::Gamepad));
	FHALInputHintsTestAccess::Bind(PreMatch.Get(),F.Source.Get());
	TestTrue(TEXT("A reconstructed screen resynchronizes from the surviving local player"),FHALInputHintsTestAccess::Shows(PreMatch.Get(),EHALInputHintDevice::Gamepad));
	FHALInputHintsTestAccess::Destruct(PreMatch.Get()); FHALInputHintsTestAccess::Destruct(Match.Get());
	TestFalse(TEXT("All screen subscriptions are released"),F.Source->OnInputDeviceChanged.IsBound());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSkillKeyTextTest,"HAL.FutureCreation.GameFlow.InputHints.SkillKeyText",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALSkillKeyTextTest::RunTest(const FString&)
{
	FInputHintFixture F;
	TStrongObjectPtr<UHALSkillIconWidget> Widget(NewObject<UHALSkillIconWidget>());
	FHALSkillIconTestAccess::Configure(Widget.Get());
	FHALSkillIconTestAccess::Bind(Widget.Get(),F.Source.Get());
	TestEqual(TEXT("Keyboard initially displays the configured skill key"),FHALSkillIconTestAccess::Text(Widget.Get()),FString(TEXT("RMB")));
	FHALInputHintsTestAccess::Key(F.Source.Get(),EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("A device event immediately replaces the skill text"),FHALSkillIconTestAccess::Text(Widget.Get()),FString(TEXT("LT")));
	Widget->SetVisibility(ESlateVisibility::Collapsed);
	FHALInputHintsTestAccess::Key(F.Source.Get(),EKeys::RightMouseButton);
	Widget->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	TestEqual(TEXT("A hidden icon is current when shown again"),FHALSkillIconTestAccess::Text(Widget.Get()),FString(TEXT("RMB")));
	FHALSkillIconTestAccess::Labels(Widget.Get(),TEXT("F"),TEXT("LB"));
	FHALInputHintsTestAccess::Key(F.Source.Get(),EKeys::Gamepad_LeftShoulder);
	TestEqual(TEXT("Designer labels are configurable instead of hard-coded during updates"),FHALSkillIconTestAccess::Text(Widget.Get()),FString(TEXT("LB")));
	FHALSkillIconTestAccess::Bind(Widget.Get(),nullptr);
	TestEqual(TEXT("A missing local input source falls back to the configured keyboard text"),FHALSkillIconTestAccess::Text(Widget.Get()),FString(TEXT("F")));
	TestFalse(TEXT("The old source is released on fallback"),F.Source->OnInputDeviceChanged.IsBoundToObject(Widget.Get()));
	FHALSkillIconTestAccess::Destruct(Widget.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSkillKeyLifecycleTest,"HAL.FutureCreation.GameFlow.InputHints.SkillKeyLifecycle",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALSkillKeyLifecycleTest::RunTest(const FString&)
{
	FInputHintFixture First,Second;
	TStrongObjectPtr<UHALSkillIconWidget> A(NewObject<UHALSkillIconWidget>()),B(NewObject<UHALSkillIconWidget>());
	FHALSkillIconTestAccess::Configure(A.Get()); FHALSkillIconTestAccess::Configure(B.Get());
	FHALInputHintsTestAccess::Key(First.Source.Get(),EKeys::Gamepad_LeftTrigger);
	FHALSkillIconTestAccess::Bind(A.Get(),First.Source.Get()); FHALSkillIconTestAccess::Bind(B.Get(),Second.Source.Get());
	TestEqual(TEXT("Construction reads the latest device instead of assuming keyboard"),FHALSkillIconTestAccess::Text(A.Get()),FString(TEXT("LT")));
	TestEqual(TEXT("Another local player's skill text stays independent"),FHALSkillIconTestAccess::Text(B.Get()),FString(TEXT("RMB")));
	FHALSkillIconTestAccess::Bind(A.Get(),Second.Source.Get());
	TestFalse(TEXT("Rebinding disconnects the previous player"),First.Source->OnInputDeviceChanged.IsBoundToObject(A.Get()));
	FHALInputHintsTestAccess::Key(First.Source.Get(),EKeys::RightMouseButton);
	FHALInputHintsTestAccess::Key(First.Source.Get(),EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("The old player cannot overwrite rebound text"),FHALSkillIconTestAccess::Text(A.Get()),FString(TEXT("RMB")));
	FHALSkillIconTestAccess::Bind(A.Get(),Second.Source.Get()); FHALSkillIconTestAccess::Destruct(A.Get());
	TestFalse(TEXT("Repeated binding leaves no subscription after destruction"),Second.Source->OnInputDeviceChanged.IsBoundToObject(A.Get()));
	FHALInputHintsTestAccess::Key(Second.Source.Get(),EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("Destroying one icon does not disconnect another"),FHALSkillIconTestAccess::Text(B.Get()),FString(TEXT("LT")));
	FHALSkillIconTestAccess::Bind(A.Get(),Second.Source.Get());
	TestEqual(TEXT("Reconstruction resynchronizes from the surviving player"),FHALSkillIconTestAccess::Text(A.Get()),FString(TEXT("LT")));
	FHALSkillIconTestAccess::Destruct(A.Get()); FHALSkillIconTestAccess::Destruct(B.Get());
	TestFalse(TEXT("Final destruction releases all text subscriptions"),Second.Source->OnInputDeviceChanged.IsBound());
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSkillKeyPreviewTest,"HAL.FutureCreation.GameFlow.InputHints.SkillKeyPreview",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALSkillKeyPreviewTest::RunTest(const FString&)
{
	FInputHintFixture F;
	TStrongObjectPtr<UHALSkillIconWidget> Widget(NewObject<UHALSkillIconWidget>());
	FHALSkillIconTestAccess::Configure(Widget.Get());
	FHALSkillIconTestAccess::Preview(Widget.Get(),EHALInputHintDevice::Gamepad);
	TestEqual(TEXT("Designer can preview the hand-controller label"),FHALSkillIconTestAccess::Text(Widget.Get()),FString(TEXT("LT")));
	FHALSkillIconTestAccess::Preview(Widget.Get(),EHALInputHintDevice::KeyboardMouse);
	TestEqual(TEXT("Designer can preview the keyboard label"),FHALSkillIconTestAccess::Text(Widget.Get()),FString(TEXT("RMB")));
	FHALSkillIconTestAccess::Preview(Widget.Get(),EHALInputHintDevice::Gamepad);
	FHALSkillIconTestAccess::LeaveDesigner(Widget.Get()); FHALSkillIconTestAccess::Bind(Widget.Get(),F.Source.Get());
	TestEqual(TEXT("Runtime state overrides the Designer preview"),FHALSkillIconTestAccess::Text(Widget.Get()),FString(TEXT("RMB")));
	FHALSkillIconTestAccess::Destruct(Widget.Get());
	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSkillKeyBlueprintTest,"HAL.FutureCreation.GameFlow.InputHints.SkillKeyBlueprint",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALSkillKeyBlueprintTest::RunTest(const FString&)
{
	const auto WidgetClass=LoadClass<UHALSkillIconWidget>(nullptr,TEXT("/Game/UI/GameFlow/Components/WBP_GF_SkillIcon.WBP_GF_SkillIcon_C"));
	if (!TestNotNull(TEXT("The saved skill icon inherits its input-text driver"),WidgetClass)) { return false; }
	FInputHintFixture F;
	TStrongObjectPtr<UHALSkillIconWidget> Widget(NewObject<UHALSkillIconWidget>(GetTransientPackage(),WidgetClass));
	if (!TestTrue(TEXT("The real widget initializes its Designer tree"),Widget->Initialize())) { return false; }
	auto* Label=Cast<UTextBlock>(Widget->GetWidgetFromName(TEXT("TXT_InputKey")));
	if (!TestNotNull(TEXT("The existing key TextBlock is still present"),Label)) { return false; }
	const auto Font=Label->GetFont(); const auto Colour=Label->GetColorAndOpacity();
	FHALSkillIconTestAccess::Bind(Widget.Get(),F.Source.Get());
	TestEqual(TEXT("BindWidget updates the real Designer text"),Label->GetText().ToString(),FString(TEXT("RMB")));
	FHALInputHintsTestAccess::Key(F.Source.Get(),EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("The real Blueprint switches to LT"),Label->GetText().ToString(),FString(TEXT("LT")));
	TestTrue(TEXT("Updating text preserves the authored font"),Label->GetFont()==Font);
	TestTrue(TEXT("Updating text preserves the authored colour"),Label->GetColorAndOpacity()==Colour);
	TestNotNull(TEXT("Existing skill refresh remains available"),Widget->FindFunction(TEXT("RefreshSkillIcon")));
	TestNotNull(TEXT("Existing energy presentation remains available"),Widget->FindFunction(TEXT("SetEnergyVisual")));
	FHALSkillIconTestAccess::Destruct(Widget.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSkillChargeCountBlueprintTest, "HAL.FutureCreation.GameFlow.InputHints.SkillChargeCountBlueprint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALSkillChargeCountBlueprintTest::RunTest(const FString&)
{
	const auto* WidgetClass = LoadClass<UHALSkillIconWidget>(nullptr, TEXT("/Game/UI/GameFlow/Components/WBP_GF_SkillIcon.WBP_GF_SkillIcon_C"));
	if (!TestNotNull(TEXT("The saved SkillIcon Blueprint loads"), WidgetClass)) { return false; }
	TStrongObjectPtr<UHALSkillIconWidget> Widget(NewObject<UHALSkillIconWidget>(GetTransientPackage(), WidgetClass));
	if (!Widget->Initialize()) { AddError(TEXT("SkillIcon failed to initialize its Designer tree")); return false; }

	const auto* Count = Widget->GetWidgetFromName(TEXT("OV_ChargeCount"));
	const auto* Plate = Cast<UImage>(Widget->GetWidgetFromName(TEXT("IMG_ChargePlate")));
	const auto* Label = Cast<UTextBlock>(Widget->GetWidgetFromName(TEXT("TXT_ChargeCount")));
	auto* Refresh = Widget->FindFunction(TEXT("RefreshSkillIcon"));
	const auto* Input = Refresh ? FindFProperty<FStructProperty>(Refresh, TEXT("InView")) : nullptr;
	if (!Count || !Plate || !Label || !Input || Input->Struct != FHALRoomView::StaticStruct())
	{
		AddError(TEXT("The real SkillIcon must supply its charge widgets and RefreshSkillIcon View input"));
		return false;
	}
	TestEqual(TEXT("The new overlay starts collapsed"), Count->GetVisibility(), ESlateVisibility::Collapsed);

	FHALRoomView View;
	View.SelectedVehicleId = TEXT("Car_07");
	View.bShowUltimateEnergy = true;
	View.LocalUltimateEnergy.Cost = HALUltimate::SideShiftCost;
	const auto ApplyView = [&]()
	{
		FStructOnScope Params(Refresh);
		Input->CopyCompleteValue(Input->ContainerPtrToValuePtr<void>(Params.GetStructMemory()), &View);
		Widget->ProcessEvent(Refresh, Params.GetStructMemory());
	};
	const auto TestCount = [&](float Energy, bool bCanActivate, const TCHAR* CountText)
	{
		View.LocalUltimateEnergy.Energy = Energy;
		View.LocalUltimateEnergy.bCanActivate = bCanActivate;
		ApplyView();
		TestEqual(TEXT("Car 07 charge count is visible"), Count->GetVisibility(), ESlateVisibility::HitTestInvisible);
		TestEqual(TEXT("The Blueprint shows the stored uses"), Label->GetText().ToString(), FString(CountText));
		const auto PlateTint = Plate->GetBrush().TintColor.GetSpecifiedColor() * Plate->GetColorAndOpacity();
		TestEqual(TEXT("Plate has the specified sRGB tint"), PlateTint.ToFColorSRGB(),
			FColor::FromHex(bCanActivate ? TEXT("FFF5E3") : TEXT("50465F")));
		TestEqual(TEXT("Text has the specified sRGB tint"), Label->GetColorAndOpacity().GetSpecifiedColor().ToFColorSRGB(),
			FColor::FromHex(bCanActivate ? TEXT("30243F") : TEXT("A89BB9")));
	};
	TestCount(0.f, false, TEXT("×0"));
	TestCount(49.9f, false, TEXT("×0"));
	TestCount(50.f, true, TEXT("×1"));
	TestCount(99.9f, true, TEXT("×1"));
	TestCount(100.f, true, TEXT("×2"));
	TestCount(50.f, false, TEXT("×1"));

	View.LocalUltimateEnergy.Cost = 25.f;
	TestCount(100.f, true, TEXT("×4"));
	View.SelectedVehicleId = TEXT("Car_08");
	ApplyView();
	TestEqual(TEXT("Switching cars immediately removes the count from layout"), Count->GetVisibility(), ESlateVisibility::Collapsed);
	View.SelectedVehicleId = TEXT("Car_07");
	View.bShowUltimateEnergy = false;
	ApplyView();
	TestEqual(TEXT("Hidden energy collapses the count"), Count->GetVisibility(), ESlateVisibility::Collapsed);
	View.bShowUltimateEnergy = true;
	View.LocalUltimateEnergy.Cost = 0.f;
	ApplyView();
	TestEqual(TEXT("No initialized cost collapses the count"), Count->GetVisibility(), ESlateVisibility::Collapsed);
	return true;
}
#endif
