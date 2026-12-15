#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "../HALSpecialBallPad.h"
#include "../HALArenaResponse.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "../HALIncomingBallWidget.h"
#include "../HALTimedBombBall.h"
#include "../HALPlayerController.h"
#include "../TestVehiclePawn.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSpecialBadgeTest, "HAL.FutureCreation.Presentation.SpecialBallBadges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALSpecialBadgeTest::RunTest(const FString&)
{
	constexpr float PulseHz = 1.5f, Floor = .28f;
	TestEqual(TEXT("The delivery icon starts fully lit"), FHALSpecialBallIndicator::SupplyBrightness(0., PulseHz, Floor), 1.f);
	TestTrue(TEXT("The symbol stays readable through the first quarter of each beat"),
		FHALSpecialBallIndicator::SupplyBrightness(.25 / PulseHz, PulseHz, Floor) > .9f);
	TestEqual(TEXT("The low point matches the chosen intensity"), FHALSpecialBallIndicator::SupplyBrightness(.5 / PulseHz, PulseHz, Floor), Floor);
	TestEqual(TEXT("The icon returns to full brightness each cycle"), FHALSpecialBallIndicator::SupplyBrightness(1. / PulseHz, PulseHz, Floor), 1.f);
	TestEqual(TEXT("Zero frequency keeps a steady icon"), FHALSpecialBallIndicator::SupplyBrightness(3.1, 0.f, Floor), 1.f);
	for (const EHALPadBall Kind : TEnumRange<EHALPadBall>())
	{
		TestEqual(TEXT("A free ball can be contested"), FHALSpecialBallIndicator::WorldScale(Kind, EBasicBallState::Free), 1.f);
		TestEqual(TEXT("Launched balls have no pickup or hazard badge"), FHALSpecialBallIndicator::WorldScale(Kind, EBasicBallState::Launched), 0.f);
		TestEqual(TEXT("Only the mounted bomb retains a compact hazard sign"),
			FHALSpecialBallIndicator::WorldScale(Kind, EBasicBallState::Controlled), Kind==EHALPadBall::TimedBomb ? .85f : 0.f);
	}
	for (const FIntPoint Size : {FIntPoint(1280,720), FIntPoint(1024,768)})
	{
		FMinimalViewInfo View;
		View.FOV=90.f; View.AspectRatio=float(Size.X)/Size.Y;
		const FMatrix Projection=View.CalculateProjectionMatrix();
		auto Mark = [&](FVector Point)
		{
			return FHALSpecialBallIndicator::AboveBall(EHALPadBall::BlackHole, Projection, Size, FVector(0,1,0), Point,125.f,.038f,true);
		};
		const auto Center=Mark({0,0,1000});
		TestTrue(TEXT("Upright badge sits above the shell"),Center && FMath::IsNearlyEqual(Center->Position.X,.5)
			&& Center->Position.Y<.5 && Center->Nib.IsZero() && Center->Brightness==1.f);
		const auto Top=Mark({0,.99*1000./Projection.M[1][1],1000.});
		TestTrue(TEXT("Badge near the top clears the score strip"),Top && Top->Position.Y>.105);
		TestFalse(TEXT("Ordinary world badge disappears off camera"),Mark({4000,0,1000}).IsSet());
	}
	return true;
}

