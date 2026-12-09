#include "HALVehicleRecall.h"
#include "ArcadeVehicleMovementComponent.h"
#include "HALMatchGameState.h"
#include "HALPlayerController.h"
#include "HALPlayerState.h"
#include "HALVehiclePresentationComponent.h"
#include "TestVehiclePawn.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALVehicleRecall, Log, All);

namespace
{
	using namespace UE::Geometry;
	// Normalised body X. Start outside the tail and finish past every nose material slot.
	constexpr float SweepStart = -1.24f;
	constexpr float SweepEnd = 1.04f;
	const FVector4f TileWhite(.86f, .94f, 1.f, 1.f);

	float SweepBow(float Cut)
	{
		const float T = FMath::Clamp((Cut - SweepStart) / (SweepEnd - SweepStart), 0.f, 1.f);
		// A gradual bend keeps the cut moving forward even at the outermost corners.
		return .36f * 4.f * T * (1.f - T);
	}

	// Centre of the arc leads its shoulders. MF_VehicleRecallSweep uses the same Y/Z profile.
	double CutAtSection(float Cut, double Y, double Z)
	{
		return Cut - SweepBow(Cut) * (FMath::Min(1., Y * Y) + .15 * FMath::Min(1., Z * Z));
	}

	double SectionRadius(double X)
	{
		return 1. - .39 * FMath::SmoothStep(.48, 1., FMath::Abs(X));
	}

	void AddLightQuad(FDynamicMesh3& Mesh, const FVector& A, const FVector& B, const FVector& C,
		const FVector& D, const FVector4f& Leading, const FVector4f& Trailing, bool bTile = false)
	{
		auto* Colors = Mesh.Attributes()->PrimaryColors();
		const int32 VA = Mesh.AppendVertex(A), VB = Mesh.AppendVertex(B);
		const int32 VC = Mesh.AppendVertex(C), VD = Mesh.AppendVertex(D);
		const int32 CA = Colors->AppendElement(Leading), CB = Colors->AppendElement(Leading);
		const int32 CC = Colors->AppendElement(Trailing), CD = Colors->AppendElement(Trailing);
		const int32 T0 = Mesh.AppendTriangle(VA, VB, VC), T1 = Mesh.AppendTriangle(VA, VC, VD);
		Colors->SetTriangle(T0, FIndex3i(CA, CB, CC));
		Colors->SetTriangle(T1, FIndex3i(CA, CC, CD));
		auto* UV = Mesh.Attributes()->PrimaryUV();
		const FVector2f Solid(.5f, .5f);
		const int32 UA = UV->AppendElement(bTile ? FVector2f(0, 0) : Solid);
		const int32 UB = UV->AppendElement(bTile ? FVector2f(1, 0) : Solid);
		const int32 UC = UV->AppendElement(bTile ? FVector2f(1, 1) : Solid);
		const int32 UD = UV->AppendElement(bTile ? FVector2f(0, 1) : Solid);
		UV->SetTriangle(T0, FIndex3i(UA, UB, UC));
		UV->SetTriangle(T1, FIndex3i(UA, UC, UD));
	}

