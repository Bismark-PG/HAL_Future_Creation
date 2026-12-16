#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
#include "../HALIncomingBallWidget.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALRoomComponent.h"
#include "../HALTravelLoadingWidget.h"
#include "Camera/CameraActor.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Misc/CommandLine.h"
#include "UnrealClient.h"

namespace
{
	class FLocalCarSpectatorRound : public IAutomationLatentCommand
	{
	public:
		explicit FLocalCarSpectatorRound(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override;
	private:
		bool CheckMarker(AHALPlayerController& PC, const TCHAR* Phase);
		bool CheckSpectating(AHALPlayerController& PC, const FHALRoomData& Room);
		void Capture(AHALPlayerController& PC, const TCHAR* Phase);
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds() + 160.;
		const bool bClientVictim = FParse::Param(FCommandLine::Get(), TEXT("HALViewClientVictim"));
		bool PracticeSeen = false, MatchSeen = false, ClientHit = false;
		int32 CameraStep = 0;
		double Next = 0., FinishAt = 0.;
		TWeakObjectPtr<AHALPlayerState> NextVictim;
	};

	const UHALIncomingBallWidget* FindDrivingOverlay(const AHALPlayerController& PC)
	{
		for (TObjectIterator<UHALIncomingBallWidget> It; It; ++It)
		{
			if (It->GetOwningPlayer() == &PC && It->IsInViewport()) { return *It; }
		}
		return nullptr;
	}

	void FLocalCarSpectatorRound::Capture(AHALPlayerController& PC, const TCHAR* Phase)
	{
		FString Folder;
		if (FParse::Value(FCommandLine::Get(), TEXT("HALViewShots="), Folder))
		{
			const FString Role = PC.HasAuthority() ? TEXT("Host") : TEXT("Client");
			FScreenshotRequest::RequestScreenshot(Folder / (Role + Phase + TEXT(".png")), true, false);
		}
	}

	bool FLocalCarSpectatorRound::CheckMarker(AHALPlayerController& PC, const TCHAR* Phase)
	{
		if (!PC.HasAuthority() && !bClientVictim) { return true; }
		for (TObjectIterator<UHALTravelLoadingWidget> It; It; ++It)
		{
			const auto Slate = It->GetCachedWidget();
			if (It->GetWorld() == PC.GetWorld() && Slate && FSlateApplication::Get().FindWidgetWindow(Slate.ToSharedRef())) { return false; }
		}
		const auto* HUD = FindDrivingOverlay(PC);
		if (!HUD || !HUD->GetLocalCarMarker() || !PC.GetPawn()) { return false; }
		int32 X, Y;
		PC.GetViewportSize(X, Y);
		FVector2D Car;
		if (!PC.ProjectWorldLocationToScreen(PC.GetPawn()->GetActorLocation(), Car, true)) { return false; }
		const FVector2D Offset = HUD->GetLocalCarMarker().GetValue() * FVector2D(X, Y) - Car;
		if (Y <= 0 || FMath::Abs(Offset.X) > Y * .08 || Offset.Y >= 0 || Offset.Y < -Y * .24) { return false; }
		Capture(PC, Phase);
		Test.AddInfo(FString::Printf(TEXT("%s: YOU above the local pawn by %.0f pixels"), Phase, -Offset.Y));
		return true;
	}

