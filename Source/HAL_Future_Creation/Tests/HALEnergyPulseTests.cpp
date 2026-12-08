#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALEnergyPulse.h"
#include "../BasicBallActor.h"
#include "../HALImpactReceiverComponent.h"
#include "../HALMatchAudio.h"
#include "../HALMatchFeverDefinition.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "../SpringPunchGimmick.h"
#include "../TestVehiclePawn.h"
#include "../VehicleHealthComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPulsePeriodTest, "HAL.FutureCreation.EnergyPulse.Schedule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPulsePeriodTest::RunTest(const FString&)
{
	FHALEnergyPulseCycle Cycle;
	Cycle.FirstChargeAt = 3.;
	double Start;
	TestEqual(TEXT("Full normal launch-to-launch period"), Cycle.PeriodFor(1.f), 10.);
	TestEqual(TEXT("Fever scales the 8.75 second recovery"), Cycle.PeriodFor(.75f), 7.8125);
	TestEqual(TEXT("Wait before initial warning"), Cycle.ShotAt(2.99, Start), int64(0));
	TestEqual(TEXT("Time zero of initial warning"), Cycle.ShotAt(3., Start), int64(1));
	TestEqual(TEXT("End of first period"), Cycle.ShotAt(12.999, Start), int64(1));
	TestEqual(TEXT("Start of second period"), Cycle.ShotAt(13., Start), int64(2));
	TestEqual(TEXT("Late join shot"), Cycle.ShotAt(10003.15, Start), int64(1001));
	TestEqual(TEXT("Late join shares the original phase origin"), Start, 10003.);
	return true;
}

class FHALEnergyPulseLiveRun : public IAutomationLatentCommand
{
public:
	explicit FHALEnergyPulseLiveRun(FAutomationTestBase& In) : Test(In) {}
	bool Update() override;
private:
	FAutomationTestBase& Test;
	int32 Stage = 0;
	double Deadline = FPlatformTime::Seconds() + 100.;
	bool bCharge = false, bFlight = false, bFade = false;
	bool Photos[3] = {};
	int64 StagedShot = 0;
	double StagedAt = 0.;
	TMap<TWeakObjectPtr<ATestVehiclePawn>, float> InitialHP;
	TMap<FGuid, TSet<TWeakObjectPtr<ATestVehiclePawn>>> ImpactTargets;
	TWeakObjectPtr<ABasicBallActor> InLane, Outside;

	static void Place(ATestVehiclePawn& Car, const AHALEnergyPulse& Pulse, double X, double Y)
	{
		auto* Body = CastChecked<UPrimitiveComponent>(Car.GetRootComponent());
		const FRotator Facing = Pulse.GetActorRightVector().Rotation();
		const FVector Location = Pulse.GetActorLocation() + Pulse.GetActorForwardVector()*X + Pulse.GetActorRightVector()*Y + FVector(0,0,110);
		Body->SetWorldLocationAndRotation(Location, Facing, false, nullptr, ETeleportType::TeleportPhysics);
		Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
		Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
	}
};

