#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../ArcadeVehicleMovementComponent.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALGameplayTags.h"
#include "../HALExpandingSlipperyArea.h"
#include "../HALMatchGameState.h"
#include "../HALMovementAreaReceiver.h"
#include "../HALPlayerController.h"
#include "../HALSlipperyTrailAbility.h"
#include "../TestVehiclePawn.h"
#include "HALVehiclePresentationTestSupport.h"
#include "Components/StaticMeshComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"

struct FHALSlipperyTrailNetworkAccess
{
	static bool HasReplicatedPatch(const AHALSlipperyTrail& Trail)
	{
		return Trail.StartTime >= 0 && Trail.Shape.InitialHalfWidth == 750 && Trail.Points.Num() == 1
			&& FMath::IsNearlyEqual(Trail.Points[0].Ground.Z, 10000., .2)
			&& FMath::IsNearlyEqual(Trail.Points[0].GroundNormal.Z, 1., .001)
			&& (!FParse::Param(FCommandLine::Get(), TEXT("HALSlipperyTrailDissolveFixture"))
				|| FMath::IsNearlyEqual(Trail.Presentation.DissolveSeconds, 1.2f))
			&& (!FParse::Param(FCommandLine::Get(), TEXT("HALSlipperyTrailPaintEdgeFixture"))
				|| (Trail.Presentation.PaintEdge.bEnabled && Trail.Presentation.PaintEdge.MaximumOutset == 12
					&& FMath::IsNearlyEqual(Trail.Presentation.PaintEdge.MaximumHalfWidthFraction, .06f)));
	}
	static UDynamicMeshComponent* GetGroundMesh(const AHALSlipperyTrail& Trail) { return Trail.GroundMesh; }
	static const TArray<FHALSlipperyTrailPoint>& GetPoints(const AHALSlipperyTrail& Trail) { return Trail.GetPresentationPath(); }
	static void LogRenderFrame(const AHALSlipperyTrail& Trail, double Edge)
	{
		const auto& Point = Trail.GetPresentationPath().Last();
		UE_LOG(LogTemp, Display, TEXT("Trail frame owner=%s realAge=%.3f emission=%.3f cursor=%.3f meshAge=%.3f linked=%d edge=%.1f"),
			*GetNameSafe(Trail.GetOwner()), Trail.ServerTime() - Trail.StartTime, Point.EmissionAge, Trail.ClientHeadAge,
			Trail.LastMeshAge, Point.bLinked, Edge);
	}
	static UMaterialInterface* GetGroundMaterial(const AHALSlipperyTrail& Trail) { return Trail.Presentation.GroundMaterial; }
	static float RenderHalfWidth(const AHALSlipperyTrail& Trail)
	{
		return Trail.Shape.MaximumHalfWidth + Trail.Presentation.PaintEdge.Padding(Trail.Shape.MaximumHalfWidth);
	}
	static float DissolveProgress(const AHALSlipperyTrail& Trail)
	{
		return Trail.Presentation.DissolveProgress(float(Trail.ServerTime() - Trail.StartTime), Trail.Shape.LifetimeSeconds);
	}
};

