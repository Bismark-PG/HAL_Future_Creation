#include "HALPickupProjectionComponent.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "TimerManager.h"

namespace
{
	/** BurstStart below this means "not bursting"; the material compares against the same number. */
	const float NoBurst = -1000.f;
}

UHALPickupProjectionComponent::UHALPickupProjectionComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(false);
}

FVector2D UHALPickupProjectionComponent::PanelSize(float IconSizeCm)
{
	const double Icon = FMath::Clamp(FMath::IsFinite(IconSizeCm) ? double(IconSizeCm) : 350., 10., 1000.);
	return FVector2D(Icon*1.5, Icon*1.5);
}

void UHALPickupProjectionComponent::SetKind(EHALPickupProjectionKind NewKind)
{
	if (Kind == NewKind) { return; }
	Kind = NewKind;
	if (IsRegistered()) { Rebuild(); }
}

void UHALPickupProjectionComponent::SetPreview(bool bNewPreview)
{
	bPreview = bNewPreview;
	if (PanelMID) { PanelMID->SetScalarParameterValue(TEXT("Blink"), bPreview ? 1.f : 0.f); }
	if (GroundMID) { GroundMID->SetScalarParameterValue(TEXT("Blink"), bPreview || bIncoming ? 1.f : 0.f); }
}

void UHALPickupProjectionComponent::SetIncoming(bool bNewIncoming, const FVector& BallOffset, float RingScale)
{
	bIncoming = bNewIncoming;
	IncomingOffset = bIncoming && !BallOffset.ContainsNaN() ? BallOffset : FVector::ZeroVector;
	IncomingRingScale = bIncoming && FMath::IsFinite(RingScale) ? FMath::Clamp(RingScale, .1f, 4.f) : 1.f;
	ApplyIncoming();
}

void UHALPickupProjectionComponent::ApplyIncoming()
{
	// Only the ball travels; the ring stays on the landing spot and blinks there as the landing cue.
	const FVector Scale = GetComponentScale().GetAbs().ComponentMax(FVector(KINDA_SMALL_NUMBER));
	if (Panel) { Panel->SetRelativeLocation(PanelRest + GetComponentQuat().UnrotateVector(IncomingOffset) / Scale); }
	if (Ground) { Ground->SetRelativeScale3D(GroundRest * FVector(IncomingRingScale, IncomingRingScale, 1.)); }
	if (GroundMID) { GroundMID->SetScalarParameterValue(TEXT("Blink"), bPreview || bIncoming ? 1.f : 0.f); }
	UpdateTrail();
}

void UHALPickupProjectionComponent::UpdateTrail()
{
	if (!bIncoming || !bShown || !Panel)
	{
		// Stops shedding; the band already drawn lives out its short life where it was left.
		if (Trail) { Trail->Deactivate(); }
		return;
	}
	if (!Trail)
	{
		const auto* Settings = GetDefault<UHALPickupProjectionSettings>();
		UNiagaraSystem* System = Settings->FlightTrail.LoadSynchronous();
		if (!System) { return; }
		// On this component, not on the ball: a rebuild replaces the ball, and the trail must outlive it.
		Trail = NewObject<UNiagaraComponent>(this, NAME_None, RF_Transient | RF_TextExportTransient);
		Trail->SetAsset(System);
		Trail->SetAutoActivate(false);
		Trail->SetupAttachment(this);
		Trail->SetCastShadow(false); Trail->SetIsReplicated(false); Trail->SetCanEverAffectNavigation(false);
		Trail->RegisterComponent();
		Trail->SetVariableLinearColor(TEXT("TrailColor"), Settings->ColorOf(Kind));
	}
	// The emitter simulates in world space, so moving the emitter with the ball lays the band along its path.
	Trail->SetRelativeLocation(Panel->GetRelativeLocation());
	// A stopped trail stays active while its last stretch fades, so ask what was requested, not whether it still draws.
	if (Trail->GetRequestedExecutionState() != ENiagaraExecutionState::Active) { Trail->Activate(true); }
}

void UHALPickupProjectionComponent::SetIdle(bool bNewIdle)
{
	if (bIdle == bNewIdle) { return; }
	bIdle = bNewIdle;
	if (GroundMID) { GroundMID->SetScalarParameterValue(TEXT("Idle"), bIdle ? 1.f : 0.f); }
	if (Panel) { Panel->SetVisibility(bShown && !bIdle); }
}

