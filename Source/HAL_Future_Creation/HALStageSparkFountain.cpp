#include "HALStageSparkFountain.h"
#include "HALMatchAudio.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "UDynamicMesh.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALFireworks, Log, All);

namespace
{
	constexpr double FeverPairDelay = .42;
	constexpr double InfieldFeverDelay = .20;
	constexpr float MaxSparkLife = 1.25f;
	constexpr float EliminationDurationScale = .70f;

	double FeverOffset(const AHALStageSparkFountain& Point)
	{
		return Point.Pair * FeverPairDelay + (Point.bInfield ? InfieldFeverDelay : 0.);
	}
}

AHALStageSparkFountain::AHALStageSparkFountain()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	Jet = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("SparkJet"));
	SetRootComponent(Jet);
	Jet->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Jet->SetGenerateOverlapEvents(false);
	Jet->SetCastShadow(false);
	Jet->SetCanEverAffectNavigation(false);
	Nozzle = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Nozzle"));
	Nozzle->SetupAttachment(Jet);
	Nozzle->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Nozzle->SetGenerateOverlapEvents(false);
	Nozzle->SetCanEverAffectNavigation(false);
}

void AHALStageSparkFountain::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	Nozzle->SetStaticMesh(bInfield ? NozzleMesh.Get() : nullptr);
}

#if !UE_BUILD_SHIPPING
AHALStageSparkFountain* AHALStageSparkFountain::NearestInfield(UWorld* World, const FVector& Location)
{
	if (!World) { return nullptr; }
	AHALStageSparkFountain* Best = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	for (TActorIterator<AHALStageSparkFountain> It(World); It; ++It)
	{
		if (!It->bInfield || It->bPreviewOnly) { continue; }
		const double Distance = FVector::DistSquared2D(It->GetActorLocation(), Location);
		if (Distance < BestDistance || (Distance == BestDistance && Best && It->GetFName().LexicalLess(Best->GetFName())))
		{
			Best = *It;
			BestDistance = Distance;
		}
	}
	return Best;
}
#endif

void AHALStageSparkFountain::Celebrate(UWorld* World, double ServerStart, ECue Cue)
{
	if (!World || World->GetNetMode() == NM_DedicatedServer || ServerStart < 0.) { return; }
	for (TActorIterator<AHALStageSparkFountain> It(World); It; ++It)
	{
		if (It->bPreviewOnly || (Cue == ECue::Kickoff && It->bInfield) || (Cue == ECue::Elimination && !It->bInfield)) { continue; }
		It->Schedule(ServerStart, Cue);
	}
}

float AHALStageSparkFountain::EmissionSeconds() const
{
	return ActiveCue == ECue::Elimination ? JetSeconds * EliminationDurationScale : JetSeconds;
}

void AHALStageSparkFountain::Schedule(double ServerStart, ECue Cue)
{
	const double StartAt = ServerStart + (Cue == ECue::Fever ? FeverOffset(*this) : 0.);
	const float Duration = Cue == ECue::Elimination ? EliminationDurationScale * JetSeconds : JetSeconds;
	// A delayed knockout RPC may arrive after a more recent replicated Fever transition.
	if (ServerStart < 0. || ServerStart < Start || UHALMatchAudio::Clock(GetWorld()) - StartAt > Duration + MaxSparkLife
		|| (Start == ServerStart && (ActiveCue == Cue || ActiveCue == ECue::Fever))) { return; }
	Start = ServerStart;
	ActiveCue = Cue;
	bLaunched = false;
	bCrackled = false;
	Jet->SetMaterial(0, SparkMaterial);
	if (bInfield) { PrepareInfieldStreaks(); }
	// A rescheduled volley can have a future start while the previous mesh is still visible.
	if (Jet->GetDynamicMesh()->GetTriangleCount() > 0) { Jet->SetMesh(UE::Geometry::FDynamicMesh3()); }
	SetActorTickEnabled(true);
	UE_LOG(LogHALFireworks, Verbose, TEXT("%s %s at %.3f"), *GetName(),
		Cue == ECue::Fever ? TEXT("Fever") : Cue == ECue::Elimination ? TEXT("KO") : TEXT("Opening"), StartAt);
}

void AHALStageSparkFountain::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Age=UHALMatchAudio::Clock(GetWorld())-Start-(ActiveCue == ECue::Fever ? FeverOffset(*this) : 0.);
	if (Age<0) { return; }
	const bool bFeverShow = ActiveCue == ECue::Fever;
	const float Gain = bInfield && bFeverShow ? .64f : 1.f;
	if (!bLaunched)
	{
		bLaunched=true;
		if (Age<.45f) { HALSound::At(this,EHALMatchSound::FireworkLaunch,GetActorLocation(),Gain * (bFeverShow ? .92f : .72f)); }
	}
	if (!bCrackled && Age>=.23f)
	{
		bCrackled=true;
		if (Age<EmissionSeconds()) { HALSound::At(this,EHALMatchSound::FireworkCrackle,GetActorLocation(),Gain * (bFeverShow ? .85f : .65f)); }
	}
	if (bInfield) { DrawInfieldJet(Age); }
	else { DrawJet(Age); }
	if (Age>EmissionSeconds()+MaxSparkLife) { SetActorTickEnabled(false); }
}