namespace
{
	class FSlipperyTrailProbe : public IAutomationLatentCommand
	{
	public:
		explicit FSlipperyTrailProbe(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			if (CompleteAt > 0) { return FPlatformTime::Seconds() >= CompleteAt; }
			if (FPlatformTime::Seconds() >= Deadline)
			{
				Test.AddError(FString::Printf(TEXT("Slippery Trail smoke timed out at stage %d; requires paired NetTest processes with -HALSlipperyTrailFixture."), Stage));
				return true;
			}
			UWorld* World = nullptr;
			for (const auto& Context : GEngine->GetWorldContexts())
			{
				auto* Candidate = Context.World();
				if (Candidate && Candidate->IsGameWorld() && (Candidate->IsNetMode(NM_Client) || Candidate->IsNetMode(NM_ListenServer)))
				{ World = Candidate; break; }
			}
			if (!World) { return false; }
			const bool bHost = World->GetNetMode() == NM_ListenServer;
			auto* PC = Cast<AHALPlayerController>(World->GetFirstPlayerController());
			auto* Own = PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			ATestVehiclePawn* Other = nullptr;
			for (TActorIterator<ATestVehiclePawn> It(World); It; ++It)
			{
				if (*It != Own && It->GetPlayerState()) { Other = *It; break; }
			}
			auto* Match = World->GetGameState<AHALMatchGameState>();
			if (!Own || !Other || !Own->GetPlayerState() || !Match) { return false; }
			auto* Source = bHost ? Own : Other;
			auto* Target = bHost ? Other : Own;
			auto* SourceASC = Cast<UHALAbilitySystemComponent>(Source->GetAbilitySystemComponent());
			auto* TargetASC = Cast<UHALAbilitySystemComponent>(Target->GetAbilitySystemComponent());
			if (!SourceASC || !TargetASC || !SourceASC->IsHealthInitialized() || !TargetASC->IsHealthInitialized()) { return false; }
			if (Stage == 0)
			{
				auto* Actor = World->SpawnActor<AActor>();
				auto* Floor = NewObject<UStaticMeshComponent>(Actor);
				Actor->AddInstanceComponent(Floor);
				Actor->SetRootComponent(Floor);
				Floor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
				Floor->SetCollisionProfileName(TEXT("BlockAll"));
				Floor->SetWorldLocation(FVector(0, 0, 9950));
				Floor->SetWorldScale3D(FVector(40, 40, 1));
				Floor->RegisterComponent();
				if (!bHost) { PC->SetName(TEXT("HAL_Trail_Ready")); }
				Stage = 1;
			}
			const FString OtherName = Other->GetPlayerState()->GetPlayerName();
			if (Match->GetMatchPhase() != EHALMatchPhase::Playing)
			{
				if (bHost && OtherName == TEXT("HAL_Trail_Ready")) { PC->HALStartMatch(); }
				return false;
			}
			auto* Movement = Target->FindComponentByClass<UArcadeVehicleMovementComponent>();
			const auto Status = Movement->GetMovementEffectStatus();
			const bool bAffected = TargetASC->HasMatchingGameplayTag(HALGameplayTags::State_Movement_SlipperyArea);
			auto* TargetReceiver = Target->FindComponentByClass<UHALMovementAreaReceiver>();
			auto* SourceReceiver = Source->FindComponentByClass<UHALMovementAreaReceiver>();
			if (bHost && Stage == 1)
			{
				FPacketSimulationSettings Lag;
				if (FParse::Param(FCommandLine::Get(), TEXT("HALTrailWeakNet")))
				{
					Lag.PktLag = 80;
				}
				World->GetNetDriver()->SetPacketSimulationSettings(Lag);
				for (auto* Vehicle : {Source, Target})
				{
					auto* Body = CastChecked<UPrimitiveComponent>(Vehicle->GetRootComponent());
					const auto Bounds = Body->CalcBounds(FTransform(Body->GetComponentScale()));
					Body->SetWorldLocationAndRotation(FVector(Vehicle == Source ? 0 : -520, 0, 10000 + Bounds.BoxExtent.Z - Bounds.Origin.Z + 2),
						FRotator(0, Vehicle == Source ? 0 : 90, 0), false, nullptr, ETeleportType::TeleportPhysics);
					Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
					Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
					Vehicle->ForceNetUpdate();
				}
				CastAfter = World->GetTimeSeconds() + 1.0;
				Stage = 2;
				return false;
			}
			if (bHost && Stage == 2 && World->GetTimeSeconds() >= CastAfter && AHALSlipperyTrail::CanLay(*Source) && Status.bReady)
			{
				if (!Test.TestTrue(TEXT("Host requests the configured skill through Primary"), Source->RequestPrimarySkill())) { return true; }
				Stage = 3;
			}
			TActorIterator<AHALSlipperyTrail> Trails(World);
			auto* Trail = Trails ? *Trails : nullptr;
			if (bCheckGround && Trail)
			{
				if (auto* Mesh = FHALSlipperyTrailNetworkAccess::GetGroundMesh(*Trail); Mesh && Mesh->IsRegistered() && Mesh->IsVisible())
				{
					if (!bSawGround)
					{
						bSawGround = true;
						GroundMesh = Mesh;
						if (bCheckDeformation)
						{
							auto* MID = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
							Test.TestTrue(TEXT("Replicated deformation creates an area-local material with the authored height"),
								MID && MID->K2_GetScalarParameterValue(TEXT("HAL_GroundBulgeHeight")) == 8.f);
						}
						else
						{
							const auto* MID = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
							Test.TestTrue(TEXT("Local ground mesh or dissolve MID uses the replicated material"),
								MID ? MID->Parent == FHALSlipperyTrailNetworkAccess::GetGroundMaterial(*Trail)
									: Mesh->GetMaterial(0) == FHALSlipperyTrailNetworkAccess::GetGroundMaterial(*Trail));
						}
						Test.TestEqual(TEXT("Ground rendering cannot affect queries or physics"),
							Mesh->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
						if (FParse::Param(FCommandLine::Get(), TEXT("HALSlipperyTrailPaintEdgeFixture")))
						{
							auto* MID = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
							Test.TestTrue(TEXT("Paint mode is written to an area-local MID"),
								MID && MID->K2_GetScalarParameterValue(TEXT("HAL_GroundPaintEdgeEnabled")) == 1.f);
						}
					}
					const double Width = Mesh->GetMesh()->GetBounds().Extents().Y;
					MaxRenderedHalfWidth = FMath::Max(MaxRenderedHalfWidth, Width);
					bSawFullWidth |= Width >= FHALSlipperyTrailNetworkAccess::RenderHalfWidth(*Trail) - .1;
				}
			}
			const bool bReadyOil = Status.bReady && Status.Definition.AreaSway.Amplitude == 0
				&& FMath::IsNearlyEqual(Status.Value.GripScale, .3f, .01f);
			if (bHost && Stage == 3 && Trail && bAffected && bReadyOil)
			{
				Test.TestEqual(TEXT("Whole cast is one regional source"), TargetReceiver->GetAreaCount(), 1);
				Test.TestEqual(TEXT("Caster is exempt from own footprint"), SourceReceiver->GetAreaCount(), 0);
				Test.TestTrue(TEXT("Caster paid the ultimate cost"), !SourceASC->GetUltimateEnergyView().bHasEnergy);
				Test.TestTrue(TEXT("GAS keeps the cast active while the actor exists"), SourceASC->GetActivatableAbilities()[0].IsActive());
				Test.TestEqual(TEXT("Parked target has no spin"), Status.Definition.OilSpin.Sequence, 0u);
				Stage = 4;
			}
			else if (!bHost && Stage == 1 && Trail && Trail->GetOwner() == Source
				&& FHALSlipperyTrailNetworkAccess::HasReplicatedPatch(*Trail) && bAffected && bReadyOil)
			{
				PC->SetName(TEXT("HAL_Trail_Affected"));
				Stage = 4;
			}
			if (Stage != 4) { return false; }
			if (bHost && !bRolling && OtherName == TEXT("HAL_Trail_Affected"))
			{
				CastChecked<UPrimitiveComponent>(Target->GetRootComponent())->SetPhysicsLinearVelocity(FVector(0, 320, 0));
				bRolling = true;
			}
			const auto& Spin = Status.Definition.OilSpin;
			if (Spin.Sequence && Spin.Sequence != LastSpin)
			{
				if (LastSpin)
				{
					const int32 IntervalFrames = Spin.StartFrame - LastStart;
					Test.TestTrue(TEXT("Continuous oil retriggers at 1.5s within a receiver sample"), IntervalFrames >= 89 && IntervalFrames <= 96);
				}
				LastSpin = Spin.Sequence;
				LastStart = Spin.StartFrame;
				++SpinCount;
				UE_LOG(LogTemp, Display, TEXT("Oil spin observed: Host=%d Sequence=%u Frame=%d Steps=%d"), bHost, LastSpin, LastStart, Spin.Frames);
			}
			if (SpinCount == 0 || (SpinCount == 1 && Status.ServerFrame - LastStart < 66))
			{
				const float CurrentYaw = Target->GetActorRotation().Yaw;
				if (bTrackedYaw) { FirstTurn += FMath::FindDeltaAngleDegrees(PreviousYaw, CurrentYaw); }
				PreviousYaw = CurrentYaw;
				bTrackedYaw = true;
				if (bHost && SpinCount == 1 && !bSecondArea && Status.ServerFrame - LastStart > 4)
				{
					FTransform Transform(FRotator::ZeroRotator, Target->GetActorLocation());
					auto* Overlap = World->SpawnActorDeferred<AHALExpandingSlipperyArea>(
						AHALExpandingSlipperyArea::StaticClass(), Transform);
					FHALExpandingSlipperyAreaConfig Config;
					Config.ExpansionSeconds = 0; Config.DurationSeconds = .24f; Config.MaximumRadius = 480;
					Overlap->ConfigureArea(Config);
					Overlap->FinishSpawning(Transform);
					Test.TestEqual(TEXT("Two oil sources can overlap during the same spin"), TargetReceiver->GetAreaCount(), 2);
					bSecondArea = true;
				}
			}
			// The unattended target coasts to rest. Keep it rolling through the repeat window.
			if (bHost && SpinCount == 1 && Status.ServerFrame - LastStart >= 66)
			{
				auto* Body = CastChecked<UPrimitiveComponent>(Target->GetRootComponent());
				const FVector Velocity = Body->GetPhysicsLinearVelocity();
				if (Velocity.Size2D() < 180.f)
				{
					Body->SetPhysicsLinearVelocity(FVector(0, 220.f, Velocity.Z));
				}
			}
			if (bCheckDissolve && Trail)
			{
				auto* Mesh = FHALSlipperyTrailNetworkAccess::GetGroundMesh(*Trail);
				auto* MID = Mesh ? Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)) : nullptr;
				const float Expected = FHALSlipperyTrailNetworkAccess::DissolveProgress(*Trail);
				const float Progress = MID ? MID->K2_GetScalarParameterValue(TEXT("HAL_GroundDissolveProgress")) : 0;
				if (Expected > .05f && Expected < .9f && Mesh && Mesh->IsVisible() && Progress > 0)
				{
					bSawDissolveClock |= FMath::IsNearlyEqual(Progress, Expected, .1f);
					if (!bAffected && Status.Definition.AreaSway.Amplitude == 0)
					{
						bSawGameplayOffWhileVisible = true;
						if (bHost)
						{
							Test.TestEqual(TEXT("Retiring pixels do not retain the authority source"), TargetReceiver->GetAreaCount(), 0);
							Test.TestFalse(TEXT("Visual retirement does not keep GAS active"), SourceASC->GetActivatableAbilities()[0].IsActive());
						}
					}
				}
			}
			bSawGripRecovery |= Status.Definition.AreaSway.Amplitude == 0
				&& Status.Value.GripScale > .3f && Status.Value.GripScale < .99f;
			if (!Trail && !bAffected && Status.bReady && FMath::IsNearlyEqual(Status.Value.GripScale, 1.f, .001f))
			{
				if (bHost && OtherName != TEXT("HAL_Trail_Done")) { return false; }
				if (bCheckGround)
				{
					Test.TestTrue(TEXT("Ground mesh appeared and expanded to full width"), bSawGround && bSawFullWidth);
					Test.TestTrue(TEXT("Expired trail no longer renders a ground mesh"), !GroundMesh.IsValid() || !GroundMesh->IsRegistered());
					UE_LOG(LogTemp, Display, TEXT("SlipperyTrail ground: Role=%s Mesh=%d FullWidth=%d HalfWidth=%.1f"),
						bHost ? TEXT("Host") : TEXT("Client"), bSawGround, bSawFullWidth, MaxRenderedHalfWidth);
				}
				Test.TestTrue(TEXT("Grip recovers after leaving oil"), bSawGripRecovery);
				Test.TestTrue(TEXT("A moving car spins again while continuously in oil"), SpinCount >= 2);
				UE_LOG(LogTemp, Display, TEXT("Oil spin chassis: Host=%d Count=%d FirstYaw=%.1f"), bHost, SpinCount, FirstTurn);
				Test.TestTrue(TEXT("Visible chassis turns nearly a full revolution"), FMath::Abs(FirstTurn) >= 300.f && FMath::Abs(FirstTurn) < 420.f);
				if (bCheckDissolve)
				{
					Test.TestTrue(TEXT("Both roles observe clock-driven dissolution"), bSawDissolveClock);
					Test.TestTrue(TEXT("Gameplay ends while retiring pixels are still visible"), bSawGameplayOffWhileVisible);
					UE_LOG(LogTemp, Display, TEXT("SlipperyTrail dissolve: Role=%s Clock=%d GameplayOffWhileVisible=%d"),
						bHost ? TEXT("Host") : TEXT("Client"), bSawDissolveClock, bSawGameplayOffWhileVisible);
				}
				Test.TestEqual(TEXT("No active sway at expiry"), Status.Definition.AreaSway.Amplitude, 0.f);
				if (bHost)
				{
					Test.TestEqual(TEXT("Expiry cleared the authority source"), TargetReceiver->GetAreaCount(), 0);
					Test.TestFalse(TEXT("Expiry ended the active GAS cast"), SourceASC->GetActivatableAbilities()[0].IsActive());
				}
				else { PC->SetName(TEXT("HAL_Trail_Done")); }
				UE_LOG(LogTemp, Display, TEXT("SlipperyTrail smoke: Role=%s Recovered=%d Revision=%u"),
					bHost ? TEXT("Host") : TEXT("Client"), bSawGripRecovery, Status.Value.Revision);
				CompleteAt = FPlatformTime::Seconds() + 4;
			}
			return false;
		}
	private:
		FAutomationTestBase& Test;
		double Deadline = FPlatformTime::Seconds() + 75;
		double CompleteAt = 0;
		double CastAfter = 0;
		int32 Stage = 0;
		uint32 LastSpin = 0;
		int32 LastStart = 0, SpinCount = 0;
		bool bRolling = false, bSecondArea = false, bTrackedYaw = false;
		double MaxRenderedHalfWidth = 0;
		float PreviousYaw = 0, FirstTurn = 0;
		bool bSawGripRecovery = false;
		const bool bCheckGround = FParse::Param(FCommandLine::Get(), TEXT("HALSlipperyTrailGroundFixture"));
		const bool bCheckDeformation = FParse::Param(FCommandLine::Get(), TEXT("HALGroundSurfaceFixture"));
		const bool bCheckDissolve = FParse::Param(FCommandLine::Get(), TEXT("HALSlipperyTrailDissolveFixture"));
		bool bSawDissolveClock = false;
		bool bSawGameplayOffWhileVisible = false;
		bool bSawGround = false;
		bool bSawFullWidth = false;
		TWeakObjectPtr<UDynamicMeshComponent> GroundMesh;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSlipperyTrailNetworkTest, "HAL.NetworkSmoke.SlipperyTrail.AreaLifecycle",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALSlipperyTrailNetworkTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FSlipperyTrailProbe>(*this));
	return true;
}

