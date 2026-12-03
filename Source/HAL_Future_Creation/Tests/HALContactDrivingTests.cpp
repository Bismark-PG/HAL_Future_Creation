#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../ArcadeVehicleMovementComponent.h"
#include "../TestVehiclePawn.h"
#include "../HALMatchGameState.h"
#include "../HALPlayerController.h"
#include "HALVehiclePresentationTestSupport.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "PhysicalMaterials/PhysicalMaterial.h"

namespace
{
	enum class EContactRun
	{
		Rail,
		SmoothRail,
		Nose,
		Opening,
		ReverseOpening,
		TailBlocked,
		Sealed,
		Push,
		Done
	};

	// The same production chassis and fixed inputs drive every run on a transient lane in Fred.
	class FContactDrivingRun : public IAutomationLatentCommand
	{
	  public:
		explicit FContactDrivingRun(FAutomationTestBase& InTest, bool bInPractice = false) : Test(InTest), bPractice(bInPractice) {}
		~FContactDrivingRun()
		{
			for (const auto& Prop : Props)
			{
				if (Prop.IsValid()) { Prop->Destroy(); }
			}
			if (Floor.IsValid()) { Floor->Destroy(); }
		}
		bool Update() override;

	  private:
		FAutomationTestBase& Test;
		const bool bPractice;
		EContactRun Run = EContactRun::Rail;
		TWeakObjectPtr<ATestVehiclePawn> Driver, Target;
		TWeakObjectPtr<AActor> Floor;
		TArray<TWeakObjectPtr<AActor>> Props;
		double SetupAt = 0., DriveAt = -1., HitAt = -1., TurnAt = -1.;
		double PreviousParallel = 0., EntryParallel = 0., PreviousNormal = 0., TargetStartX = 0.;
		double PreloadAt = -1., EntryYaw = 0.;
		const double Deadline = FPlatformTime::Seconds() + 55.;
	};

	AActor* AddBox(UWorld& World, FVector Center, FVector Extent, UPhysicalMaterial* Material = nullptr)
	{
		auto* Actor = World.SpawnActor<AActor>();
		auto* Box = NewObject<UBoxComponent>(Actor);
		Actor->AddInstanceComponent(Box);
		Actor->SetRootComponent(Box);
		Box->SetMobility(EComponentMobility::Static);
		Box->SetBoxExtent(Extent);
		Box->SetWorldLocation(Center);
		Box->SetCollisionProfileName(TEXT("BlockAll"));
		if (Material) { Box->SetPhysMaterialOverride(Material); }
		Box->RegisterComponent();
		return Actor;
	}

