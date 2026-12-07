#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "../HALStatusFXParticleBinding.h"
#include "../HALVehicleFXTargets.h"
#include "../HALVehicleStatusFXDefinition.h"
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
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "NiagaraDataSetAccessor.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "RenderingThread.h"

/** The particle layers of the pickup recipes that have one, bound to a car-sized mesh through the real status FX contract and drawn. The ram guard has none. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupStatusParticleRenderTest,"HAL.RenderSmoke.PickupStatusParticles.ParticleKinds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPickupStatusParticleRenderTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender()) { AddError(TEXT("This test requires a real RHI.")); return false; }
	const TCHAR* Names[] = {TEXT("Heal"),TEXT("Energy"),TEXT("Boost")}; const int32 Kinds = UE_ARRAY_COUNT(Names);
	TArray<const UHALVehicleStatusFXDefinition*> Recipes;
	for (const TCHAR* Name : Names)
	{
		const auto* Recipe = LoadObject<UHALVehicleStatusFXDefinition>(nullptr,*FString::Printf(TEXT("/Game/Data/StatusFX/DA_StatusFX_Pickup%s"),Name));
		FString Error;
		if (!TestNotNull(TEXT("Saved pickup recipe"),Recipe) || !TestTrue(FString::Printf(TEXT("%s recipe validates: %s"),Name,*Error),Recipe->Validate(Error))) { return false; }
		if (!TestEqual(TEXT("One particle layer per particle pickup"),Recipe->NiagaraLayers.Num(),1) || !TestNotNull(TEXT("Layer has a system"),Recipe->NiagaraLayers[0].BoundsSystem.Get())) { return false; }
		auto* System = Recipe->NiagaraLayers[0].BoundsSystem.Get();
		System->RequestCompile(false); System->WaitForCompilationComplete();
		if (!TestTrue(FString::Printf(TEXT("%s system cold loads and compiles"),Name),System->IsReadyToRun())) { return false; }
		Recipes.Add(Recipe);
	}
	if (auto* Sprite = LoadObject<UMaterial>(nullptr,TEXT("/Game/Assets/FX/Materials/M_FX_PickupMote")); TestNotNull(TEXT("Saved sprite material"),Sprite))
	{ Sprite->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous); }
	FAssetCompilingManager::Get().FinishAllCompilation();
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(true).SetTransactional(false);
	auto* W = UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(W);
	ON_SCOPE_EXIT { W->DestroyWorld(false); GEngine->DestroyWorldContext(W); };
	auto* Owner = W->SpawnActor<AActor>(); auto* Root = NewObject<USceneComponent>(Owner); Owner->SetRootComponent(Root); Root->RegisterComponent();
	auto* Floor = NewObject<UStaticMeshComponent>(Owner); Floor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane")));
	Floor->SetupAttachment(Root); Floor->SetRelativeScale3D(FVector(60,60,1)); Floor->RegisterComponent();
	auto* Sun = W->SpawnActor<ADirectionalLight>(); Sun->SetActorRotation(FRotator(-60,30,0)); Sun->GetLightComponent()->SetIntensity(1.5f);
	auto* Cube = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Stand-in car mesh"),Cube)) { return false; }
	// A scaled block the size of a car; its local bounds stay 100 cm so the mesh scale has to be honoured.
	TArray<UNiagaraComponent*> Particles; TArray<FBox> Bounds;
	for (int32 I = 0; I < Kinds; ++I)
	{
		auto* Car = NewObject<UStaticMeshComponent>(Owner); Car->SetStaticMesh(Cube); Car->SetupAttachment(Root);
		Car->SetRelativeLocation(FVector(0,-400.+400.*I,45)); Car->SetRelativeScale3D(FVector(2.3,1.5,.8)); Car->RegisterComponent();
		FHALVehicleFXTarget Target; Target.Id = TEXT("Body"); Target.Kind = EHALVehicleFXMeshKind::Static; Target.Mesh = Car;
		// Deliberately off-centre bounds, so a system that ignores the centre parameter is caught below.
		Target.LocalBounds = Cube->GetBoundingBox().ShiftBy(FVector(0,0,30)); Target.MeshToWorld = Car->GetComponentTransform();
		Bounds.Add(FBox::BuildAABB(Target.LocalBounds.GetCenter(),Target.LocalBounds.GetExtent()*(1+Recipes[I]->NiagaraLayers[0].PaddingFraction)));
		const auto& Layer = Recipes[I]->NiagaraLayers[0];
		auto* P = NewObject<UNiagaraComponent>(Owner,NAME_None,RF_Transient); P->SetAutoActivate(false); P->SetAsset(Layer.BoundsSystem.Get());
		FString Error;
		if (!TestTrue(FString::Printf(TEXT("%s system meets the status FX contract: %s"),Names[I],*Error),HALStatusFXParticle::Configure(P,Target,Layer,Error))) { return false; }
		P->SetVariableVec3(TEXT("User.FX_BoundsCenter"),Target.LocalBounds.GetCenter());
		P->SetVariableVec3(TEXT("User.FX_BoundsExtent"),Target.LocalBounds.GetExtent()*(1+Layer.PaddingFraction));
		P->SetVariableFloat(TEXT("User.FX_Intensity"),1); P->SetVariableFloat(TEXT("User.FX_Residue"),0); P->SetVariableFloat(TEXT("User.FX_Age"),.5f);
		P->SetVariableFloat(TEXT("User.FX_SpawnRate"),Layer.SpawnRate); P->SetVariableInt(TEXT("User.FX_MaxParticles"),Layer.MaximumParticles);
		P->RegisterComponent(); Particles.Add(P);
	}
	auto* Capture = W->SpawnActor<ASceneCapture2D>(); auto* Camera = Capture->GetCaptureComponent2D(); Camera->bCaptureEveryFrame = false;
	Camera->CaptureSource = SCS_FinalColorLDR;
	Camera->PostProcessSettings.bOverride_AutoExposureMethod = true; Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Camera->PostProcessSettings.bOverride_AutoExposureBias = true; Camera->PostProcessSettings.AutoExposureBias = 0;
	const int32 X = 1280, Y = 720;
	auto* Target = NewObject<UTextureRenderTarget2D>(); Target->InitCustomFormat(X,Y,PF_B8G8R8A8,false); Camera->TextureTarget = Target;
	const FString Output = FPaths::ProjectSavedDir() / TEXT("Diagnostics/PickupParticles/Render");
	IFileManager::Get().MakeDirectory(*Output,true);
	const auto Pixels = [&](const TCHAR* Name)
	{
		W->SendAllEndOfFrameUpdates(); FlushRenderingCommands(); Camera->CaptureScene(); TArray<FColor> P; Target->GameThread_GetRenderTargetResource()->ReadPixels(P);
		TestTrue(TEXT("Render proof saved"),FFileHelper::CreateBitmap(*(Output / Name),X,Y,P.GetData())); return P;
	};
	const auto Aim = [&](const FVector& From,const FVector& At,float Fov) { Camera->FOVAngle = Fov; Camera->SetWorldLocationAndRotation(From,(At-From).Rotation()); };
	const auto Count = [](UNiagaraComponent* P)
	{
		int32 N = 0;
		if (auto Controller = P->GetSystemInstanceController()) { if (auto* System = Controller->GetSystemInstance_Unsafe()) { for (const auto& E : System->GetEmitters()) { N += E->GetNumParticles(); } } }
		return N;
	};
	Aim(FVector(-1100,0,700),FVector(0,0,40),60);
	const auto Before = Pixels(TEXT("PickupParticles_None.bmp"));
	for (int32 I = 0; I < Kinds; ++I)
	{
		Particles[I]->Activate(true);
		Particles[I]->AdvanceSimulation(45,1.f/60);
		FBox Spawned(ForceInit);
		if (auto Controller = Particles[I]->GetSystemInstanceController()) { if (auto* System = Controller->GetSystemInstance_Unsafe()) { for (const auto& E : System->GetEmitters())
		{
			const auto Position = FNiagaraDataSetAccessor<FNiagaraPosition>::CreateReader(E->GetParticleData(),TEXT("Position"));
			if (Position.IsValid()) { for (int32 J = 0; J < E->GetNumParticles(); ++J) { Spawned += FVector(Position[J]); } }
		} } }
		// Positions are in the mesh's own space. Crosses have risen and streaks have run back since they spawned; the rest stay put.
		const FBox Limit = Bounds[I].ExpandBy(I == 0 ? FVector(2,2,100) : I == 2 ? FVector(170,2,2) : FVector(2,2,2));
		AddInfo(FString::Printf(TEXT("%s spawn box %s inside %s"),Names[I],*Spawned.ToString(),*Limit.ToString()));
		TestTrue(FString::Printf(TEXT("%s stays around the car's padded bounds"),Names[I]),Spawned.IsValid && Limit.IsInside(Spawned));
		TestTrue(FString::Printf(TEXT("%s spreads over the car, not one spot"),Names[I]),Spawned.IsValid && Spawned.GetSize().X > Bounds[I].GetSize().X*.4 && Spawned.GetSize().Y > Bounds[I].GetSize().Y*.4);
		const int32 N = Count(Particles[I]);
		AddInfo(FString::Printf(TEXT("%s particles alive after 0.75 s: %d (budget %d)"),Names[I],N,Recipes[I]->NiagaraLayers[0].MaximumParticles));
		TestTrue(FString::Printf(TEXT("%s emits particles"),Names[I]),N > 0);
		TestTrue(FString::Printf(TEXT("%s stays inside its particle budget"),Names[I]),N <= Recipes[I]->NiagaraLayers[0].MaximumParticles);
	}
	const auto Close = Pixels(TEXT("PickupParticles_Close.bmp"));
	int32 Green = 0, Yellow = 0, Violet = 0;
	for (int32 I = 0; I < Close.Num(); ++I)
	{
		const FColor C = Close[I]; const FColor B = Before[I];
		if (FMath::Abs(int32(C.R)-B.R)+FMath::Abs(int32(C.G)-B.G)+FMath::Abs(int32(C.B)-B.B) <= 30) { continue; }
		Green += C.G > 130 && C.G > C.R+40 && C.G > C.B+40;
		Yellow += C.R > 140 && C.G > 140 && FMath::Min(C.R,C.G) > C.B+50;
		Violet += C.B > 130 && C.B > C.G+40;
	}
	AddInfo(FString::Printf(TEXT("Pickup particle pixels: green=%d yellow=%d violet=%d"),Green,Yellow,Violet));
	TestTrue(TEXT("Heal crosses draw in green"),Green > 60);
	TestTrue(TEXT("Energy arcs draw in yellow"),Yellow > 60);
	TestTrue(TEXT("Boost streaks draw in violet"),Violet > 60);
	// Match camera as measured in MVPB_Match: 80 degrees down, 90 degree FOV, about 1670 cm up.
	Aim(FVector(-295,0,1670),FVector::ZeroVector,90);
	Pixels(TEXT("PickupParticles_MatchCamera.bmp"));
	// A zero rate is how the status system ends a layer: nothing new spawns and the rest dies out.
	for (auto* P : Particles) { P->SetVariableFloat(TEXT("User.FX_SpawnRate"),0); P->AdvanceSimulation(210,1.f/60); TestEqual(TEXT("Particles die out once the rate is zero"),Count(P),0); }
	return true;
}

/** The ram guard's shield: nothing before the seed, grows from both sides to the centre line, and ends as one piece that is nearly clear along the middle. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupGuardCrystalRenderTest,"HAL.RenderSmoke.PickupStatusParticles.GuardCrystal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPickupGuardCrystalRenderTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender()) { AddError(TEXT("This test requires a real RHI.")); return false; }
	const auto* Recipe = LoadObject<UHALVehicleStatusFXDefinition>(nullptr,TEXT("/Game/Data/StatusFX/DA_StatusFX_PickupGuard"));
	auto* Material = Recipe ? Cast<UMaterial>(Recipe->OverlayMaterial.Get()) : nullptr;
	if (!TestNotNull(TEXT("Guard recipe has its own overlay material"),Material)) { return false; }
	TestEqual(TEXT("Guard uses the crystal shell"),Material->GetName(),FString(TEXT("M_FX_PickupCrystal_Overlay")));
	TestNotNull(TEXT("Guard draws on its own one-layer shell, not on the car body"),Recipe->ShellMesh.Get());
	TestEqual(TEXT("Guard has no particles, only the shield"),Recipe->NiagaraLayers.Num(),0);
	Material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
	FAssetCompilingManager::Get().FinishAllCompilation();
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).SetTransactional(false);
	auto* W = UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(W);
	ON_SCOPE_EXIT { W->DestroyWorld(false); GEngine->DestroyWorldContext(W); };
	auto* Owner = W->SpawnActor<AActor>(); auto* Root = NewObject<USceneComponent>(Owner); Owner->SetRootComponent(Root); Root->RegisterComponent();
	auto* Floor = NewObject<UStaticMeshComponent>(Owner); Floor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane")));
	Floor->SetupAttachment(Root); Floor->SetRelativeScale3D(FVector(60,60,1)); Floor->RegisterComponent();
	auto* Sun = W->SpawnActor<ADirectionalLight>(); Sun->SetActorRotation(FRotator(-60,30,0)); Sun->GetLightComponent()->SetIntensity(1.5f);
	// A car-sized rounded body with its nose along +X.
	auto* Car = NewObject<UStaticMeshComponent>(Owner); Car->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere")));
	Car->SetupAttachment(Root); Car->SetRelativeLocation(FVector(0,0,60)); Car->SetRelativeScale3D(FVector(4.2,2.,1.1)); Car->RegisterComponent();
	auto* MID = UMaterialInstanceDynamic::Create(Material,Owner);
	for (const auto& S : Recipe->Scalars) { MID->SetScalarParameterValue(S.Parameter,S.Value); }
	for (const auto& C : Recipe->Colors) { MID->SetVectorParameterValue(C.Parameter,C.Value); }
	MID->SetScalarParameterValue(Recipe->IntensityParameter,1); MID->SetScalarParameterValue(Recipe->ResidueParameter,0);
	// This capture has no eye adaptation, so the material's exposure compensation overshoots and thin parts wash out to white. Turn it down to compare.
	MID->SetScalarParameterValue(TEXT("Glow"),.08f);
	auto* Capture = W->SpawnActor<ASceneCapture2D>(); auto* Camera = Capture->GetCaptureComponent2D(); Camera->bCaptureEveryFrame = false;
	Camera->CaptureSource = SCS_FinalColorLDR;
	Camera->PostProcessSettings.bOverride_AutoExposureMethod = true; Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Camera->PostProcessSettings.bOverride_AutoExposureBias = true; Camera->PostProcessSettings.AutoExposureBias = 0;
	const int32 X = 1280, Y = 720;
	auto* Target = NewObject<UTextureRenderTarget2D>(); Target->InitCustomFormat(X,Y,PF_B8G8R8A8,false); Camera->TextureTarget = Target;
	// Looking forward and down from behind the tail: the car's two sides are the picture's left and right.
	const FVector From(-620,0,640); Camera->FOVAngle = 60; Camera->SetWorldLocationAndRotation(From,(FVector(0,0,40)-From).Rotation());
	const FString Output = FPaths::ProjectSavedDir() / TEXT("Diagnostics/PickupParticles/Render");
	IFileManager::Get().MakeDirectory(*Output,true);
	const auto Pixels = [&](const TCHAR* Name)
	{
		W->SendAllEndOfFrameUpdates(); FlushRenderingCommands(); Camera->CaptureScene(); TArray<FColor> P; Target->GameThread_GetRenderTargetResource()->ReadPixels(P);
		TestTrue(TEXT("Render proof saved"),FFileHelper::CreateBitmap(*(Output / Name),X,Y,P.GetData())); return P;
	};
	const auto Before = Pixels(TEXT("GuardCrystal_None.bmp"));
	Car->SetOverlayMaterial(MID);
	const float Ages[] = {.03f,.14f,.24f,.45f,2.f};
	TArray<TArray<bool>> Drawn; TArray<int32> Counts; TArray<double> Rows;
	// Rows here holds how far, on average, the drawn pixels are from the picture's centre column.
	for (int32 I = 0; I < 5; ++I)
	{
		MID->SetScalarParameterValue(Recipe->AgeParameter,Ages[I]);
		const auto P = Pixels(*FString::Printf(TEXT("GuardCrystal_%03dms.bmp"),FMath::RoundToInt(Ages[I]*1000)));
		auto& D = Drawn.AddDefaulted_GetRef(); D.SetNum(P.Num()); int32 N = 0; double Row = 0;
		for (int32 J = 0; J < P.Num(); ++J)
		{
			D[J] = FMath::Abs(int32(P[J].R)-Before[J].R)+FMath::Abs(int32(P[J].G)-Before[J].G)+FMath::Abs(int32(P[J].B)-Before[J].B) > 24;
			if (D[J]) { ++N; Row += FMath::Abs(J%X-X/2); }
		}
		Counts.Add(N); Rows.Add(N ? Row/N : 0);
	}
	AddInfo(FString::Printf(TEXT("Crystal pixels by age: %d %d %d %d %d; mean distance from the centre column %.0f %.0f %.0f %.0f %.0f"),Counts[0],Counts[1],Counts[2],Counts[3],Counts[4],Rows[0],Rows[1],Rows[2],Rows[3],Rows[4]));
	TestTrue(TEXT("Nothing is drawn before the seed"),Counts[0] < 50);
	TestTrue(TEXT("The finished shield is drawn"),Counts[4] > 8000);
	// One piece: once grown, no shard seams are left, so the picture no longer changes with the cell size.
	const auto Whole = Pixels(TEXT("GuardCrystal_Whole.bmp"));
	MID->SetScalarParameterValue(TEXT("CellSize"),41);
	const auto Recut = Pixels(TEXT("GuardCrystal_Recut.bmp"));
	int32 Seams = 0;
	for (int32 J = 0; J < Whole.Num(); ++J) { Seams += FMath::Abs(int32(Whole[J].R)-Recut[J].R)+FMath::Abs(int32(Whole[J].G)-Recut[J].G)+FMath::Abs(int32(Whole[J].B)-Recut[J].B) > 24; }
	AddInfo(FString::Printf(TEXT("Pixels that still depend on the shard cells once grown: %d"),Seams));
	TestTrue(TEXT("The grown shell is one piece with no shard pattern left"),Seams < 200);
	// Fresh hexagons glow white, so more of the picture changes during the sweep than once it has settled.
	TestTrue(TEXT("The shield is partly grown part way through"),Counts[1] > 300 && Counts[1] < Counts[2] && Counts[2] < Counts[3]);
	TestTrue(TEXT("It grows from the sides towards the centre line"),Rows[1] > Rows[2]+4 && Rows[2] > Rows[3]+4);
	const auto Strip = [&](int32 Age,int32 Index)
	{
		int32 N = 0;
		for (int32 Row = 0; Row < Y; ++Row) { for (int32 Col = Index*40; Col < Index*40+40; ++Col) { N += Drawn[Age][Row*X+Col]; } }
		return N;
	};
	TestTrue(TEXT("The hexagons have not reached the centre line early on"),Strip(1,X/80) < Strip(3,X/80)/4);
	TestTrue(TEXT("The sweep has reached the centre line within half a second"),Strip(3,X/80) > 3000);
	// Nearly clear along the middle: far fewer pixels change in the centre strip than in the strongest strip to one side.
	int32 Strongest = 0;
	for (int32 Index = 0; Index < X/40; ++Index) { Strongest = FMath::Max(Strongest,Strip(4,Index)); }
	AddInfo(FString::Printf(TEXT("Changed pixels in the centre strip %d, in the strongest strip %d"),Strip(4,X/80),Strongest));
	TestTrue(TEXT("The middle of the shield is nearly clear"),Strip(4,X/80) < Strongest/3);
	return true;
}
#endif