	void DrawScanBand(FDynamicMesh3& Mesh, const FBox& Bounds, float Cut, const FVector& LocalEye)
	{
		const float Alpha = FMath::SmoothStep(-1.12f, -.89f, Cut) * (1.f - FMath::SmoothStep(.90f, SweepEnd, Cut));
		if (Alpha <= 0.f) { return; }
		const FVector Extent = Bounds.GetExtent();
		const double Radius = SectionRadius(Cut) * 1.07;
		const FVector Width = FVector::ForwardVector * FMath::Clamp(Extent.X * .064, 4., 14.);
		const FVector4f Ice(.20f, .72f, 1.f, .78f * Alpha), White(.93f, .98f, 1.f, Alpha);
		const FVector4f Fade(.32f, .74f, 1.f, 0.f);
		// Only the near half bridges gaps between body parts. The far half would show through the erased shell.
		const FVector Direction = LocalEye - Bounds.GetCenter();
		const double Facing = FMath::Atan2(Direction.Z / FMath::Max(1., Extent.Z), Direction.Y / FMath::Max(1., Extent.Y));
		constexpr int32 Segments = 28;
		const auto SectionPoint = [&](double Angle)
		{
			const double Y = Radius * FMath::Cos(Angle), Z = Radius * FMath::Sin(Angle);
			return Bounds.GetCenter() + Extent * FVector(CutAtSection(Cut, Y, Z), Y, Z);
		};
		FVector Last = SectionPoint(Facing - UE_HALF_PI);
		for (int32 I = 1; I <= Segments; ++I)
		{
			const FVector Next = SectionPoint(Facing + UE_PI * (double(I) / Segments - .5));
			AddLightQuad(Mesh, Last + Width, Next + Width, Next, Last, Ice, White);
			AddLightQuad(Mesh, Last, Next, Next - Width * .7, Last - Width * .7, White, Fade);
			Last = Next;
		}
	}
}

FTransform FHALVehicleRecallCue::PoseAt(float Age) const
{
	const double T = FMath::Clamp(Age, 0.f, Lead + Duration);
	FTransform Result = Body;
	const double Spin = AngularRadians.Size();
	if (Spin > UE_SMALL_NUMBER)
	{ Result.SetRotation((FQuat(AngularRadians / Spin, Spin * T) * Body.GetRotation()).GetNormalized()); }
	Result.AddToTranslation(FVector(Velocity) * T + FVector::UpVector * (.5 * GravityZ * T * T));
	if (bHasFloor)
	{
		const double Floor = FMath::Min(double(FloorZ), Bounds.TransformBy(Body).Min.Z);
		Result.AddToTranslation(FVector::UpVector * FMath::Max(0., Floor - Bounds.TransformBy(Result).Min.Z));
	}
	return Result;
}

bool AHALVehicleRecall::Capture(ATestVehiclePawn& Pawn, const UHALVehicleRecallStyle& Style, FHALVehicleRecallCue& Out)
{
	const auto* Presentation = Pawn.FindComponentByClass<UHALVehiclePresentationComponent>();
	const auto* Movement = Pawn.FindComponentByClass<UArcadeVehicleMovementComponent>();
	if (!Presentation || !Movement) { return false; }
	FHALVehicleFXTargetSnapshot Snapshot;
	Presentation->CaptureStatusFXTargets(Snapshot);
	if (Snapshot.Targets.IsEmpty() || !Snapshot.VehicleBounds.IsValid) { return false; }
	Out.Body = Snapshot.VehicleToWorld;
	Out.Bounds = Snapshot.VehicleBounds;
	FVector V, W;
	Movement->GetEliminationVelocity(V,W);
	Out.Velocity = V;
	Out.AngularRadians = W;
	Out.GravityZ = Pawn.GetWorld()->GetGravityZ();
	const FVector Origin = Out.Body.GetLocation();
	FHitResult Hit;
	if (Pawn.GetWorld()->LineTraceSingleByObjectType(Hit, Origin, Origin - FVector(0,0,3000), FCollisionObjectQueryParams(ECC_WorldStatic),
		FCollisionQueryParams(SCENE_QUERY_STAT(HALVehicleRecallFloor), false, &Pawn)) && Hit.ImpactNormal.Z > .55f)
	{
		Out.bHasFloor = true;
		Out.FloorZ = Hit.ImpactPoint.Z;
	}
	const bool bNearFloor = Out.bHasFloor && Out.Bounds.TransformBy(Out.Body).Min.Z <= Out.FloorZ + 22.;
	Out.Lead = bNearFloor ? FMath::Clamp(Style.ImpactLead, 0.f, .3f) : 0.f;
	Out.Duration = FMath::Clamp(Style.ScanSeconds, .15f, 1.f);
	Out.FragmentSeconds = FMath::Clamp(Style.FragmentSeconds, .08f, .35f);
	for (const auto& Target : Snapshot.Targets)
	{
		auto* Mesh = Target.Mesh.Get();
		if (!Mesh) { continue; }
		auto& Part = Out.Parts.AddDefaulted_GetRef();
		Part.Relative = Target.MeshToWorld.GetRelativeTransform(Out.Body);
		if (auto* Skinned = Cast<USkeletalMeshComponent>(Mesh))
		{
			Part.Skeletal = Skinned->GetSkeletalMeshAsset();
			Part.BonePose = Skinned->GetBoneSpaceTransforms();
		}
		else { Part.Static = Cast<UStaticMesh>(Target.MeshAsset.Get()); }
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			auto* Source = Mesh->GetMaterial(Slot);
			// Dynamic instances are local objects. Send the stable livery asset across the network.
			while (auto* Dynamic = Cast<UMaterialInstanceDynamic>(Source)) { Source = Dynamic->Parent; }
			Part.Materials.Add(Source);
		}
	}
	return !Out.Parts.IsEmpty();
}

