#include "../HALPlayerController.h"
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "HALDriveTuningSession.h"
#include "SHALDriveTuner.h"
#include "../ArcadeVehicleMovementComponent.h"
#include "../HALMovementEffectBridge.h"
#include "../HALVehicleTestPlayerController.h"
#include "../TestVehiclePawn.h"
#include "../VehicleDefinition.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateApplication.h"
#include "TimerManager.h"

namespace
{
	ATestVehiclePawn* ConfiguredVehicle(AHALPlayerController& PC)
	{
		auto* Car = Cast<ATestVehiclePawn>(PC.GetPawn());
		return Car && Car->GetConfigurationSource()==EVehicleConfigurationSource::Definition && Car->IsConfigurationValid()
			&& Car->GetVehicleDefinition() ? Car : nullptr;
	}
}
#endif

void AHALPlayerController::SetPawn(APawn* InPawn)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (DriveSession && DriveTuningPawn.Get() != InPawn) { EndDriveTuning(true); }
	if (HasAuthority() && GetPawn() && GetPawn()!=InPawn)
	{
		if (auto* Bridge = GetPawn()->FindComponentByClass<UHALMovementEffectBridge>()) { Bridge->SetDriveTuning({}); }
	}
#endif
	Super::SetPawn(InPawn);
}

void AHALPlayerController::HALDriveTuner()
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	auto* Local = GetLocalPlayer();
	if (!IsLocalController() || !Local || !Local->ViewportClient || !FSlateApplication::IsInitialized()) { return; }
	if (bDriveTunerEditing)
	{
		QueueDrivingTrial(true);
		bDriveTunerEditing = false;
		RestoreDrivingInput();
		return;
	}
#if WITH_EDITOR
	if (IsCameraTunerOpen()) { CloseCameraTuner(true); }
#endif
	auto* Vehicle = ConfiguredVehicle(*this);
	if (!Vehicle) { ClientMessage(TEXT("驾驶调参需要先驾驶一辆已配置车型 DA 的车。")); return; }
	if (DriveSession && DriveTuningPawn.Get()!=Vehicle) { EndDriveTuning(false); }
	if (!DriveSession)
	{
		DriveTuningPawn = Vehicle;
		// Asset changes are restricted to the explicit Save action.
		DriveSession = MakeShared<FHALDriveTuningSession>(*const_cast<UVehicleDefinition*>(Vehicle->GetVehicleDefinition()));
		DrivePanel = HALDrivingTuning::MakePanel(*this,DriveSession.ToSharedRef());
		Local->ViewportClient->AddViewportWidgetContent(DrivePanel.ToSharedRef(),9999);
	}
	if (auto* TestPC=Cast<AHALVehicleTestPlayerController>(this)) { TestPC->FinishCameraNavigation(); }
	Vehicle->NeutralizeInputForMenu();
	bDrivePreviousCursor = bShowMouseCursor;
	bDrivePreviousUIOnly = Local->ViewportClient->IgnoreInput();
	DrivePreviousFocus = FSlateApplication::Get().GetUserFocusedWidget(Local->GetControllerId());
	bDriveTunerEditing = true;
	bShowMouseCursor = true;
	FInputModeUIOnly Mode;
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock).SetWidgetToFocus(DrivePanel);
	SetInputMode(Mode);
#endif
}

void AHALPlayerController::HALDriveCompare()
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (DriveSession) { SelectDrivingTrial(!DriveSession->IsTrial()); }
#endif
}

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
void AHALPlayerController::RestoreDrivingInput()
{
	auto* Local = GetLocalPlayer();
	if (!Local || !Local->ViewportClient) { return; }
	bShowMouseCursor = bDrivePreviousCursor;
	if (bDrivePreviousUIOnly)
	{
		FInputModeUIOnly Mode; Mode.SetWidgetToFocus(DrivePreviousFocus.Pin()); SetInputMode(Mode);
	}
	else if (bDrivePreviousCursor)
	{
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock).SetWidgetToFocus(DrivePreviousFocus.Pin());
		SetInputMode(Mode);
	}
	else { SetInputMode(FInputModeGameOnly()); }
	FlushPressedKeys();
	DrivePreviousFocus.Reset();
	RefreshRoomUI();
}

void AHALPlayerController::EndDriveTuning(bool bRestoreInput)
{
	if (!DriveSession) { return; }
	GetWorldTimerManager().ClearTimer(DriveSendTimer);
	auto* Local = GetLocalPlayer();
	if (Local && Local->ViewportClient && DrivePanel) { Local->ViewportClient->RemoveViewportWidgetContent(DrivePanel.ToSharedRef()); }
	const bool bRestore = bDriveTunerEditing && bRestoreInput;
	bDriveTunerEditing = false;
	DrivePanel.Reset();
	DriveSession.Reset();
	DriveTuningPawn.Reset();
	DriveTunerMessage.Reset();
	if (bRestore) { RestoreDrivingInput(); }
	DrivePreviousFocus.Reset();
}

