#include "HALVehicleTestPlayerController.h"
#include "HALDrivingControls.h"

#include "HALVehicleTestGameMode.h"
#include "HALDynamicCameraComponent.h"
#include "HALPlayerState.h"
#include "HALAbilitySystemComponent.h"
#include "HALHealthAttributeSet.h"
#include "TestVehiclePawn.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "InputCoreTypes.h"
#include "Framework/Commands/InputChord.h"
#include "UnrealClient.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	constexpr float MinimumObservationDistance=25.f;
	constexpr float MaximumObservationDistance=50000.f;

	/** Private Slate implementation owned by the test controller; no separate UObject/widget asset. */
	class SHALVehicleTestPanel final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SHALVehicleTestPanel) {} SLATE_ARGUMENT(AHALVehicleTestPlayerController*, Controller) SLATE_END_ARGS()
		void Construct(const FArguments& Args)
		{
			Controller=Args._Controller;
			if (const auto* PC=Controller.Get())
			{
				if (const auto* Mode=PC->GetWorld()->GetAuthGameMode<AHALVehicleTestGameMode>())
				{ for (const auto& Class:Mode->GetTestVehicleClasses()) { VehicleOptions.Add(MakeShared<TSubclassOf<ATestVehiclePawn>>(Class)); } }
			}
			if (!VehicleOptions.IsEmpty()) { SelectedVehicle=VehicleOptions[0]; SelectedOpponent=VehicleOptions[0]; }
			ChildSlot
			[
				SNew(SOverlay).Visibility(EVisibility::SelfHitTestInvisible)
				+SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(12)
				[
					SNew(SBox).WidthOverride(360)
					[
						SAssignNew(PanelBorder,SBorder).Padding(12).BorderBackgroundColor(FLinearColor(0.025f,0.03f,0.04f,0.92f))
						[
							SNew(SVerticalBox)
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[SNew(STextBlock).Text(FText::FromString(TEXT("SINGLE VEHICLE TEST")))]
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[
								SNew(SComboBox<TSharedPtr<TSubclassOf<ATestVehiclePawn>>>).IsFocusable(false)
								.OptionsSource(&VehicleOptions).InitiallySelectedItem(SelectedVehicle)
								.OnGenerateWidget_Lambda([](const auto Option){ return SNew(STextBlock).Text(VehicleLabel(Option)); })
								.OnSelectionChanged_Lambda([this](const auto Option,ESelectInfo::Type){ SelectedVehicle=Option; })
								[SNew(STextBlock).Text_Lambda([this]{ return VehicleLabel(SelectedVehicle); })]
							]
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[SNew(SButton).Tag(TEXT("HALVehicleTest.Apply")).IsFocusable(false).Text(FText::FromString(TEXT("Apply selected vehicle")))
								.OnClicked_Lambda([this]{ if (auto* PC=Controller.Get();PC && SelectedVehicle.IsValid()) { PC->ApplyTestVehicle(*SelectedVehicle); } return FReply::Handled(); })]
							+SVerticalBox::Slot().AutoHeight().Padding(0,4,0,4)
							[SNew(STextBlock).Text(FText::FromString(TEXT("OPPONENT CAR (undriven, spawns ahead of you)")))]
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[
								SNew(SComboBox<TSharedPtr<TSubclassOf<ATestVehiclePawn>>>).IsFocusable(false)
								.OptionsSource(&VehicleOptions).InitiallySelectedItem(SelectedOpponent)
								.OnGenerateWidget_Lambda([](const auto Option){ return SNew(STextBlock).Text(VehicleLabel(Option)); })
								.OnSelectionChanged_Lambda([this](const auto Option,ESelectInfo::Type){ SelectedOpponent=Option; })
								[SNew(STextBlock).Text_Lambda([this]{ return VehicleLabel(SelectedOpponent); })]
							]
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[
								SNew(SHorizontalBox)
								+SHorizontalBox::Slot().FillWidth(1).Padding(0,0,4,0)
								[SNew(SButton).Tag(TEXT("HALVehicleTest.Opponent")).IsFocusable(false).Text(FText::FromString(TEXT("Spawn / replace opponent")))
									.OnClicked_Lambda([this]{ if (auto* PC=Controller.Get();PC && SelectedOpponent.IsValid()) { PC->ApplyOpponentVehicle(*SelectedOpponent); } return FReply::Handled(); })]
								+SHorizontalBox::Slot().AutoWidth()
								[SNew(SButton).Tag(TEXT("HALVehicleTest.OpponentRemove")).IsFocusable(false).Text(FText::FromString(TEXT("Remove")))
									.OnClicked_Lambda([this]{ if (auto* PC=Controller.Get()) { PC->RemoveOpponentVehicle(); } return FReply::Handled(); })]
							]
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[SNew(SButton).Tag(TEXT("HALVehicleTest.Camera")).IsFocusable(false)
								.Text_Lambda([this]{ const auto* PC=Controller.Get(); return FText::FromString(PC && PC->IsObservationCameraActive()?TEXT("Switch to vehicle camera [F2]"):TEXT("Switch to observation camera [F2]")); })
								.OnClicked_Lambda([this]{ if (auto* PC=Controller.Get()) { PC->ToggleTestCamera(); } return FReply::Handled(); })]
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[SNew(SButton).Tag(TEXT("HALVehicleTest.DrivingMode")).IsFocusable(false)
								.Text_Lambda([this]{ auto* Options=UHALDrivingControls::For(Controller.Get()); return Options ? Options->OptionLabel() : FText::GetEmpty(); })
								.OnClicked_Lambda([this]{ if (auto* Options=UHALDrivingControls::For(Controller.Get())) { Options->Toggle(); } return FReply::Handled(); })]
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[SNew(SButton).Tag(TEXT("HALVehicleTest.Focus")).IsFocusable(false).Text(FText::FromString(TEXT("Focus vehicle from the side")))
								.OnClicked_Lambda([this]{ if (auto* PC=Controller.Get()) { if (!PC->IsObservationCameraActive()) { PC->ToggleTestCamera(); } else { PC->FocusObservationCamera(); } } return FReply::Handled(); })]
							+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
							[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]{
								const auto* PC=Controller.Get();
								const auto* Mode=PC && PC->GetWorld()?PC->GetWorld()->GetAuthGameMode<AHALVehicleTestGameMode>():nullptr;
								const auto* PS=PC?PC->GetPlayerState<AHALPlayerState>():nullptr;
								const auto* ASC=PS?PS->GetHALAbilitySystemComponent():nullptr;
								const auto* HP=ASC?ASC->GetSet<UHALHealthAttributeSet>():nullptr;
								return FText::FromString(FString::Printf(TEXT("%s\nOpponent: %s\nPawn: %s\nGAS: %s  HP: %.0f / %.0f"),Mode?*Mode->GetTestStatus():TEXT("Vehicle Test GameMode required"),Mode?*Mode->GetOpponentStatus():TEXT("none"),*GetNameSafe(PC?PC->GetPawn():nullptr),ASC && PC && ASC->GetAvatarActor()==PC->GetPawn() && ASC->IsHealthInitialized()?TEXT("Ready"):TEXT("Waiting"),HP?HP->GetCurrentHP():0.f,HP?HP->GetMaxHP():0.f));
							})]
							+SVerticalBox::Slot().AutoHeight()
							[SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(TEXT("Observation: Alt + LMB orbit, Alt + MMB zoom, Alt + RMB pan. Wheel: zoom. Release the gesture to drive.\nVehicle camera: hold MMB for mouse look. RMB: vehicle skill.")))]
						]
					]
				]
			];
		}
		bool IsPointerOverPanel() const { return PanelBorder.IsValid() && PanelBorder->IsHovered(); }
	private:
		static FText VehicleLabel(const TSharedPtr<TSubclassOf<ATestVehiclePawn>>& Option)
		{
			FString Name=Option.IsValid() && Option->Get()?Option->Get()->GetName():TEXT("No configured vehicle");
			Name.RemoveFromEnd(TEXT("_C"));
			return FText::FromString(Name);
		}
		TWeakObjectPtr<AHALVehicleTestPlayerController> Controller;
		TSharedPtr<SBorder> PanelBorder;
		TArray<TSharedPtr<TSubclassOf<ATestVehiclePawn>>> VehicleOptions;
		TSharedPtr<TSubclassOf<ATestVehiclePawn>> SelectedVehicle;
		TSharedPtr<TSubclassOf<ATestVehiclePawn>> SelectedOpponent;
	};
}