bool FHALEnergyPulseLiveRun::Update()
{
	if (FPlatformTime::Seconds() > Deadline)
	{
		Test.AddError(FString::Printf(TEXT("Pulse test timed out, stage %d, charge/fire/fade %d/%d/%d"), Stage, bCharge,bFlight,bFade));
		return true;
	}
	UWorld* W = nullptr;
	for (const auto& Context : GEngine->GetWorldContexts())
	{
		auto* Candidate = Context.World();
		if (Candidate && Candidate->IsGameWorld() && Candidate->GetMapName().EndsWith(TEXT("Fred_TestScene"))) { W = Candidate; break; }
	}
	if (!W) { return false; }
	TActorIterator<AHALEnergyPulse> It(W);
	if (!It) { Test.AddError(TEXT("Missing pilot in Fred")); return true; }
	auto* P = *It;
	++It;
	if (It) { Test.AddError(TEXT("Fred must have exactly one pilot")); return true; }
	auto* GS = W->GetGameState<AHALMatchGameState>();
	auto* PC = W->GetFirstPlayerController();
	if (!GS || !PC || !PC->GetPawn() || P->Cycle.FirstChargeAt < 0.) { return false; }
	const bool bNetwork = W->GetNetMode() != NM_Standalone;
	if (Stage == 7) { return FPlatformTime::Seconds() - StagedAt > 2.; }
	if (bNetwork && GS->PlayerArray.Num() < 2) { return false; }
	if (GS->GetMatchPhase() != EHALMatchPhase::Playing)
	{
		if (auto* Host = Cast<AHALPlayerController>(PC); Host && W->IsNetMode(NM_ListenServer)
			&& GS->GetMatchPhase() == EHALMatchPhase::WaitingForPlayers) { Host->HALStartMatch(); }
		return false;
	}
	const double Now = UHALMatchAudio::Clock(W);
	double Start;
	const int64 Shot = P->Cycle.ShotAt(Now, Start);
	const double Age = Now - Start;
	bCharge |= P->VisiblePhase == EHALPulsePhase::Charging && P->Lane->IsVisible() && P->Field->IsVisible();
	if (!bFlight && P->VisiblePhase == EHALPulsePhase::Firing && P->Packet->IsVisible())
	{
		bFlight = true;
		if (W->GetNetMode() != NM_Client && P->Packet->GetStaticMesh())
		{
			const double FrontX = P->Packet->GetRelativeLocation().X
				+ P->Packet->GetStaticMesh()->GetBoundingBox().Max.X * P->Packet->GetRelativeScale3D().X;
			Test.TestTrue(TEXT("Rendered leading face meets the authoritative front"), FMath::IsNearlyEqual(FrontX, double(P->PreviousFront), .1));
		}
	}
	bFade |= P->VisiblePhase == EHALPulsePhase::Dissolving && !P->Packet->IsVisible()
		&& P->Field->IsVisible() && FMath::IsNearlyEqual(P->Field->GetRelativeLocation().X, double(P->Cycle.Tuning.Range), 1.);
	if (Stage == 0)
	{
		int32 Old = 0;
		for (TActorIterator<ASpringPunchGimmick> Punch(W); Punch; ++Punch) { ++Old; }
		Test.TestEqual(TEXT("Three original punches retained in Fred"), Old, 3);
		Test.TestTrue(TEXT("Emitter faces into the track through the ring"), (P->Ring->GetUpVector() | P->GetActorForwardVector()) > .999);
		Test.TestTrue(TEXT("No physical blocking from the mount or VFX"), !P->GetActorEnableCollision()
			&& P->Ring->GetCollisionEnabled() == ECollisionEnabled::NoCollision && P->Packet->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
		Test.TestTrue(TEXT("Saved Blueprint art configured"), P->RingAsset && P->LaneMaterial && P->FieldMaterial && P->PacketMaterial && P->SparkMaterial);
		Test.TestTrue(TEXT("Flow covers the physical ring surface"), P->RingLightMaterial && P->Ring->GetOverlayMaterial() == P->RingLightMaterial);
		Test.TestEqual(TEXT("Saved range cm"), P->Cycle.Tuning.Range, 1200.f);
		Test.TestEqual(TEXT("Saved width cm"), P->Cycle.Tuning.Width, 550.f);
		if (FParse::Param(FCommandLine::Get(), TEXT("HALPulsePhotos")))
		{
			const FVector Look = P->GetActorLocation()+P->GetActorForwardVector()*550.+FVector(0,0,105);
			const FVector Eye = Look+P->GetActorForwardVector()*1190.+P->GetActorRightVector()*570.+FVector(0,0,1690);
			auto* Camera = W->SpawnActor<ACameraActor>(Eye, (Look-Eye).Rotation());
			Camera->GetCameraComponent()->SetFieldOfView(62.f);
			PC->SetViewTarget(Camera);
		}
		Stage = 1;
	}
	if (StagedShot && Shot == StagedShot && Stage == 2 && FParse::Param(FCommandLine::Get(), TEXT("HALPulsePhotos")) && !FScreenshotRequest::IsScreenshotRequested())
	{
		const int32 ShotType = Age > .70 && Age < .95 ? 0 : Age > 1.16 && Age < 1.23 ? 1 : Age > 1.32 && Age < 1.42 ? 2 : INDEX_NONE;
		if (ShotType != INDEX_NONE && !Photos[ShotType])
		{
			const TCHAR* Names[] = {TEXT("Charge.png"),TEXT("Fire.png"),TEXT("Dissolve.png")};
			FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Diagnostics/EnergyPulse")/Names[ShotType]),false,false);
			Photos[ShotType] = true;
		}
	}
	TArray<ATestVehiclePawn*> Cars;
	for (TActorIterator<ATestVehiclePawn> Car(W); Car; ++Car)
	{
		auto* Health = Car->FindComponentByClass<UVehicleHealthComponent>();
		if (!Car->GetPlayerState() || !Health || !Health->IsHealthReady()) { continue; }
		Cars.Add(*Car);
		const auto Impact = Car->FindComponentByClass<UHALImpactReceiverComponent>()->GetLastImpact();
		if (W->GetNetMode() != NM_Client && Impact.EventId.IsValid() && Impact.EffectiveTier == EHALImpactTier::Heavy && Impact.PushPreset == EHALImpactPushPreset::ExtraLong)
		{
			// A later car-to-car collision replaces LastImpact even during the same pulse.
			auto& Targets = ImpactTargets.FindOrAdd(Impact.EventId);
			Targets.Add(*Car);
		}
	}
	if (Cars.Num() != (bNetwork ? 2 : 1)) { return false; }
	if (W->GetNetMode() == NM_Client)
	{
		if (Stage == 1) { PC->SetName(TEXT("PulseReady")); Stage = 2; }
		if (Stage == 2 && GS->PlayerArray.ContainsByPredicate([](const auto& PS){ return PS && PS->GetPlayerName() == TEXT("PulseArmed"); }))
		{
			for (auto* Car : Cars) { InitialHP.Add(Car, Car->FindComponentByClass<UVehicleHealthComponent>()->GetCurrentHP()); }
			Stage = 3;
		}
		// Several contacts can occur between network updates. Health is the durable replicated outcome.
		if (Stage == 3 && bCharge && bFlight && bFade && !Cars.ContainsByPredicate([this](ATestVehiclePawn* Car)
		{
			const float* Before = InitialHP.Find(Car);
			return !Before || Car->FindComponentByClass<UVehicleHealthComponent>()->GetCurrentHP() != *Before - 15.f;
		}))
		{
			Test.TestTrue(TEXT("Client only presents the authoritative pulse"), P->LastShot == 0 && !P->Attack.IsActive());
			PC->SetName(TEXT("PulseSeen"));
			Stage = 4;
		}
		return Stage == 4 && GS->PlayerArray.ContainsByPredicate([](const auto& PS){ return PS && PS->GetPlayerName() == TEXT("PulseDone"); });
	}
	if (Stage == 1 && Shot && Age >= 0. && Age < .45)
	{
		if (bNetwork && !Cars.ContainsByPredicate([](const auto* Car){ return Car->GetPlayerState()->GetPlayerName() == TEXT("PulseReady"); })) { return false; }
		for (int32 I=0; I<Cars.Num(); ++I)
		{
			InitialHP.Add(Cars[I], Cars[I]->FindComponentByClass<UVehicleHealthComponent>()->GetCurrentHP());
			Place(*Cars[I], *P, I ? 830. : 340., I ? 115. : -115.);
		}
		if (bNetwork) { PC->SetName(TEXT("PulseArmed")); }
		StagedShot = Shot; Stage = 2;
	}
	else if (Stage == 2 && Shot == StagedShot && Age > 1.43)
	{
		const auto* Targets = ImpactTargets.Find(P->Attack.GetSnapshot().AttackId);
		Test.TestEqual(TEXT("Every struck car received Heavy / Extra Long from this same shot"), Targets ? Targets->Num() : 0, Cars.Num());
		for (auto* Car : Cars)
		{
			Test.TestEqual(TEXT("Exactly one 15 damage hit through the row"), Car->FindComponentByClass<UVehicleHealthComponent>()->GetCurrentHP(), InitialHP.FindChecked(Car)-15.f);
		}
		Place(*Cars[0], *P, 170., 0.);
		if (Cars.Num()>1) { Place(*Cars[1], *P, 650., 900.); }
		StagedAt = Now; Stage = 3;
	}
	else if (Stage == 3 && Now-StagedAt > 1.1)
	{
		Test.TestTrue(TEXT("Cooling aperture returns to the muzzle while the actor sleeps"), P->VisiblePhase == EHALPulsePhase::Idle
			&& P->Field->IsVisible() && P->Field->GetRelativeLocation().X < P->RingDiameter * .5f
			&& !P->Lane->IsVisible() && !P->Packet->IsVisible() && !P->IsActorTickEnabled());
		Test.TestTrue(TEXT("Car parked inside the cooled muzzle stays above the track"), Cars[0]->GetActorLocation().Z > P->GetActorLocation().Z - 15.);
		Test.TestEqual(TEXT("No return or afterglow hit"), Cars[0]->FindComponentByClass<UVehicleHealthComponent>()->GetCurrentHP(), InitialHP.FindChecked(Cars[0])-15.f);
		Place(*Cars[0], *P, 480., -1150.);
		Stage = 4;
	}
	else if (Stage == 4 && Shot > StagedShot && Age >= 0. && Age < .5)
	{
		UClass* Type = LoadClass<ABasicBallActor>(nullptr, TEXT("/Game/Blueprints/Balls/BP_BasicBall.BP_BasicBall_C"));
		for (int32 I=0; I<2; ++I)
		{
			const FVector Pos = P->GetActorLocation()+P->GetActorForwardVector()*650.+P->GetActorRightVector()*(I ? 630. : 0.)+FVector(0,0,145);
			auto* Ball = W->SpawnActor<ABasicBallActor>(Type, Pos, FRotator::ZeroRotator);
			if (!Test.TestNotNull(TEXT("Free ball fixture"), Ball)) { return true; }
			Ball->GetPhysicsRoot()->SetEnableGravity(false);
			(I ? Outside : InLane) = Ball;
		}
		StagedShot = Shot; Stage = 5;
	}
	else if (Stage == 5 && Shot == StagedShot && Age > 1.24)
	{
		Test.TestTrue(TEXT("One loose ball pushed in the shot direction"), InLane.IsValid() && P->PushedBalls.Contains(InLane.Get())
			&& (InLane->GetPhysicsRoot()->GetPhysicsLinearVelocity()|P->GetActorForwardVector()) > 500.);
		Test.TestTrue(TEXT("Ball outside the telegraph stayed clear"), Outside.IsValid() && !P->PushedBalls.Contains(Outside.Get()));
		Test.TestTrue(TEXT("All three phases rendered using the placed Blueprint"), bCharge && bFlight && bFade);
		if (!bNetwork)
		{
			P->ApplyFever(GetDefault<UHALMatchFeverDefinition>());
			double PreservedStart;
			Test.TestEqual(TEXT("Fever preserves the current pulse number"), P->Cycle.ShotAt(Now, PreservedStart), Shot);
			Test.TestTrue(TEXT("Fever preserves the active phase origin"), FMath::IsNearlyEqual(PreservedStart, Start, .001));
			Test.TestTrue(TEXT("Fever scales only the recovery"), FMath::IsNearlyEqual(P->Cycle.Period,
				P->Cycle.PeriodFor(GetDefault<UHALMatchFeverDefinition>()->GimmickWaitMultiplier), .001));
			return true;
		}
		Stage = 6;
	}
	else if (Stage == 6 && GS->PlayerArray.ContainsByPredicate([](const auto& PS){ return PS && PS->GetPlayerName() == TEXT("PulseSeen"); }))
	{
		PC->SetName(TEXT("PulseDone"));
		StagedAt = FPlatformTime::Seconds(); Stage = 7;
	}
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPulseFredTest, "HAL.EnergyPulse.Fred.CycleAndContact",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALPulseFredTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FHALEnergyPulseLiveRun>(*this));
	return true;
}
#endif
