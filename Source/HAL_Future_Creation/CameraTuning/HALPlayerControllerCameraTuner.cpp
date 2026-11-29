#include "../HALPlayerController.h"
#if WITH_EDITOR
#include "HALCameraTuningSession.h"
#include "SHALCameraTuner.h"
#include "../HALVehicleTestPlayerController.h"
#include "../TestVehiclePawn.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/UserInterfaceSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SDPIScaler.h"
#endif

void AHALPlayerController::HALCameraTuner()
{
#if WITH_EDITOR
	if (IsCameraTunerOpen()) { CloseCameraTuner(true); return; }
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (IsDriveTunerEditing()) { HALDriveTuner(); }
#endif
	auto* Local = GetLocalPlayer();
	if (!IsLocalController() || !Local || !Local->ViewportClient || !FSlateApplication::IsInitialized()) { return; }
	if (auto* TestPC = Cast<AHALVehicleTestPlayerController>(this)) { TestPC->FinishCameraNavigation(); }
	auto* Vehicle = Cast<ATestVehiclePawn>(GetPawn());
	if (Vehicle) { Vehicle->NeutralizeInputForMenu(); }
	bCursorBeforeTuner = bShowMouseCursor;
	bUIOnlyBeforeTuner = Local->ViewportClient->IgnoreInput();
	FocusBeforeTuner = FSlateApplication::Get().GetUserFocusedWidget(Local->GetControllerId());
	auto Size = TAttribute<FVector2D>::Create(TAttribute<FVector2D>::FGetter::CreateWeakLambda(this,[this]{
		int32 X, Y; GetViewportSize(X,Y); return FVector2D(X,Y);
	}));
	auto* Profile = FHALCameraTuningSession::ProfileFor(this);
	auto Panel = HALCameraTuning::MakePanel(Profile, Vehicle ? Vehicle->GetVehicleDefinition() : nullptr, Size,
		FSimpleDelegate::CreateWeakLambda(this,[this]{ CloseCameraTuner(true); }));
	// Keep number fields readable even in the 960 x 540 local multiplayer launch windows.
	CameraTunerPanel = SNew(SDPIScaler).DPIScale_Lambda([Size]{
		const float Scale = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(Size.Get().IntPoint());
		return 1.f / FMath::Clamp(Scale, .5f, 1.f);
	})[Panel];
	// The selection and pause screens use the window overlay above the per-player game layer.
	Local->ViewportClient->AddViewportWidgetContent(CameraTunerPanel.ToSharedRef(), 10000);
	bShowMouseCursor = true;
	FInputModeUIOnly Mode;
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock).SetWidgetToFocus(Panel);
	SetInputMode(Mode);
	UE_LOG(LogTemp, Display, TEXT("CameraTuner opened: %s on %s"), *GetNameSafe(Profile), *GetName());
#endif
}

#if WITH_EDITOR
void AHALPlayerController::CloseCameraTuner(bool bRestoreInput)
{
	if (!CameraTunerPanel) { return; }
	auto* Local = GetLocalPlayer();
	if (Local && Local->ViewportClient) { Local->ViewportClient->RemoveViewportWidgetContent(CameraTunerPanel.ToSharedRef()); }
	CameraTunerPanel.Reset();
	if (bRestoreInput && Local && Local->ViewportClient)
	{
		bShowMouseCursor = bCursorBeforeTuner;
		if (bUIOnlyBeforeTuner)
		{
			FInputModeUIOnly Mode; Mode.SetWidgetToFocus(FocusBeforeTuner.Pin()); SetInputMode(Mode);
		}
		else if (bCursorBeforeTuner)
		{
			FInputModeGameAndUI Mode; Mode.SetHideCursorDuringCapture(false).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock)
				.SetWidgetToFocus(FocusBeforeTuner.Pin()); SetInputMode(Mode);
		}
		else { SetInputMode(FInputModeGameOnly()); }
		RefreshRoomUI();
	}
	FocusBeforeTuner.Reset();
}
#endif