AHALVehicleTestPlayerController::AHALVehicleTestPlayerController()
{ bAutoManageActiveCameraTarget=false; }

void AHALVehicleTestPlayerController::BeginPlay()
{
	// Keep HAL inheritance for GAS lifecycle/debug commands, but skip its lobby, room delegates and readiness timer.
	APlayerController::BeginPlay();
	if (IsLocalController() && GetLocalPlayer())
	{
		if (UGameViewportClient* Viewport=GetLocalPlayer()->ViewportClient)
		{
			TestPanel=SNew(SHALVehicleTestPanel).Controller(this).Visibility(EVisibility::SelfHitTestInvisible);
			TestPanelViewport=Viewport;
			TestPanelPlayer=GetLocalPlayer();
			Viewport->AddViewportWidgetForPlayer(GetLocalPlayer(),TestPanel.ToSharedRef(),200);
		}
		ApplyTestInputMode();
	}
	RefreshTestView();
}

void AHALVehicleTestPlayerController::SetupInputComponent()
{
	// Fred uses its own camera and test tools, plus the same local menu keys as the arena.
	APlayerController::SetupInputComponent();
	BindLocalMenuKeys();
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	InputComponent->BindKey(EKeys::F6,IE_Pressed,this,&ThisClass::HALDriveTuner);
	InputComponent->BindKey(EKeys::F5,IE_Pressed,this,&ThisClass::HALDriveCompare);
#endif
#if WITH_EDITOR
	InputComponent->BindKey(EKeys::F7,IE_Pressed,this,&ThisClass::HALCameraTuner);
#endif
	InputComponent->BindKey(EKeys::F2,IE_Pressed,this,&ThisClass::ToggleTestCamera);
	InputComponent->BindKey(EKeys::MiddleMouseButton,IE_Pressed,this,&ThisClass::BeginCameraNavigation).bConsumeInput=false;
	InputComponent->BindKey(EKeys::MiddleMouseButton,IE_Released,this,&ThisClass::FinishCameraNavigation).bConsumeInput=false;
	InputComponent->BindKey(FInputChord(EKeys::LeftMouseButton,false,false,true,false),IE_Pressed,this,&ThisClass::BeginObservationOrbit);
	InputComponent->BindKey(FInputChord(EKeys::MiddleMouseButton,false,false,true,false),IE_Pressed,this,&ThisClass::BeginObservationZoom);
	InputComponent->BindKey(FInputChord(EKeys::RightMouseButton,false,false,true,false),IE_Pressed,this,&ThisClass::BeginObservationPan);
	InputComponent->BindAxisKey(EKeys::MouseWheelAxis,this,&ThisClass::OnObservationWheel).bConsumeInput=false;
}