namespace
{
	struct FTrailEdgeObservation
	{
		int32 Frames = 0;
		int32 AdvancingFrames = 0;
		int32 PointUpdates = 0;
		int32 LastCount = 0;
		double LastEdge = 0.;
		double FirstEdge = 0.;
		double LastTime = 0.;
		TArray<double> FrameTimes;
		TArray<double> Steps;

		void Observe(AHALSlipperyTrail& Trail, double Now)
		{
			const auto& Points = FHALSlipperyTrailNetworkAccess::GetPoints(Trail);
			const auto* Mesh = FHALSlipperyTrailNetworkAccess::GetGroundMesh(Trail);
			if (!Mesh || !Mesh->IsVisible() || Points.Num() < 3) { return; }
			// Sample the actual leading edge in the straight, level lane while both cars are still moving.
			if (Points.Last().EmissionAge < .3f || Points.Last().EmissionAge > 2.1f) { return; }
			const double Edge = Mesh->Bounds.Origin.X + Mesh->Bounds.BoxExtent.X;
			if (FParse::Param(FCommandLine::Get(), TEXT("HALTrailMotionLog")) && Points.Last().EmissionAge >= .8f && Points.Last().EmissionAge < 1.f)
			{
				FHALSlipperyTrailNetworkAccess::LogRenderFrame(Trail, Edge);
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("HALTrailMotionLog")) && Points.Num() != LastCount)
			{
				UE_LOG(LogTemp, Display, TEXT("Trail delivery owner=%s points=%d emission=%.3f headX=%.1f edgeX=%.1f"),
					*GetNameSafe(Trail.GetOwner()), Points.Num(), Points.Last().EmissionAge, double(Points.Last().Ground.X), Edge);
			}
			if (LastTime > 0.)
			{
				const double Dt = Now - LastTime;
				const double Step = Edge - LastEdge;
				FrameTimes.Add(1000. * Dt);
				Steps.Add(Step);
				++Frames;
				if (Step > 350. * Dt) { ++AdvancingFrames; } // Exclude stationary-cap width growth.
				PointUpdates += Points.Num() != LastCount;
			}
			else { FirstEdge = Edge; }
			LastCount = Points.Num();
			LastTime = Now;
			LastEdge = Edge;
		}