namespace
{
	class FSupplyNetworkRun : public IAutomationLatentCommand
	{
	public:
		explicit FSupplyNetworkRun(FAutomationTestBase& InTest) : Test(InTest) {}
		~FSupplyNetworkRun() override
		{
			if (auto* Fixture = HUDSupply.Get()) { Fixture->PadsPerWave = SavedPadsPerWave; }
		}
		bool Update() override;
	private:
		FAutomationTestBase& Test;
		double Deadline = FPlatformTime::Seconds() + 100.;
		double Start = -1.;
		double Finished = -1.;
		double MinZ = MAX_dbl;
		double MaxZ = -MAX_dbl;
		bool bNamed = false;
		bool bPlacedCar = false;
		bool bCrossed = false;
		bool bWarnShot = false;
		double DeliveryPhotoAt = -1.;
		TMap<TWeakObjectPtr<AHALSpecialBallPad>, FHALSpecialBallPadWarning> Warnings;
		TWeakObjectPtr<AHALSpecialBallPad> PreviousSite;
		TSet<FName> Deliveries;
		TSet<TWeakObjectPtr<AHALSpecialBallPad>> DeliveredPads;
		int32 ExpectedWaveSize = 0;
		TWeakObjectPtr<UHALSpecialBallSupplyDefinition> HUDSupply;
		int32 SavedPadsPerWave = 0;
		TWeakObjectPtr<ACameraActor> Camera;
		const bool bCheckHUD = FParse::Param(FCommandLine::Get(), TEXT("HALSupplyHUDFixture"));
		bool bExpectEdge = false, bSawFirstView = false, bPlacedForPickup = false;
		double BadgeDropAt = -1., ChangedViewAt = -1., LastEdgeAge = 0.;
		float MinBrightness = 1.f, MaxBrightness = 0.f;
		TWeakObjectPtr<AHALSpecialBall> BadgeBall;
	};