float UHALPickupProjectionComponent::GetGroundRadius() const
{
	const float Radius = GroundRadiusOverride > 0 && FMath::IsFinite(GroundRadiusOverride) ? GroundRadiusOverride : GetDefault<UHALPickupProjectionSettings>()->GroundRadius;
	return FMath::Clamp(Radius, 10.f, 1000.f);
}

void UHALPickupProjectionComponent::SetGroundRadius(float NewRadiusCm)
{
	if (GroundRadiusOverride == NewRadiusCm) { return; }
	GroundRadiusOverride = NewRadiusCm;
	if (IsRegistered()) { Rebuild(); }
}

void UHALPickupProjectionComponent::SetProjectionShown(bool bNewShown)
{
	bShown = bNewShown;
	if (const UWorld* World = GetWorld()) { World->GetTimerManager().ClearTimer(BurstTimer); }
	if (PanelMID) { PanelMID->SetScalarParameterValue(TEXT("BurstStart"), NoBurst); }
	if (GroundMID) { GroundMID->SetScalarParameterValue(TEXT("BurstStart"), NoBurst); }
	if (Panel) { Panel->SetVisibility(bShown && !bIdle); }
	if (Ground) { Ground->SetVisibility(bShown); }
	UpdateTrail();
}

void UHALPickupProjectionComponent::PlayCollected()
{
	const UWorld* World = GetWorld();
	const bool bWasShown = bShown;
	SetProjectionShown(false);
	if (!bWasShown || !World || !Panel || !PanelMID) { return; }
	// The material plays the burst from this moment on its own clock; nothing ticks here.
	const float Seconds = FMath::Clamp(GetDefault<UHALPickupProjectionSettings>()->BurstSeconds, .05f, 2.f);
	PanelMID->SetScalarParameterValue(TEXT("BurstStart"), World->GetTimeSeconds());
	PanelMID->SetScalarParameterValue(TEXT("BurstSeconds"), Seconds);
	Panel->SetVisibility(true);
	if (bHealingGround && Ground && GroundMID)
	{
		GroundMID->SetScalarParameterValue(TEXT("BurstStart"), World->GetTimeSeconds());
		GroundMID->SetScalarParameterValue(TEXT("BurstSeconds"), Seconds);
		Ground->SetVisibility(true);
	}
	World->GetTimerManager().SetTimer(BurstTimer, FTimerDelegate::CreateWeakLambda(this, [this]
	{
		if (!bShown)
		{
			if (Panel) { Panel->SetVisibility(false); }
			if (Ground) { Ground->SetVisibility(false); }
		}
	}), Seconds, false);
}

void UHALPickupProjectionComponent::OnRegister()
{
	Super::OnRegister();
	Rebuild();
}

void UHALPickupProjectionComponent::OnUnregister()
{
	Clear();
	if (Trail) { Trail->DestroyComponent(); Trail = nullptr; }
	Super::OnUnregister();
}

#if WITH_EDITOR
void UHALPickupProjectionComponent::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	if (IsRegistered()) { Rebuild(); }
}
#endif

void UHALPickupProjectionComponent::Clear()
{
	if (const UWorld* World = GetWorld()) { World->GetTimerManager().ClearTimer(BurstTimer); }
	if (Panel) { Panel->DestroyComponent(); Panel = nullptr; }
	if (Ground) { Ground->DestroyComponent(); Ground = nullptr; }
	PanelMID = nullptr; GroundMID = nullptr;
	bHealingGround = false;
}

