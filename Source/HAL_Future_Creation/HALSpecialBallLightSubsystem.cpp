#include "HALSpecialBallLightSubsystem.h"

#include "HALArenaResponse.h"
#include "HALMatchBallLifecycle.h"
#include "HALSmokeScreenTypes.h"
#include "HALSpecialBall.h"
#include "HALSpecialBallPad.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "SceneView.h"
#include "TimerManager.h"

bool UHALSpecialBallLightSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const auto* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && FApp::CanEverRender() && !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

void UHALSpecialBallLightSubsystem::Track(AHALSpecialBall& Ball)
{
	if (GetWorld()->GetNetMode() == NM_DedicatedServer || GetDefault<UHALMatchBallSettings>()->SpecialBallLightLumens <= 0.f) { return; }
	Balls.AddUnique(&Ball);
	if (!RefreshTimer.IsValid())
	{
		// Only selection and overlap need sampling. Attachment follows the smoothed ball every rendered frame.
		GetWorld()->GetTimerManager().SetTimer(RefreshTimer, this, &ThisClass::Refresh, .05f, true);
	}
}

void UHALSpecialBallLightSubsystem::Forget(AHALSpecialBall& Ball)
{
	Balls.Remove(&Ball);
	for (UPointLightComponent* Light : Pool)
	{
		if (Light->GetAttachParent() == Ball.GetVisualMesh()) { Release(*Light); }
	}
	if (Balls.IsEmpty()) { GetWorld()->GetTimerManager().ClearTimer(RefreshTimer); }
}

void UHALSpecialBallLightSubsystem::Deinitialize()
{
	GetWorld()->GetTimerManager().ClearTimer(RefreshTimer);
	for (UPointLightComponent* Light : Pool) { Light->DestroyComponent(); }
	Pool.Reset();
	Balls.Reset();
	Super::Deinitialize();
}

UPointLightComponent* UHALSpecialBallLightSubsystem::Acquire()
{
	for (UPointLightComponent* Light : Pool)
	{
		if (!Light->GetAttachParent()) { return Light; }
	}
	if (Pool.Num() >= MaxLights) { return nullptr; }
	auto* Light = NewObject<UPointLightComponent>(this, NAME_None, RF_Transient);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetVisibility(false);
	Light->SetAbsolute(false, true, true);
	Light->SetCastShadows(false);
	Light->SetIntensityUnits(ELightUnits::Lumens);
	Light->SetIndirectLightingIntensity(0.f);
	Light->SetVolumetricScatteringIntensity(0.f);
	Light->SetSourceRadius(32.f);
	Light->SetSpecularScale(.03f);
	Light->RegisterComponentWithWorld(GetWorld());
	Pool.Add(Light);
	return Light;
}

void UHALSpecialBallLightSubsystem::Release(UPointLightComponent& Light)
{
	Light.SetVisibility(false);
	Light.DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
}

void UHALSpecialBallLightSubsystem::Refresh()
{
	Balls.RemoveAll([](const auto& Ball) { return !Ball.IsValid(); });
	if (Balls.IsEmpty()) { GetWorld()->GetTimerManager().ClearTimer(RefreshTimer); }
	const auto* Player = GetWorld()->GetFirstLocalPlayerFromController();
	FSceneViewProjectionData View;
	if (Balls.IsEmpty() || !Player || !Player->ViewportClient || !Player->ViewportClient->Viewport
		|| !Player->GetProjectionData(Player->ViewportClient->Viewport, View) || View.GetConstrainedViewRect().IsEmpty())
	{
		for (UPointLightComponent* Light : Pool) { Release(*Light); }
		return;
	}
	const auto* Controller = Player->GetPlayerController(GetWorld());
	const auto* Target = Controller ? Controller->GetViewTarget() : nullptr;
	RefreshForView(View.ComputeViewProjectionMatrix(), Target ? Target->GetActorLocation() : View.ViewOrigin);
}

void UHALSpecialBallLightSubsystem::RefreshForView(const FMatrix& ViewProjection, const FVector& Focus)
{
	struct FCandidate
	{
		UStaticMeshComponent* Mesh;
		FVector Position;
		EHALPadBall Kind;
		double Distance;
		float Weight;
		UPointLightComponent* Light;
	};
	const auto* Settings = GetDefault<UHALMatchBallSettings>();
	const float Lumens = FMath::Clamp(Settings->SpecialBallLightLumens, 0.f, 680.f);
	const float Radius = FMath::Clamp(Settings->SpecialBallLightRadius, 200.f, 800.f);
	TArray<FCandidate, TInlineAllocator<8>> Candidates;
	for (const auto& Weak : Balls)
	{
		const auto* Ball = Weak.Get();
		if (!Ball || !Ball->IsActiveForPresentation() || Ball->IsHidden() || Lumens <= 0.f) { continue; }
		// The timed bomb intentionally hides this mesh and displays its assembly at the same transform.
		auto* Mesh = Ball->GetVisualMesh();
		if (!IsValid(Mesh)) { continue; }
		const FVector Position = Mesh->GetComponentLocation();
		const FVector4 Clip = ViewProjection.TransformFVector4(FVector4(Position, 1.));
		if (Clip.W <= 0.) { continue; }
		const double Edge = FMath::Max(FMath::Abs(Clip.X), FMath::Abs(Clip.Y)) / Clip.W;
		if (Edge >= 1.) { continue; }
		const auto* Holder = Ball->GetPresentationState().Holder.Get();
		if (Holder && (!IsValid(Holder) || Holder->IsHidden() || HALSmoke::IsConcealed(Holder))) { continue; }
		const EHALPadBall Kind = HALSpecialBall::KindOf(*Ball);
		if (Kind == EHALPadBall::None) { continue; }

		auto* Existing = Pool.FindByPredicate([Mesh](const auto& Light) { return Light->GetAttachParent() == Mesh; });
		// Keep the incumbent on close calls and fade at the viewport edge.
		const double Distance = FVector::DistSquared2D(Position, Focus) * (Existing ? .85 : 1.);
		const float Weight = FMath::SmoothStep(0., .1, 1. - Edge);
		Candidates.Add({Mesh, Position, Kind, Distance, Weight, Existing ? Existing->Get() : nullptr});
	}
	Candidates.StableSort([](const FCandidate& A, const FCandidate& B) { return A.Distance < B.Distance; });
	if (Candidates.Num() > MaxLights) { Candidates.SetNum(MaxLights, EAllowShrinking::No); }
	for (UPointLightComponent* Light : Pool)
	{
		if (!Candidates.ContainsByPredicate([Light](const FCandidate& C) { return C.Light == Light; })) { Release(*Light); }
	}
	for (const FCandidate& C : Candidates)
	{
		// At coincidence N balls divide a single light's budget. Beyond the radius each gets full strength.
		float Overlap = 1.f;
		for (const FCandidate& Other : Candidates)
		{
			if (Other.Mesh == C.Mesh) { continue; }
			const double D2 = FVector::DistSquared(C.Position, Other.Position);
			Overlap += Other.Weight * FMath::Square(FMath::Max(0., 1. - D2 / FMath::Square(Radius)));
		}
		auto* Light = C.Light ? C.Light : Acquire();
		if (!Light) { continue; }
		if (!C.Light)
		{
			if (!Light->AttachToComponent(C.Mesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale)) { continue; }
			Light->SetLightColor(FHALArenaResponse::BallTint(C.Kind));
		}
		Light->SetAttenuationRadius(Radius);
		Light->SetIntensity(Lumens * C.Weight / Overlap);
		Light->SetVisibility(true);
	}
}