AHALVehicleRecall::AHALVehicleRecall()
{
	PrimaryActorTick.bCanEverTick = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Pose")));
	ScanFX = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("ScanFX"));
	ScanFX->SetupAttachment(RootComponent);
	ScanFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	ScanFX->SetGenerateOverlapEvents(false);
	ScanFX->SetCanEverAffectNavigation(false);
	ScanFX->SetCastShadow(false);
	SetActorEnableCollision(false);
}

void FHALVehicleRecallCue::SetFinalContact(const FHALFinalContact& Contact, const UHALVehicleRecallStyle& Style)
{
	StartTime = Contact.Time;
	Body = Contact.Body;
	SlowSeconds = FMath::Clamp(Style.FinalHitSeconds, 0.f, .6f);
	PlaybackRate = FMath::Clamp(Style.FinalHitPlaybackRate, .1f, 1.f);
	Lead = FMath::Max(Lead, SlowSeconds * PlaybackRate);
	ContactPoint = Contact.Point;
	ContactNormal = Contact.Normal;
}

AHALVehicleRecall* AHALVehicleRecall::SpawnVisual(UWorld& World, const FHALVehicleRecallCue& Cue, const UHALVehicleRecallStyle& Style)
{
	const auto* State = World.GetGameState<AHALMatchGameState>();
	if (!State || !Style.FallbackSurface || Cue.Parts.IsEmpty()) { return nullptr; }
	const float Age = Cue.VisualAge(FMath::Max(0., State->GetServerWorldTimeSeconds() - Cue.StartTime));
	if (Age >= Cue.Lead + Cue.Duration + Cue.FragmentSeconds) { return nullptr; }
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Recall = World.SpawnActor<AHALVehicleRecall>(StaticClass(), Cue.Body, Params);
	if (!Recall) { return nullptr; }
	Recall->Data = Cue;
	Recall->BuildParts(Style);
	Recall->PrepareFragments(Style);
	Recall->DrawAt(Age);
	return Recall;
}

AHALVehicleRecall* AHALVehicleRecall::Play(UWorld& World, const FHALVehicleRecallCue& Cue, const UHALVehicleRecallStyle& Style)
{
	auto* Recall = SpawnVisual(World, Cue, Style);
	if (!Recall) { return nullptr; }
	const auto* State = World.GetGameState<AHALMatchGameState>();
	if (Cue.SlowSeconds>0.f)
	{
		for (auto It=World.GetPlayerControllerIterator(); It; ++It)
		{ if (auto* PC=Cast<AHALPlayerController>(It->Get()); PC && PC->IsLocalController()) { PC->FrameFinalContact(Cue); } }
	}
	for (APlayerState* Member : State->PlayerArray)
	{
		auto* PS = Cast<AHALPlayerState>(Member);
		if (!PS || PS->GetRoomData().PlayerKey != Cue.Driver) { continue; }
		if (auto* PC = Cast<AHALPlayerController>(PS->GetPlayerController()); PC && PC->IsLocalController())
		{ PC->BeginEliminationView(Cue); }
		if (auto* Original = PS->GetPawn()) { Original->SetActorHiddenInGame(true); }
		break;
	}
	UE_LOG(LogHALVehicleRecall, Verbose, TEXT("Scan round=%lld driver=%s age=%.3f lead=%.3f pose=%s v=%s parts=%d"),
		Cue.Round, *Cue.Driver.ToString(), Cue.VisualAge(State->GetServerWorldTimeSeconds() - Cue.StartTime), Cue.Lead, *Cue.Body.Rotator().ToCompactString(), *Cue.Velocity.ToCompactString(), Recall->Meshes.Num());
	return Recall;
}