void UHALPickupProjectionComponent::Rebuild()
{
	Clear();
	const UWorld* World = GetWorld();
	if (!World || IsTemplate() || World->GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender()) { return; }
	const auto* Settings = GetDefault<UHALPickupProjectionSettings>();
	const FLinearColor Accent = Settings->ColorOf(Kind);
	// Sizes are world cm whatever the pickup's own scale is, so every pickup reads the same from the match camera.
	const FVector Scale = GetComponentScale().GetAbs().ComponentMax(FVector(KINDA_SMALL_NUMBER));
	// Unsynchronised bob and pulse between neighbouring pickups; any stable per-instance number will do.
	const float Phase = float(GetTypeHash(GetComponentLocation()) % 628) * .01f;
	const auto Dress = [&](UPrimitiveComponent* Part)
	{
		Part->SetupAttachment(this);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision); Part->SetGenerateOverlapEvents(false);
		Part->SetCastShadow(false); Part->bReceivesDecals = false; Part->SetCanEverAffectNavigation(false);
		Part->SetIsReplicated(false); Part->SetVisibility(bShown);
		Part->RegisterComponent();
	};
	const auto Tint = [&](UMaterialInstanceDynamic* MID)
	{
		MID->SetVectorParameterValue(TEXT("FrameColor"), Settings->FrameColor);
		MID->SetVectorParameterValue(TEXT("AccentColor"), Accent);
		MID->SetScalarParameterValue(TEXT("Phase"), Phase);
		MID->SetScalarParameterValue(TEXT("Blink"), bPreview ? 1.f : 0.f);
	};

	UMaterialInterface* HealingPanel = bUseHealingHologram && Kind == EHALPickupProjectionKind::Heal ? Settings->HealPanelMaterial.LoadSynchronous() : nullptr;
	if (UMaterialInterface* Material = HealingPanel ? HealingPanel : Settings->PanelMaterial.LoadSynchronous())
	{
		const float IconDiameter = PanelSize(Settings->IconSize).X/1.5;
		const float Lift = HealingPanel ? FMath::Clamp(Settings->HealLift, 0.f, 500.f) : Settings->BallLift;
		// The healing quad also contains a beam down to the floor, with space for the collection pulse.
		const FVector2D Size = HealingPanel ? FVector2D(IconDiameter*1.8, FMath::Max(IconDiameter*2.8f, Lift*2.f+40.f)) : PanelSize(Settings->IconSize);
		PanelMID = UMaterialInstanceDynamic::Create(Material, this);
		Tint(PanelMID);
		PanelMID->SetVectorParameterValue(TEXT("PanelSize"), FLinearColor(Size.X, Size.Y, 0, 0));
		PanelMID->SetScalarParameterValue(TEXT("IconSize"), IconDiameter);
		PanelMID->SetScalarParameterValue(TEXT("GroundDistance"), Lift);
		// The material draws each kind's own extra around the ball; the order is the enum's.
		PanelMID->SetScalarParameterValue(TEXT("Kind"), float(uint8(Kind)));
		const TSoftObjectPtr<UTexture2D>& Icon = Kind == EHALPickupProjectionKind::Heal ? Settings->HealIcon
			: Kind == EHALPickupProjectionKind::Energy ? Settings->EnergyIcon
			: Kind == EHALPickupProjectionKind::Guard ? Settings->GuardIcon : Settings->BoostIcon;
		if (UTexture2D* Texture = Icon.LoadSynchronous()) { PanelMID->SetTextureParameterValue(TEXT("Icon"), Texture); }
		Panel = NewObject<UMaterialBillboardComponent>(this, NAME_None, RF_Transient | RF_TextExportTransient);
		FMaterialSpriteElement Element; Element.Material = PanelMID;
		// The engine sprite maps U (our width) to BaseSizeY and V (our height) to BaseSizeX; same as the generator's forecast row.
		Element.BaseSizeX = Size.Y*.5f; Element.BaseSizeY = Size.X*.5f;
		Panel->SetElements({Element});
		PanelRest = FVector(0, 0, Lift/Scale.Z);
		Panel->SetRelativeLocation(PanelRest);
		Dress(Panel);
		Panel->SetVisibility(bShown && !bIdle);
	}

	UStaticMesh* Mesh = Settings->GroundMesh.LoadSynchronous();
	UMaterialInterface* HealingGround = bUseHealingHologram && Kind == EHALPickupProjectionKind::Heal && Mesh ? Settings->HealGroundMaterial.LoadSynchronous() : nullptr;
	UMaterialInterface* Material = Mesh ? (HealingGround ? HealingGround : Settings->GroundMaterial.LoadSynchronous()) : nullptr;
	if (Material)
	{
		GroundMID = UMaterialInstanceDynamic::Create(Material, this);
		bHealingGround = HealingGround != nullptr;
		Tint(GroundMID);
		GroundMID->SetScalarParameterValue(TEXT("Idle"), bIdle ? 1.f : 0.f);
		Ground = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient | RF_TextExportTransient);
		Ground->SetStaticMesh(Mesh);
		Ground->SetMaterial(0, GroundMID);
		const double Radius = GetGroundRadius();
		const double MeshRadius = FMath::Max(1., Mesh->GetBounds().BoxExtent.GetMax());
		Ground->SetRelativeLocation(FVector(0, 0, Settings->GroundLift/Scale.Z));
		GroundRest = FVector(Radius/MeshRadius/Scale.X, Radius/MeshRadius/Scale.Y, 1.);
		Ground->SetRelativeScale3D(GroundRest);
		Dress(Ground);
	}
	if (Trail) { Trail->SetVariableLinearColor(TEXT("TrailColor"), Accent); }
	ApplyIncoming();
}