	bool FContactDrivingRun::Update()
	{
		if (FPlatformTime::Seconds() > Deadline)
		{
			Test.AddError(TEXT("Contact driving fixture timed out"));
			return true;
		}
		UWorld* W = nullptr;
		for (const auto& Context : GEngine->GetWorldContexts())
		{
			if (Context.World() && Context.World()->IsGameWorld() &&
				Context.World()->GetMapName().EndsWith(bPractice ? TEXT("MVPB_PracticeRoom") : TEXT("Fred_TestScene")))
			{
				W = Context.World();
				break;
			}
		}
		if (!W) { return false; }
		const double Now = W->GetTimeSeconds();
		FVector Lane(0., 0., 3000.);
		if (!bPractice && !Floor.IsValid()) { Floor = AddBox(*W, Lane - FVector(0, 0, 25), FVector(6000, 4500, 25)); }
		const bool bSlide = Run == EContactRun::Rail || Run == EContactRun::SmoothRail;
		const bool bOpen = Run == EContactRun::Opening || Run == EContactRun::ReverseOpening;
		const bool bPocket = bOpen || Run == EContactRun::Sealed || Run == EContactRun::TailBlocked;
		const bool bReverse = Run == EContactRun::ReverseOpening || Run == EContactRun::TailBlocked;
		if (!Driver.IsValid())
		{
			if (bPractice)
			{
				// Find the northern rail from its collision bounds, then use the room's actual floor height.
				double North = -UE_BIG_NUMBER;
				for (TActorIterator<AStaticMeshActor> It(W); It; ++It)
				{
					const auto* Mesh = It->GetStaticMeshComponent();
					const FBox Box = Mesh->Bounds.GetBox();
					const FVector Size = Box.GetExtent();
					if (Mesh->GetCollisionObjectType() == ECC_WorldStatic && Size.X > 10. * Size.Y && Size.Z > 150. &&
						Box.Min.Y > North)
					{
						North = Box.Min.Y;
						Lane = FVector(Box.GetCenter().X, North - 305., Box.GetCenter().Z);
					}
				}
				FHitResult Ground;
				if (North == -UE_BIG_NUMBER ||
					!W->LineTraceSingleByChannel(Ground, Lane + FVector(0, 0, 550), Lane - FVector(0, 0, 550), ECC_Visibility))
				{
					Test.AddError(TEXT("The practice room rail or floor is missing"));
					return true;
				}
				Lane.Z = Ground.ImpactPoint.Z;
			}
			auto* Type = LoadClass<ATestVehiclePawn>(
				nullptr, TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_08.BP_VehiclePawn_Car_08_C"));
			if (!Test.TestNotNull(TEXT("Car08 production class"), Type)) { return true; }
			FActorSpawnParameters Spawn;
			Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			const float Yaw = bSlide ? 30.f : 0.f;
			const FVector Origin = Lane + FVector(0, 0, 65);
			Driver = W->SpawnActor<ATestVehiclePawn>(Type, Origin, FRotator(0, Yaw, 0), Spawn);
			if (!Test.TestNotNull(TEXT("Car08 in lane"), Driver.Get())) { return true; }
			Props.Add(Driver.Get());
			auto* Body = CastChecked<UStaticMeshComponent>(Driver->GetRootComponent());
			const FBoxSphereBounds Bounds = Body->CalcBounds(FTransform(Body->GetComponentScale()));
			const double X = Bounds.BoxExtent.X, Y = Bounds.BoxExtent.Y;
			auto Blocker = [&](FVector Center, float Heading, bool bParked)
			{
				auto* Car = W->SpawnActor<ATestVehiclePawn>(Type, Origin + Center, FRotator(0, Heading, 0), Spawn);
				auto* Root = CastChecked<UPrimitiveComponent>(Car->GetRootComponent());
				if (bParked) { Root->SetSimulatePhysics(false); }
				Props.Add(Car);
				return Car;
			};
			if (bSlide)
			{
				if (!bPractice)
				{
					UPhysicalMaterial* Material = nullptr;
					if (Run == EContactRun::SmoothRail)
					{
						Material = NewObject<UPhysicalMaterial>();
						Material->Friction = 0;
						Material->StaticFriction = 0;
						Material->bOverrideFrictionCombineMode = true;
						Material->FrictionCombineMode = EFrictionCombineMode::Min;
					}
					Props.Add(AddBox(*W, Lane + FVector(0, 330, 150), FVector(4500, 25, 150), Material));
				}
			}
			else if (Run == EContactRun::Nose) { Props.Add(AddBox(*W, Lane + FVector(420, 0, 150), FVector(25, 1500, 150))); }
			else if (Run == EContactRun::Push)
			{
				Target = Blocker(FVector(2 * X + 70, 0, 0), 0, false);
				TargetStartX = Target->GetActorLocation().X;
			}
			else
			{
				// Two parked cars straddle opposite bumpers. Each end of this asymmetric
				// chassis has an open turn direction and a direction blocked by the other car.
				// For the sealed control the two cars instead flank both full-length sides.
				const FVector Center =
					Run != EContactRun::Sealed ? FVector(X + Y - 4., X + Y * .35, 0.) : FVector(0., 2. * Y - 2., 0.);
				const float Heading = Run != EContactRun::Sealed ? 90.f : 0.f;
				Blocker(Center, Heading, true);
				Blocker(-Center, Heading, true);
			}
			SetupAt = Now;
			DriveAt = HitAt = TurnAt = PreloadAt = -1.;
			PreviousNormal = PreviousParallel = EntryParallel = 0.;
			return false;
		}
		auto* Body = CastChecked<UPrimitiveComponent>(Driver->GetRootComponent());
		if (DriveAt < 0.)
		{
			if (Now - SetupAt < .65) { return false; }
			FVehicleInputCmd Input;
			Input.Throttle = bReverse ? 0.f : 1.f;
			Input.Brake = bReverse ? 1.f : 0.f;
			if (bPocket && PreloadAt < 0.)
			{
				Driver->FindComponentByClass<UArcadeVehicleMovementComponent>()->SetInputCommand(Input);
				PreloadAt = Now;
				return false;
			}
			if (bPocket && Now - PreloadAt < .55) { return false; }
			if (bPocket) { Input.Steering = Run == EContactRun::TailBlocked ? -1.f : 1.f; }
			EntryYaw = Driver->GetActorRotation().Yaw;
			Driver->FindComponentByClass<UArcadeVehicleMovementComponent>()->SetInputCommand(Input);
			if (bSlide || Run == EContactRun::Nose || Run == EContactRun::Push)
			{
				Body->SetPhysicsLinearVelocity(Driver->GetActorForwardVector().GetSafeNormal2D() * 1000.);
			}
			DriveAt = Now;
			return false;
		}
		const double Age = Now - DriveAt;
		const FVector V = Body->GetPhysicsLinearVelocity();
		if (bSlide)
		{
			if (HitAt < 0. && PreviousNormal - V.Y > 100.)
			{
				HitAt = Now;
				EntryParallel = PreviousParallel;
			}
			PreviousNormal = V.Y;
			PreviousParallel = V.X;
			if (HitAt < 0. || Now - HitAt < .2)
			{
				if (Age < 2.) { return false; }
				Test.AddError(TEXT("Rail contact was not observed"));
			}
			const double Ratio = V.X / FMath::Max(1., EntryParallel);
			Test.AddInfo(FString::Printf(TEXT("Rail smooth=%d tangent before=%.1f after=%.1f cm/s retained=%.3f"),
										 Run == EContactRun::SmoothRail, EntryParallel, V.X, Ratio));
			Test.TestTrue(TEXT("A 30 degree scrape retains at least 75 percent of its tangent"), Ratio >= .75 && HitAt >= 0.);
		}
		else if (bPocket)
		{
			const double Yaw = FMath::FindDeltaAngleDegrees(EntryYaw, double(Driver->GetActorRotation().Yaw));
			const double IntendedYaw = Run == EContactRun::ReverseOpening ? -Yaw : Yaw;
			if (TurnAt < 0. && IntendedYaw >= 5.) { TurnAt = Age; }
			if (Age < .5) { return false; }
			Test.AddInfo(FString::Printf(TEXT("Pocket open=%d reverse=%d yaw@0.5=%.2f first5deg=%.3fs progress=%s"), bOpen,
										 bReverse, Yaw, TurnAt, *(Driver->GetActorLocation() - Lane).ToCompactString()));
			if (bOpen)
			{
				Test.TestTrue(TEXT("Steering turns into the opening within half a second"), TurnAt >= 0. && TurnAt <= .51);
			}
			else
			{
				Test.TestTrue(TEXT("A blocked tail or a closed pocket remains blocked sideways"),
							  FMath::Abs(Yaw) < 5. && FMath::Abs(Driver->GetActorLocation().Y - Lane.Y) < 8.);
			}
		}
		else
		{
			if (Age < 1.) { return false; }
			if (Run == EContactRun::Nose)
			{
				Test.TestTrue(TEXT("Square wall impact remains a stop"), FMath::Abs(V.X) < 100. && FMath::Abs(V.Y) < 100.);
			}
			else
			{
				const double Push = Target->GetActorLocation().X - TargetStartX;
				Test.AddInfo(FString::Printf(TEXT("Head-on shove moved the other chassis %.1f cm"), Push));
				Test.TestTrue(TEXT("A driver can still shove the other vehicle"), Push > 75.);
			}
		}
		for (const auto& Prop : Props)
		{
			if (Prop.IsValid()) { Prop->Destroy(); }
		}
		Props.Reset();
		Driver.Reset();
		Target.Reset();
		if (bPractice) { return true; }
		Run = static_cast<EContactRun>(int32(Run) + 1);
		if (Run == EContactRun::Done)
		{
			Floor->Destroy();
			return true;
		}
		return false;
	}

	// Exercise the simulated owner and the authority copy of the same remote driver.
	class FNetworkContactRun : public IAutomationLatentCommand
	{
	  public:
		explicit FNetworkContactRun(FAutomationTestBase& InTest, bool bInPocket = false) : Test(InTest), bPocket(bInPocket) {}
		bool Update() override;

	  private:
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds() + 85.;
		const bool bPocket;
		bool bParked = false;
		double PeakContactTime = 0.;
		TArray<TWeakObjectPtr<AActor>> Props;

	  public:
		~FNetworkContactRun()
		{
			for (const auto& Prop : Props)
			{
				if (Prop.IsValid()) { Prop->Destroy(); }
			}
		}

	  private:
		bool bReady = false, bPlaced = false, bDriving = false, bMeasured = false;
		double PlacedAt = 0., CompleteAt = -1., HitAt = -1., PreviousTangent = 0., PreviousNormal = 0., EntryTangent = 0.;
	};

	bool FNetworkContactRun::Update()
	{
		if (CompleteAt >= 0.) { return FPlatformTime::Seconds() - CompleteAt > 4.; }
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Test.AddError(
				FString::Printf(TEXT("Two-process contact test timed out. Placed=%d parked=%d driving=%d peak contact=%.3fs"),
								bPlaced, bParked, bDriving, PeakContactTime));
			return true;
		}
		UWorld* World = nullptr;
		for (const auto& Context : GEngine->GetWorldContexts())
		{
			auto* W = Context.World();
			if (W && W->IsGameWorld() && (W->GetNetMode() == NM_Client || W->GetNetMode() == NM_ListenServer))
			{
				World = W;
				break;
			}
		}
		if (!World) { return false; }
		const bool bHost = World->GetNetMode() == NM_ListenServer;
		const FString Prefix = bPocket ? TEXT("Pocket") : TEXT("Rail");
		auto* PC = Cast<AHALPlayerController>(World->GetFirstPlayerController());
		auto* Own = PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
		auto* Match = World->GetGameState<AHALMatchGameState>();
		ATestVehiclePawn* Peer = nullptr;
		for (TActorIterator<ATestVehiclePawn> It(World); It; ++It)
		{
			if (*It != Own && It->GetPlayerState())
			{
				Peer = *It;
				break;
			}
		}
		if (!Own || !Own->GetPlayerState() || !Peer || !Match) { return false; }
		if (!bReady)
		{
			Props.Add(AddBox(*World, FVector(0, 0, 9975), FVector(10000, 4000, 25)));
			if (!bPocket) { Props.Add(AddBox(*World, FVector(0, 850, 10150), FVector(10000, 25, 150))); }
			if (bHost)
			{
				FPacketSimulationSettings Lag;
				Lag.PktLag = 80;
				World->GetNetDriver()->SetPacketSimulationSettings(Lag);
			}
			PC->SetName(Prefix + (bHost ? TEXT("ReadyH") : TEXT("ReadyC")));
			bReady = true;
		}
		const FString PeerName = Peer->GetPlayerState()->GetPlayerName();
		if (Match->GetMatchPhase() == EHALMatchPhase::WaitingForPlayers)
		{
			if (bHost && PeerName == Prefix + TEXT("ReadyC")) { PC->HALStartMatch(); }
			return false;
		}
		if (!PeerName.StartsWith(Prefix)) { return false; }
		auto* Driver = bHost ? Peer : Own;
		auto* Body = FHALPresentationTestAccess::Body(Driver);
		const double Now = World->GetTimeSeconds();
		if (!bPlaced)
		{
			if (bHost)
			{
				Body->SetWorldLocationAndRotation(FVector(0, 0, 10160), FRotator(0, bPocket ? 0 : 30, 0), false, nullptr,
												  ETeleportType::TeleportPhysics);
				Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
				Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
				Driver->ForceNetUpdate();
				PC->SetName(Prefix + TEXT("PlacedH"));
			}
			else if (PeerName != Prefix + TEXT("PlacedH") || Driver->GetActorLocation().Z < 9950) { return false; }
			bPlaced = true;
			PlacedAt = Now;
		}
		if (bPocket && !bParked)
		{
			if (Now - PlacedAt < .75) { return false; }
			if (bHost)
			{
				const double HalfWidth = Body->CalcBounds(FTransform(Body->GetComponentScale())).BoxExtent.Y;
				FActorSpawnParameters Spawn;
				Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				for (const float Side : {-1.f, 1.f})
				{
					const FVector Center = Driver->GetActorLocation() + FVector(0., Side * (2. * HalfWidth - 3.), 0.);
					auto* Blocker = World->SpawnActor<ATestVehiclePawn>(Driver->GetClass(), Center, FRotator::ZeroRotator, Spawn);
					if (!Test.TestNotNull(TEXT("Parked network chassis"), Blocker)) { return true; }
					FHALPresentationTestAccess::Body(Blocker)->SetSimulatePhysics(false);
					Blocker->ForceNetUpdate();
					Props.Add(Blocker);
				}
				bParked = true;
			}
			else
			{
				int32 Count = 0;
				for (TActorIterator<ATestVehiclePawn> It(World); It; ++It)
				{
					if (*It == Own || *It == Peer || It->GetActorLocation().Z < 9950) { continue; }
					FHALPresentationTestAccess::Body(*It)->SetSimulatePhysics(false);
					++Count;
				}
				bParked = Count == 2;
			}
			return false;
		}
		if (!bHost && !bDriving && Now - PlacedAt > .8)
		{
			FHALPresentationTestAccess::SetInput(Own, bPocket ? 1.f : 0.f, 1.f);
			bDriving = true;
		}
		const FVector V = Body->GetPhysicsLinearVelocity();
		if (bPocket && !bMeasured)
		{
			FVehicleNetStateData State;
			if (!Driver->FindComponentByClass<UArcadeVehicleMovementComponent>()->CaptureNetState(State)) { return false; }
			PeakContactTime = FMath::Max(PeakContactTime, double(State.JamSeconds));
			if (PeakContactTime < .16 || Now - PlacedAt < 2.) { return false; }
			Test.TestTrue(TEXT("Remote driver stays in the sealed pocket"),
						  FMath::Abs(Driver->GetActorLocation().Y) < 15. && FMath::Abs(Driver->GetActorRotation().Yaw) < 5.);
			Test.AddInfo(FString::Printf(TEXT("Remote driver %s loaded the blocked chassis for %.3fs; yaw=%.2f"),
										 bHost ? TEXT("authority") : TEXT("owner"), PeakContactTime,
										 Driver->GetActorRotation().Yaw));
			PC->SetName(Prefix + (bHost ? TEXT("DoneH") : TEXT("DoneC")));
			bMeasured = true;
		}
		else if (!bMeasured)
		{
			if (HitAt < 0. && Driver->GetActorLocation().Y > 470. && PreviousTangent > 350. && PreviousNormal - V.Y > 100.)
			{
				HitAt = Now;
				EntryTangent = PreviousTangent;
			}
			PreviousNormal = V.Y;
			PreviousTangent = V.X;
			if (HitAt < 0. || Now - HitAt < .2) { return false; }
			const double Ratio = V.X / EntryTangent;
			Test.AddInfo(
				FString::Printf(TEXT("Remote driver %s retained %.1f%% along the rail; resimulations=%d"),
								bHost ? TEXT("authority") : TEXT("owner"), 100. * Ratio,
								Driver->FindComponentByClass<UArcadeVehicleMovementComponent>()->GetResimulationRunCount()));
			Test.TestTrue(TEXT("Remote driver retains at least 75 percent on this machine"), Ratio >= .75);
			PC->SetName(Prefix + (bHost ? TEXT("DoneH") : TEXT("DoneC")));
			bMeasured = true;
		}
		if (PeerName.StartsWith(Prefix + TEXT("Done")))
		{
			if (!bHost) { FHALPresentationTestAccess::SetInput(Own, 0.f); }
			CompleteAt = FPlatformTime::Seconds();
		}
		return false;
	}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALContactDrivingTest, "HAL.DrivingSmoke.ContactHandling",
								 EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALContactDrivingTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FContactDrivingRun>(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALNetworkRailTest, "HAL.NetworkSmoke.ContactDriving.ClientRail",
								 EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
									 EAutomationTestFlags::EngineFilter)
bool FHALNetworkRailTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FNetworkContactRun>(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPracticeRailTest, "HAL.DrivingSmoke.PracticeRail",
								 EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALPracticeRailTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FContactDrivingRun>(*this, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALNetworkPocketTest, "HAL.NetworkSmoke.ContactDriving.BlockedChassis",
								 EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
									 EAutomationTestFlags::EngineFilter)
bool FHALNetworkPocketTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FNetworkContactRun>(*this, true));
	return true;
}
#endif
