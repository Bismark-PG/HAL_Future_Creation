#include "HALExpandingAreaVisualComponent.h"
#include "HALExpandingAreaGeometry.h"
#include "HALExpandingBoostArea.h"
#include "HALExpandingEnergyArea.h"
#include "HALPickupProjectionComponent.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "TimerManager.h"

UHALExpandingAreaVisualComponent::UHALExpandingAreaVisualComponent()
{
	// Match the world-XY area even when a generator has non-unit scale or rotation.
	SetUsingAbsoluteRotation(true);
	SetUsingAbsoluteScale(true);
}

void UHALExpandingAreaVisualComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!FApp::CanEverRender() || GetWorld()->GetNetMode() == NM_DedicatedServer) { return; }
	GetWorld()->GetTimerManager().SetTimer(RefreshTimer, this, &ThisClass::Refresh, 1.f / 30.f, true);
}

void UHALExpandingAreaVisualComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	GetWorld()->GetTimerManager().ClearTimer(RefreshTimer);
	Super::EndPlay(Reason);
}

void UHALExpandingAreaVisualComponent::CreateVisuals(float HalfHeight, bool bBoost)
{
	bInitialized = true;
	FVector Ground, Normal;
	HALExpandingArea::FindGround(*GetOwner(), HalfHeight, Ground, Normal);
	SetWorldLocation(Ground);
	Accent = bBoost ? FLinearColor(.52f, .055f, 1.f) : FLinearColor(1.f, .74f, .012f);
	const auto* Assets = GetDefault<UHALPickupProjectionSettings>();
	const auto AttachPart = [this](UPrimitiveComponent* Part)
	{
		Part->SetupAttachment(this);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetCastShadow(false);
		Part->bReceivesDecals = false;
		Part->RegisterComponent();
	};

	UStaticMesh* Plane = Assets->GroundMesh.LoadSynchronous();
	UMaterialInterface* Surface = RingMaterial.LoadSynchronous();
	if (Plane && Surface)
	{
		auto* MID = UMaterialInstanceDynamic::Create(Surface, this);
		MID->SetVectorParameterValue(TEXT("AccentColor"), Accent);
		MID->SetVectorParameterValue(TEXT("FrameColor"), FMath::Lerp(Accent, FLinearColor::White, .6f));
		MID->SetScalarParameterValue(TEXT("Blink"), 0.f);
		MID->SetScalarParameterValue(TEXT("Opacity"), 1.f);
		Ring = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
		Ring->SetStaticMesh(Plane);
		Ring->SetMaterial(0, MID);
		Ring->SetRelativeLocation(FVector(0, 0, 3)); // Same clearance as the healing field.
		AttachPart(Ring);
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("%s: missing area ground mesh or material."), *GetNameSafe(GetOwner()));
	}

	UTexture2D* Icon = (bBoost ? Assets->BoostIcon : Assets->EnergyIcon).LoadSynchronous();
	UMaterialInterface* Face = SymbolMaterial.LoadSynchronous();
	if (!Icon || !Face)
	{
		UE_LOG(LogTemp, Warning, TEXT("%s: missing area icon or material."), *GetNameSafe(GetOwner()));
		return;
	}
	constexpr int32 SymbolCount = 6;
	for (int32 Index = 0; Index < SymbolCount; ++Index)
	{
		auto* MID = UMaterialInstanceDynamic::Create(Face, this);
		MID->SetTextureParameterValue(TEXT("SlateUI"), Icon);
		MID->SetScalarParameterValue(TEXT("OpacityFromTexture"), 1.f);
		FMaterialSpriteElement Sprite;
		Sprite.Material = MID;
		Sprite.BaseSizeX = Sprite.BaseSizeY = 42.f; // Half size in cm at full scale.
		auto* Symbol = NewObject<UMaterialBillboardComponent>(GetOwner(), NAME_None, RF_Transient);
		Symbol->SetElements({Sprite});
		AttachPart(Symbol);
		Symbols.Add(Symbol);
		SymbolMaterials.Add(MID);
	}
}

void UHALExpandingAreaVisualComponent::Refresh()
{
	const auto* Boost = Cast<AHALExpandingBoostArea>(GetOwner());
	const auto* Energy = Cast<AHALExpandingEnergyArea>(GetOwner());
	if (!Boost && !Energy) { return; }
	const float Radius = Boost ? Boost->GetCurrentRadius() : Energy->GetCurrentRadius();
	if (Radius <= 0.f)
	{
		// Wait for replication. Also hide expired fields before the destroy packet arrives.
		if (bInitialized && IsVisible()) { SetVisibility(false, true); }
		return;
	}
	if (!bInitialized)
	{
		CreateVisuals(Boost ? Boost->GetAreaConfig().HalfHeight : Energy->GetAreaConfig().HalfHeight, Boost != nullptr);
	}
	if (!IsVisible()) { SetVisibility(true, true); }
	if (Ring)
	{
		const float Scale = Radius / FMath::Max(1.f, Ring->GetStaticMesh()->GetBounds().BoxExtent.X);
		Ring->SetRelativeScale3D(FVector(Scale, Scale, 1.f));
	}

	// Stagger the rise and alternate inner/outer positions to leave the centre clear for vehicles.
	const float CycleSeconds = Boost ? 1.05f : 1.8f;
	const float Clock = FMath::Frac(GetWorld()->GetTimeSeconds() / CycleSeconds);
	const float Size = FMath::Min(1.f, Radius / 240.f);
	for (int32 Index = 0; Index < Symbols.Num(); ++Index)
	{
		const float Offset = float(Index) / Symbols.Num();
		const float Phase = FMath::Frac(Clock + Offset);
		const float Angle = UE_TWO_PI * (Offset + .04f);
		const float Distance = Radius * (Index % 2 ? .69f : .44f);
		const float Height = Size * FMath::Lerp(25.f, 135.f, Phase);
		Symbols[Index]->SetRelativeLocationAndRotation(FVector(FMath::Cos(Angle) * Distance,
			FMath::Sin(Angle) * Distance, Height), FRotator::ZeroRotator);
		Symbols[Index]->SetRelativeScale3D(FVector(Size));
		FLinearColor Tint = Accent * 1.8f;
		Tint.A = .94f * FMath::SmoothStep(0.f, .15f, Phase) * (1.f - FMath::SmoothStep(.68f, 1.f, Phase));
		SymbolMaterials[Index]->SetVectorParameterValue(TEXT("TintColorAndOpacity"), Tint);
	}
}