bool AHALVehicleTestPlayerController::IsPointerOnPanel() const
{ return TestPanel.IsValid() && StaticCastSharedPtr<SHALVehicleTestPanel>(TestPanel)->IsPointerOverPanel(); }

bool AHALVehicleTestPlayerController::BypassesRoomReadiness(const APawn* Pawn)
{
	const auto* PC=Pawn?Cast<AHALVehicleTestPlayerController>(Pawn->GetController()):nullptr;
	return PC && PC->IsLocalController() && AHALVehicleTestGameMode::IsTestWorld(PC->GetWorld());
}

bool AHALVehicleTestPlayerController::AllowsVehicleCameraInput(const APlayerController* Controller)
{
	const auto* PC=Cast<AHALVehicleTestPlayerController>(Controller);
	return Controller && (!Controller->bShowMouseCursor || (PC && !PC->bObservationView));
}

bool AHALVehicleTestPlayerController::AllowsVehicleCameraMouseInput(const AController* Controller)
{
	const auto* PC=Cast<AHALVehicleTestPlayerController>(Controller);
	return !PC || (!PC->bObservationView && PC->bCameraNavigation);
}

void AHALVehicleTestPlayerController::TickActor(float Dt,ELevelTick TickType,FActorTickFunction& ThisTickFunction)
{
	// A solo test has no match roster. Only run the camera handoff while its own car is being recalled.
	APlayerController::TickActor(Dt,TickType,ThisTickFunction);
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (!GetPawn() && IsWatchingElimination()) { UpdateRoundSpectator(Dt); }
#endif
}