void AHALStageSparkFountain::DrawJet(float Age)
{
	UE::Geometry::FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	auto* Colors=Mesh.Attributes()->PrimaryColors();
	FRandomStream Pattern(PatternSeed+(ActiveCue == ECue::Fever ? 101 : 0));
	const FVector Axis=FRotator(Elevation,0,0).Vector();
	for (int32 I=0; I<220; ++I)
	{
		const float Born=Pattern.FRandRange(0,JetSeconds);
		const float End=Pattern.FRandRange(.42f,1.14f);
		const FVector Velocity=Axis*SparkSpeed*Pattern.FRandRange(.66f,1.08f)
			+FVector(0,Pattern.FRandRange(-105.f,105.f),Pattern.FRandRange(-115.f,115.f));
		const float Width=Pattern.FRandRange(1.8f,4.7f);
		const float Trail=Pattern.FRandRange(.016f,.045f);
		const float Gold=Pattern.FRandRange(.40f,.86f);
		const float T=Age-Born;
		if (T<0 || T>=End) { continue; }
		auto Position=[&](float Time) { return Velocity*Time+FVector(0,0,-470.f*Time*Time); };
		const FVector Head=Position(T), Tail=Position(FMath::Max(0.f,T-Trail));
		const FVector Side(0,Width,0);
		const float Fade=1.f-FMath::SmoothStep(.55f,1.f,T/End);
		const int32 A=Mesh.AppendVertex(Head+Side), B=Mesh.AppendVertex(Head-Side), C=Mesh.AppendVertex(Tail);
		const int32 Face=Mesh.AppendTriangle(A,B,C);
		const FVector4f Hot(1.f,Gold+.09f,.26f,Fade), Tip(1.f,.29f,.045f,Fade*.32f);
		const int32 CA=Colors->AppendElement(Hot), CB=Colors->AppendElement(Hot), CC=Colors->AppendElement(Tip);
		Colors->SetTriangle(Face,UE::Geometry::FIndex3i(CA,CB,CC));
	}
	Jet->SetMesh(MoveTemp(Mesh));
}

void AHALStageSparkFountain::PrepareInfieldStreaks()
{
	FRandomStream Random(PatternSeed + (ActiveCue == ECue::Fever ? 101 : 0));
	constexpr float SlotHalfWidth = 26.f;
	const float Duration = EmissionSeconds();
	const int32 Count = FMath::Clamp(InfieldStreakCount, 32, 800);
	Streaks.Reset(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		auto& Spark = Streaks.AddDefaulted_GetRef();
		const bool bCore = Index % 4 == 0;
		const bool bEmber = Index % 4 == 1;
		const float Spread = bCore ? 5.f : bEmber ? 20.f : 15.f;
		const FRotator Direction(Elevation + Random.FRandRange(-Spread, Spread),
			Random.FRandRange(-Spread * 1.5f, Spread * 1.5f), 0.);
		Spark.Origin = FVector(Random.FRandRange(-4.f, 4.f), Random.FRandRange(-SlotHalfWidth, SlotHalfWidth), 6.f);
		Spark.Velocity = Direction.Vector() * SparkSpeed * Random.FRandRange(bEmber ? .86f : .75f, bEmber ? 1.20f : 1.14f);
		// Spread births over the whole volley, including the very first frame.
		Spark.Birth = (Index + Random.FRand()) * Duration / Count;
		Spark.Life = bCore ? Random.FRandRange(.22f, .49f) : Random.FRandRange(.58f, 1.03f);
		Spark.Width = bEmber ? Random.FRandRange(3.6f, 6.4f) : Random.FRandRange(1.7f, bCore ? 5.1f : 3.9f);
		Spark.Trail = bEmber ? Random.FRandRange(.021f, .052f) : Random.FRandRange(.075f, .16f);
		const float Gold = Random.FRandRange(.32f, .62f);
		Spark.Color = bCore ? FLinearColor(1.f, .88f, .57f) : FLinearColor(1.f, Gold, bEmber ? .065f : .19f);
	}
}