void AHALVehicleRecall::BuildParts(const UHALVehicleRecallStyle& Style)
{
	ScanFX->SetMaterial(0, Style.GlintMaterial);
	for (const auto& Part : Data.Parts)
	{
		UMeshComponent* Mesh = nullptr;
		UPoseableMeshComponent* Pose = nullptr;
		if (Part.Skeletal)
		{
			Pose = NewObject<UPoseableMeshComponent>(this);
			Pose->SetSkinnedAssetAndUpdate(Part.Skeletal);
			Mesh = Pose;
		}
		else if (Part.Static)
		{
			auto* Static = NewObject<UStaticMeshComponent>(this);
			Static->SetStaticMesh(Part.Static);
			Mesh = Static;
		}
		if (!Mesh) { continue; }
		Mesh->SetupAttachment(RootComponent);
		Mesh->SetRelativeTransform(Part.Relative);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		for (int32 Slot=0; Slot<Part.Materials.Num(); ++Slot)
		{
			const auto* Variant = Style.Surfaces.Find(TSoftObjectPtr<UMaterialInterface>(Part.Materials[Slot].Get()));
			Mesh->SetMaterial(Slot, Variant && *Variant ? Variant->Get() : Style.FallbackSurface.Get());
		}
		Mesh->RegisterComponent();
		if (Pose && !Part.BonePose.IsEmpty() && Pose->BoneSpaceTransforms.Num() == Part.BonePose.Num())
		{
			Pose->BoneSpaceTransforms = Part.BonePose;
			Pose->MarkRefreshTransformDirty();
			Pose->RefreshBoneTransforms();
		}
		Meshes.Add(Mesh);
	}
}

void AHALVehicleRecall::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const auto* State = GetWorld()->GetGameState<AHALMatchGameState>();
	if (!State || State->GetServerWorldTimeSeconds() >= Data.EndTime()) { Destroy(); return; }
	DrawAt(Data.VisualAge(FMath::Max(0., State->GetServerWorldTimeSeconds() - Data.StartTime)));
}

