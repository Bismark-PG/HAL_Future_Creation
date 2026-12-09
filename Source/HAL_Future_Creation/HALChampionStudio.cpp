#include "HALChampionStudio.h"
#include "HALVehiclePresentationConfig.h"
#include "VehicleDefinition.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

AHALChampionStudio::AHALChampionStudio()
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Studio")));
	SetActorEnableCollision(false);
	Camera = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("PortraitCamera"));
	Camera->SetupAttachment(RootComponent);
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	Camera->bAlwaysPersistRenderingState = false;
	Camera->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Camera->ProjectionType = ECameraProjectionMode::Orthographic;
	Camera->OrthoWidth = 1000;
	Camera->CaptureSource = SCS_SceneColorHDR;
	Camera->ShowFlags.SetAtmosphere(false);
	Camera->ShowFlags.SetFog(false);
	Camera->ShowFlags.SetVolumetricFog(false);
	Camera->ShowFlags.SetMotionBlur(false);
	Camera->ShowFlags.SetTemporalAA(false);
	const FVector Eye(980, 1360, 560);
	Camera->SetRelativeLocationAndRotation(Eye, (-Eye).Rotation());

	const auto AddLight = [this](FName Name, FVector Position, FColor Color, float Strength)
	{
		auto* Light = CreateDefaultSubobject<UPointLightComponent>(Name);
		Light->SetupAttachment(RootComponent);
		Light->SetRelativeLocation(Position);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetLightingChannels(false, false, true);
		Light->bUseInverseSquaredFalloff = false;
		Light->SetAttenuationRadius(2400);
		Light->SetLightFalloffExponent(2);
		Light->SetLightColor(Color);
		Light->SetIntensity(Strength);
		Light->SetCastShadows(false);
	};
	AddLight(TEXT("WarmSoftbox"), {550,420,750}, {255,239,212}, 5.2f);
	AddLight(TEXT("CoolFill"), {-160,620,260}, {196,215,255}, 2.2f);
	AddLight(TEXT("Rim"), {-580,-350,550}, {255,210,162}, 6.f);
}

bool AHALChampionStudio::Frame(const TArray<const UVehicleDefinition*>& Winners)
{
	if (Winners.IsEmpty() || !Cars.IsEmpty()) { return false; }
	const int32 Columns = Winners.Num()==1 ? 1 : 2;
	const int32 Rows = FMath::DivideAndRoundUp(Winners.Num(), Columns);
	const FVector Right = Camera->GetRightVector();
	const FVector Up = Camera->GetUpVector();
	for (int32 I=0; I<Winners.Num(); ++I)
	{
		const auto* Definition = Winners[I];
		if (!Definition) { return false; }
		UMeshComponent* Car = nullptr;
		FTransform Rest;
		if (const auto* Rig=Definition->Presentation.Get(); Rig && Rig->bReadyForUse && Rig->Mesh)
		{
			auto* Mesh = NewObject<USkeletalMeshComponent>(this);
			Mesh->SetSkeletalMesh(Rig->Mesh);
			Car=Mesh; Rest=Rig->RelativeTransform;
		}
		else if (Definition->Visual.Mesh)
		{
			auto* Mesh=NewObject<UStaticMeshComponent>(this);
			Mesh->SetStaticMesh(Definition->Visual.Mesh);
			for (int32 Slot=0; Slot<Definition->Visual.Materials.Num(); ++Slot) { Mesh->SetMaterial(Slot,Definition->Visual.Materials[Slot]); }
			Car=Mesh; Rest=Definition->Visual.RelativeTransform;
		}
		if (!Car) { return false; }
		Car->SetupAttachment(RootComponent);
		Car->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Car->SetGenerateOverlapEvents(false);
		Car->SetCanEverAffectNavigation(false);
		Car->SetCastShadow(false);
		Car->SetLightingChannels(false,false,true);
		Car->SetVisibleInSceneCaptureOnly(true);
		Car->bForceMipStreaming=true;
		Car->RegisterComponent();
		Car->SetComponentTickEnabled(false);
		Rest.SetLocation(FVector::ZeroVector);
		const auto Bounds = Car->CalcBounds(Rest);
		const double Scale = FMath::Min(482./Columns / FMath::Max(1.,Bounds.BoxExtent.Size2D()),
			294./Rows / FMath::Max(1., Bounds.BoxExtent.Z + FMath::Abs(Camera->GetForwardVector().Z)*Bounds.BoxExtent.Size2D()));
		Rest.SetScale3D(Rest.GetScale3D()*Scale);
		const int32 InRow = FMath::Min(Columns, Winners.Num() - (I/Columns)*Columns);
		Stations.Add(Right*((I%Columns-(InRow-1)*.5)*500.)+Up*(((Rows-1)*.5-I/Columns)*300.));
		Centers.Add(Bounds.Origin*Scale);
		Cars.Add(Car);
		RestPoses.Add(Rest);
		Camera->ShowOnlyComponent(Car);
	}
	auto* Target = NewObject<UTextureRenderTarget2D>(this);
	Target->RenderTargetFormat = RTF_RGBA16f;
	Target->ClearColor = FLinearColor(0,0,0,1);
	Target->InitAutoFormat(896, 560);
	Camera->TextureTarget = Target;
	CaptureAt(0., 0.f);
	return true;
}

void AHALChampionStudio::CaptureAt(double Seconds, float DegreesPerSecond)
{
	const FQuat Spin(FVector::UpVector,FMath::DegreesToRadians(-18.+FMath::Fmod(Seconds*DegreesPerSecond,360.)));
	for (int32 I=0; I<Cars.Num(); ++I)
	{
		FTransform Pose=RestPoses[I];
		Pose.SetRotation(Spin*Pose.GetRotation());
		Pose.SetLocation(Stations[I]-Spin.RotateVector(Centers[I]));
		Cars[I]->SetRelativeTransform(Pose);
	}
	Camera->CaptureScene();
}

bool AHALChampionStudio::AreCarsReady() const
{
	for (const UMeshComponent* Car : Cars)
	{
		if (!Car->GetSceneProxy() || Car->IsCompiling()) { return false; }
		for (int32 Slot=0; Slot<Car->GetNumMaterials(); ++Slot)
		{
			const auto* Material=Car->GetMaterial(Slot);
			if (Material && Material->IsCompiling()) { return false; }
		}
	}
	return !Cars.IsEmpty();
}

UTextureRenderTarget2D* AHALChampionStudio::GetTarget() const { return Camera->TextureTarget; }