void AHALVehicleTestPlayerController::PostSeamlessTravel()
{
	// An explicit developer travel must not restart HAL's room readiness polling.
	APlayerController::PostSeamlessTravel();
}

void AHALVehicleTestPlayerController::ApplyTestInputMode()
{
	if (!GetLocalPlayer()) { return; }
	bShowMouseCursor=!bCameraNavigation;
	if (bCameraNavigation) { SetInputMode(FInputModeGameOnly()); }
	else
	{
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		SetInputMode(Mode);
	}
}

void AHALVehicleTestPlayerController::BeginCameraNavigation()
{
	// The unmodified middle button controls mouse look in the vehicle view.
	if (bObservationView || IsPointerOnPanel()) { return; }
	bCameraNavigation=true;
	ApplyTestInputMode();
}

bool AHALVehicleTestPlayerController::IsAltHeld() const
{ return IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt); }

bool AHALVehicleTestPlayerController::IsCameraViewportFocused() const
{
	const auto* LocalPlayerRef=GetLocalPlayer();
	const auto* Viewport=LocalPlayerRef && LocalPlayerRef->ViewportClient?LocalPlayerRef->ViewportClient->Viewport:nullptr;
	return Viewport && Viewport->HasFocus() && Viewport->IsForegroundWindow();
}

void AHALVehicleTestPlayerController::BeginObservationOrbit() { BeginObservationDrag(EObservationDrag::Orbit); }
void AHALVehicleTestPlayerController::BeginObservationZoom() { BeginObservationDrag(EObservationDrag::Zoom); }
void AHALVehicleTestPlayerController::BeginObservationPan() { BeginObservationDrag(EObservationDrag::Pan); }

void AHALVehicleTestPlayerController::BeginObservationDrag(EObservationDrag Drag)
{
	if (!bObservationView || !ObservationCamera || !IsAltHeld() || IsPointerOnPanel() || !IsCameraViewportFocused()) { return; }
	ObservationDrag=Drag;
	if (bCameraNavigation) { return; }
	bCameraNavigation=true;
	if (auto* Vehicle=Cast<ATestVehiclePawn>(GetPawn())) { Vehicle->SetMenuInputActive(true); }
	ApplyTestInputMode();
}

void AHALVehicleTestPlayerController::FinishCameraNavigation()
{
	if (!bCameraNavigation) { return; }
	bCameraNavigation=false;
	ObservationDrag=EObservationDrag::None;
	if (bObservationView)
	{ if (auto* Vehicle=Cast<ATestVehiclePawn>(GetPawn())) { Vehicle->SetMenuInputActive(false); } }
	ApplyTestInputMode();
}

