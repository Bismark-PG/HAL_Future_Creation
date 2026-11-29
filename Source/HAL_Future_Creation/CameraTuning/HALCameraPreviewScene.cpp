#include "HALCameraPreviewScene.h"
#if WITH_EDITOR
#include "../VehicleDefinition.h"
#include "../HALVehiclePresentationConfig.h"
#include "../SpringPunchGimmick.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"

FHALCameraPreviewScene::FHALCameraPreviewScene(const UVehicleDefinition* OwnVehicle)
	: Scene(FPreviewScene::ConstructionValues().SetEditor(GIsEditor).SetCreatePhysicsScene(false).SetTransactional(false)
		.SetForceMipsResident(false).SetLightRotation(FRotator(-52, -38, 0)).SetLightBrightness(4.6f))
{
	auto MeshPart = [&](const TCHAR* Path, const TCHAR* Material, const FTransform& Transform, bool bCastShadow = false)
	{
		auto* Mesh = LoadObject<UStaticMesh>(nullptr, Path);
		if (!Mesh) { return static_cast<UStaticMeshComponent*>(nullptr); }
		// Arena materials measure height and radius from ActorPositionWS. An ownerless
		// component always reports zero there, which makes the sideline net disappear.
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		auto* Anchor = Scene.GetWorld()->SpawnActor<AActor>(Params);
		if (!Anchor) { return static_cast<UStaticMeshComponent*>(nullptr); }
		auto* Part = NewObject<UStaticMeshComponent>(Anchor, NAME_None, RF_Transient);
		Anchor->SetRootComponent(Part);
		Part->SetStaticMesh(Mesh);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCastShadow(bCastShadow);
		if (auto* Surface = LoadObject<UMaterialInterface>(nullptr, Material))
		{
			Part->SetForceDisableNanite(IsTranslucentBlendMode(*Surface));
			Part->SetMaterial(0, Surface);
		}
		Scene.AddComponent(Part, Transform);
		return Part;
	};
	// The compact match arena's visible rings share a pivot below driving height.
	// Express the authored transforms relative to the center inlay, where the rehearsal starts.
	const FTransform Rings(FQuat::Identity, FVector(0, 0, -1266.22), FVector(.5625));
	MeshPart(TEXT("/Game/Imported/BattleStadium/Meshes/SM_0254_base_circle_inflatable_007"),
		TEXT("/Game/Assets/Materials/ArenaDeck/MI_ArenaDeck_Center"), Rings);
	MeshPart(TEXT("/Game/Imported/BattleStadium/Meshes/SM_0252_base_circle_inflatable_005"),
		TEXT("/Game/Assets/Materials/ArenaNight/MI_ArenaNight_Perimeter"), Rings);
	MeshPart(TEXT("/Game/Assets/Meshes/ArenaDeck/SM_ArenaDeck_CenterInlay"),
		TEXT("/Game/Assets/Materials/ArenaDeck/MI_ArenaDeck_CenterInlay"), FTransform::Identity);
	MeshPart(TEXT("/Game/Assets/Meshes/ArenaDeck/SM_ArenaDeck_InsetLamp"),
		TEXT("/Game/Assets/Materials/ArenaNight/MI_ArenaNight_InsetLamp"),
		FTransform(FRotator(0, 15, 0), FVector(0, 0, .14), FVector(1.45, 1.45, .35)));
	MeshPart(TEXT("/Game/Assets/Meshes/ArenaDeck/SM_ArenaDeck_ShieldBoundary"),
		TEXT("/Game/Assets/Materials/ArenaNight/MI_ArenaNight_SidelineNet"),
		FTransform(FQuat::Identity, FVector(0, 0, -1129.73), FVector(200.11458, 200.11458, 50.63319)));
	Ball = MeshPart(TEXT("/Game/Assets/Balls/Primary/SM_PrimaryBall_Orbital"),
		TEXT("/Game/Assets/Balls/Primary/MI_PrimaryBall_Orbital"), FTransform::Identity, true);
	if (Ball)
	{
		const double Radius = Ball->GetStaticMesh()->GetBounds().BoxExtent.X;
		Ball->SetWorldScale3D(FVector(115. / FMath::Max(1., Radius)));
	}
	AddPunch();
	for (int32 I = 0; I < 4; ++I)
	{
		const UVehicleDefinition* Def = I == 0 ? OwnVehicle : nullptr;
		if (!Def)
		{
			const FString Path = FString::Printf(TEXT("/Game/Data/MVP_B/DA_Vehicle_Car_%02d"), I + 1);
			Def = LoadObject<UVehicleDefinition>(nullptr, *Path);
		}
		const auto* Art = Def ? Def->Presentation.Get() : nullptr;
		if (!Art || !Art->Mesh) { continue; }
		Cars[I] = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Cars[I]->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Cars[I]->SetSkeletalMesh(Art->Mesh);
		VehicleOffsets[I] = Art->RelativeTransform;
		Scene.AddComponent(Cars[I], VehicleOffsets[I]);
	}
	Capture = NewObject<USceneCaptureComponent2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
	Capture->ShowFlags.SetMotionBlur(false);
	Capture->ShowFlags.SetEyeAdaptation(false);
	Capture->TextureTarget = NewObject<UTextureRenderTarget2D>(Capture);
	Capture->TextureTarget->RenderTargetFormat = RTF_RGBA8_SRGB;
	Capture->TextureTarget->InitAutoFormat(1280, 720);
	Scene.AddComponent(Capture, FTransform::Identity);
	Brush.SetResourceObject(Capture->TextureTarget);
	Brush.DrawAs = ESlateBrushDrawType::Image;
	Brush.SetImageSize(FVector2D(1280, 720));
}

