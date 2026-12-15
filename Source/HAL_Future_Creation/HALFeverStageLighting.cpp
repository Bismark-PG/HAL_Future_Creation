#include "HALFeverStageLighting.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/PointLight.h"
#include "Engine/SpotLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

AHALFeverStageLighting::AHALFeverStageLighting()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Stage"));
	PrimaryActorTick.bCanEverTick = false;
#if !UE_BUILD_SHIPPING
	// Only the direct-map console preview needs replication. The match already replicates its clock.
	bReplicates = true;
	bAlwaysRelevant = true;
	NetDormancy = DORM_Initial;
#endif
}

void AHALFeverStageLighting::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer) { return; }
	auto AddLight = [this](ALight* Actor, FLinearColor Accent)
	{
		if (ULightComponent* Light = IsValid(Actor) ? Actor->GetLightComponent() : nullptr)
		{
			Lights.Add({Light, Light->GetLightColor(), Accent});
		}
	};
	for (ASpotLight* Light : VioletStandLights) { AddLight(Light, VioletStandAccent); }
	for (ASpotLight* Light : TealStandLights) { AddLight(Light, TealStandAccent); }
	for (APointLight* Light : DeckLights) { AddLight(Light, DeckLightAccent); }
	for (AStaticMeshActor* Lens : DeckLenses) { AddMaterial(Lens, TEXT("Lens Tint"), TEXT("Lens Emission"), LensAccent, LensPeakEmissionMultiplier); }
	AddMaterial(SidelineNet, TEXT("Shield Color"), TEXT("Glow Strength"), NetAccent, NetPeakGlowMultiplier);
	Response.Begin(*GetWorld(), SidelineNet, ResponseStyle);
	bFixturesReady = true;
	GetWorld()->GameStateSetEvent.AddUObject(this, &ThisClass::BindGameState);
	BindGameState(GetWorld()->GetGameState());
}

void AHALFeverStageLighting::AddMaterial(AStaticMeshActor* Actor, FName Tint, FName Emission, FLinearColor Accent, float PeakMultiplier)
{
	UStaticMeshComponent* Mesh = IsValid(Actor) ? Actor->GetStaticMeshComponent() : nullptr;
	if (!Mesh) { return; }
	for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* Original = Mesh->GetMaterial(Slot);
		FLinearColor Rest;
		float RestEmission = 0.f;
		if (!Original || !Original->GetVectorParameterValue(Tint, Rest) || !Original->GetScalarParameterValue(Emission, RestEmission)) { continue; }
		if (UMaterialInstanceDynamic* Instance = Mesh->CreateDynamicMaterialInstance(Slot, Original))
		{
			Materials.Add({Mesh, Original, Instance, Slot, Tint, Emission, Rest, Accent, RestEmission, RestEmission * PeakMultiplier});
		}
	}
}

void AHALFeverStageLighting::EndPlay(const EEndPlayReason::Type Reason)
{
	Response.End();
	GetWorldTimerManager().ClearTimer(AccentTimer);
	GetWorld()->GameStateSetEvent.RemoveAll(this);
	if (BoundRoom.IsValid()) { BoundRoom->OnFeverChanged.RemoveAll(this); }
	BoundRoom.Reset();
	MusicStartedAt.Reset();
	FeverStartedAt = -1.;
	ApplyWeight(0.f);
	for (const FMaterialTarget& Target : Materials)
	{
		if (Target.Mesh.IsValid() && Target.Instance.IsValid() && Target.Mesh->GetMaterial(Target.Slot) == Target.Instance.Get())
		{
			Target.Mesh->SetMaterial(Target.Slot, Target.Original.Get());
		}
	}
	Materials.Reset();
	Lights.Reset();
	bFixturesReady = false;
	Super::EndPlay(Reason);
}

void AHALFeverStageLighting::BindGameState(AGameStateBase* GameState)
{
	if (BoundRoom.IsValid()) { BoundRoom->OnFeverChanged.RemoveAll(this); }
	const auto* State = Cast<AHALMatchGameState>(GameState);
	BoundRoom = State ? State->GetRoom() : nullptr;
	if (BoundRoom.IsValid()) { BoundRoom->OnFeverChanged.AddUObject(this, &ThisClass::OnFeverChanged); }
	RefreshFever();
}

void AHALFeverStageLighting::OnFeverChanged(const UHALMatchFeverDefinition*) { RefreshFever(); }

double AHALFeverStageLighting::ServerTime() const
{
	const auto* State = GetWorld()->GetGameState();
	return State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
}