void AHALVehicleTestPlayerController::ToggleTestCamera()
{
	FinishCameraNavigation();
	if (!bObservationView)
	{
		if (!GetPawn()) { return; }
		if (!ObservationCamera)
		{
			FActorSpawnParameters Params; Params.ObjectFlags|=RF_Transient;
			ObservationCamera=GetWorld()->SpawnActor<ACameraActor>(Params);
			if (!ObservationCamera) { return; }
			ObservationCamera->SetReplicates(false);
		}
		bObservationView=true;
		FocusObservationCamera();
	}
	else { bObservationView=false; }
	RefreshTestView();
	ApplyTestInputMode();
}

void AHALVehicleTestPlayerController::FocusObservationCamera()
{
	const APawn* ControlledVehicle=GetPawn();
	if (!ControlledVehicle || !ObservationCamera) { return; }
	FinishCameraNavigation();
	const auto* Body=Cast<UPrimitiveComponent>(ControlledVehicle->GetRootComponent());
	const FVector Focus=Body?Body->Bounds.Origin:ControlledVehicle->GetActorLocation();
	ObservationPivot=Focus;
	FVector Right=FVector::VectorPlaneProject(ControlledVehicle->GetActorRightVector(),FVector::UpVector).GetSafeNormal();
	if (Right.IsNearlyZero()) { Right=FVector::RightVector; }
	const FVector Location=Focus+Right*ObservationDistance+FVector::UpVector*FMath::Max(60.f,ObservationDistance*0.18f);
	ObservationCamera->SetActorLocationAndRotation(Location,(Focus-Location).Rotation());
	ObservationCamera->GetCameraComponent()->SetFieldOfView(60);
}

void AHALVehicleTestPlayerController::OnPossess(APawn* NewPawn)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	ClearRoundSpectator();
	bAutoManageActiveCameraTarget = false;
#endif
	Super::OnPossess(NewPawn);
	RefreshTestView();
}

void AHALVehicleTestPlayerController::SetTestPanelVisible(bool bVisible)
{
	if (TestPanel) { TestPanel->SetVisibility(bVisible ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed); }
}

void AHALVehicleTestPlayerController::RefreshTestView()
{
	if (APawn* ControlledVehicle=GetPawn())
	{
		if (auto* Camera=ControlledVehicle->FindComponentByClass<UHALDynamicCameraComponent>()) { Camera->ClearObservationInput(); }
		if (bObservationView && ObservationCamera) { FocusObservationCamera(); SetViewTarget(ObservationCamera); }
		else { SetViewTarget(ControlledVehicle); }
	}
}

void AHALVehicleTestPlayerController::ApplyTestVehicle(TSubclassOf<ATestVehiclePawn> Class)
{
	if (auto* Mode=GetWorld()->GetAuthGameMode<AHALVehicleTestGameMode>()) { Mode->ChangeTestVehicle(this,Class); }
	ApplyTestInputMode();
}

void AHALVehicleTestPlayerController::ApplyOpponentVehicle(TSubclassOf<ATestVehiclePawn> Class)
{
	if (auto* Mode=GetWorld()->GetAuthGameMode<AHALVehicleTestGameMode>()) { Mode->ChangeOpponentVehicle(this,Class); }
	ApplyTestInputMode();
}

void AHALVehicleTestPlayerController::RemoveOpponentVehicle()
{
	if (auto* Mode=GetWorld()->GetAuthGameMode<AHALVehicleTestGameMode>()) { Mode->RemoveOpponentVehicle(); }
	ApplyTestInputMode();
}

