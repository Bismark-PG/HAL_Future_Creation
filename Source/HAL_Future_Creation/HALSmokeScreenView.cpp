#include "HALSmokeScreenView.h"
#include "HALMatchAudio.h"
#include "HALSmokeScreen.h"
#include "HALPlayerController.h"
#include "HALVehiclePresentationComponent.h"
#include "TestVehiclePawn.h"
#include "VehicleHealthComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "SceneView.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBox.h"
#include "HAL/IConsoleManager.h"

bool UHALSmokeScreenView::ShouldHideWorldTarget(const AActor* Target) { return HALSmoke::IsConcealed(Target); }
TSharedRef<SWidget> UHALSmokeScreenView::RebuildWidget() { return SNew(SBox); }
void UHALSmokeScreenView::NativeConstruct()
{
	Super::NativeConstruct(); SetVisibility(ESlateVisibility::HitTestInvisible); SetIsFocusable(false);
	ForceVolatile(true); // Camera projection and cloud growth must repaint while this view is active.
}
void UHALSmokeScreenView::NativeDestruct()
{
	ReleaseOutlines();
	Super::NativeDestruct();
}
void UHALSmokeScreenView::ReleaseOutlines()
{
	bDrawOutlines=false;
	if(IsValid(OutlineCapture)) { OutlineCapture->DestroyComponent(); }
	OutlineCapture=nullptr; OutlineDepth=nullptr; OutlineMID=nullptr;
}
void UHALSmokeScreenView::UpdateOutlines(APawn* Viewer,UMaterialInterface* Material,double Now)
{
	bDrawOutlines=false;
	auto* PC=GetOwningPlayer();
	auto* LP=GetOwningLocalPlayer();
	if(!Viewer||!Material||!PC||!LP||!LP->ViewportClient||!LP->ViewportClient->Viewport||!FApp::CanEverRender())
	{ ReleaseOutlines(); return; }

	// Only visible presentation meshes participate. A remote pawn has no local Controller.
	TArray<UMeshComponent*,TInlineAllocator<8>> Meshes;
	for(TActorIterator<ATestVehiclePawn> It(GetWorld());It;++It)
	{
		const auto* Health=It->FindComponentByClass<UVehicleHealthComponent>();
		if(It->IsHidden() || (Health&&Health->IsHealthReady()&&Health->GetCurrentHP()<=0)
			|| !HALSmoke::CanOutline(Viewer,*It,Now)) { continue; }
		if(const auto* Provider=It->FindComponentByClass<UHALVehiclePresentationComponent>())
		{
			FHALVehicleFXTargetSnapshot Snapshot;
			Provider->CaptureStatusFXTargets(Snapshot);
			for(const auto& Target:Snapshot.Targets)
			{ if(auto* Mesh=Target.Mesh.Get()) { Meshes.AddUnique(Mesh); } }
		}
	}
	if(Meshes.IsEmpty()) { return; }
	FSceneViewProjectionData Projection;
	if(!LP->GetProjectionData(LP->ViewportClient->Viewport,Projection)) { return; }
	const FIntRect Rect=Projection.GetConstrainedViewRect();
	if(Rect.Width()<1||Rect.Height()<1) { return; }
	// A single bounded depth pass shared by all eligible cars. No stencil leases or CPU readback.
	const float Scale=FMath::Min(1.f,960.f/float(FMath::Max(Rect.Width(),Rect.Height())));
	const int32 W=FMath::Max(1,FMath::RoundToInt(Rect.Width()*Scale)), H=FMath::Max(1,FMath::RoundToInt(Rect.Height()*Scale));
	if(!IsValid(OutlineCapture))
	{
		OutlineDepth=NewObject<UTextureRenderTarget2D>(this);
		OutlineDepth->Filter=TF_Nearest;
		OutlineDepth->InitCustomFormat(W,H,PF_R32_FLOAT,true);
		OutlineCapture=NewObject<USceneCaptureComponent2D>(PC,NAME_None,RF_Transient);
		OutlineCapture->bCaptureEveryFrame=false; OutlineCapture->bCaptureOnMovement=false;
		OutlineCapture->PrimitiveRenderMode=ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		OutlineCapture->CaptureSource=SCS_SceneDepth;
		OutlineCapture->ShowFlags.DisableFeaturesForUnlit();
		OutlineCapture->ShowFlags.SetAntiAliasing(false);
		OutlineCapture->bUseCustomProjectionMatrix=true;
		OutlineCapture->TextureTarget=OutlineDepth;
		OutlineCapture->RegisterComponent();
	}
	if(OutlineDepth->SizeX!=W||OutlineDepth->SizeY!=H) { OutlineDepth->ResizeTarget(W,H); }
	OutlineCapture->ClearShowOnlyComponents();
	for(auto* Mesh:Meshes) { OutlineCapture->ShowOnlyComponent(Mesh); }
	FVector Eye; FRotator Rotation; PC->GetPlayerViewPoint(Eye,Rotation);
	OutlineCapture->SetWorldLocationAndRotation(Projection.ViewOrigin,Rotation);
	OutlineCapture->CustomProjectionMatrix=Projection.ProjectionMatrix;
	OutlineCapture->CaptureScene();
	if(!OutlineMID||OutlineMID->Parent!=Material)
	{ OutlineMID=UMaterialInstanceDynamic::Create(Material,this); }
	OutlineMID->SetTextureParameterValue(TEXT("VehicleDepth"),OutlineDepth);
	OutlineMID->SetVectorParameterValue(TEXT("Texel"),FLinearColor(1.f/W,1.f/H,0,0));
	bDrawOutlines=true;
}
void UHALSmokeScreenView::NativeTick(const FGeometry& G,float Delta)
{
	Super::NativeTick(G,Delta); auto* PC=GetOwningPlayer(); if(!PC||!PC->IsLocalController()) { return; }
	APawn* Pawn=PC->GetPawn();
	if(const auto* Match=Cast<AHALPlayerController>(PC);Match&&Match->IsRoundSpectating()) { Pawn=nullptr; }
	if(!IsValid(Pawn)||Pawn->IsActorBeingDestroyed()) { Pawn=nullptr; }
	if(LastPawn.Get()!=Pawn) { Obscuration=0; bHasPosition=false; LastPawn=Pawn; }
	TSet<AHALSmokeScreen*> Active; float Desired=0; const FHALSmokeScreenFX* Chosen=nullptr;
	const double Now=HALSmoke::ServerTime(GetWorld());
	UMaterialInterface* OutlineStyle=nullptr;
	FadingFields.RemoveAll([Now](const FHALFadingSmokeField& Field){ return Now-Field.ReleaseTime>=Field.ReleaseSeconds; });
	for(const auto& Field:FadingFields) { Field.Material->SetScalarParameterValue(TEXT("Clock"),float(Now)); }
	for(TActorIterator<AHALSmokeScreen> It(GetWorld());It;++It)
	{
		auto* Source=*It; if(Source->IsActorBeingDestroyed()||Source->GetStartTime()<0) { continue; }
		Active.Add(Source); const auto& FX=Source->GetFX();
		if(Pawn&&Source->GetOwner()==Pawn&&FX.CloudMaterial&&FX.OutlineMaterial) { OutlineStyle=FX.OutlineMaterial; }
		if(FX.CloudMaterial)
		{
			auto& M=CloudMaterials.FindOrAdd(Source);
			if(!M||M->Parent!=FX.CloudMaterial) { M=UMaterialInstanceDynamic::Create(FX.CloudMaterial,this); }
			M->SetScalarParameterValue(TEXT("Clock"),float(Now)); M->SetScalarParameterValue(TEXT("FlowSpeed"),FX.FlowSpeed);
			M->SetVectorParameterValue(TEXT("DarkColor"),FX.DarkColor); M->SetVectorParameterValue(TEXT("LightColor"),FX.LightColor);
		}
		const float Weight=Pawn?Source->Influence(*Pawn,true,Now,bHasPosition?&PreviousPosition:nullptr)*FX.MaximumObscuration:0;
		if(!Chosen||Weight>Desired) { Chosen=&FX; Desired=Weight; }
	}
	for(auto It=CloudMaterials.CreateIterator();It;++It) { if(!Active.Contains(It.Key())) { It.RemoveCurrent(); } }
	UpdateOutlines(Pawn,OutlineStyle,Now);
	if(Pawn) { PreviousPosition=HALSmoke::TargetPosition(*Pawn); bHasPosition=true; }
	else { bHasPosition=false; Obscuration=0; }
	if(Chosen)
	{
		FadeIn=Chosen->FadeInSeconds; FadeOut=Chosen->FadeOutSeconds;
		if(Chosen->MaximumObscuration>0) { FullStrength=Chosen->MaximumObscuration; }
		if(Chosen->ScreenMaterial)
		{
			if(!ScreenMaterial||ScreenMaterial->Parent!=Chosen->ScreenMaterial) { ScreenMaterial=UMaterialInstanceDynamic::Create(Chosen->ScreenMaterial,this); }
			ScreenMaterial->SetScalarParameterValue(TEXT("Clock"),float(Now)); ScreenMaterial->SetScalarParameterValue(TEXT("FlowSpeed"),Chosen->FlowSpeed);
			ScreenMaterial->SetVectorParameterValue(TEXT("DarkColor"),Chosen->DarkColor); ScreenMaterial->SetVectorParameterValue(TEXT("LightColor"),Chosen->LightColor);
		}
	}
	// Preserve the last style while fading after the final source is removed.
	if (Obscuration<=.01f && Desired>.04f) { HALSound::Private(Pawn,EHALMatchSound::SmokeObscured); }
	Obscuration=HALSmoke::AdvanceObscuration(Obscuration,Desired,Delta,FadeIn,FadeOut,FullStrength);
	if(ScreenMaterial)
	{ ScreenMaterial->SetScalarParameterValue(TEXT("Strength"),Obscuration); ScreenMaterial->SetScalarParameterValue(TEXT("Clock"),float(Now)); }
	if(Active.IsEmpty()&&FadingFields.IsEmpty()&&Obscuration<=.001f)
	{ SetVisibility(ESlateVisibility::Collapsed); CloudMaterials.Reset(); ScreenMaterial=nullptr; bHasPosition=false; LastPawn.Reset(); }
}
int32 UHALSmokeScreenView::NativePaint(const FPaintArgs& A,const FGeometry& G,const FSlateRect& C,FSlateWindowElementList& E,int32 L,const FWidgetStyle& S,bool B) const
{
	const int32 Base=Super::NativePaint(A,G,C,E,L,S,B);
	if(!GetOwningPlayer()||!FSlateApplication::IsInitialized()) { return Base; }
	static const auto* Debug=IConsoleManager::Get().FindConsoleVariable(TEXT("hal.SmokeDebug"));
	if(Debug&&Debug->GetInt()>=2) { return Base; } // Explicit local calibration mode; no gameplay bypass.
	const double Now=HALSmoke::ServerTime(GetWorld());
	const auto PaintField=[&](UMaterialInstanceDynamic* Material,const FHALSmokeScreenRules& R,const TArray<FHALSmokePuff>& Puffs,
		double StartTime,float CloudOpacity,float Release)
	{
		FSlateBrush Brush; Brush.SetResourceObject(Material);
		const auto Resource=FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		const uint32 FieldSeed=GetTypeHash(FMath::RoundToInt64(StartTime*1000.0));
		for(const auto& P:Puffs)
		{
			const float Age=float(Now-StartTime)-P.BirthAge;
			const float Alpha=R.Density(Age)*CloudOpacity*Release; if(Alpha<=.001f) { continue; }
			const float Radius=R.Radius(Age); const FVector Center=FVector(P.Ground)+FVector(0,0,R.Height*.5f);
			// Phase is stable across replication, removal of older puffs and repainting.
			const uint32 Seed=HashCombineFast(FieldSeed,GetTypeHash(FMath::RoundToInt(P.BirthAge*1000)));
			const float Phase=float(Seed%251)/251.f;
			const float Remaining=Release*(1.f-FMath::SmoothStep(R.PuffSeconds-R.DissolveSeconds,R.PuffSeconds,Age));
			TArray<FSlateVertex> Vertices; TArray<SlateIndex> Indices; bool Valid=true;
			const FColor Color=FLinearColor(1,1,1,Alpha).ToFColor(false);
			const auto Add=[&](FVector World,FVector2f UV)
			{
				FVector2D Screen;
				if(!UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(GetOwningPlayer(),World,Screen,true)) { Valid=false; return; }
				Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(G.GetAccumulatedRenderTransform(),FVector2f(Screen),FVector4f(UV.X,UV.Y,Phase,Remaining),UV,Color));
			};
			Add(Center,FVector2f(.5f));
			for(int32 I=0;I<=R.WallRays;++I)
			{
				const float Angle=2*PI*I/R.WallRays,Length=FMath::Min(Radius,P.Boundary(Angle));
				const FVector2f XY(FMath::Cos(Angle)*Length,FMath::Sin(Angle)*Length);
				Add(Center+FVector(XY.X,XY.Y,0),FVector2f(.5f)+FVector2f(FMath::Cos(Angle),FMath::Sin(Angle))*.5f);
				if(I>0) { Indices.Append({SlateIndex(0),SlateIndex(I),SlateIndex(I+1)}); }
			}
			if(Valid) { FSlateDrawElement::MakeCustomVerts(E,Base+1,Resource,Vertices,Indices,nullptr,0,0); }
		}
	};
	for(const auto& Field:FadingFields)
	{
		const float Release=1.f-FMath::SmoothStep(0.f,Field.ReleaseSeconds,float(Now-Field.ReleaseTime));
		PaintField(Field.Material,Field.Rules,Field.Puffs,Field.StartTime,Field.CloudOpacity,Release);
	}
	for(const auto& Pair:CloudMaterials)
	{
		const auto* Source=Pair.Key.Get();
		if(IsValid(Source)&&!Source->IsActorBeingDestroyed()&&Pair.Value)
		{ PaintField(Pair.Value,Source->GetRules(),Source->GetPuffs(),Source->GetStartTime(),Source->GetFX().CloudOpacity,1); }
	}
	if(bDrawOutlines&&OutlineMID&&LastPawn.IsValid()&&LastPawn==GetOwningPlayer()->GetPawn())
	{
		FSlateBrush Brush; Brush.SetResourceObject(OutlineMID);
		FSlateDrawElement::MakeBox(E,Base+2,G.ToPaintGeometry(),&Brush,ESlateDrawEffect::None,FLinearColor::White);
	}
	if(ScreenMaterial&&Obscuration>.001f)
	{
		FSlateBrush Brush; Brush.SetResourceObject(ScreenMaterial);
		FSlateDrawElement::MakeBox(E,Base+3,G.ToPaintGeometry(),&Brush,ESlateDrawEffect::None,FLinearColor::White);
	}
	return Base+3;
}
void UHALSmokeScreenView::FadeField(AHALSmokeScreen& Source)
{
	TObjectPtr<UMaterialInstanceDynamic> Material;
	if(!CloudMaterials.RemoveAndCopyValue(&Source,Material)||!Material||Source.GetPuffs().IsEmpty()) { return; }
	auto& Field=FadingFields.AddDefaulted_GetRef();
	Field.Material=Material; Field.Rules=Source.GetRules(); Field.Puffs=Source.GetPuffs(); Field.StartTime=Source.GetStartTime();
	Field.ReleaseTime=HALSmoke::ServerTime(GetWorld()); Field.ReleaseSeconds=FMath::Min(Source.GetFX().FadeOutSeconds,Field.Rules.DissolveSeconds);
	Field.CloudOpacity=Source.GetFX().CloudOpacity;
}
void UHALSmokeViewSubsystem::FadeForLocalPlayers(AHALSmokeScreen& Source)
{
	auto* World=Source.GetWorld();
	if(!World||World->bIsTearingDown||!FApp::CanEverRender()) { return; }
	for(auto It=World->GetPlayerControllerIterator();It;++It)
	{
		auto* PC=It->Get(); auto* LP=PC?PC->GetLocalPlayer():nullptr;
		auto* Sub=LP?LP->GetSubsystem<UHALSmokeViewSubsystem>():nullptr;
		if(Sub&&Sub->View&&Sub->View->GetWorld()==World) { Sub->View->FadeField(Source); }
	}
}
void UHALSmokeViewSubsystem::EnsureForWorld(UWorld* W)
{
	if(!W||!W->IsGameWorld()||!FApp::CanEverRender()||W->bIsTearingDown) { return; }
	for(auto It=W->GetPlayerControllerIterator();It;++It)
	{
		auto* PC=It->Get(); auto* LP=PC&&PC->IsLocalController()?PC->GetLocalPlayer():nullptr; if(!LP) { continue; }
		auto* Subsystem=LP->GetSubsystem<UHALSmokeViewSubsystem>(); if(!Subsystem) { continue; }
		if(Subsystem->View&&Subsystem->View->GetWorld()!=W) { Subsystem->View->RemoveFromParent(); Subsystem->View=nullptr; }
		if(!Subsystem->View)
		{
			Subsystem->View=CreateWidget<UHALSmokeScreenView>(PC,UHALSmokeScreenView::StaticClass());
			if(Subsystem->View) { Subsystem->View->AddToPlayerScreen(-1000); }
			if(!Subsystem->Cleanup.IsValid()) { Subsystem->Cleanup=FWorldDelegates::OnWorldCleanup.AddUObject(Subsystem,&ThisClass::CleanupWorld); }
		}
		if(Subsystem->View) { Subsystem->View->SetVisibility(ESlateVisibility::HitTestInvisible); }
	}
}
void UHALSmokeViewSubsystem::CleanupWorld(UWorld* W,bool,bool)
{ if(View&&View->GetWorld()==W) { View->RemoveFromParent(); View=nullptr; } }
void UHALSmokeViewSubsystem::Deinitialize()
{
	if(View) { View->RemoveFromParent(); View=nullptr; }
	FWorldDelegates::OnWorldCleanup.Remove(Cleanup); Super::Deinitialize();
}