void AHALPlayerController::SelectDrivingTrial(bool bTrial)
{
	if (!DriveSession || DriveTuningPawn.Get()!=GetPawn()) { return; }
	DriveSession->SelectTrial(bTrial);
	QueueDrivingTrial(true);
}

void AHALPlayerController::QueueDrivingTrial(bool bImmediate)
{
	if (!DriveSession) { return; }
	auto& Timers = GetWorldTimerManager();
	if (bImmediate)
	{
		Timers.ClearTimer(DriveSendTimer);
		SendDrivingTrial();
	}
	else if (!Timers.IsTimerActive(DriveSendTimer))
	{
		DriveTunerMessage=TEXT("正在试调…");
		Timers.SetTimer(DriveSendTimer,this,&ThisClass::SendDrivingTrial,.15f,false);
	}
}

void AHALPlayerController::SendDrivingTrial()
{
	auto* Car = ConfiguredVehicle(*this);
	if (!DriveSession || !Car || Car!=DriveTuningPawn.Get() || Car->GetVehicleDefinition()!=DriveSession->Source()) { return; }
	const auto* Bridge = Car->FindComponentByClass<UHALMovementEffectBridge>();
	if (!Bridge || !Bridge->GetBindingEpoch().IsValid())
	{
		DriveTunerMessage=TEXT("等待车辆物理就绪");
		GetWorldTimerManager().SetTimer(DriveSendTimer,this,&ThisClass::SendDrivingTrial,.25f,false);
		return;
	}
	DriveTunerMessage=TEXT("正在同步驾驶参数");
	ServerDriveTuning(Car,Bridge->GetBindingEpoch(),++DriveRequestId,DriveSession->Active());
}

void AHALPlayerController::SaveDrivingTrial()
{
	const auto* Car = ConfiguredVehicle(*this);
	if (!DriveSession || !bDriveTunerEditing || !Car || Car!=DriveTuningPawn.Get() || Car->GetVehicleDefinition()!=DriveSession->Source()) { return; }
	FString Result;
	if (DriveSession->Save(Result)) { QueueDrivingTrial(true); }
	DriveTunerMessage=MoveTemp(Result);
}
#endif

void AHALPlayerController::ServerDriveTuning_Implementation(APawn* ExpectedPawn, FGuid Epoch, uint32 RequestId, const FHALDriveTuningValues& Values)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	auto* Car = ConfiguredVehicle(*this);
	bool bAccepted = false;
	if (Car && Car==ExpectedPawn && Car->GetController()==this && Values.Values.Num()==FHALDriveTuningValues::Count && Values.IsValid())
	{
		auto* Bridge = Car->FindComponentByClass<UHALMovementEffectBridge>();
		auto* Movement = Car->FindComponentByClass<UArcadeVehicleMovementComponent>();
		if (Bridge && Movement && Epoch.IsValid() && Bridge->GetBindingEpoch()==Epoch)
		{
			const auto Authored = Movement->GetAuthoredDriving();
			// Accept authorable values only for this avatar. Bound large values before they reach Chaos.
			static const float Ceilings[] = {40000,30000,40000,120,200,200,100,10000,1,100,20,10000,1,50000};
			static_assert(UE_ARRAY_COUNT(Ceilings)==FHALDriveTuningValues::Count);
			bool bInRange = true;
			for (int32 I=0; I<Values.Values.Num(); ++I)
			{
				if (Values.Values[I]>FMath::Max(Ceilings[I],Authored.Values[I]*2.f)) { bInRange=false; break; }
			}
			if (bInRange) { bAccepted = Bridge->SetDriveTuning(Values==Authored ? FHALDriveTuningValues{} : Values); }
		}
	}
	ClientDriveTuningResult(ExpectedPawn,RequestId,bAccepted);
#endif
}

void AHALPlayerController::ClientDriveTuningResult_Implementation(APawn* ExpectedPawn, uint32 RequestId, bool bAccepted)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (DriveSession && ExpectedPawn==DriveTuningPawn.Get() && RequestId==DriveRequestId)
	{
		if (!bAccepted) { DriveTunerMessage=TEXT("服务器未接受本次试调，请确认当前车辆后重试。"); }
		else if (DriveTunerMessage==TEXT("正在同步驾驶参数")) { DriveTunerMessage=TEXT("已同步到当前车辆"); }
	}
#endif
}