	bool FLocalCarSpectatorRound::CheckSpectating(AHALPlayerController& PC, const FHALRoomData& Room)
	{
		if (!PC.CanControlSpectatorCamera() || PC.GetPawn() || !Cast<ACameraActor>(PC.GetViewTarget())) { return false; }
		const auto* HUD = FindDrivingOverlay(PC);
		if (!HUD || HUD->GetLocalCarMarker()) { return false; }
		const auto* Selected = Room.Members.FindByPredicate([&](const auto& P){ return P && P->GetRoomData().Number == PC.GetSpectatedPlayerNumber(); });
		if (!Selected || !(*Selected)->GetRoomData().ReadyAvatar) { return false; }
		const FVector Focus = (*Selected)->GetRoomData().ReadyAvatar->GetActorLocation();
		const AActor* Camera = PC.GetViewTarget();
		const float Expected = CameraStep <= 1 ? 4500.f : CameraStep == 2 ? 3000.f : 6000.f;
		const FVector DesiredEye = Focus - Camera->GetActorForwardVector() * Expected;
		if (FVector::Dist(DesiredEye, Camera->GetActorLocation()) > 8.) { return false; }
		// A long boom with the former narrow FOV still showed less floor than the driving camera.
		const FVector HalfRuler = Camera->GetActorRightVector() * 100.;
		FVector2D Start, End;
		if (!PC.ProjectWorldLocationToScreen(Focus-HalfRuler, Start, true) || !PC.ProjectWorldLocationToScreen(Focus+HalfRuler, End, true)) { return false; }
		int32 Width, Height;
		PC.GetViewportSize(Width, Height);
		const double Span = 200. * Width / FMath::Max(1., FVector2D::Distance(Start, End));
		if (FMath::Abs(Span - 2. * Expected) > .035 * Expected) { return false; }
		Test.AddInfo(FString::Printf(TEXT("Watching P%d, measured boom %.0f cm and horizontal field %.0f cm"),
			PC.GetSpectatedPlayerNumber(), FVector::Dist(Focus, Camera->GetActorLocation()), Span));

		auto& Slate = FSlateApplication::Get();
		const int32 User = PC.GetLocalPlayer()->GetSlateUser()->GetUserIndex();
		auto Press = [&](FKey Key)
		{
			const FKeyEvent Event(Key,FModifierKeysState(),User,false,0,0);
			Slate.ProcessKeyDownEvent(Event); Slate.ProcessKeyUpEvent(Event);
		};
		auto Stick = [&](float Value){ Slate.ProcessAnalogInputEvent(FAnalogInputEvent(EKeys::Gamepad_LeftX,FModifierKeysState(),User,false,0,0,Value)); };
		if (CameraStep == 0)
		{
			Capture(PC, TEXT("Spectating"));
			Next = FPlatformTime::Seconds() + .5;
		}
		else if (CameraStep == 1)
		{
			TArray<int32> Alive;
			for (const auto& Player : Room.Match.Players) { if (Player.Life == EHALRoundLife::Alive) { Alive.Add(Player.Number); } }
			Alive.Sort();
			const int32 Original = PC.GetSpectatedPlayerNumber();
			const int32 Index = Alive.Find(Original);
			if (Index == INDEX_NONE || Alive.Num() < 2) { return false; }
			const int32 Right = Alive[(Index + 1) % Alive.Num()];
			const int32 Left = Alive[(Index + Alive.Num() - 1) % Alive.Num()];
			Press(EKeys::Right); Test.TestEqual(TEXT("Right selects next live seat"), PC.GetSpectatedPlayerNumber(), Right);
			Press(EKeys::A); Test.TestEqual(TEXT("A selects previous live seat"), PC.GetSpectatedPlayerNumber(), Original);
			Press(EKeys::D); Test.TestEqual(TEXT("D selects next live seat"), PC.GetSpectatedPlayerNumber(), Right);
			Press(EKeys::Left); Test.TestEqual(TEXT("Left selects previous live seat"), PC.GetSpectatedPlayerNumber(), Original);
			Press(EKeys::Gamepad_DPad_Left); Test.TestEqual(TEXT("D-pad selects previous live seat"), PC.GetSpectatedPlayerNumber(), Left);
			Stick(0.f); Stick(.9f); Stick(.94f); Stick(.55f); Stick(.8f);
			Test.TestEqual(TEXT("Held left stick advances only once"), PC.GetSpectatedPlayerNumber(), Original);
			Stick(0.f); Stick(.9f); Stick(0.f);
			Test.TestEqual(TEXT("Rearmed stick advances again"), PC.GetSpectatedPlayerNumber(), Right);
			for (int32 I=0; I<9; ++I) { Press(EKeys::Gamepad_DPad_Up); }
		}
		else if (CameraStep == 2)
		{
			auto* Viewport = PC.GetLocalPlayer()->ViewportClient.Get();
			for (int32 I=0; I<9; ++I)
			{
				for (const auto Event : {IE_Pressed, IE_Released})
				{
					Viewport->InputKey(FInputKeyEventArgs(Viewport->Viewport, FInputDeviceId::CreateFromInternalId(0),
						EKeys::MouseScrollDown, Event, Event==IE_Pressed?1.f:0.f, false, FPlatformTime::Cycles64()));
				}
			}
		}
		return ++CameraStep == 4;
	}