void FHALCameraPreviewScene::AddPunch()
{
	// Borrow the authored base and fist; running the Blueprint would start a gameplay timer.
	auto* Class = LoadClass<ASpringPunchGimmick>(nullptr, TEXT("/Game/Blueprints/MapMechanic/BP_SpringPunch.BP_SpringPunch_C"));
	if (!Class) { return; }
	auto* Template = Class->GetDefaultObject<ASpringPunchGimmick>();
	TInlineComponentArray<UStaticMeshComponent*> Parts(Template);
	TArray<TPair<UStaticMeshComponent*,FTransform>> Poses;
	FBox Bounds(ForceInit);
	for (auto* Part : Parts)
	{
		if (!Part->GetStaticMesh()) { continue; }
		FTransform Local = FTransform::Identity;
		for (const USceneComponent* Parent = Part; Parent && Parent != Template->GetRootComponent(); Parent = Parent->GetAttachParent())
		{
			Local *= Parent->GetRelativeTransform();
		}
		Bounds += Part->GetStaticMesh()->GetBoundingBox().TransformBy(Local);
		Poses.Emplace(Part, Local);
	}
	if (!Bounds.IsValid) { return; }
	const double Scale = 400. / FMath::Max(Bounds.GetSize().GetMax(),1.);
	const FRotator Direction(0,90,0);
	const FVector Foot(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Min.Z);
	const FTransform Anchor(Direction, FVector(50,-390,0) - Direction.RotateVector(Foot * Scale), FVector(Scale));
	for (const auto& [TemplateMesh, Local] : Poses)
	{
		auto* Mesh = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetStaticMesh(TemplateMesh->GetStaticMesh());
		for (int32 Slot = 0; Slot < TemplateMesh->GetNumMaterials(); ++Slot) { Mesh->SetMaterial(Slot, TemplateMesh->GetMaterial(Slot)); }
		const FTransform WorldPose = Local * Anchor;
		Scene.AddComponent(Mesh, WorldPose);
		PunchParts.Add({Mesh, WorldPose.GetLocation(), TemplateMesh->GetAttachParent() != Template->GetRootComponent()});
	}
}

void FHALCameraPreviewScene::Draw(const FHALCameraRehearsal& Rehearsal)
{
	const auto& Frame = Rehearsal.View();
	if (!Frame.bValid) { return; }
	const auto& Stage = Rehearsal.Scene();
	for (const auto& Part : PunchParts)
	{
		Part.Mesh->SetVisibility(Stage.PunchExtension >= 0);
		if (Part.bExtends && Stage.PunchExtension >= 0) { Part.Mesh->SetWorldLocation(Part.Rest + FVector(0, 220 * Stage.PunchExtension, 0)); }
	}
	for (int32 I = 0; I < 4; ++I)
	{
		if (!Cars[I]) { continue; }
		Cars[I]->SetVisibility(I < Stage.VehicleCount);
		if (I < Stage.VehicleCount)
		{
			const FTransform Body(FRotator(0, Stage.Yaw[I], 0), Stage.Vehicles[I]);
			Cars[I]->SetWorldTransform(VehicleOffsets[I] * Body);
		}
	}
	if (Ball)
	{
		Ball->SetVisibility(Stage.bBallVisible);
		Ball->SetWorldLocation(Stage.Ball - Ball->GetStaticMesh()->GetBounds().Origin * Ball->GetComponentScale());
	}
	// The sidebar does not narrow the simulated game view. Letterbox the image at its actual aspect.
	const float Aspect = Frame.View.AspectRatio;
	const int32 Width = FMath::Clamp(FMath::RoundToInt(900 * Aspect), 1, 1440);
	const int32 Height = FMath::Max(1, FMath::RoundToInt(Width / Aspect));
	if (Capture->TextureTarget->SizeX != Width || Capture->TextureTarget->SizeY != Height)
	{
		Capture->TextureTarget->ResizeTarget(Width, Height);
		Brush.SetImageSize(FVector2D(Width, Height));
	}
	Capture->SetCameraView(Frame.View);
	Capture->PostProcessSettings = Frame.View.PostProcessSettings;
	Capture->PostProcessBlendWeight = Frame.View.PostProcessBlendWeight;
	Capture->CaptureScene();
}
#endif