void AHALVehicleTestPlayerController::PlayerTick(float Dt)
{
	Super::PlayerTick(Dt);
	if (!bCameraNavigation) { return; }
	if (!IsCameraViewportFocused()) { FinishCameraNavigation(); return; }
	if (!bObservationView)
	{ if (!IsInputKeyDown(EKeys::MiddleMouseButton)) { FinishCameraNavigation(); } return; }
	const FKey Button=ObservationDrag==EObservationDrag::Orbit?EKeys::LeftMouseButton:
		ObservationDrag==EObservationDrag::Zoom?EKeys::MiddleMouseButton:EKeys::RightMouseButton;
	if (!IsAltHeld() || !IsInputKeyDown(Button) || ObservationDrag==EObservationDrag::None)
	{ FinishCameraNavigation(); return; }
	float MouseX=0,MouseY=0; GetInputMouseDelta(MouseX,MouseY);
	ApplyObservationDrag(MouseX,MouseY);
}

void AHALVehicleTestPlayerController::ApplyObservationDrag(float MouseX,float MouseY)
{
	if (!bObservationView || !ObservationCamera || !FMath::IsFinite(MouseX) || !FMath::IsFinite(MouseY)) { return; }
	if (ObservationDrag==EObservationDrag::Zoom)
	{ ZoomObservationCamera((MouseX+MouseY)*ObservationZoomSensitivity); return; }
	const float Distance=FMath::Clamp(float((ObservationCamera->GetActorLocation()-ObservationPivot).Size()),MinimumObservationDistance,MaximumObservationDistance);
	FRotator Rotation=ObservationCamera->GetActorRotation();
	if (ObservationDrag==EObservationDrag::Orbit)
	{
		Rotation.Yaw+=MouseX*ObservationLookSensitivity;
		Rotation.Pitch=FMath::Clamp(Rotation.Pitch-MouseY*ObservationLookSensitivity,-89.f,89.f);
		ObservationCamera->SetActorLocationAndRotation(ObservationPivot-Rotation.Vector()*Distance,Rotation);
	}
	else if (ObservationDrag==EObservationDrag::Pan)
	{
		int32 Width=0,Height=0; GetViewportSize(Width,Height);
		const float CmPerPixel=2.f*Distance*FMath::Tan(FMath::DegreesToRadians(ObservationCamera->GetCameraComponent()->FieldOfView*0.5f))/(Width>0?Width:1280);
		const FRotationMatrix Basis(Rotation);
		const FVector Offset=(-Basis.GetUnitAxis(EAxis::Y)*MouseX+Basis.GetUnitAxis(EAxis::Z)*MouseY)*CmPerPixel*ObservationPanSensitivity;
		ObservationPivot+=Offset;
		ObservationCamera->AddActorWorldOffset(Offset);
	}
}

void AHALVehicleTestPlayerController::ZoomObservationCamera(float Amount)
{
	if (!bObservationView || !ObservationCamera || !FMath::IsFinite(Amount)) { return; }
	const float Distance=FMath::Max(float((ObservationCamera->GetActorLocation()-ObservationPivot).Size()),MinimumObservationDistance);
	const float NextDistance=FMath::Clamp(Distance*FMath::Exp(-FMath::Clamp(Amount,-5.f,5.f)),MinimumObservationDistance,MaximumObservationDistance);
	ObservationCamera->SetActorLocation(ObservationPivot-ObservationCamera->GetActorForwardVector()*NextDistance);
}

void AHALVehicleTestPlayerController::OnObservationWheel(float Steps)
{
	if (FMath::IsNearlyZero(Steps) || IsPointerOnPanel() || !IsCameraViewportFocused()) { return; }
	ZoomObservationCamera(Steps*ObservationZoomSensitivity*30.f);
}

void AHALVehicleTestPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
	if (TestPanel.IsValid())
	{
		if (auto* Viewport=TestPanelViewport.Get()) { Viewport->RemoveViewportWidgetForPlayer(TestPanelPlayer.Get(),TestPanel.ToSharedRef()); }
		TestPanel.Reset(); TestPanelViewport.Reset(); TestPanelPlayer.Reset();
	}
	if (ObservationCamera) { ObservationCamera->Destroy(); ObservationCamera=nullptr; }
	Super::EndPlay(Reason);
}
