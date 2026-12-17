#include "HALArenaEffectGenerator.h"
#include "HALMatchAudio.h"

#include "HALBlackHole.h"
#include "BasicBallActor.h"
#include "HALImpactReceiverComponent.h"
#include "TestVehiclePawn.h"
#include "VehicleNetPhysicsData.h"
#include "Engine/OverlapResult.h"
#include "HALElectricSphereGimmick.h"
#include "HALExpandingSlipperyArea.h"
#include "HALExpandingHealingArea.h"
#include "HALExpandingEnergyArea.h"
#include "HALExpandingBoostArea.h"
#include "HALGameFlowPermissions.h"
#include "HALMatchGameState.h"
#include "HALMatchFeverDefinition.h"
#include "HALRoomComponent.h"
#include "Components/BoxComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/SceneComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

namespace
{
	const TCHAR* EffectName(EHALArenaEffect Effect)
	{
		switch (Effect)
		{
		case EHALArenaEffect::SlipperyArea: return TEXT("SLIPPERY");
		case EHALArenaEffect::BlackHole: return TEXT("BLACK HOLE");
		case EHALArenaEffect::ElectricField: return TEXT("ELECTRIC");
		case EHALArenaEffect::HealingArea: return TEXT("HEALING");
		case EHALArenaEffect::EnergyArea: return TEXT("ENERGY");
		case EHALArenaEffect::BoostArea: return TEXT("BOOST");
		default: return TEXT("---");
		}
	}
	FColor EffectColor(EHALArenaEffect Effect)
	{
		switch (Effect)
		{
		case EHALArenaEffect::SlipperyArea: return FColor(40,220,255);
		case EHALArenaEffect::BlackHole: return FColor(200,80,255);
		case EHALArenaEffect::ElectricField: return FColor(255,220,40);
		case EHALArenaEffect::HealingArea: return FColor::Green;
		case EHALArenaEffect::EnergyArea: return FColor::Yellow;
		case EHALArenaEffect::BoostArea: return FColor::Orange;
		default: return FColor::White;
		}
	}
	void FinishNormals(UE::Geometry::FDynamicMesh3& Mesh)
	{
		UE::Geometry::FMeshNormals::QuickComputeVertexNormals(Mesh);
		Mesh.EnableAttributes();
		UE::Geometry::FMeshNormals::InitializeOverlayToPerVertexNormals(Mesh.Attributes()->PrimaryNormals());
	}
}

