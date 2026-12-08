#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "../HALPickupProjectionComponent.h"
#include "../HALPickupPad.h"
#include "AssetCompilingManager.h"
#include "MaterialShaderPrecompileMode.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/MaterialBillboardComponent.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupProjectionRenderTest,"HAL.RenderSmoke.PickupProjection.FourKinds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPickupProjectionRenderTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender()) { AddError(TEXT("This test requires a real RHI.")); return false; }
	const auto* Settings = GetDefault<UHALPickupProjectionSettings>();
	for (const auto& Soft : {Settings->PanelMaterial,Settings->GroundMaterial,Settings->HealPanelMaterial,Settings->HealGroundMaterial})
	{
		auto* M = Cast<UMaterial>(Soft.LoadSynchronous());
		if (!TestNotNull(TEXT("Saved projection material"),M)) { return false; }
		M->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
	}
	FAssetCompilingManager::Get().FinishAllCompilation();
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).SetTransactional(false);
	auto* W = UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(W);
	ON_SCOPE_EXIT { W->DestroyWorld(false); GEngine->DestroyWorldContext(W); };
	auto* Owner = W->SpawnActor<AActor>(); auto* Root = NewObject<USceneComponent>(Owner); Owner->SetRootComponent(Root); Root->RegisterComponent();
	// A lit grey floor at the pickups' own height, so a ring that z-fights or sinks shows up in the proof.
	auto* Floor = NewObject<UStaticMeshComponent>(Owner); Floor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane")));
	Floor->SetupAttachment(Root); Floor->SetRelativeScale3D(FVector(60,60,1)); Floor->RegisterComponent();
	auto* Sun = W->SpawnActor<ADirectionalLight>(); Sun->SetActorRotation(FRotator(-60,30,0)); Sun->GetLightComponent()->SetIntensity(1.5f);
	TArray<UHALPickupProjectionComponent*> Projections;
	const EHALPickupProjectionKind Kinds[] = {EHALPickupProjectionKind::Heal,EHALPickupProjectionKind::Energy,EHALPickupProjectionKind::Guard,EHALPickupProjectionKind::Boost};
	for (int32 I = 0; I < 4; ++I)
	{
		auto* P = NewObject<UHALPickupProjectionComponent>(Owner); P->SetupAttachment(Root);
		P->SetRelativeLocation(FVector(0,-450.+300.*I,0)); P->RegisterComponent(); P->SetKind(Kinds[I]); Projections.Add(P);
		if (!TestNotNull(TEXT("Hologram built"),P->GetPanel()) || !TestNotNull(TEXT("Ring built"),P->GetGround())) { return false; }
	}
	auto* Capture = W->SpawnActor<ASceneCapture2D>(); auto* Camera = Capture->GetCaptureComponent2D(); Camera->bCaptureEveryFrame = false;
	Camera->CaptureSource = SCS_FinalColorLDR;
	Camera->PostProcessSettings.bOverride_AutoExposureMethod = true; Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Camera->PostProcessSettings.bOverride_AutoExposureBias = true; Camera->PostProcessSettings.AutoExposureBias = 0;
	const int32 X = 1280, Y = 720;
	auto* Target = NewObject<UTextureRenderTarget2D>(); Target->InitCustomFormat(X,Y,PF_B8G8R8A8,false); Camera->TextureTarget = Target;
	FString Output;
	if (!FParse::Value(FCommandLine::Get(),TEXT("HALPickupProjectionOutput="),Output)) { Output = FPaths::ProjectSavedDir() / TEXT("Diagnostics/PickupProjection/Render"); }
	IFileManager::Get().MakeDirectory(*Output,true);
	const auto Pixels = [&](const TCHAR* Name)
	{
		Camera->CaptureScene(); TArray<FColor> P; Target->GameThread_GetRenderTargetResource()->ReadPixels(P);
		TestTrue(TEXT("Render proof saved"),FFileHelper::CreateBitmap(*(Output / Name),X,Y,P.GetData())); return P;
	};
	const auto Difference = [](const TArray<FColor>& A,const TArray<FColor>& B) { int32 N = 0; for (int32 I = 0; I < A.Num(); ++I) { N += FMath::Abs(int32(A[I].R)-B[I].R)+FMath::Abs(int32(A[I].G)-B[I].G)+FMath::Abs(int32(A[I].B)-B[I].B) > 30; } return N; };
	// Match camera as measured in MVPB_Match: 80 degrees down, 90 degree FOV, about 1670 cm up.
	const auto Aim = [&](const FVector& From,const FVector& At,float Fov) { Camera->FOVAngle = Fov; Camera->SetWorldLocationAndRotation(From,(At-From).Rotation()); };
	Aim(FVector(-295,0,1670),FVector::ZeroVector,90);
	const auto Match = Pixels(TEXT("PickupProjection_MatchCamera.bmp"));
	Aim(FVector(-900,0,520),FVector(0,0,60),60);
	const auto Close = Pixels(TEXT("PickupProjection_Close.bmp"));
	int32 Green = 0, Yellow = 0, White = 0, Violet = 0;
	for (const FColor C : Close)
	{
		Green += C.G > 130 && C.G > C.R+50 && C.G > C.B+50;
		Yellow += C.R > 140 && C.G > 140 && FMath::Min(C.R,C.G) > C.B+60 && FMath::Abs(int32(C.R)-C.G) < 50;
		White += C.R > 170 && C.G > 170 && C.B > 170;
		Violet += C.B > 130 && C.B > C.R+25 && C.R > C.G+15;
	}
	AddInfo(FString::Printf(TEXT("Pickup projection pixels: green=%d yellow=%d white=%d violet=%d"),Green,Yellow,White,Violet));
	TestTrue(TEXT("Heal draws in green"),Green > 400);
	TestTrue(TEXT("Energy draws in yellow"),Yellow > 400);
	TestTrue(TEXT("Guard draws in white"),White > 400);
	TestTrue(TEXT("Boost draws in violet"),Violet > 400);
	for (auto* P : Projections) { P->SetProjectionShown(false); }
	const auto Hidden = Pixels(TEXT("PickupProjection_Hidden.bmp"));
	TestTrue(TEXT("Hiding removes the projection from the picture"),Difference(Close,Hidden) > 2000);
	// Part way through the burst: the ball has faded while the ring and shards fly out.
	for (auto* P : Projections)
	{
		P->SetProjectionShown(true); P->PlayCollected();
		if (auto* M = Cast<UMaterialInstanceDynamic>(P->GetPanel()->GetMaterial(0))) { M->SetScalarParameterValue(TEXT("BurstStart"),W->GetTimeSeconds()-.15f); }
		if (auto* M = Cast<UMaterialInstanceDynamic>(P->GetGround()->GetMaterial(0))) { M->SetScalarParameterValue(TEXT("BurstStart"),W->GetTimeSeconds()-.15f); }
	}
	TestTrue(TEXT("Burst draws once the pickup is taken"),Difference(Pixels(TEXT("PickupProjection_Burst.bmp")),Hidden) > 1500);
	for (auto* P : Projections) { P->SetProjectionShown(false); }
	// The pad itself: plate, floating ring and the blinking announcement of the next pickup.
	auto* Pad = W->SpawnActor<AHALPickupPad>(AHALPickupPad::StaticClass(),FTransform(FVector(0,0,0)));
	if (TestNotNull(TEXT("Pad spawns"),Pad) && TestNotNull(TEXT("Pad plate has a mesh"),Pad->FindComponentByClass<UStaticMeshComponent>()->GetStaticMesh().Get()))
	{
		// Without this the ring is captured in the grey default material while its own shader still compiles.
		if (auto* M = Cast<UMaterial>(Pad->GetOrbit()->GetMaterial(0))) { M->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous); }
		FAssetCompilingManager::Get().FinishAllCompilation();
		Pad->GetPreview()->SetKind(EHALPickupProjectionKind::Energy); Pad->GetPreview()->SetProjectionShown(true);
		const auto PadClose = Pixels(TEXT("PickupPad_Close.bmp"));
		TestTrue(TEXT("Pad draws"),Difference(PadClose,Hidden) > 5000);
		Aim(FVector(-295,0,1670),FVector::ZeroVector,90);
		Pixels(TEXT("PickupPad_MatchCamera.bmp"));
		Pad->Destroy();
	}
	Aim(FVector(-295,0,1670),FVector::ZeroVector,90);
	TestTrue(TEXT("Readable from the match camera"),Difference(Match,Pixels(TEXT("PickupProjection_MatchCamera_Hidden.bmp"))) > 800);
	return true;
}
#endif