void AHALStageSparkFountain::DrawInfieldJet(float Age)
{
	using namespace UE::Geometry;
	FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	auto* Colors = Mesh.Attributes()->PrimaryColors();
	const auto* PC = GetWorld()->GetFirstLocalPlayerFromController();
	const auto* Camera = PC && PC->PlayerController ? PC->PlayerController->PlayerCameraManager.Get() : nullptr;
	const FVector Eye = Camera ? GetActorTransform().InverseTransformPosition(Camera->GetCameraLocation()) : FVector(0., 0., 5000.);

	for (const FStreak& Spark : Streaks)
	{
		const float T = Age - Spark.Birth;
		if (T <= 0.f || T >= Spark.Life) { continue; }
		auto Position = [&Spark](float Time)
		{
			return Spark.Origin + Spark.Velocity * Time - FVector(0., 0., 515. * Time * Time);
		};
		const FVector Head = Position(T);
		const FVector Tail = Position(FMath::Max(0.f, T - Spark.Trail));
		const FVector Axis = Head - Tail;
		const FVector Side = FVector::CrossProduct(Axis, Eye - Head).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector) * Spark.Width;
		const FVector Shoulder = Head - Axis * .22;
		const int32 A = Mesh.AppendVertex(Head), B = Mesh.AppendVertex(Shoulder + Side);
		const int32 C = Mesh.AppendVertex(Tail), D = Mesh.AppendVertex(Shoulder - Side);
		const float Fade = 1.f - FMath::SmoothStep(.48f, 1.f, T / Spark.Life);
		const FVector4f Gold(Spark.Color.R, Spark.Color.G, Spark.Color.B, Fade);
		const int32 CA = Colors->AppendElement(Gold), CB = Colors->AppendElement(Gold);
		const int32 CC = Colors->AppendElement(FVector4f(1.f, .29f, .045f, .04f * Fade));
		const int32 CD = Colors->AppendElement(Gold);
		Colors->SetTriangle(Mesh.AppendTriangle(A,B,D), FIndex3i(CA,CB,CD));
		Colors->SetTriangle(Mesh.AppendTriangle(B,C,D), FIndex3i(CB,CC,CD));
	}
	Jet->SetMesh(MoveTemp(Mesh));
}

#if !UE_BUILD_SHIPPING
namespace
{
	FAutoConsoleCommandWithWorldAndArgs FireworksPreview(TEXT("hal.Fireworks"),
		TEXT("hal.Fireworks [here|ko|fever]. Local visual/audio preview in the match arena. Default: beside the camera focus."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&AHALStageSparkFountain::Preview));
}

void AHALStageSparkFountain::Preview(const TArray<FString>& Args, UWorld* World)
{
	if (!World || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer) { return; }
	const FString Mode = Args.IsEmpty() ? TEXT("here") : Args[0].ToLower();
	if (Args.Num() > 1 || (Mode != TEXT("here") && Mode != TEXT("ko") && Mode != TEXT("fever")))
	{
		UE_LOG(LogHALFireworks, Display, TEXT("Usage: hal.Fireworks [here|ko|fever]"));
		return;
	}
	auto* Local = World->GetFirstLocalPlayerFromController();
	auto* Camera = Local && Local->PlayerController ? Local->PlayerController->PlayerCameraManager.Get() : nullptr;
	if (!Camera) { return; }
	const FVector Eye = Camera->GetCameraLocation();
	const FRotator View = Camera->GetCameraRotation();
	FVector Focus = Camera->GetViewTarget() ? Camera->GetViewTarget()->GetActorLocation() : Eye;
	auto* Point = NearestInfield(World, Focus);
	if (!Point)
	{
		UE_LOG(LogHALFireworks, Display, TEXT("No infield fountains in this level. Open MVPB_Match to preview the show."));
		return;
	}
	const double Now = UHALMatchAudio::Clock(World);
	if (Mode == TEXT("fever")) { Celebrate(World, Now, ECue::Fever); }
	else if (Mode == TEXT("ko")) { Celebrate(World, Now, ECue::Elimination); }
	else
	{
		const FVector Aim = View.Vector();
		if (Aim.Z < -.1) { Focus = Eye + Aim * ((Point->GetActorLocation().Z - Eye.Z) / Aim.Z); }
		FVector Right = View.RotateVector(FVector::RightVector).GetSafeNormal2D();
		const FVector UpScreen = FVector::CrossProduct(Right, FVector::UpVector);
		FVector Position = Focus - Right * 480. - UpScreen * 320.;
		Position.Z = Point->GetActorLocation().Z;
		const FRotator Rotation = (UpScreen + Right * .25).Rotation();
		AHALStageSparkFountain* PreviewPoint = nullptr;
		for (TActorIterator<AHALStageSparkFountain> It(World); It; ++It)
		{
			if (It->bPreviewOnly) { PreviewPoint = *It; break; }
		}
		if (!PreviewPoint)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			PreviewPoint = World->SpawnActor<AHALStageSparkFountain>(Position, Rotation, Params);
			if (!PreviewPoint) { return; }
			PreviewPoint->bPreviewOnly = true;
			PreviewPoint->bInfield = true;
		}
		PreviewPoint->SetActorLocationAndRotation(Position, Rotation);
		PreviewPoint->Nozzle->SetStaticMesh(Point->NozzleMesh);
		PreviewPoint->SparkMaterial = Point->SparkMaterial;
		PreviewPoint->PatternSeed = Point->PatternSeed;
		PreviewPoint->JetSeconds = Point->JetSeconds;
		PreviewPoint->Elevation = Point->Elevation;
		PreviewPoint->SparkSpeed = Point->SparkSpeed;
		PreviewPoint->InfieldStreakCount = Point->InfieldStreakCount;
		PreviewPoint->Schedule(Now, ECue::Elimination);
		PreviewPoint->SetLifeSpan(PreviewPoint->EmissionSeconds() + MaxSparkLife + .1f);
	}
	UE_LOG(LogHALFireworks, Display, TEXT("Local fireworks preview: %s"), *Mode);
}
#endif