FHALArenaGeneratorConfig::FHALArenaGeneratorConfig()
{
	SlipperyAreaClass = AHALExpandingSlipperyArea::StaticClass();
	BlackHoleClass = AHALBlackHole::StaticClass();
	ElectricFieldClass = AHALElectricSphereGimmick::StaticClass();
	HealingAreaClass = AHALExpandingHealingArea::StaticClass();
	EnergyAreaClass = AHALExpandingEnergyArea::StaticClass();
	BoostAreaClass = AHALExpandingBoostArea::StaticClass();
}
UClass* FHALArenaGeneratorConfig::EffectClass(EHALArenaEffect Effect) const
{
	switch (Effect)
	{
	case EHALArenaEffect::SlipperyArea: return SlipperyAreaClass.Get();
	case EHALArenaEffect::BlackHole: return BlackHoleClass.Get();
	case EHALArenaEffect::ElectricField: return ElectricFieldClass.Get();
	case EHALArenaEffect::HealingArea: return HealingAreaClass.Get();
	case EHALArenaEffect::EnergyArea: return EnergyAreaClass.Get();
	case EHALArenaEffect::BoostArea: return BoostAreaClass.Get();
	default: return nullptr;
	}
}
float FHALArenaGeneratorConfig::PreviewRadius(EHALArenaEffect Effect) const
{
	if (!EffectClass(Effect)) { return 0; }
	switch (Effect)
	{
	case EHALArenaEffect::SlipperyArea: return SlipperyAreaClass->GetDefaultObject<AHALExpandingSlipperyArea>()->GetAreaConfig().MaximumRadius;
	case EHALArenaEffect::BlackHole: return BlackHoleClass->GetDefaultObject<AHALBlackHole>()->GetBlackHoleConfig().MaximumRadius;
	case EHALArenaEffect::ElectricField: return ElectricFieldClass->GetDefaultObject<AHALElectricSphereGimmick>()->GetSphereConfig().Radius;
	case EHALArenaEffect::HealingArea: return HealingAreaClass->GetDefaultObject<AHALExpandingHealingArea>()->GetAreaConfig().MaximumRadius;
	case EHALArenaEffect::EnergyArea: return EnergyAreaClass->GetDefaultObject<AHALExpandingEnergyArea>()->GetAreaConfig().MaximumRadius;
	case EHALArenaEffect::BoostArea: return BoostAreaClass->GetDefaultObject<AHALExpandingBoostArea>()->GetAreaConfig().MaximumRadius;
	default: return 0;
	}
}
FVector FHALArenaGeneratorConfig::PlacementOffset(EHALArenaEffect Effect) const
{
	switch (Effect)
	{
	case EHALArenaEffect::SlipperyArea: return EffectOffset+SlipperyAreaOffset;
	case EHALArenaEffect::BlackHole: return EffectOffset+BlackHoleOffset;
	case EHALArenaEffect::ElectricField: return EffectOffset+ElectricFieldOffset;
	case EHALArenaEffect::HealingArea: return EffectOffset+HealingAreaOffset;
	case EHALArenaEffect::EnergyArea: return EffectOffset+EnergyAreaOffset;
	case EHALArenaEffect::BoostArea: return EffectOffset+BoostAreaOffset;
	default: return EffectOffset;
	}
}
bool FHALArenaGeneratorConfig::Validate(FString& Error) const
{
	if (EffectPool != EHALArenaEffectPool::Traps && EffectPool != EHALArenaEffectPool::PositiveAreas)
	{ Error = TEXT("Unknown arena effect pool."); return false; }
	const auto Time = [](float V) { return FMath::IsFinite(V) && V >= 0 && V <= 60; };
	const auto Offset = [](const FVector& V) { return !V.ContainsNaN() && V.GetAbsMax() <= 10000; };
	if (!Time(RollSeconds) || !Time(RevealSeconds) || !Time(HintSeconds) || !Time(SpawnDelaySeconds) || !Time(FinishSeconds)
		|| !Offset(EffectOffset) || PillarHalfExtent.ContainsNaN()
		|| PillarHalfExtent.GetMin() < 1 || PillarHalfExtent.GetMax() > 2000)
	{ Error = TEXT("Invalid timing, effect offset or pillar extent."); return false; }
	if (!FMath::IsFinite(TextHeightOffset) || FMath::Abs(TextHeightOffset) > 10000)
	{ Error = TEXT("Text height offset must be within -10000 to 10000 cm."); return false; }
	if (!FMath::IsFinite(MeshSinkDepth) || MeshSinkDepth < 0 || MeshSinkDepth > 10000
		|| !FMath::IsFinite(MeshRotationDegrees) || FMath::Abs(MeshRotationDegrees) > 7200)
	{ Error = TEXT("Invalid mesh sink depth or rotation."); return false; }
	const auto Range = [](float V, float Min, float Max) { return FMath::IsFinite(V) && V >= Min && V <= Max; };
	if (!Range(RiseUpSpeed,0,1500) || !Range(RiseOutSpeed,0,2000) || !Range(RiseClearance,0,200) || !Range(RiseClearSeconds,0,2))
	{ Error = TEXT("Invalid pillar rise speed or clearance."); return false; }
	if (!Range(ForecastIconSize,10,2000) || !Range(ForecastSideScale,.1f,1) || !Range(ForecastSpacing,10,4000) || !Range(ForecastRollSpeed,.5f,30))
	{ Error = TEXT("Invalid forecast icon size, side scale, spacing or roll speed."); return false; }
	for (int32 Slot = 0; Slot < 3; ++Slot)
	{
		const auto Effect = EffectAtSlot(Slot);
		if (!Offset(PlacementOffset(Effect))) { Error = TEXT("Combined effect offset exceeds 10000 cm on an axis."); return false; }
		const auto* Class = EffectClass(Effect);
		if (!Class || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
			|| !Class->GetDefaultObject<AActor>()->GetIsReplicated())
		{ Error = FString::Printf(TEXT("%s needs a valid replicated effect class."),EffectName(Effect)); return false; }
	}
	if (EffectPool == EHALArenaEffectPool::Traps
		&& (!Offset(SlipperyAreaOffset) || !Offset(BlackHoleOffset) || !Offset(ElectricFieldOffset)
		|| !SlipperyAreaClass->GetDefaultObject<AHALExpandingSlipperyArea>()->GetAreaConfig().IsValid()
		|| !BlackHoleClass->GetDefaultObject<AHALBlackHole>()->GetBlackHoleConfig().IsValid()
		|| !ElectricFieldClass->GetDefaultObject<AHALElectricSphereGimmick>()->GetSphereConfig().Validate()))
	{ Error = TEXT("An effect class has invalid default settings."); return false; }
	if (EffectPool == EHALArenaEffectPool::PositiveAreas
		&& (!Offset(HealingAreaOffset) || !Offset(EnergyAreaOffset) || !Offset(BoostAreaOffset)
		|| !HealingAreaClass->GetDefaultObject<AHALExpandingHealingArea>()->GetAreaConfig().IsValid()
		|| !EnergyAreaClass->GetDefaultObject<AHALExpandingEnergyArea>()->GetAreaConfig().IsValid()
		|| !BoostAreaClass->GetDefaultObject<AHALExpandingBoostArea>()->GetAreaConfig().IsValid()))
	{ Error = TEXT("A positive area class has invalid default settings or placement."); return false; }
	Error.Reset(); return true;
}
EHALArenaEffect FHALArenaGeneratorConfig::EffectAtSlot(int32 Slot) const
{
	if (Slot < 0 || Slot >= 3) { return EHALArenaEffect::None; }
	if (EffectPool == EHALArenaEffectPool::Traps) { return static_cast<EHALArenaEffect>(1 + Slot); }
	if (EffectPool == EHALArenaEffectPool::PositiveAreas) { return static_cast<EHALArenaEffect>(4 + Slot); }
	return EHALArenaEffect::None;
}
int32 FHALArenaGeneratorConfig::EffectSlot(EHALArenaEffect Effect) const
{
	for (int32 Slot = 0; Slot < 3; ++Slot) { if (EffectAtSlot(Slot) == Effect && Effect != EHALArenaEffect::None) { return Slot; } }
	return INDEX_NONE;
}
UTexture2D* FHALArenaGeneratorConfig::IconAtSlot(int32 Slot) const
{
	if (Slot < 0 || Slot >= 3) { return nullptr; }
	if (EffectPool == EHALArenaEffectPool::PositiveAreas)
	{ return Slot == 0 ? HealingAreaIcon.Get() : Slot == 1 ? EnergyAreaIcon.Get() : BoostAreaIcon.Get(); }
	return Slot == 0 ? SlipperyAreaIcon.Get() : Slot == 1 ? BlackHoleIcon.Get() : ElectricFieldIcon.Get();
}
bool FHALArenaGeneratorConfig::CanShowForecast() const
{
	return ForecastMaterial && (EffectPool == EHALArenaEffectPool::Traps
		|| (EffectPool == EHALArenaEffectPool::PositiveAreas && HealingAreaIcon && EnergyAreaIcon && BoostAreaIcon));
}
FLinearColor FHALArenaGeneratorConfig::HintColor() const
{
	FLinearColor Color = EffectPool == EHALArenaEffectPool::PositiveAreas ? PositiveAreasHintColor : TrapsHintColor;
	Color.A = 1.f;
	return Color;
}
EHALArenaEffect FHALArenaGeneratorConfig::Draw(FRandomStream& Random, EHALArenaEffectPool Pool)
{
	if (Pool != EHALArenaEffectPool::Traps && Pool != EHALArenaEffectPool::PositiveAreas) { return EHALArenaEffect::None; }
	return static_cast<EHALArenaEffect>((Pool == EHALArenaEffectPool::Traps ? 1 : 4) + Random.RandRange(0,2));
}