		void Check(FAutomationTestBase& Test, bool bClient, const TCHAR* View)
		{
			if (!Test.TestTrue(TEXT("Moving trail emitted measurable geometry"), Frames > 0)) { return; }
			FrameTimes.Sort();
			Steps.Sort();
			const int32 P95 = FMath::CeilToInt(.95 * Frames) - 1;
			UE_LOG(LogTemp, Display, TEXT("Trail motion %s %s frames=%d advancing=%d packets=%d distance=%.0fcm stepP95=%.1fcm frameP95=%.1fms"),
				bClient ? TEXT("Client") : TEXT("Host"), View, Frames, AdvancingFrames, PointUpdates,
				LastEdge - FirstEdge, Steps[P95], FrameTimes[P95]);
			Test.TestTrue(TEXT("Moving trail rendered across several network samples"), Frames >= 20 && PointUpdates >= 3 && LastEdge - FirstEdge > 800.);
			if (bClient)
			{
				Test.TestTrue(TEXT("The visible edge advances between network updates"), AdvancingFrames > Frames * .6 && AdvancingFrames > PointUpdates);
			}
		}
	};

	class FMovingSlipperyTrailProbe : public IAutomationLatentCommand
	{
	public:
		explicit FMovingSlipperyTrailProbe(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			const double Now = FPlatformTime::Seconds();
			if (CompleteAt > 0.) { return Now >= CompleteAt; }
			if (Now > Deadline)
			{
				if (auto* PC = DriveController.Get()) { PC->ConsoleCommand(TEXT("Input.-action IA_VehicleThrottle"), false); }
				Test.AddError(TEXT("Timed out waiting for both moving Car01 casts"));
				return true;
			}
			UWorld* World = nullptr;
			for (const auto& Context : GEngine->GetWorldContexts())
			{
				auto* W = Context.World();
				if (W && W->IsGameWorld() && (W->IsNetMode(NM_Client) || W->IsNetMode(NM_ListenServer))) { World = W; break; }
			}
			if (!World) { return false; }
			const bool bHost = World->IsNetMode(NM_ListenServer);
			auto* PC = Cast<AHALPlayerController>(World->GetFirstPlayerController());
			auto* Own = PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
			auto* Match = World->GetGameState<AHALMatchGameState>();
			if (!Own || !Own->GetPlayerState() || !Match) { return false; }
			if (!bReady)
			{
				auto* FloorActor = World->SpawnActor<AActor>();
				auto* Floor = NewObject<UStaticMeshComponent>(FloorActor);
				FloorActor->SetRootComponent(Floor);
				Floor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
				Floor->SetCollisionProfileName(TEXT("BlockAll"));
				Floor->SetWorldScale3D(FVector(500, 100, 1));
				Floor->SetWorldLocation(FVector(0., 0., 9950.));
				Floor->RegisterComponent();
				PC->SetName(bHost ? TEXT("TrailMotionHost") : TEXT("TrailMotionClient"));
				bReady = true;
			}
			ATestVehiclePawn* Other = nullptr;
			for (TActorIterator<ATestVehiclePawn> It(World); It; ++It)
			{
				if (*It != Own && It->GetPlayerState() && It->GetPlayerState()->GetPlayerName().StartsWith(TEXT("TrailMotion"))) { Other = *It; break; }
			}
			if (!Other) { return false; }
			if (Match->GetMatchPhase() != EHALMatchPhase::Playing) { if (bHost) { PC->HALStartMatch(); } return false; }
			if (!bPlaced)
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("HALTrailWeakNet")))
				{
					FPacketSimulationSettings Net;
					Net.PktLagMin = 10;
					Net.PktJitter = 20;
					Net.PktLoss = 1;
					World->GetNetDriver()->SetPacketSimulationSettings(Net);
				}
				if (bHost)
				{
					for (auto* Car : {Own, Other})
					{
						auto* Body = FHALPresentationTestAccess::Body(Car);
						const auto Bounds = Body->CalcBounds(FTransform(Body->GetComponentScale()));
						Body->SetWorldLocationAndRotation(FVector(-9000., Car == Own ? -1800. : 1800., 10001. + Bounds.BoxExtent.Z - Bounds.Origin.Z),
							FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
						Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
						Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
						CastChecked<UHALAbilitySystemComponent>(Car->GetAbilitySystemComponent())->GrantUltimateEnergy(100.f);
						Car->ForceNetUpdate();
					}
				}
				bPlaced = true;
			}
			if (Own->GetActorLocation().Z < 9000.) { return false; }
			if (!DriveController.IsValid())
			{
				PC->ConsoleCommand(TEXT("Input.+action IA_VehicleThrottle 1"), false);
				DriveController = PC;
			}
			if (!bCast && Own->GetVelocity().X > 1250. && AHALSlipperyTrail::CanLay(*Own))
			{
				bCast = Own->RequestPrimarySkill();
			}
			bool bTrailExists = false;
			for (TActorIterator<AHALSlipperyTrail> It(World); It; ++It)
			{
				if (It->GetOwner() == Own) { Local.Observe(**It, Now); }
				else if (It->GetOwner() == Other) { Remote.Observe(**It, Now); }
				bTrailExists = true;
			}
			if (!bTrailExists && Local.Frames && Remote.Frames)
			{
				PC->ConsoleCommand(TEXT("Input.-action IA_VehicleThrottle"), false);
				Local.Check(Test, !bHost, TEXT("self"));
				Remote.Check(Test, !bHost, TEXT("observer"));
				CompleteAt = Now + 3.;
			}
			return false;
		}
	private:
		FAutomationTestBase& Test;
		FTrailEdgeObservation Local, Remote;
		const double Deadline = FPlatformTime::Seconds() + 70.;
		double CompleteAt = 0.;
		bool bReady = false;
		bool bPlaced = false;
		TWeakObjectPtr<AHALPlayerController> DriveController;
		bool bCast = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSlipperyTrailMovingNetworkTest, "HAL.NetworkSmoke.SlipperyTrail.MovingCast",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALSlipperyTrailMovingNetworkTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FMovingSlipperyTrailProbe>(*this));
	return true;
}
#endif