	bool FSupplyNetworkRun::Update()
	{
		const double Now = FPlatformTime::Seconds();
		if (Finished > 0.) { return Now > Finished + 2.; }
		if (Now > Deadline) { Test.AddError(FString::Printf(TEXT("Supply test timed out: named=%d started=%.1f crossed=%d deliveries=%d"), bNamed, Start, bCrossed, Deliveries.Num())); return true; }
		UWorld* W = nullptr;
		for (const auto& Context : GEngine->GetWorldContexts())
		{
			auto* World = Context.World();
			if (World && (World->IsNetMode(NM_ListenServer) || World->IsNetMode(NM_Client)) && World->IsGameWorld()) { W = World; break; }
		}
		if (!W) { return false; }
		auto* PC = Cast<AHALPlayerController>(W->GetFirstPlayerController());
		auto* Match = W->GetGameState<AHALMatchGameState>();
		auto* Car = PC ? Cast<ATestVehiclePawn>(PC->GetPawn()) : nullptr;
		if (!Match || !Car || !PC->IsLocalController()) { return false; }
		const bool bHost = W->IsNetMode(NM_ListenServer);
		if (!bHost && !bNamed) { PC->SetName(TEXT("SupplyObserver")); bNamed = true; }
		if (bHost && Match->GetMatchPhase() == EHALMatchPhase::WaitingForPlayers)
		{
			for (const auto& PS : Match->PlayerArray)
			{
				if (PS && PS->GetPlayerName() == TEXT("SupplyObserver")) { PC->HALStartMatch(); break; }
			}
		}
		if (Match->GetMatchPhase() != EHALMatchPhase::Playing) { return false; }
		TArray<AHALSpecialBallPad*> Pads;
		for (TActorIterator<AHALSpecialBallPad> It(W); It; ++It) { Pads.Add(*It); }
		if (!Test.TestTrue(TEXT("The formal map contains supply pads"), !Pads.IsEmpty())) { return true; }
		Pads.Sort([](const AHALSpecialBallPad& A, const AHALSpecialBallPad& B)
		{
			return A.RotationOrder == B.RotationOrder ? A.GetFName().LexicalLess(B.GetFName()) : A.RotationOrder < B.RotationOrder;
		});
		const FVector Anchor = Pads[0]->GetActorLocation();
		const bool bPhotos = !bHost && FParse::Param(FCommandLine::Get(), TEXT("HALSupplyScreens"));
		const auto Clock = W->GetTimeSeconds();
		const UHALIncomingBallWidget* HUD = nullptr;
		if (bCheckHUD)
		{
			for (TObjectIterator<UHALIncomingBallWidget> It; It; ++It)
			{
				if (It->GetWorld()==W && It->GetOwningPlayer()==PC && It->IsInViewport()) { HUD=*It; break; }
			}
			if (!HUD) { return false; }
		}
		auto LookAt = [&](FVector Focus)
		{
			if (!Camera.IsValid()) { Camera=W->SpawnActor<ACameraActor>(); }
			const FRotator Look(-73.,35.,0.);
			Camera->SetActorLocationAndRotation(Focus-Look.Vector()*2200.,Look);
			Camera->GetCameraComponent()->SetFieldOfView(68.f);
			Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
			PC->SetViewTarget(Camera.Get());
		};
		FVector Midfield = FVector::ZeroVector;
		for (auto* Pad : Pads) { Midfield += Pad->GetActorLocation(); }
		Midfield /= Pads.Num();
		if (Start < 0.)
		{
			Start = Clock;
			auto* SupplyDA = GetDefault<UHALMatchBallSettings>()->SpecialBallSupply.LoadSynchronous();
			if (!Test.TestTrue(TEXT("The formal supply has a positive wave size"), SupplyDA && SupplyDA->PadsPerWave > 0)) { return true; }
			ExpectedWaveSize = FMath::Min(Pads.Num(), SupplyDA->PadsPerWave);
			if (bHost && bCheckHUD)
			{
				// The optional HUD test follows one notification across camera changes and pickup.
				HUDSupply = SupplyDA;
				SavedPadsPerWave = SupplyDA->PadsPerWave;
				SupplyDA->PadsPerWave = 1;
			}
			for (const auto* Pad : Pads)
			{
				auto* Mesh = Pad->FindComponentByClass<UStaticMeshComponent>();
				if (!Test.TestTrue(TEXT("Formal pad has production mesh and no collision or overlaps"),
					Mesh && Mesh->GetStaticMesh() && Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision && !Mesh->GetGenerateOverlapEvents())) { return true; }
				const FVector Extents = Mesh->GetStaticMesh()->GetBoundingBox().GetExtent() * Mesh->GetComponentScale().GetAbs();
				Test.TestTrue(TEXT("Visible casting spans its authored diameter on this peer"),
					SupplyDA && FMath::IsNearlyEqual(2.*FMath::Max(Extents.Y,Extents.Z), double(SupplyDA->PadDiameter), 1.));
				const double Rim = FMath::Max(Extents.Y,Extents.Z)*.9;
				for (double Offset : {-Rim, 0., Rim})
				{
					const FVector At = Pad->GetActorLocation() + FVector(Offset,0,0);
					FHitResult Hit;
					const bool bFloor = W->LineTraceSingleByChannel(Hit,At+FVector(0,0,80),At-FVector(0,0,30),ECC_Visibility);
					if (!Test.TestTrue(TEXT("Ground probe at hub and rims reaches unchanged driving plane"), bFloor && Hit.GetActor()!=Pad && FMath::Abs(Hit.ImpactPoint.Z-At.Z)<1.)) { return true; }
				}
			}
			if (bPhotos && !bCheckHUD)
			{
				const FVector Eye = Anchor + FVector(-450,-520,760);
				Camera = W->SpawnActor<ACameraActor>(Eye,(Anchor+FVector(0,0,40)-Eye).Rotation());
				Camera->GetCameraComponent()->SetFieldOfView(49.f);
				PC->SetViewTarget(Camera.Get());
			}
		}
		if (bHost && !bCrossed)
		{
			auto* Body = CastChecked<UPrimitiveComponent>(Car->GetRootComponent());
			if (!bPlacedCar)
			{
				Car->SetActorLocationAndRotation(Anchor + FVector(-460,0,100), FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
				Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
				Body->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
				bPlacedCar = true;
			}
			const double X = Car->GetActorLocation().X - Anchor.X;
			if (Clock - Start > 2. && X < 400.)
			{
				Body->SetPhysicsLinearVelocity(FVector(700.,0.,Body->GetPhysicsLinearVelocity().Z));
				if (FMath::Abs(X)<190.) { MinZ=FMath::Min(MinZ,Car->GetActorLocation().Z); MaxZ=FMath::Max(MaxZ,Car->GetActorLocation().Z); }
			}
			else if (X >= 400.)
			{
				bCrossed = true;
				Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
				Test.TestTrue(TEXT("Driving all the way over the empty pad produces no step"), MaxZ >= MinZ && MaxZ-MinZ < 12.);
				Test.AddInfo(FString::Printf(TEXT("Actual suspension crossing height variation %.2f cm."), MaxZ-MinZ));
			}
		}
		if (bPhotos && Clock-Start>5. && !bPlacedCar) { FScreenshotRequest::RequestScreenshot(TEXT("SpecialBallPad_Idle.png"),false,false); bPlacedCar=true; }
		for (auto* Pad : Pads)
		{
			const auto& Warning = Pad->GetWarning();
			if (Warning.Ball == EHALPadBall::None) { continue; }
			const auto* Prior = Warnings.Find(Pad);
			if (!Prior || Prior->StartedAt < Warning.StartedAt)
			{
				// Both peers should have a reserved lane on the real deck before the short sweep starts.
				int32 LinkedSurfaces = 0;
				for (TActorIterator<AStaticMeshActor> Mesh(W); Mesh; ++Mesh)
				{
					const auto* MID = Cast<UMaterialInstanceDynamic>(Mesh->GetStaticMeshComponent()->GetMaterial(0));
					if (!MID) { continue; }
					const FVector Local = Pad->GetActorLocation() - Mesh->GetActorLocation();
					for (int32 Index = 0; Index < 4; ++Index)
					{
						FLinearColor Stamp, Tint;
						const FString Key = FString::Printf(TEXT("StagePad%d"), Index);
						if (!MID->GetVectorParameterValue(FName(*Key), Stamp) || Stamp.A <= 0.f
							|| !FMath::IsNearlyEqual(double(Stamp.R), Local.X, .2) || !FMath::IsNearlyEqual(double(Stamp.G), Local.Y, .2)) { continue; }
						const auto Expected = FHALArenaResponse::BallTint(Warning.Ball);
						Test.TestTrue(TEXT("The reserved lane carries the announced hue"), MID->GetVectorParameterValue(FName(*(Key+TEXT("RGB"))), Tint)
							&& Tint.CopyWithNewOpacity(1.f).Equals(Expected, .001f));
						Test.TestTrue(TEXT("The gather ends at the local equivalent of the server deadline"),
							FMath::Abs(Stamp.B + Stamp.A - Clock - (Warning.StartedAt + Warning.Duration - Match->GetServerWorldTimeSeconds())) < .12);
						++LinkedSurfaces;
						break;
					}
				}
				Test.TestEqual(TEXT("Inner deck and perimeter both received the pad reservation"), LinkedSurfaces, 2);
				Warnings.Add(Pad, Warning);
				if (bCheckHUD)
				{
					if (Pads.Num() > 1 && !Test.TestTrue(TEXT("Single-pad fixture rotates to a different site"), Pad != PreviousSite.Get())) { return true; }
					bExpectEdge = Deliveries.Num() == 2 || (Deliveries.IsEmpty() != bHost);
					LookAt(bExpectEdge ? Midfield : Pad->GetActorLocation());
					Test.TestFalse(TEXT("Pad warning does not announce a delivery"),HUD->GetSupplyIndicator().IsSet());
				}
			}
			if (bPhotos && Deliveries.IsEmpty() && !bWarnShot && Match->GetServerWorldTimeSeconds()-Warning.StartedAt > Warning.Duration*.6f)
			{
				FScreenshotRequest::RequestScreenshot(TEXT("SpecialBallPad_Warning.png"),false,false); bWarnShot = true;
			}
		}
		for (TActorIterator<AHALSpecialBall> It(W); It; ++It)
		{
			if (Deliveries.Contains(It->GetFName())) { continue; }
			const EHALPadBall Actual = HALSpecialBall::KindOf(**It);
			const double MaxDistance = Actual == EHALPadBall::TimedBomb
				? 15. + CastChecked<UHALTimedBombBallDefinition>(It->GetTypeDefinition())->PatrolSpeed * .35 : 15.;
			auto** Site = Pads.FindByPredicate([&](const auto* Pad)
			{
				return FVector::Dist2D(It->GetActorLocation(), Pad->GetActorLocation()) < MaxDistance;
			});
			const auto* Warning = Site ? Warnings.Find(*Site) : nullptr;
			if (!Test.TestTrue(TEXT("Free replicated ball matches the warned type and pad"),
				Warning && Actual == Warning->Ball && It->GetBallState()==EBasicBallState::Free && !It->IsPrimaryMatchBall())) { return true; }
			DeliveredPads.Add(*Site);
			Deliveries.Add(It->GetFName());
			if (bCheckHUD)
			{
				BadgeBall=*It; BadgeDropAt=Clock; bSawFirstView=false; ChangedViewAt=-1.;
				LastEdgeAge=0.; MinBrightness=1.f; MaxBrightness=0.f;
			}
			Test.AddInfo(FString::Printf(TEXT("Drop %d saw %s at %s, %.2f seconds since Playing."),Deliveries.Num(),*It->GetClass()->GetName(),*(*Site)->GetName(),Clock-Start));
			if (bPhotos && Deliveries.Num()==1) { DeliveryPhotoAt = Clock+.28; }
			PreviousSite=*Site;
		}
		if (DeliveryPhotoAt > 0. && Clock >= DeliveryPhotoAt)
		{
			FScreenshotRequest::RequestScreenshot(TEXT("SpecialBallPad_Delivery.png"),false,false); DeliveryPhotoAt = -1.;
		}
		if (bCheckHUD && BadgeDropAt>=0.)
		{
			if (!Test.TestNotNull(TEXT("Newly delivered ball still present"),BadgeBall.Get())) { return true; }
			const EHALPadBall Kind=HALSpecialBall::KindOf(*BadgeBall.Get());
			const bool bWorld=HUD->GetSpecialIndicators().ContainsByPredicate([Kind](const auto& Mark){ return Mark.Kind==Kind && Mark.Nib.IsZero(); });
			const auto& Edge=HUD->GetSupplyIndicator();
			const bool bEdge=Edge && Edge->Kind==Kind && FMath::IsNearlyEqual(Edge->Nib.SizeSquared(),1.,.001);
			const double Age=Clock-BadgeDropAt;
			const auto* Settings = GetDefault<UHALMatchBallSettings>();
			const float NoticeSeconds = Settings->SupplyNoticeSeconds;
			if (bEdge)
			{
				LastEdgeAge = Age;
				MinBrightness = FMath::Min(MinBrightness, Edge->Brightness);
				MaxBrightness = FMath::Max(MaxBrightness, Edge->Brightness);
			}
			if (!bSawFirstView && Age>.22)
			{
				if (bExpectEdge ? (bEdge && !bWorld) : (bWorld && !Edge))
				{
					bSawFirstView=true;
					if (bEdge)
					{
						Test.TestEqual(TEXT("Offscreen badge uses its own configured width"), Edge->SizeFraction,
							FMath::Clamp(Settings->SupplyNoticeScreenFraction, .025f, .10f));
					}
					Test.AddInfo(FString::Printf(TEXT("Drop %d, %s saw %s badge at age %.2fs."),Deliveries.Num(),
						bHost ? TEXT("host") : TEXT("client"),bEdge ? TEXT("offscreen") : TEXT("on-ball"),Age));
					if (FParse::Param(FCommandLine::Get(),TEXT("HALSupplyScreens")))
					{
						const FString Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Diagnostics/SpecialBallReadability"));
						IFileManager::Get().MakeDirectory(*Dir,true);
						const FString Name=FString::Printf(TEXT("%s_%s_%s.png"), bHost ? TEXT("Host") : TEXT("Client"),
							bEdge ? TEXT("Edge") : TEXT("Field"),*StaticEnum<EHALPadBall>()->GetNameStringByValue(uint8(Kind)));
						FScreenshotRequest::RequestScreenshot(Dir/Name,true,false);
					}
				}
				else if (Age>1.4) { Test.AddError(FString::Printf(TEXT("Drop HUD mismatch, expected edge %d, got edge %d field %d."),bExpectEdge,bEdge,bWorld)); return true; }
			}
			else if (bSawFirstView && Deliveries.Num() == 3)
			{
				// Both cameras start outside. One player sees the ball first, the other sees it picked up from offscreen.
				if (bHost && ChangedViewAt < 0. && Age > .75)
				{
					LookAt(BadgeBall->GetActorLocation()); ChangedViewAt=Clock;
				}
				if (bHost && !bPlacedForPickup && ChangedViewAt >= 0. && Clock-ChangedViewAt > .55)
				{
					Test.TestTrue(TEXT("Entering the view cancels the active notice and shows a steady field badge"), !Edge && bWorld);
					const FVector Offset(BadgeBall->AllowsAutomaticPickup() ? 300. : 110., 0., 55.);
					Car->SetActorLocationAndRotation(BadgeBall->GetActorLocation()-Offset, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
					CastChecked<UPrimitiveComponent>(Car->GetRootComponent())->SetPhysicsLinearVelocity(FVector::ZeroVector);
					bPlacedForPickup = true;
				}
				if (BadgeBall->GetBallState() == EBasicBallState::Controlled && !Edge)
				{
					Test.TestTrue(TEXT("Pickup clears the notice before expiry"), Age < NoticeSeconds);
					if (!bHost) { Test.TestTrue(TEXT("The remote notice was active until pickup"), Age-LastEdgeAge < .4); }
					Test.AddInfo(FString::Printf(TEXT("Pickup observed at %.2fs with the edge notice cleared."), Age));
					BadgeDropAt=-1.;
				}
				else if (Age > NoticeSeconds) { Test.AddError(TEXT("Early pickup did not clear the notice within the delivery window.")); return true; }
			}
			else if (bSawFirstView && ChangedViewAt < 0.)
			{
				if (!bExpectEdge && Age>.65) { LookAt(Midfield); ChangedViewAt=Clock; }
				if (bExpectEdge && Age>NoticeSeconds+.35)
				{
					Test.TestFalse(TEXT("Offscreen spawn notice times out while still outside"),Edge.IsSet());
					Test.TestTrue(TEXT("The notice remains until the end of its configured duration"), FMath::Abs(LastEdgeAge-NoticeSeconds)<.35);
					Test.TestTrue(TEXT("The visible edge icon reaches its configured light and dark phases"),
						MinBrightness <= Settings->SupplyNoticeMinBrightness + .08f && MaxBrightness > .90f);
					Test.AddInfo(FString::Printf(TEXT("Last visible at %.2fs, brightness %.2f to %.2f."),LastEdgeAge,MinBrightness,MaxBrightness));
					LookAt(BadgeBall->GetActorLocation()); ChangedViewAt=Clock;
				}
			}
			else if (ChangedViewAt >= 0. && Clock-ChangedViewAt>.45)
			{
				Test.TestTrue(TEXT("Changing cameras shows only the world badge upon return; leaving never re-announces"),
					!Edge && bWorld==bExpectEdge);
				BadgeDropAt=-1.;
			}
		}
		if (Deliveries.Num() >= (bCheckHUD ? 3 : ExpectedWaveSize) && BadgeDropAt < 0.)
		{
			if (!bCheckHUD)
			{
				if (!Test.TestEqual(TEXT("One ball at each configured wave site"), DeliveredPads.Num(), ExpectedWaveSize)) { return true; }
				const auto& First = Warnings.FindChecked(*DeliveredPads.CreateConstIterator());
				for (const auto& Entry : Warnings)
				{
					Test.TestTrue(TEXT("All sites share the authoritative warning timestamp and duration"),
						Entry.Value.StartedAt == First.StartedAt && Entry.Value.Duration == First.Duration);
				}
			}
			int32 Primaries = 0;
			for (TActorIterator<ABasicBallActor> It(W); It; ++It) { Primaries += It->IsPrimaryMatchBall(); }
			Test.TestEqual(TEXT("Original primary remains unique on both peers"), Primaries,1);
			if (bHost) { Test.TestTrue(TEXT("Vehicle traversed the empty pad"),bCrossed); }
			Finished = Now;
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALSpecialBallSupplyNetworkTest,"HAL.NetworkSmoke.SpecialBallSupply.FormalMatch",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
bool FHALSpecialBallSupplyNetworkTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(),TEXT("HALSupplyFixture"))) { AddWarning(TEXT("Requires a listen host and client with -HALSupplyFixture.")); return true; }
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FSupplyNetworkRun>(*this)); return true;
}
#endif