	bool FLocalCarSpectatorRound::Update()
	{
		const double Now = FPlatformTime::Seconds();
		if (FinishAt > 0.) { return Now >= FinishAt; }
		if (Now > Deadline) { Test.AddError(FString::Printf(TEXT("Local view timeout: practice=%d match=%d spectator step=%d"), PracticeSeen, MatchSeen, CameraStep)); return true; }
		if (Now < Next) { return false; }
		Next = Now + .13;
		auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
		auto* PC = World ? Cast<AHALPlayerController>(World->GetFirstPlayerController()) : nullptr;
		auto* GS = World ? World->GetGameState<AHALMatchGameState>() : nullptr;
		auto* PS = PC ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
		if (!GS || !PS || !PC->GetLocalPlayer()) { return false; }
		auto* Room = GS->GetRoom();
		const auto& Data = Room->GetData();
		const auto& Identity = PS->GetRoomData();
		const bool Host = World->GetNetMode() == NM_ListenServer;
		auto HasName = [&](const TCHAR* Name){ return Data.Members.ContainsByPredicate([&](const auto& P){return P && P->GetPlayerName() == Name;}); };
		if (Data.Phase == EHALRoomPhase::Open && !PC->IsRoomRequestPending())
		{
			if (Identity.Phase == EHALRoomPlayerPhase::Selecting)
			{
				const FName DesiredVehicle = Host ? TEXT("Car_03") : TEXT("Car_05");
				if (Identity.VehicleId != DesiredVehicle) { PC->SelectRoomVehicle(DesiredVehicle); }
				else { PC->ConfirmRoomVehicle(); }
			}
			else if (Identity.Phase == EHALRoomPlayerPhase::Ready)
			{
				if (!PracticeSeen)
				{
					PracticeSeen = CheckMarker(*PC, TEXT("Practice"));
					if (PracticeSeen) { Next = Now + .5; }
					return false;
				}
				if (PracticeSeen && bClientVictim && PS->GetPlayerName() != TEXT("ViewPractice")) { PC->SetName(TEXT("ViewPractice")); }
				if (Host && PracticeSeen && Data.Members.Num()==4 && HasName(TEXT("ViewPractice")) && Room->CheckStart(PC)==EHALRoomResult::Accepted) { PC->RequestStartMatch(); }
			}
			return false;
		}
		if (Data.Host && Data.Host->GetPlayerName() == TEXT("ViewDone")) { FinishAt = Now + (Host ? 3. : .5); return false; }
		if (Data.Phase != EHALRoomPhase::Playing || Data.Members.Num() != 4) { return false; }
		if (!MatchSeen)
		{
			MatchSeen = CheckMarker(*PC, TEXT("Match"));
			if (MatchSeen) { Next = Now + .5; }
			return false;
		}
		if (bClientVictim && !PC->IsRoundSpectating() && PS->GetPlayerName() != TEXT("ViewVictim")) { PC->SetName(TEXT("ViewVictim")); }
		if (Host && !NextVictim.IsValid())
		{
			const auto* Victim = Data.Members.FindByPredicate([](const auto& P){return P && P->GetPlayerName()==TEXT("ViewVictim");});
			if (!Victim) { return false; }
			NextVictim = *Victim;
			PS->GetHALAbilitySystemComponent()->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),0.f);
		}
		if (!PC->IsRoundSpectating()) { return false; }
		if (CameraStep < 4 && !CheckSpectating(*PC, Data)) { return false; }
		if (bClientVictim && PS->GetPlayerName() != TEXT("ViewPassed")) { PC->SetName(TEXT("ViewPassed")); }
		if (Host && !ClientHit)
		{
			for (int32 I=0; I<3 && PC->GetSpectatedPlayerNumber()!=NextVictim->GetRoomData().Number; ++I) { PC->CycleSpectatedPlayer(1); }
			Test.TestEqual(TEXT("Following the next victim"), PC->GetSpectatedPlayerNumber(), NextVictim->GetRoomData().Number);
			NextVictim->GetHALAbilitySystemComponent()->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(),0.f);
			ClientHit = true;
		}
		if (Host && HasName(TEXT("ViewPassed")))
		{
			Test.TestTrue(TEXT("Eliminating the followed car automatically selects a survivor"), PC->GetSpectatedPlayerNumber()>0 && PC->GetSpectatedPlayerNumber()!=NextVictim->GetRoomData().Number);
			PC->SetName(TEXT("ViewDone"));
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALLocalCarSpectatorTest, "HAL.NetworkSmoke.GameFlow.LocalCarSpectator",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALLocalCarSpectatorTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(),TEXT("HALFourSeatFixture"))) { AddWarning(TEXT("Requires four game processes and one rendered client marked -HALViewClientVictim.")); return true; }
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FLocalCarSpectatorRound>(*this));
	return true;
}
#endif