void AHALVehicleRecall::PrepareFragments(const UHALVehicleRecallStyle& Style)
{
	const FVector Center = Data.Bounds.GetCenter();
	const FVector Extent = Data.Bounds.GetExtent();
	const float Length = FMath::Clamp(Style.FragmentLengthRatio, .05f, .25f);
	const float Travel = FMath::Clamp(Style.FragmentTravelRatio, .05f, .65f);
	FRandomStream Pattern(HashCombine(GetTypeHash(Data.Driver), GetTypeHash(Data.Round)));
	constexpr int32 Rows = 9, Lanes = 3;
	Fragments.Reset(Rows * Lanes);
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		for (int32 Lane = 0; Lane < Lanes; ++Lane)
		{
			const float Cut = FMath::Lerp(-.96f, .98f, (Row + .5f) / Rows) + Pattern.FRandRange(-.022f, .022f);
			const double Side = (Lane - 1) * .65 + Pattern.FRandRange(-.10f, .10f);
			const double Height = (Row + Lane) % 4 == 0 ? -.64 : .70;
			const double Section = SectionRadius(Cut);
			const double Y = Side * Section, Z = Height * Section * FMath::Sqrt(1. - Side * Side);
			const FVector Local = Center + Extent * FVector(CutAtSection(Cut, Y, Z), Y, Z);
			auto& Piece = Fragments.AddDefaulted_GetRef();
			Piece.Born = Data.Lead + Data.Duration * (Cut - SweepStart) / (SweepEnd - SweepStart);
			const FTransform AtBirth = Data.PoseAt(Piece.Born);
			Piece.Origin = AtBirth.TransformPosition(Local);
			// Sample the moving point, including floor contact and angular velocity. A detached tile
			// can then be reconstructed at any server age without ticking or networking individual tiles.
			constexpr float Step = .002f;
			Piece.Velocity = (Piece.Origin - Data.PoseAt(Piece.Born - Step).TransformPosition(Local)) / Step;
			Piece.Drift = AtBirth.TransformVector(Extent * FVector(-2. * Travel * Pattern.FRandRange(.8f, 1.2f),
				Side * .31, Pattern.FRandRange(.12f, .32f)));
			const FQuat Direction = AtBirth.GetRotation() *
				FQuat(FVector::UpVector, FMath::DegreesToRadians(Pattern.FRandRange(-13.f, 13.f)));
			Piece.LengthAxis = Direction.GetAxisX();
			Piece.WidthAxis = Direction.GetAxisY();
			Piece.HalfLength = AtBirth.GetScaledAxis(EAxis::X).Size() * Extent.X * Length * Pattern.FRandRange(.78f, 1.12f);
			Piece.Twist = Pattern.FRandRange(-.55f, .55f);
		}
	}
}

void AHALVehicleRecall::DrawAt(float Age)
{
	const FTransform Pose = Data.PoseAt(Age);
	SetActorTransform(Pose);
	const float Progress = FMath::Clamp((Age - Data.Lead) / Data.Duration, 0.f, 1.f);
	const float Cut = FMath::Lerp(SweepStart, SweepEnd, Progress);
	// Every material slot uses the same rolling body frame, including separately mounted parts.
	const FVector Center = Pose.TransformPosition(Data.Bounds.GetCenter());
	const FVector Extent = Data.Bounds.GetExtent();
	const auto CoordinateAxis = [&](EAxis::Type Axis, double HalfExtent)
	{
		const FVector Scaled = Pose.GetScaledAxis(Axis);
		return Scaled / FMath::Max(UE_SMALL_NUMBER, Scaled.SizeSquared() * HalfExtent);
	};
	const FVector X = CoordinateAxis(EAxis::X, Extent.X);
	const FVector Y = CoordinateAxis(EAxis::Y, Extent.Y);
	const FVector Z = CoordinateAxis(EAxis::Z, Extent.Z);
	const float Parameters[] = {
		float(Center.X), float(Center.Y), float(Center.Z), Cut,
		float(X.X), float(X.Y), float(X.Z), SweepBow(Cut),
		float(Y.X), float(Y.Y), float(Y.Z), 0,
		float(Z.X), float(Z.Y), float(Z.Z), 0
	};
	for (UMeshComponent* Mesh : Meshes)
	{
		Mesh->SetCustomPrimitiveDataFloatArray(0, MakeArrayView(Parameters));
	}
	DrawScanFX(Age, Cut, Pose);
}