AHALArenaEffectGenerator::AHALArenaEffectGenerator()
{
	bReplicates = true; bAlwaysRelevant = true;
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("GeneratorBase")));
	PillarBody = CreateDefaultSubobject<UBoxComponent>(TEXT("PillarBody")); PillarBody->SetupAttachment(RootComponent);
	PillarBody->SetCollisionProfileName(TEXT("BlockAll")); PillarBody->SetGenerateOverlapEvents(false);
	PillarVisual = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("PillarVisual")); PillarVisual->SetupAttachment(RootComponent);
	PillarVisual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HintRing = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("HintRing")); HintRing->SetupAttachment(RootComponent);
	HintRing->SetCollisionEnabled(ECollisionEnabled::NoCollision); HintRing->SetVisibility(false); HintRing->SetCastShadow(false);
	StageText = CreateDefaultSubobject<UTextRenderComponent>(TEXT("StageText")); StageText->SetupAttachment(RootComponent);
	StageText->SetHorizontalAlignment(EHTA_Center); StageText->SetVerticalAlignment(EVRTA_TextCenter);
	StageText->SetWorldSize(22); StageText->SetRelativeRotation(FRotator(90,0,0));
	ForecastPanel = CreateDefaultSubobject<UMaterialBillboardComponent>(TEXT("ForecastPanel")); ForecastPanel->SetupAttachment(RootComponent);
	ForecastPanel->SetCollisionEnabled(ECollisionEnabled::NoCollision); ForecastPanel->SetGenerateOverlapEvents(false);
	ForecastPanel->SetCastShadow(false); ForecastPanel->SetVisibility(false);
}
bool AHALArenaEffectGenerator::ConfigureGenerator(const FHALArenaGeneratorConfig& Config)
{
	FString Error;
	if (!HasAuthority() || HasActorBegunPlay() || !Config.Validate(Error)) { return false; }
	Settings = Config; RefreshGeometry(); return true;
}
void AHALArenaEffectGenerator::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform); RefreshGeometry(); RefreshPresentation();
}
void AHALArenaEffectGenerator::RefreshGeometry()
{
	const FVector Extent = Settings.PillarHalfExtent.ContainsNaN() ? FVector(40,40,100) : Settings.PillarHalfExtent.ComponentMax(FVector(1));
	// Construction and RepNotify may run in either order. Never install a live collider here.
	PillarBody->SetCollisionEnabled(Settings.bSolidPillar && !GetWorld()->IsGameWorld()
		? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	PillarBody->SetBoxExtent(Extent); PillarBody->SetRelativeLocation(FVector(0,0,Extent.Z));
	UE::Geometry::FDynamicMesh3 Mesh;
	for (int32 Index=0;Index<8;++Index) { Mesh.AppendVertex(FVector3d((Index&1)?Extent.X:-Extent.X,(Index&2)?Extent.Y:-Extent.Y,(Index&4)?Extent.Z:-Extent.Z)); }
	for (const auto& Triangle : TArray<UE::Geometry::FIndex3i>{{0,2,1},{1,2,3},{4,5,6},{5,7,6},{0,1,4},{1,5,4},{2,6,3},{3,6,7},{0,4,2},{2,4,6},{1,3,5},{3,7,5}})
	{ Mesh.AppendTriangle(Triangle); }
	FinishNormals(Mesh); PillarVisual->SetMesh(MoveTemp(Mesh));
	PillarVisual->SetRelativeLocation(FVector(0,0,Extent.Z));
	PillarVisual->SetMaterial(0,UMaterial::GetDefaultMaterial(MD_Surface));
	// UE 5.8 can lose the debug vertex-colour material across travel. Keep the runtime
	// tint on the mesh itself, including on placements saved with the old override.
	if (HintRing->GetColorOverrideMode() != EDynamicMeshComponentColorOverrideMode::None)
	{
		HintRing->SetColorOverrideMode(EDynamicMeshComponentColorOverrideMode::None);
	}
	if (UMaterialInterface* Surface = HintRingMaterial.LoadSynchronous())
	{
		auto* Tint = Cast<UMaterialInstanceDynamic>(HintRing->GetMaterial(0));
		if (!Tint || Tint->Parent != Surface)
		{
			Tint = UMaterialInstanceDynamic::Create(Surface,HintRing);
			HintRing->SetMaterial(0,Tint);
		}
		Tint->SetVectorParameterValue(TEXT("Color"),Settings.HintColor());
	}
	else { HintRing->SetMaterial(0,UMaterial::GetDefaultMaterial(MD_Surface)); }
	const float TextOffset = FMath::IsFinite(Settings.TextHeightOffset) ? FMath::Clamp(Settings.TextHeightOffset,-10000.f,10000.f) : 0.f;
	StageText->SetRelativeLocation(FVector(0,0,Extent.Z*2+12+TextOffset));
	// The billboard is sized in world cm, so lift its centre by half its world height above the scaled anchor.
	const double ScaleZ = FMath::Max(double(KINDA_SMALL_NUMBER),FMath::Abs(GetActorScale3D().Z));
	ForecastPanel->SetRelativeLocation(FVector(0,0,Extent.Z*2+TextOffset+ForecastPanelSize().Y*.5/ScaleZ));
	ForecastMID = nullptr;
	BuiltRingRadius = -1;
}
void AHALArenaEffectGenerator::BeginPlay()
{
	Super::BeginPlay(); bReady = true; RefreshGeometry();
	if (HasAuthority())
	{
		FString Error;
		if (!Settings.Validate(Error))
		{
			UE_LOG(LogTemp,Error,TEXT("Arena generator %s disabled: %s"),*GetName(),*Error);
			EnterStage(EHALArenaGeneratorStage::Disabled); return;
		}
		Random.Initialize(Settings.RandomSeed != 0 ? Settings.RandomSeed : FMath::Rand());
		if (const auto* Match = GetWorld()->GetGameState<AHALMatchGameState>())
		{
			Match->GetRoom()->OnFeverChanged.AddUObject(this, &ThisClass::ApplyFever);
			ApplyFever(Match->GetRoom()->GetActiveFever());
		}
	}
	UpdatePillarCollision();
	InitializeMeshMotion();
	UpdateGenerator();
	if (bEnding || IsActorBeingDestroyed()) { return; }
	FTimerManagerTimerParameters Timer; Timer.bLoop = true; Timer.bMaxOncePerFrame = true;
	GetWorldTimerManager().SetTimer(UpdateTimer,this,&ThisClass::UpdateGenerator,.05f,Timer);
}
double AHALArenaEffectGenerator::ServerNow() const
{
	const auto* GS = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	return GS ? GS->GetServerWorldTimeSeconds() : GetWorld() ? GetWorld()->GetTimeSeconds() : 0;
}
bool AHALArenaEffectGenerator::CanRun() const
{
	if (!HALGameFlow::Permissions(GetWorld()).bWorldInteractions) { return false; }
	const auto* Match = GetWorld()->GetGameState<AHALMatchGameState>();
	if (!Match) { return true; }
	const auto* Room = Match->GetRoom();
	if (Room && Room->IsEnabled()) { return !Settings.bWaitForMatchStart || Room->GetData().Phase == EHALRoomPhase::Playing; }
	// Disabling the startup wait is useful for previewing in legacy maps; it must not disable round-end cleanup.
	return Match->GetMatchPhase() != EHALMatchPhase::Finished
		&& (!Settings.bWaitForMatchStart || Match->GetMatchPhase() == EHALMatchPhase::Playing);
}
void AHALArenaEffectGenerator::EnterStage(EHALArenaGeneratorStage Stage, float Duration)
{
	State.Stage = Stage; State.StartedAt = ServerNow(); State.Duration = Duration;
	ForceNetUpdate(); RefreshPresentation();
}

void AHALArenaEffectGenerator::ApplyFever(const UHALMatchFeverDefinition* Fever)
{
	const float Previous = WaitMultiplier;
	WaitMultiplier = Fever ? Fever->GimmickWaitMultiplier : 1.f;
	if (Previous == WaitMultiplier || State.Duration <= 0.f) { return; }
	const double Now = ServerNow();
	const double Age = FMath::Clamp(Now - State.StartedAt, 0., double(State.Duration));
	if (State.Stage == EHALArenaGeneratorStage::Rolling)
	{
		// The reel has already travelled for Age seconds. Preserve that distance and shorten its remaining roll.
		State.Duration = float(Age + (State.Duration - Age) * WaitMultiplier / Previous);
	}
	else if (State.Stage == EHALArenaGeneratorStage::Finished)
	{
		const double Fraction = Age / State.Duration;
		State.Duration = Settings.FinishSeconds * WaitMultiplier;
		State.StartedAt = Now - Fraction * State.Duration;
	}
	else { return; }
	ForceNetUpdate();
	RefreshPresentation();
}
void AHALArenaEffectGenerator::BeginCycle()
{
	State.Cycle = State.Cycle == MAX_int32 ? 1 : State.Cycle+1;
	State.Effect = EHALArenaEffect::None; State.WarningRadius = 0; State.ActiveEffect = nullptr; PendingClass = nullptr;
	EnterStage(EHALArenaGeneratorStage::Rolling,Settings.RollSeconds * WaitMultiplier);
}
void AHALArenaEffectGenerator::UpdateGenerator()
{
	if (!bReady || bEnding) { return; }
	if (HasAuthority() && State.Stage != EHALArenaGeneratorStage::Disabled)
	{
		if (!CanRun())
		{
			RemoveEffect();
			if (State.Stage != EHALArenaGeneratorStage::Waiting)
			{
				State.Effect = EHALArenaEffect::None; State.WarningRadius = 0; PendingClass = nullptr;
				EnterStage(EHALArenaGeneratorStage::Waiting);
			}
		}
		else if (State.Stage == EHALArenaGeneratorStage::Waiting) { BeginCycle(); }
		else if (State.Stage != EHALArenaGeneratorStage::Active && ServerNow()-State.StartedAt >= State.Duration)
		{
			switch (State.Stage)
			{
			case EHALArenaGeneratorStage::Rolling:
				State.Effect = FHALArenaGeneratorConfig::Draw(Random,Settings.EffectPool); PendingClass = Settings.EffectClass(State.Effect);
				State.EffectCenter = GetActorLocation()+Settings.PlacementOffset(State.Effect);
				State.WarningRadius = Settings.PreviewRadius(State.Effect);
				State.RolledSeconds = float(FMath::Max(0.,ServerNow()-State.StartedAt));
				EnterStage(EHALArenaGeneratorStage::Revealing,Settings.RevealSeconds); break;
			case EHALArenaGeneratorStage::Revealing: EnterStage(EHALArenaGeneratorStage::Hint,Settings.HintSeconds); break;
			case EHALArenaGeneratorStage::Hint: EnterStage(EHALArenaGeneratorStage::Delay,Settings.SpawnDelaySeconds); break;
			case EHALArenaGeneratorStage::Delay: SpawnEffect(); break;
			case EHALArenaGeneratorStage::Finished: BeginCycle(); break;
			default: break;
			}
		}
	}
	RefreshPresentation();
}
void AHALArenaEffectGenerator::SpawnEffect()
{
	if (!HasAuthority() || State.ActiveEffect) { return; }
	if (!PendingClass)
	{
		UE_LOG(LogTemp,Error,TEXT("Arena generator %s lost its selected effect class."),*GetName());
		EnterStage(EHALArenaGeneratorStage::Disabled); return;
	}
	const FTransform Pose(FQuat::Identity,State.EffectCenter,FVector::OneVector);
	auto* Effect = GetWorld()->SpawnActorDeferred<AActor>(PendingClass,Pose,this,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (Effect) { Effect->FinishSpawning(Pose); }
	if (bEnding) { if (IsValid(Effect)) { Effect->Destroy(); } return; }
	if (!IsValid(Effect) || Effect->IsActorBeingDestroyed())
	{
		UE_LOG(LogTemp,Error,TEXT("Arena generator %s failed to spawn %s."),*GetName(),*GetNameSafe(PendingClass));
		EnterStage(EHALArenaGeneratorStage::Disabled); return;
	}
	State.ActiveEffect = Effect; Effect->OnEndPlay.AddUniqueDynamic(this,&ThisClass::EffectEnded);
	EnterStage(EHALArenaGeneratorStage::Active);
}
void AHALArenaEffectGenerator::EffectEnded(AActor* Actor, EEndPlayReason::Type Reason)
{
	if (!HasAuthority() || bEnding || State.ActiveEffect != Actor) { return; }
	State.ActiveEffect = nullptr;
	if (Reason == EEndPlayReason::Destroyed)
	{
		// Exactly one authority event. Neither a Fever retime nor a late replica can replay the lift.
		if (State.Stage == EHALArenaGeneratorStage::Active && bRetractable && Settings.bSolidPillar && CanRun()) { LaunchOnRise(); }
		EnterStage(EHALArenaGeneratorStage::Finished,Settings.FinishSeconds * WaitMultiplier);
	}
	else { EnterStage(EHALArenaGeneratorStage::Waiting); }
}
void AHALArenaEffectGenerator::RemoveEffect()
{
	if (auto* Effect = State.ActiveEffect.Get())
	{
		State.ActiveEffect = nullptr; Effect->OnEndPlay.RemoveDynamic(this,&ThisClass::EffectEnded);
		if (HasAuthority() && !Effect->IsActorBeingDestroyed()) { Effect->Destroy(); }
	}
}
EHALArenaEffect AHALArenaEffectGenerator::GetDisplayedEffect() const
{
	if (State.Stage != EHALArenaGeneratorStage::Rolling) { return State.Effect; }
	return Settings.EffectAtSlot(int32(FMath::RoundToDouble(GetForecastPosition()))%3);
}
float AHALArenaEffectGenerator::GetStageRemainingSeconds() const
{
	if (State.Stage == EHALArenaGeneratorStage::Waiting || State.Stage == EHALArenaGeneratorStage::Active || State.Stage == EHALArenaGeneratorStage::Disabled) { return -1; }
	return float(FMath::Max(0.,double(State.Duration)-(ServerNow()-State.StartedAt)));
}
void AHALArenaEffectGenerator::RefreshPresentation()
{
	// Runs on authority (including dedicated servers) and peers, independent of render-only copies.
	if (HasActorBegunPlay())
	{
		const bool bRolling=State.Stage==EHALArenaGeneratorStage::Rolling;
		const float Progress=bRolling && State.Duration>0 ? FMath::Clamp(float((ServerNow()-State.StartedAt)/State.Duration),0.f,1.f) : 0.f;
		HALSound::Loop(this,EHALMatchSound::ForecastRoll,bRolling ? 1.f : 0.f,1.36f-.6f*Progress);
		if (State.Stage==EHALArenaGeneratorStage::Revealing) { HALSound::Phase(this,EHALMatchSound::ForecastLock,State.StartedAt,GetActorLocation()); }
	}
	if (bReady) { UpdatePillarCollision(); }
	RefreshMeshMotion();
	RefreshForecast();
	const bool bWarning = State.Stage == EHALArenaGeneratorStage::Hint || State.Stage == EHALArenaGeneratorStage::Delay;
	HintRing->SetVisibility(bWarning && State.WarningRadius > 0);
	if (bWarning && State.WarningRadius > 0)
	{
		if (BuiltRingRadius != State.WarningRadius)
		{
			UE::Geometry::FDynamicMesh3 Mesh;
			constexpr int32 Segments = 64;
			const double Outer = State.WarningRadius, Inner = FMath::Max(0.,Outer-8.);
			for (int32 I=0;I<Segments;++I)
			{
				const double Angle = I*2.*UE_PI/Segments;
				for (double Radius : {Inner,Outer}) { Mesh.AppendVertex(FVector3d(FMath::Cos(Angle)*Radius,FMath::Sin(Angle)*Radius,0)); }
			}
			for (int32 I=0;I<Segments;++I)
			{
				const int32 A=I*2,B=(I+1)%Segments*2;
				Mesh.AppendTriangle(A,A+1,B); Mesh.AppendTriangle(A+1,B+1,B);
			}
			FinishNormals(Mesh); HintRing->SetMesh(MoveTemp(Mesh)); BuiltRingRadius = State.WarningRadius;
		}
		FVector Ground = State.EffectCenter;
		FHitResult Hit; FCollisionQueryParams Query(SCENE_QUERY_STAT(GeneratorHintGround),false,this);
		if (GetWorld() && GetWorld()->LineTraceSingleByObjectType(Hit,Ground+FVector(0,0,300),Ground-FVector(0,0,1000),FCollisionObjectQueryParams(ECC_WorldStatic),Query))
		{ Ground = Hit.ImpactPoint; }
		Ground.Z += 3;
		HintRing->SetWorldLocationAndRotation(Ground,FQuat::Identity); HintRing->SetWorldScale3D(FVector::OneVector);
	}
	const auto Displayed = GetDisplayedEffect();
	const TCHAR* Label = TEXT("WAITING");
	switch (State.Stage)
	{
	case EHALArenaGeneratorStage::Rolling: Label=TEXT("ROLL"); break;
	case EHALArenaGeneratorStage::Revealing: Label=TEXT("CHOSEN"); break;
	case EHALArenaGeneratorStage::Hint: Label=TEXT("WARNING"); break;
	case EHALArenaGeneratorStage::Delay: Label=TEXT("INCOMING"); break;
	case EHALArenaGeneratorStage::Active: Label=TEXT("ACTIVE"); break;
	case EHALArenaGeneratorStage::Finished: Label=TEXT("FINISHED"); break;
	case EHALArenaGeneratorStage::Disabled: Label=TEXT("DISABLED"); break;
	default: break;
	}
	const float Remaining = GetStageRemainingSeconds();
	StageText->SetText(FText::FromString(Remaining >= 0 ? FString::Printf(TEXT("%s\n%s\n%.1f"),Label,EffectName(Displayed),Remaining)
		: FString::Printf(TEXT("%s\n%s"),Label,EffectName(Displayed))));
	StageText->SetTextRenderColor(bWarning ? Settings.HintColor().ToFColor(true) : EffectColor(Displayed));
	if (bReady && (!bPresented || PresentedStage != State.Stage || PresentedCycle != State.Cycle))
	{
		bPresented=true; PresentedStage=State.Stage; PresentedCycle=State.Cycle;
		if (GetNetMode()!=NM_DedicatedServer) { OnGeneratorStageChanged(State.Stage,State.Effect,State.Cycle); }
	}
}

double AHALArenaEffectGenerator::ForecastPosition(const FHALArenaGeneratorConfig& Config, const FHALArenaGeneratorState& InState, double Age)
{
	const double Speed = Config.ForecastRollSpeed;
	if (InState.Stage == EHALArenaGeneratorStage::Rolling) { return FMath::Max(0.,Age)*Speed; }
	if (InState.Stage == EHALArenaGeneratorStage::Waiting || InState.Stage == EHALArenaGeneratorStage::Disabled || Config.EffectSlot(InState.Effect) == INDEX_NONE) { return 0; }
	// The reel only ever slows down: p = Start + D*(1-(1-s)^n) leaves the roll at exactly its speed when n = Tangent/D.
	// The stop is the last matching icon within Tangent/1.6 (n >= 1.6: steady braking that ends in a crisp click),
	// pushed a lap on when that would brake too hard and then crawl (n > 3.2). Reveals shorter than ~1.3 s at
	// 8 icons/s cannot fit a whole lap in that window and clamp n instead, at the cost of a small speed step.
	const double Start = FMath::Max(0.,double(InState.RolledSeconds))*Speed, Tangent = Speed*FMath::Max(0.f,Config.RevealSeconds);
	int64 Target = FMath::FloorToInt64(Start+Tangent/1.6+1e-6);
	Target -= ((Target-Config.EffectSlot(InState.Effect))%3+3)%3;
	while (double(Target)-Start < FMath::Max(.75,Tangent/3.2)) { Target += 3; }
	if (InState.Stage != EHALArenaGeneratorStage::Revealing || Config.RevealSeconds <= 0) { return double(Target); }
	const double Distance = double(Target)-Start, S = FMath::Clamp(Age/Config.RevealSeconds,0.,1.);
	return Start+Distance*(1.-FMath::Pow(1.-S,FMath::Clamp(Tangent/Distance,1.5,4.)));
}
float AHALArenaEffectGenerator::GetForecastPosition() const
{
	return float(ForecastPosition(Settings,State,ServerNow()-State.StartedAt));
}
float AHALArenaEffectGenerator::GetForecastCountdown() const
{
	const bool bHint = State.Stage == EHALArenaGeneratorStage::Hint;
	if (!bHint && State.Stage != EHALArenaGeneratorStage::Delay) { return -1; }
	const float Total = Settings.HintSeconds+Settings.SpawnDelaySeconds;
	return Total > 0 ? FMath::Clamp((GetStageRemainingSeconds()+(bHint ? Settings.SpawnDelaySeconds : 0))/Total,0.f,1.f) : 0;
}
FVector2D AHALArenaEffectGenerator::ForecastPanelSize() const
{
	// Row of three icons with a margin, plus room below for the countdown bar and the projection beam.
	const double Icon = FMath::Clamp(FMath::IsFinite(Settings.ForecastIconSize) ? Settings.ForecastIconSize : 220.f,10.f,2000.f);
	const double Gap = FMath::Clamp(FMath::IsFinite(Settings.ForecastSpacing) ? Settings.ForecastSpacing : 230.f,10.f,4000.f);
	return FVector2D(Gap*2+Icon*1.3,Icon*2.1);
}
void AHALArenaEffectGenerator::RefreshForecast()
{
	if (!bReady) { return; }
	const bool bForecastReady = Settings.CanShowForecast();
	const bool bShown = !bEnding && bForecastReady && !IsNetMode(NM_DedicatedServer)
		&& (State.Stage == EHALArenaGeneratorStage::Rolling || State.Stage == EHALArenaGeneratorStage::Revealing
			|| State.Stage == EHALArenaGeneratorStage::Hint || State.Stage == EHALArenaGeneratorStage::Delay);
	if (bShown && (!ForecastMID || ForecastMID->Parent != Settings.ForecastMaterial))
	{
		const FVector2D Size = ForecastPanelSize();
		ForecastMID = UMaterialInstanceDynamic::Create(Settings.ForecastMaterial,this);
		ForecastMID->SetVectorParameterValue(TEXT("PanelSize"),FLinearColor(Size.X,Size.Y,0,0));
		ForecastMID->SetScalarParameterValue(TEXT("IconSize"),Settings.ForecastIconSize);
		ForecastMID->SetScalarParameterValue(TEXT("Spacing"),Settings.ForecastSpacing);
		ForecastMID->SetScalarParameterValue(TEXT("SideScale"),Settings.ForecastSideScale);
		// Keep the existing material parameter names: these are reel slots, not gameplay effect IDs.
		if (Settings.IconAtSlot(0)) { ForecastMID->SetTextureParameterValue(TEXT("IconSlippery"),Settings.IconAtSlot(0)); }
		if (Settings.IconAtSlot(1)) { ForecastMID->SetTextureParameterValue(TEXT("IconBlackHole"),Settings.IconAtSlot(1)); }
		if (Settings.IconAtSlot(2)) { ForecastMID->SetTextureParameterValue(TEXT("IconElectric"),Settings.IconAtSlot(2)); }
		FMaterialSpriteElement Element; Element.Material = ForecastMID;
		// The engine sprite maps U (our row axis) to BaseSizeY and V to BaseSizeX; verified in PIE.
		Element.BaseSizeX = Size.Y*.5f; Element.BaseSizeY = Size.X*.5f;
		ForecastPanel->SetElements({Element});
	}
	// The debug text is the fallback only; a configured row replaces it in every stage.
	ForecastPanel->SetVisibility(bShown); StageText->SetVisibility(!bForecastReady && !bEnding);
	if (!bShown) { GetWorldTimerManager().ClearTimer(ForecastTimer); return; }
	UpdateForecast();
	if (!GetWorldTimerManager().IsTimerActive(ForecastTimer))
	{
		FTimerManagerTimerParameters Timer; Timer.bLoop = true; Timer.bMaxOncePerFrame = true;
		GetWorldTimerManager().SetTimer(ForecastTimer,this,&ThisClass::UpdateForecast,1.f/60,Timer);
	}
}
void AHALArenaEffectGenerator::UpdateForecast()
{
	if (!ForecastMID) { return; }
	// Wrapped so the shader keeps full float precision on long rolls; the three icons repeat exactly.
	ForecastMID->SetScalarParameterValue(TEXT("Position"),float(FMath::Fmod(double(GetForecastPosition()),3.)));
	const bool bLocked = State.Stage == EHALArenaGeneratorStage::Hint || State.Stage == EHALArenaGeneratorStage::Delay;
	ForecastMID->SetScalarParameterValue(TEXT("Lock"),bLocked ? 1.f : 0.f);
	ForecastMID->SetScalarParameterValue(TEXT("Progress"),GetForecastCountdown());
	ForecastMID->SetVectorParameterValue(TEXT("LockColor"),Settings.HintColor());
}

bool AHALArenaEffectGenerator::FindOccupants(float ExtraSpace, TArray<AActor*>* OutActors) const
{
	TArray<FOverlapResult> Hits;
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(HALPillarClearance),false,this);
	GetWorld()->OverlapMultiByObjectType(Hits,PillarBody->GetComponentLocation(),PillarBody->GetComponentQuat(),
		FCollisionObjectQueryParams::AllDynamicObjects,FCollisionShape::MakeBox(PillarBody->GetScaledBoxExtent()+FVector(ExtraSpace)),Query);
	for (const auto& Hit : Hits)
	{
		AActor* Actor = Hit.GetActor();
		if (!IsValid(Actor) || Hit.GetComponent()!=Actor->GetRootComponent()
			|| (!Actor->IsA<ATestVehiclePawn>() && !Actor->IsA<ABasicBallActor>())) { continue; }
		if (!OutActors) { return true; }
		OutActors->AddUnique(Actor);
	}
	return OutActors && !OutActors->IsEmpty();
}

void AHALArenaEffectGenerator::LaunchOnRise()
{
	TArray<AActor*> Occupants;
	if (!FindOccupants(0.f,&Occupants)) { return; }
	const auto Outward = [this](UPrimitiveComponent& Body)
	{
		const FVector Velocity = Body.GetPhysicsLinearVelocity();
		if (Velocity.SizeSquared2D() >= FMath::Square(Settings.RiseOutSpeed)) { return FVector::ZeroVector; }
		FVector Direction = (Body.GetComponentLocation()-PillarBody->GetComponentLocation()).GetSafeNormal2D();
		if (Direction.IsNearlyZero()) { Direction = Body.GetForwardVector().GetSafeNormal2D(); }
		if (Direction.IsNearlyZero()) { Direction = FVector::ForwardVector; }
		// Keep a moving car on its path instead of reversing it as it crosses the centre.
		if (Velocity.Size2D() > Settings.RiseOutSpeed*.5f && FVector::DotProduct(Velocity,Direction)<0.)
		{ Direction = Velocity.GetSafeNormal2D(); }
		return Direction * Settings.RiseOutSpeed;
	};

	// Visit balls first so a ball dropped in the second pass never receives an extra impulse.
	for (AActor* Actor : Occupants)
	{
		auto* Ball = Cast<ABasicBallActor>(Actor);
		if (!Ball || Ball->GetBallState()!=EBasicBallState::Free) { continue; }
		auto* Body = Cast<UPrimitiveComponent>(Ball->GetRootComponent());
		if (!Body || !Body->IsSimulatingPhysics()) { continue; }
		FVehicleImpactAction Lift;
		Lift.DeltaVelocity = Outward(*Body);
		Lift.bLimitOutwardSpeed = true;
		Lift.bMinimumUpwardSpeed = Settings.RiseUpSpeed>0.f;
		Lift.MinimumUpwardSpeed = Settings.RiseUpSpeed;
		Body->AddImpulse(Lift.ResolveLinearDelta(Body->GetPhysicsLinearVelocity()),NAME_None,true);
		Ball->ForceNetUpdate();
	}
	for (AActor* Actor : Occupants)
	{
		auto* Car = Cast<ATestVehiclePawn>(Actor);
		auto* Body = IsValid(Car) ? Cast<UPrimitiveComponent>(Car->GetRootComponent()) : nullptr;
		if (!Body || !Body->IsSimulatingPhysics()) { continue; }
		if (auto* Receiver = Car->FindComponentByClass<UHALImpactReceiverComponent>())
		{ Receiver->TryPillarLift(Outward(*Body),Settings.RiseUpSpeed); }
	}
}

void AHALArenaEffectGenerator::UpdatePillarCollision()
{
	// Only PillarBody blocks gameplay. Authored meshes and animation copies are visual only.
	TInlineComponentArray<UStaticMeshComponent*> Meshes; GetComponents(Meshes);
	bool bTwoMeshes = Meshes.Num()==2;
	for (auto* Mesh : Meshes)
	{
		bTwoMeshes &= Mesh->GetStaticMesh()!=nullptr;
		if (Mesh->IsSimulatingPhysics()) { Mesh->SetSimulatePhysics(false); }
		if (Mesh->GetCollisionEnabled()!=ECollisionEnabled::NoCollision) { Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
		if (Mesh->GetGenerateOverlapEvents()) { Mesh->SetGenerateOverlapEvents(false); }
	}
	bRetractable = (bTwoMeshes || MeshMotionSources.Num()==2) && Settings.bAnimateMeshes && Settings.MeshSinkDepth>0;
	const bool bSunk = bRetractable && State.Stage==EHALArenaGeneratorStage::Active;
	const bool bRising = bRetractable && State.Stage==EHALArenaGeneratorStage::Finished && GetStageRemainingSeconds()>0;
	bool bSolid = !bEnding && Settings.bSolidPillar && !bSunk && !bRising;
	if (HasAuthority())
	{
		// Only guard an OFF -> ON transition. A normal contact must never open an already solid pillar.
		double ClearAt=State.RiseClearAt;
		if (bSunk || !Settings.bSolidPillar) { ClearAt=-1.; }
		else if (!PillarBody->IsCollisionEnabled())
		{
			if (FindOccupants(Settings.RiseClearance)) { ClearAt=0.; }
			else if (ClearAt>=0.)
			{
				const double Now=ServerNow();
				if (ClearAt==0.) { ClearAt=Now+Settings.RiseClearSeconds; }
				if (Now>=ClearAt) { ClearAt=-1.; }
			}
			bSolid &= ClearAt<0.;
		}
		if (State.bPillarSolid!=bSolid || State.RiseClearAt!=ClearAt)
		{
			State.bPillarSolid=bSolid;
			State.RiseClearAt=ClearAt;
			ForceNetUpdate();
		}
	}
	else
	{
		// A predicted body may still be inside when the server's clear notification arrives.
		bSolid = bSolid && State.bPillarSolid && (PillarBody->IsCollisionEnabled() || !FindOccupants(Settings.RiseClearance));
	}
	const auto Mode=bSolid ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision;
	if (PillarBody->GetCollisionEnabled()!=Mode) { PillarBody->SetCollisionEnabled(Mode); }
}

void AHALArenaEffectGenerator::ClearPillarCollision()
{
	PillarBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AHALArenaEffectGenerator::InitializeMeshMotion()
{
	if (!Settings.bAnimateMeshes || IsNetMode(NM_DedicatedServer) || MeshMotionRoot) { return; }
	TInlineComponentArray<UStaticMeshComponent*> Meshes;
	GetComponents(Meshes);
	// A native placeholder has no authored meshes. Do not guess which decorations to move if more are added.
	if (Meshes.Num() != 2) { return; }
	for (const auto* Mesh : Meshes)
	{
		if (!Mesh->GetStaticMesh() || Mesh->IsSimulatingPhysics()) { return; }
	}
	MeshMotionRoot = NewObject<USceneComponent>(this,TEXT("MeshMotionRoot"),RF_Transient);
	MeshMotionRoot->SetupAttachment(RootComponent);
	MeshMotionRoot->SetMobility(EComponentMobility::Movable);
	MeshMotionRoot->RegisterComponent();
	for (auto* Source : Meshes)
	{
		FMeshMotionSource Saved;
		Saved.Source = Source; Saved.bVisible = Source->IsVisible();
		Saved.bHiddenInGame = Source->bHiddenInGame; Saved.bCastShadow = Source->CastShadow;
		MeshMotionSources.Add(Saved);
		// The component template preserves materials and render settings without editing the BP asset.
		auto* Visual = NewObject<UStaticMeshComponent>(this,Source->GetClass(),NAME_None,RF_Transient,Source);
		// Instance templates skip automatic ownership in UActorComponent::PostInitProperties.
		AddOwnedComponent(Visual);
		Visual->SetIsReplicated(false);
		Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Visual->SetGenerateOverlapEvents(false);
		Visual->SetSimulatePhysics(false);
		Visual->SetMobility(EComponentMobility::Movable);
		Visual->SetupAttachment(MeshMotionRoot);
		Visual->SetRelativeTransform(Source->GetComponentTransform().GetRelativeTransform(GetActorTransform()));
		Visual->RegisterComponent();
		Source->SetVisibility(false,false); Source->SetHiddenInGame(true,false); Source->SetCastShadow(false);
	}
}

float AHALArenaEffectGenerator::MeshMotionAlpha() const
{
	const double Age = FMath::Max(0.,ServerNow()-State.StartedAt);
	double Progress = 0;
	if (State.Stage == EHALArenaGeneratorStage::Active) { return 1.f; }
	// Stay below a protected or trapped occupant even if the next forecast has already begun.
	if (State.RiseClearAt==0.) { return 1.f; }
	if (Settings.bSolidPillar && !PillarBody->IsCollisionEnabled() && State.Stage != EHALArenaGeneratorStage::Finished
		&& State.RiseClearAt<0.) { return 1.f; }
	if (State.Stage == EHALArenaGeneratorStage::Finished)
	{ Progress = State.Duration > 0 ? 1.-FMath::Clamp(Age/State.Duration,0.,1.) : 0; }
	else if (State.Stage == EHALArenaGeneratorStage::Revealing || State.Stage == EHALArenaGeneratorStage::Hint || State.Stage == EHALArenaGeneratorStage::Delay)
	{
		const double Duration = double(Settings.RevealSeconds)+Settings.HintSeconds+Settings.SpawnDelaySeconds;
		const double Previous = State.Stage == EHALArenaGeneratorStage::Delay ? double(Settings.RevealSeconds)+Settings.HintSeconds
			: State.Stage == EHALArenaGeneratorStage::Hint ? Settings.RevealSeconds : 0;
		Progress = Duration > 0 ? FMath::Clamp((Previous+Age)/Duration,0.,1.) : 1;
	}
	// The clearance window doubles as the remaining visual rise. Never outrun the normal stage clock.
	if (State.RiseClearAt>0. && Settings.RiseClearSeconds>0.f)
	{
		Progress=FMath::Max(Progress,FMath::Clamp((State.RiseClearAt-ServerNow())/Settings.RiseClearSeconds,0.,1.));
	}
	return float(Progress*Progress*(3.-2.*Progress));
}

void AHALArenaEffectGenerator::UpdateMeshMotion()
{
	if (!MeshMotionRoot) { return; }
	const float Alpha = MeshMotionAlpha();
	const FQuat Rotation(FVector::UpVector,FMath::DegreesToRadians(Settings.MeshRotationDegrees*Alpha));
	MeshMotionRoot->SetWorldLocationAndRotation(GetActorLocation()-FVector(0,0,Settings.MeshSinkDepth*Alpha),Rotation*GetActorQuat());
	MeshMotionRoot->SetWorldScale3D(GetActorScale3D());
}

void AHALArenaEffectGenerator::RefreshMeshMotion()
{
	if (!bReady) { return; }
	// Instance components can arrive after BeginPlay (for example on a late network replica).
	if (!MeshMotionRoot) { InitializeMeshMotion(); }
	if (!MeshMotionRoot) { return; }
	UpdateMeshMotion();
	const bool bMoving = State.RiseClearAt>0. || State.Stage == EHALArenaGeneratorStage::Revealing || State.Stage == EHALArenaGeneratorStage::Hint
		|| State.Stage == EHALArenaGeneratorStage::Delay || State.Stage == EHALArenaGeneratorStage::Finished;
	if (bMoving && !GetWorldTimerManager().IsTimerActive(MeshMotionTimer))
	{
		FTimerManagerTimerParameters Timer; Timer.bLoop = true; Timer.bMaxOncePerFrame = true;
		GetWorldTimerManager().SetTimer(MeshMotionTimer,this,&ThisClass::UpdateMeshMotion,1.f/60,Timer);
	}
	else if (!bMoving) { GetWorldTimerManager().ClearTimer(MeshMotionTimer); }
}

void AHALArenaEffectGenerator::ClearMeshMotion()
{
	GetWorldTimerManager().ClearTimer(MeshMotionTimer);
	if (MeshMotionRoot)
	{
		TArray<USceneComponent*> Copies; MeshMotionRoot->GetChildrenComponents(false,Copies);
		for (auto* Copy : Copies) { Copy->DestroyComponent(); }
		MeshMotionRoot->DestroyComponent(); MeshMotionRoot = nullptr;
	}
	for (const auto& Saved : MeshMotionSources)
	{
		if (auto* Source = Saved.Source.Get())
		{ Source->SetVisibility(Saved.bVisible,false); Source->SetHiddenInGame(Saved.bHiddenInGame,false); Source->SetCastShadow(Saved.bCastShadow); }
	}
	MeshMotionSources.Reset();
}

void AHALArenaEffectGenerator::OnRep_Settings() { RefreshGeometry(); RefreshPresentation(); }
void AHALArenaEffectGenerator::OnRep_State() { RefreshPresentation(); }
void AHALArenaEffectGenerator::EndPlay(const EEndPlayReason::Type Reason)
{
	if (const auto* Match = GetWorld()->GetGameState<AHALMatchGameState>()) { Match->GetRoom()->OnFeverChanged.RemoveAll(this); }
	bEnding=true; GetWorldTimerManager().ClearTimer(UpdateTimer); RemoveEffect();
	ClearMeshMotion(); GetWorldTimerManager().ClearTimer(ForecastTimer); ForecastPanel->SetVisibility(false);
	ClearPillarCollision();
	HintRing->SetVisibility(false); StageText->SetVisibility(false);
	Super::EndPlay(Reason);
}
void AHALArenaEffectGenerator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AHALArenaEffectGenerator,Settings); DOREPLIFETIME(AHALArenaEffectGenerator,State);
}
