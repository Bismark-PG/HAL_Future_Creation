#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALVehicleRecall.h"
#include "../HALMatchGameState.h"
#include "../HALVehicleTestGameMode.h"
#include "../HALVehicleTestPlayerController.h"
#include "../HALPlayerState.h"
#include "../HALAbilitySystemComponent.h"
#include "../HALHealthAttributeSet.h"
#include "../TestVehiclePawn.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "UDynamicMesh.h"
#include "Engine/Engine.h"
#include "Engine/Console.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALVehicleRecallAssets, "HAL.FutureCreation.Match.VehicleRecall.MotionAndLiveries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALVehicleRecallAssets::RunTest(const FString&)
{
	const auto* Style = LoadObject<UHALVehicleRecallStyle>(nullptr,TEXT("/Game/Data/Gameflow/DA_VehicleRecall.DA_VehicleRecall"));
	if (!TestNotNull(TEXT("Formal recall style"),Style)) { return false; }
	TestNotNull(TEXT("Fallback scan"),Style->FallbackSurface.Get());
	if (TestNotNull(TEXT("Common scan and fragment material"), Style->GlintMaterial.Get()))
	{
		TestTrue(TEXT("Rolling rectangles are visible from both sides"), Style->GlintMaterial->IsTwoSided());
		TestEqual(TEXT("Rectangles retain coverage over a bright floor"), Style->GlintMaterial->GetBlendMode(), BLEND_Translucent);
	}
#if WITH_EDITOR
	TSet<UMaterial*> Checked;
	for (const auto& Pair:Style->Surfaces)
	{
		UMaterial* Surface=Pair.Value?Pair.Value->GetMaterial():nullptr;
		if (!Surface || Checked.Contains(Surface) || Surface->BlendMode!=BLEND_Masked) { continue; }
		Checked.Add(Surface);
		const auto& Mask=Surface->GetEditorOnlyData()->OpacityMask;
		TestTrue(Surface->GetName()+TEXT(" uses the scan graph for opacity masking"),Mask.Expression && !Mask.UseConstant);
	}
#endif
	for (int32 Number=1;Number<=12;++Number)
	{
		const auto Path=FString::Printf(TEXT("/Game/Assets/Cars/Car_%02d/SKM_Car_%02d.SKM_Car_%02d"),Number,Number,Number);
		const auto* Mesh=LoadObject<USkeletalMesh>(nullptr,*Path);
		if (!TestNotNull(*Path,Mesh)) { continue; }
		for (const auto& Slot:Mesh->GetMaterials())
		{
			const auto* Mat=Style->Surfaces.Find(TSoftObjectPtr<UMaterialInterface>(Slot.MaterialInterface.Get()));
			TestTrue(FString::Printf(TEXT("Car%02d slot %s retains a clipped surface"),Number,*Slot.MaterialSlotName.ToString()),
				Mat && *Mat && (*Mat)->GetBlendMode()!=BLEND_Opaque);
		}
	}
	FHALVehicleRecallCue Cue;
	Cue.Body=FTransform(FRotator(14,30,28),FVector(0,0,210));
	Cue.Velocity=FVector(450,-310,270); Cue.AngularRadians=FVector(2,-.8,1.1);
	Cue.Bounds=FBox(FVector(-110,-55,-22),FVector(105,52,35)); Cue.bHasFloor=true;
	TestTrue(TEXT("First frame retains impact attitude"),Cue.PoseAt(0).Equals(Cue.Body));
	auto Air=Cue.PoseAt(.2f);
	TestTrue(TEXT("Airborne car travels horizontally and rises"),Air.GetLocation().Equals(FVector(90,-62,244.4),.15));
	TestFalse(TEXT("Airborne car keeps rotating"),Air.GetRotation().Equals(Cue.Body.GetRotation(),.01));
	TestEqual(TEXT("Ordinary recall uses real time"),Cue.VisualAge(.35f),.35f);
	const double NormalEnd=Cue.EndTime();
	Cue.SlowSeconds=.35f; Cue.PlaybackRate=.4f;
	TestTrue(TEXT("Terminal impact plays at forty percent through the first 350 ms"),FMath::IsNearlyEqual(Cue.VisualAge(.35f),.14f,1.e-6f));
	TestTrue(TEXT("After the hit the roll runs at normal speed"),FMath::IsNearlyEqual(Cue.VisualAge(.55f)-Cue.VisualAge(.35f),.2f,1.e-6f));
	TestTrue(TEXT("The scan and last tiles finish on the extended server timeline"),FMath::IsNearlyEqual(Cue.EndTime()-NormalEnd,.21,1.e-5));
	Cue.Body.SetLocation(FVector(0,0,22)); Cue.Body.SetRotation(FQuat::Identity);
	Cue.AngularRadians=FVector::ZeroVector; Cue.Velocity=FVector(310,0,0);
	TestTrue(TEXT("Grounded slide stays on floor without a bounce"),Cue.PoseAt(.2f).GetLocation().Equals(FVector(62,0,22),.1));
	return true;
}