void AHALVehicleRecall::DrawScanFX(float Age, float Cut, const FTransform& Pose)
{
	using namespace UE::Geometry;
	FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	const auto* Local = GetWorld()->GetFirstLocalPlayerFromController();
	const auto* Camera = Local && Local->PlayerController ? Local->PlayerController->PlayerCameraManager.Get() : nullptr;
	const FVector Eye = Camera ? Camera->GetCameraLocation() : Pose.GetLocation() + FVector::UpVector * 3000.;
	const float SlowLead = Data.SlowSeconds * Data.PlaybackRate;
	if (Age < SlowLead)
	{
		const float T = Age / SlowLead;
		const FVector Facing = (Eye - FVector(Data.ContactPoint)).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		// Lift along the view ray so a side impact stays visible from overhead at its exact screen position.
		const FVector Contact = FVector(Data.ContactPoint) + Facing * FMath::Clamp(Data.Bounds.GetExtent().Z * Pose.GetScale3D().GetAbsMax(), 10., 65.);
		FVector Along, Across;
		Facing.FindBestAxisVectors(Along, Across);
		const FVector ImpactAxis=FVector::VectorPlaneProject(FVector(Data.ContactNormal),Facing).GetSafeNormal();
		if (!ImpactAxis.IsNearlyZero()) { Along=ImpactAxis; Across=FVector::CrossProduct(Facing,Along); }
		const double Size = Data.Bounds.GetExtent().GetMax() * (.20 + .35 * T);
		const FVector4f Gold(1.f, .64f, .18f, 1.f-T), Core(1.f, .96f, .76f, 1.f-T);
		for (int32 Ray=0; Ray<8; ++Ray)
		{
			const double Angle = Ray * UE_PI / 4. + .17;
			const FVector Axis = FMath::Cos(Angle)*Along + FMath::Sin(Angle)*Across;
			const FVector Tip = Contact + Axis * Size * (Ray==0 ? 1.6 : (Ray%2) ? .65 : 1.);
			const FVector Mid = Contact + Axis * Size * (.22 + .28*T);
			const FVector Side = FVector::CrossProduct(Facing,Axis) * Size * .075 * (1.-T);
			AddLightQuad(Mesh,Pose.InverseTransformPosition(Mid-Side),Pose.InverseTransformPosition(Tip),
				Pose.InverseTransformPosition(Mid+Side),Pose.InverseTransformPosition(Contact+Axis*Size*.16*T),Core,Gold);
		}
	}
	DrawScanBand(Mesh, Data.Bounds, Cut, Pose.InverseTransformPosition(Eye));
	for (const FFragment& Piece : Fragments)
	{
		const float Elapsed = Age - Piece.Born;
		if (Elapsed < 0.f || Elapsed >= Data.FragmentSeconds) { continue; }
		const float Life = Elapsed / Data.FragmentSeconds;
		const float Shrink = 1.f - FMath::SmoothStep(.12f, 1.f, Life);
		FVector World = Piece.Origin + Piece.Velocity * Elapsed + Piece.Drift * Life
			+ FVector::UpVector * (.5 * Data.GravityZ * Elapsed * Elapsed);
		if (Data.bHasFloor) { World.Z = FMath::Max(World.Z, double(Data.FloorZ) + 2.); }
		// Keep the four corners legible from the match and side cameras, even during an upside-down roll.
		const FVector Normal = (Eye - World).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		FVector Axis = FVector::VectorPlaneProject(Piece.LengthAxis, Normal);
		if (Axis.SizeSquared() < .04) { Axis = FVector::VectorPlaneProject(Piece.WidthAxis, Normal); }
		Axis = FQuat(Normal, Piece.Twist * Life).RotateVector(Axis.GetSafeNormal());
		// UV margins carry the soft edge outside the solid rectangular face.
		const FVector HalfLong = Pose.InverseTransformVector(Axis * (Piece.HalfLength * Shrink / .86));
		const FVector HalfWide = Pose.InverseTransformVector(FVector::CrossProduct(Normal, Axis) * (Piece.HalfLength * Shrink * .43 / .70));
		const FVector P = Pose.InverseTransformPosition(World);
		FVector4f Color = TileWhite;
		Color.W = 1.f - FMath::SmoothStep(.55f, 1.f, Life);
		const FVector4f Edge(.59f, .73f, .86f, Color.W);
		AddLightQuad(Mesh, P - HalfLong - HalfWide, P + HalfLong - HalfWide,
			P + HalfLong + HalfWide, P - HalfLong + HalfWide, Color, Edge, true);
	}
	ScanFX->SetMesh(MoveTemp(Mesh));
}