void AHALFeverStageLighting::RefreshFever()
{
	if (!bFixturesReady) { return; }
	double StartedAt = -1.;
	if (BoundRoom.IsValid() && BoundRoom->GetActiveFever())
	{
		StartedAt = BoundRoom->GetData().Match.FeverStartedAt;
	}
#if !UE_BUILD_SHIPPING
	else if (BoundRoom.IsValid() && !BoundRoom->IsEnabled()) { StartedAt = PreviewStartedAt; }
#endif
	if (StartedAt == FeverStartedAt) { return; }
	FeverStartedAt = StartedAt;
	Response.Fever(StartedAt);
	MusicStartedAt.Reset();
	ScoreBarSeconds = 0.;
	GetWorldTimerManager().ClearTimer(AccentTimer);
	if (FeverStartedAt >= 0.) { UpdateAccent(); }
	else { ApplyWeight(0.f); }
}

void AHALFeverStageLighting::SynchronizeMusicPlayback(double PositionSeconds)
{
	// A music listener may receive the same room notification before this actor's listener.
	RefreshFever();
	if (FeverStartedAt < 0. || !FMath::IsFinite(PositionSeconds)) { return; }
	ScoreBarSeconds = 0.;
	if (PositionSeconds >= 0.) { MusicStartedAt = ServerTime() - PositionSeconds; }
	else { MusicStartedAt.Reset(); }
	UpdateAccent();
}

void AHALFeverStageLighting::SynchronizeScore(double FirstBarServerTime, double BarSeconds)
{
	RefreshFever();
	if (FeverStartedAt < 0. || BarSeconds <= 0.) { return; }
	MusicStartedAt = FirstBarServerTime;
	ScoreBarSeconds = BarSeconds;
	UpdateAccent();
}

FHALFeverBeat AHALFeverStageLighting::SampleBeat(double ServerNow, double RoundFeverStart) const
{
	constexpr double Rise = .08, Hold = .16, Release = .44;
	const bool bScore = RoundFeverStart == FeverStartedAt && ScoreBarSeconds > 0.;
	const double Period = bScore ? ScoreBarSeconds : FMath::Clamp(BeatsPerAccent, 4, 64) * 60. / FMath::Clamp(TempoBPM, 30.f, 240.f);
	const double Origin = RoundFeverStart == FeverStartedAt ? MusicStartedAt.Get(RoundFeverStart) : RoundFeverStart;
	const double SinceFirstRise = ServerNow - Origin - (bScore ? 0. : FMath::Max(FirstDownbeatSeconds, 0.f)) + Rise;
	if (SinceFirstRise < 0.) { return {SinceFirstRise - Rise, 0.f, -SinceFirstRise}; }
	// Sample absolute time. Late joiners and skipped frames go straight to the current accent.
	const double Phase = FMath::Fmod(SinceFirstRise, Period);
	const double FromPeak = Phase - Rise;
	if (Phase < Rise)
	{
		return {FromPeak, float(FMath::SmoothStep(0., Rise, Phase)), FMath::Min(Rise - Phase, 1. / 60.)};
	}
	if (FromPeak < Hold) { return {FromPeak, 1.f, Hold - FromPeak}; }
	if (FromPeak < Hold + Release)
	{
		return {FromPeak, float(1. - FMath::SmoothStep(Hold, Hold + Release, FromPeak)), FMath::Min(Hold + Release - FromPeak, 1. / 60.)};
	}
	return {FromPeak, 0.f, Period - Phase};
}

void AHALFeverStageLighting::UpdateAccent()
{
	const FHALFeverBeat Beat = SampleBeat(ServerTime(), FeverStartedAt);
	ApplyWeight(Beat.Weight);
	GetWorldTimerManager().SetTimer(AccentTimer, this, &ThisClass::UpdateAccent, FMath::Max(float(Beat.NextLightUpdate), .001f), false);
}

void AHALFeverStageLighting::ApplyWeight(float Weight)
{
	if (Weight == LastWeight) { return; }
	LastWeight = Weight;
	for (const FLightTarget& Target : Lights)
	{
		if (ULightComponent* Light = Target.Light.Get())
		{
			Light->SetLightColor(FMath::Lerp(Target.Rest, Target.Accent, Weight));
		}
	}
	for (const FMaterialTarget& Target : Materials)
	{
		if (UMaterialInstanceDynamic* Instance = Target.Instance.Get())
		{
			Instance->SetVectorParameterValue(Target.Tint, FMath::Lerp(Target.Rest, Target.Accent, Weight));
			Instance->SetScalarParameterValue(Target.Emission, FMath::Lerp(Target.RestEmission, Target.PeakEmission, Weight));
		}
	}
}

void AHALFeverStageLighting::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALFeverStageLighting, PreviewStartedAt);
}

#if !UE_BUILD_SHIPPING
void AHALFeverStageLighting::SetPreviewActive(bool bActive)
{
	if (!HasAuthority() || bActive == (PreviewStartedAt >= 0.)) { return; }
	FlushNetDormancy();
	PreviewStartedAt = bActive ? ServerTime() : -1.;
	ForceNetUpdate();
	RefreshFever();
}
#endif