/** Freeze individual samples of the real effect for rendering on the same map, car and camera. */
class FHALRecallRenderFrames : public IAutomationLatentCommand
{
public:
	explicit FHALRecallRenderFrames(FAutomationTestBase& InTest) : Test(InTest) {}
	bool Update() override
	{
		UWorld* World=nullptr;
		for (const auto& C:GEngine->GetWorldContexts()) { if (C.World() && C.World()->IsGameWorld()) { World=C.World(); break; } }
		const double Now=FPlatformTime::Seconds();
		if (Now>Deadline) { Test.AddError(TEXT("No renderable match car / recall frames timed out")); return true; }
		if (!World) { return false; }
		auto* State=World->GetGameState<AHALMatchGameState>();
		auto* PC=World->GetFirstPlayerController();
		auto* Car=PC?Cast<ATestVehiclePawn>(PC->GetPawn()):nullptr;
		if (!State || !Car || !Car->IsConfigurationValid()) { return false; }
		if (State->GetMatchPhase()!=EHALMatchPhase::Playing) { State->SetMatchPhase(EHALMatchPhase::Playing); }
		if (!State->GetRecallStyle()) { return false; }
		if (Step==0)
		{
			Cue.StartTime=State->GetServerWorldTimeSeconds(); Cue.Driver=FGuid(3,0,0,8);
			if (!AHALVehicleRecall::Capture(*Car,*State->GetRecallStyle(),Cue)) { return false; }
			Car->SetActorHiddenInGame(true);
			Cue.Lead=0;
			Cue.Body.SetRotation(FRotator(19,26,31).Quaternion());
			Cue.Body.AddToTranslation(FVector(0,0,120));
			Cue.Velocity=FVector(175,65,225);
			Cue.AngularRadians=FVector(1.45,-.6,.72);
			Recall=AHALVehicleRecall::Play(*World,Cue,*State->GetRecallStyle());
			if (!Test.TestNotNull(TEXT("Started real recall actor"),Recall.Get())) { Car->SetActorHiddenInGame(false); return true; }
			Test.TestFalse(TEXT("Cosmetic cannot block or hit players"),Recall->GetActorEnableCollision());
			Test.TestTrue(TEXT("Actual car geometry restored"),!Recall->Meshes.IsEmpty());
			Recall->SetActorTickEnabled(false);
			CheckSweepAndTiles();
			const FVector Focus=Cue.Body.GetLocation()+FVector(22,8,12);
			const FVector Eye=Focus+FVector(-420,-540,980);
			Camera=World->SpawnActor<ACameraActor>(Eye,(Focus-Eye).Rotation());
			Camera->GetCameraComponent()->SetFieldOfView(55.f); PC->SetViewTarget(Camera.Get());
			IFileManager::Get().MakeDirectory(*Directory,true);
			Next=Now+1.5; ++Step;
		}
		if (Now<Next) { return false; }
		if (Step<=10)
		{
			const int32 Sample=(Step-1)/2;
			const float Samples[]={0.f,.28f*Cue.Duration,.57f*Cue.Duration,.84f*Cue.Duration,Cue.Duration+.25f*Cue.FragmentSeconds};
			if (Step%2==1) { Recall->DrawAt(Samples[Sample]); }
			else { FScreenshotRequest::RequestScreenshot(Directory/FString::Printf(TEXT("Scan%d.png"),Sample+1),false,false); }
			++Step; Next=Now+.34; return false;
		}
		if (Step==11) { Recall->SetActorTickEnabled(true); ++Step; Next=Now+.25; return false; }
		Test.TestFalse(TEXT("Expired presentation removed"),Recall.IsValid());
		PC->SetViewTarget(Car); Car->SetActorHiddenInGame(false); Camera->Destroy();
		return true;
	}
private:
	void CheckSweepAndTiles()
	{
		if (Recall->Meshes.IsEmpty() || Recall->Fragments.IsEmpty()) { Test.AddError(TEXT("Missing scan geometry")); return; }
		const auto* Body = Recall->Meshes[0].Get();
		const auto* FX = Recall->ScanFX->GetDynamicMesh();
		const FVector Center = Cue.Bounds.GetCenter();
		const double HalfLength = Cue.Bounds.GetExtent().X;
		auto MaterialDistance = [&](const FVector& World)
		{
			const auto& P = Body->GetCustomPrimitiveData().Data;
			const FVector Offset = World - FVector(P[0], P[1], P[2]);
			const double Y = FVector::DotProduct(Offset, FVector(P[8], P[9], P[10]));
			const double Z = FVector::DotProduct(Offset, FVector(P[12], P[13], P[14]));
			return FVector::DotProduct(Offset, FVector(P[4], P[5], P[6])) - P[3]
				+ P[7] * (FMath::Min(1., Y * Y) + .15 * FMath::Min(1., Z * Z));
		};
		Recall->DrawAt(0.f);
		if (!Test.TestTrue(TEXT("The cut and rolling frame reach the livery shader"),
			Body->GetCustomPrimitiveData().Data.Num() >= 15)) { return; }
		Test.TestTrue(TEXT("Tail starts intact"), MaterialDistance(Cue.Body.TransformPosition(Center - FVector::ForwardVector * HalfLength)) > 0.);
		Test.TestEqual(TEXT("No particles before the first cut"), FX->GetTriangleCount(), 0);
		const FVector Corner = Cue.Bounds.Max;
		double Previous = MaterialDistance(Cue.Body.TransformPosition(Corner));
		bool bForwardAtShoulder = true;
		for (int32 I = 1; I <= 20; ++I)
		{
			const float Age = Cue.Duration * I / 20.f;
			Recall->DrawAt(Age);
			const double Distance = MaterialDistance(Cue.PoseAt(Age).TransformPosition(Corner));
			bForwardAtShoulder &= Distance < Previous;
			Previous = Distance;
		}
		Test.TestTrue(TEXT("Even at the corner the arched cut never uncovers bodywork"), bForwardAtShoulder);
		for (const auto& Piece : Recall->Fragments)
		{
			Recall->DrawAt(Piece.Born);
			Test.TestTrue(TEXT("Tile starts on the same moving cut as the vehicle mask"), FMath::Abs(MaterialDistance(Piece.Origin)) < .002);
		}
		const float Middle = Cue.Duration * .57f;
		Recall->DrawAt(Middle);
		const FTransform Pose = Cue.PoseAt(Middle);
		Test.TestTrue(TEXT("Rolled tail is gone and nose remains"),
			MaterialDistance(Pose.TransformPosition(Center - FVector::ForwardVector * HalfLength)) < 0. &&
			MaterialDistance(Pose.TransformPosition(Center + FVector::ForwardVector * HalfLength)) > .2);

		const float TailAge = Cue.Duration + .25f * Cue.FragmentSeconds;
		Recall->DrawAt(TailAge);
		Test.TestTrue(TEXT("Nose has cleared before the last rectangles fade"),
			MaterialDistance(Cue.PoseAt(TailAge).TransformPosition(Center + FVector::ForwardVector * HalfLength)) < 0.);
		const auto& Mesh = FX->GetMeshRef();
		if (!Test.TestTrue(TEXT("Detached rectangles survive the last body slice"), Mesh.VertexCount() >= 4)) { return; }
		const auto* Colors = Mesh.Attributes()->PrimaryColors();
		const FVector4f Color = Colors->GetElement(0);
		Test.TestTrue(TEXT("The fragment is luminous cold white"), Color.X > .8f && Color.X < Color.Y && Color.Y < Color.Z);
		for (int32 Vertex = 0; Vertex < Mesh.VertexCount(); Vertex += 4)
		{
			const FVector Side = Mesh.GetVertex(Vertex + 2) - Mesh.GetVertex(Vertex + 1);
			const FVector Long = Mesh.GetVertex(Vertex + 1) - Mesh.GetVertex(Vertex);
			Test.TestTrue(TEXT("Every loose tile is an elongated rectangle"),
				FMath::Abs(FVector::DotProduct(Long.GetSafeNormal(), Side.GetSafeNormal())) < .01 && Long.Size() * .86 > 2. * Side.Size() * .70);
			const FVector4f Other = Colors->GetElement(Vertex);
			Test.TestTrue(TEXT("Tile RGB is shared regardless of size or age"), Other.X == Color.X && Other.Y == Color.Y && Other.Z == Color.Z);
		}
		const FVector EndCorner = Mesh.GetVertex(0);
		Recall->DrawAt(0.f);
		Recall->DrawAt(TailAge);
		Test.TestTrue(TEXT("Late playback reconstructs the same detached tile"), FX->GetMeshRef().GetVertex(0).Equals(EndCorner, .01));
		Recall->DrawAt(Cue.Lead + Cue.Duration + Cue.FragmentSeconds);
		Test.TestEqual(TEXT("No residual geometry at the handoff"), FX->GetTriangleCount(), 0);
	}
	FAutomationTestBase& Test;
	double Deadline=FPlatformTime::Seconds()+55., Next=0;
	int32 Step=0;
	FHALVehicleRecallCue Cue;
	TWeakObjectPtr<AHALVehicleRecall> Recall;
	TWeakObjectPtr<ACameraActor> Camera;
	const FString Directory=FPaths::ProjectSavedDir()/TEXT("Diagnostics/VehicleRecall/Frames");
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALVehicleRecallRenderTest,"HAL.RenderSmoke.Match.VehicleRecall",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALVehicleRecallRenderTest::RunTest(const FString&)
{
	ADD_LATENT_AUTOMATION_COMMAND(FHALRecallRenderFrames(*this));
	return true;
}

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
namespace
{
	class FFredAirKO : public IAutomationLatentCommand
	{
	public:
		explicit FFredAirKO(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			if (FPlatformTime::Seconds() > Deadline) { Test.AddError(TEXT("Timed out waiting for the Fred air KO or respawn")); return true; }
			UWorld* World = nullptr;
			for (const auto& Context : GEngine->GetWorldContexts())
			{
				if (Context.World() && Context.World()->IsGameWorld() && AHALVehicleTestGameMode::IsTestWorld(Context.World()))
				{ World = Context.World(); break; }
			}
			if (!World) { return false; }
			auto* PC = Cast<AHALVehicleTestPlayerController>(World->GetFirstPlayerController());
			auto* Car = PC ? PC->GetPawn<ATestVehiclePawn>() : nullptr;
			auto* PS = PC ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
			const auto* Health = PS ? PS->GetHALAbilitySystemComponent()->GetSet<UHALHealthAttributeSet>() : nullptr;
			const double Now = World->GetTimeSeconds();
			if (!Health || Now < ReadyAt) { return false; }
			switch (Step)
			{
			case EStep::Launch:
				if (!Car || !Car->IsConfigurationValid()) { return false; }
				Original = Car;
				Model = Car->GetClass();
				AtLaunch = Car->GetActorTransform();
				if (auto* Viewport = World->GetGameViewport(); Pass == 1 && Viewport && Viewport->ViewportConsole)
				{ Viewport->ViewportConsole->FakeGotoState(FName(TEXT("Open"))); }
				PC->ConsoleCommand(TEXT("hal.TestAirKO"), false);
				PC->ConsoleCommand(TEXT("hal.TestAirKO"), false);
				if (auto* Viewport = World->GetGameViewport(); Viewport && Viewport->ViewportConsole)
				{ Test.TestFalse(TEXT("Console closed for playback"), Viewport->ViewportConsole->ConsoleActive()); }
				Step = EStep::Observe;
				break;
			case EStep::Observe:
			{
				TActorIterator<AHALVehicleRecall> It(World);
				if (!It) { return false; }
				Recall = *It;
				++It;
				Test.TestFalse(TEXT("Repeated input produced only one scan"), bool(It));
				Test.TestFalse(TEXT("Previous gameplay car retired"), Original.IsValid());
				Test.TestTrue(TEXT("Eliminated player has zero HP and a held camera"), Health->GetCurrentHP() == 0 && PC->IsWatchingElimination()
					&& Cast<ACameraActor>(PC->GetViewTarget()) != nullptr);
				FirstScan = Recall->GetActorTransform();
				Test.TestTrue(TEXT("Car actually rose before scanning"), FirstScan.GetLocation().Z > AtLaunch.GetLocation().Z + 32.);
				Test.TestTrue(TEXT("The scan starts in a rolled pose"),
					FVector::DotProduct(FirstScan.GetRotation().GetUpVector(), AtLaunch.GetRotation().GetUpVector()) < .98);
				Step = EStep::Scan;
				ReadyAt = Now + .25;
				break;
			}
			case EStep::Scan:
				if (!Test.TestTrue(TEXT("Real recall is still on screen"), Recall.IsValid())) { return true; }
				Test.TestFalse(TEXT("The car keeps rotating during the scan"), Recall->GetActorQuat().Equals(FirstScan.GetRotation(), .015));
				if (Pass == 1)
				{
					FVector Center, Extent;
					Recall->GetActorBounds(false, Center, Extent);
					int32 Width = 0, Height = 0;
					PC->GetViewportSize(Width, Height);
					for (const double Sign : { -1., 1. })
					{
						FVector2D Pixel;
						const bool bVisible = PC->ProjectWorldLocationToScreen(Center + FVector::UpVector * Extent.Z * Sign, Pixel);
						Test.TestTrue(TEXT("Side view frames the whole height of the airborne car"), bVisible && Pixel.X > 0 && Pixel.X < Width
							&& Pixel.Y > 0 && Pixel.Y < Height);
					}
				}
				if (FParse::Param(FCommandLine::Get(), TEXT("HALCaptureAirKO")))
				{
					const FString Folder = FPaths::ProjectSavedDir() / TEXT("Diagnostics/FredAirKO");
					IFileManager::Get().MakeDirectory(*Folder, true);
					FScreenshotRequest::RequestScreenshot(Folder / (Pass == 0 ? TEXT("Driving.png") : TEXT("Side.png")), false, false);
				}
				Step = EStep::Respawn;
				break;
			case EStep::Respawn:
				if (!Car || Car == Original.Get()) { return false; }
				Test.TestFalse(TEXT("Finished recall removed"), Recall.IsValid());
				Test.TestTrue(TEXT("Same model respawned with full HP"), Car->GetClass() == Model && Health->GetCurrentHP() == Health->GetMaxHP());
				Test.TestTrue(TEXT("Previous camera mode restored"), PC->GetViewTarget() == (Pass == 0 ? static_cast<AActor*>(Car) : PC->GetObservationCamera()));
				if (++Pass == 1)
				{
					PC->ToggleTestCamera();
					Step = EStep::Launch;
					ReadyAt = Now + .5;
					break;
				}
				// Changing cars while the launch is pending must spare the replacement.
				PC->ConsoleCommand(TEXT("hal.TestAirKO"), false);
				PC->ApplyTestVehicle(Model);
				Original = PC->GetPawn<ATestVehiclePawn>();
				if (!Test.TestTrue(TEXT("Manual change accepted"), Original.IsValid() && Original.Get() != Car)) { return true; }
				PS->GetHALAbilitySystemComponent()->SetNumericAttributeBase(UHALHealthAttributeSet::GetCurrentHPAttribute(), 0.f);
				Step = EStep::ZeroHP;
				ReadyAt = Now + 1.4;
				break;
			case EStep::ZeroHP:
				Test.TestTrue(TEXT("A manual replacement at ordinary zero HP stays drivable"), Car && Car == Original.Get()
					&& AHALVehicleTestGameMode::AllowsRecoveryAtZeroHP(Car) && !TActorIterator<AHALVehicleRecall>(World));
				return true;
			}
			return false;
		}
	private:
		enum class EStep { Launch, Observe, Scan, Respawn, ZeroHP };
		EStep Step = EStep::Launch;
		FAutomationTestBase& Test;
		double Deadline = FPlatformTime::Seconds() + 45., ReadyAt = .8;
		int32 Pass = 0;
		TWeakObjectPtr<ATestVehiclePawn> Original;
		TWeakObjectPtr<AHALVehicleRecall> Recall;
		TSubclassOf<ATestVehiclePawn> Model;
		FTransform AtLaunch, FirstScan;
	};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALFredAirKOTest, "HAL.VehicleTest.Fred.AirKO",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHALFredAirKOTest::RunTest(const FString&)
{
	ADD_LATENT_AUTOMATION_COMMAND(FFredAirKO(*this));
	return true;
}
#endif
#endif
