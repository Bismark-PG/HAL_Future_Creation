#include "HALBallComicFXComponent.h"
#include "HALBallPresentationComponent.h"
#include "HALBallComicFXSettings.h"
#include "HALHoldOutlineSubsystem.h"
#include "HALMagnetBeamPresentationComponent.h"
#include "HALIncomingBallWidget.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

static TAutoConsoleVariable<int32> CVarHALBallComicFXLog(TEXT("hal.BallComicFXLog"), 0,
	TEXT("Log ball ink trail and aim arrow starts and stops (0 off, 1 on). Presentation only."));

FHALBallComicFXTransition HALBallComicFX::ResolveTransition(const FHALBallComicFXSeen& Previous, const FBallRepState& Next)
{
	FHALBallComicFXTransition Out;
	const bool bTrailWas = Previous.bValid && Previous.State == EBasicBallState::Launched;
	const bool bTrailWanted = Next.State == EBasicBallState::Launched;
	// A new sequence is a new shot even when the state reads Launched on both sides.
	Out.bStartTrail = bTrailWanted && (!bTrailWas || Previous.Sequence != Next.StateSequence || Previous.LauncherPlayerId != Next.LastLauncherPlayerId);
	Out.bStopTrail = bTrailWas && (!bTrailWanted || Out.bStartTrail);
	const bool bAimWas = Previous.bValid && Previous.State == EBasicBallState::Controlled;
	const bool bAimWanted = Next.State == EBasicBallState::Controlled && Next.Holder != nullptr;
	Out.bStartAim = bAimWanted && (!bAimWas || Previous.Holder.Get() != Next.Holder.Get()
		|| (Next.CaptureStart.IsValid() && Previous.Sequence != Next.StateSequence));
	Out.bStopAim = bAimWas && (!bAimWanted || Out.bStartAim);
	return Out;
}

namespace
{
	/** 0 -> overshoot -> 1 over the pop time; exactly 1 afterwards. Shared by the aim arrow and the hold rings. */
	float HALComicPop(float Seconds, float PopSeconds, float Overshoot)
	{
		if (!FMath::IsFinite(Seconds) || PopSeconds <= 0 || Seconds >= PopSeconds) { return 1.f; }
		const float Alpha = FMath::Clamp(Seconds / PopSeconds, 0.f, 1.f);
		// Share of the pop time spent rising to the overshoot; the rest settles back to full size.
		constexpr float RiseShare = .6f;
		return Alpha < RiseShare ? FMath::Lerp(0.f, Overshoot, Alpha / RiseShare)
			: FMath::Lerp(Overshoot, 1.f, (Alpha - RiseShare) / (1.f - RiseShare));
	}
}

float HALBallComicFX::AimPopScale(const FHALBallComicFXConfig& Config, float AimSeconds)
{
	return HALComicPop(AimSeconds, Config.AimPopSeconds, Config.AimPopOvershoot);
}

float HALBallComicFX::HoldRingScale(const FHALBallComicFXConfig& Config, EHALBallHoldRingPhase Phase, float PhaseSeconds)
{
	if (Phase == EHALBallHoldRingPhase::Shown) { return HALComicPop(PhaseSeconds, Config.HoldPopSeconds, Config.HoldPopOvershoot); }
	if (Phase != EHALBallHoldRingPhase::Leaving || !FMath::IsFinite(PhaseSeconds) || Config.HoldShrinkSeconds <= 0) { return 0.f; }
	return FMath::Clamp(1.f - PhaseSeconds / Config.HoldShrinkSeconds, 0.f, 1.f);
}

bool HALBallComicFX::HoldMarkerQuad(const FHALBallComicFXConfig& Config, const FVector& RoofCentre, const FVector& HolderForward,
	float BodyLengthCm, float BodyWidthCm, const FVector& ViewForward, const FVector& ViewUp, float Scale, FTransform& OutQuad)
{
	if (RoofCentre.ContainsNaN() || HolderForward.ContainsNaN() || ViewForward.ContainsNaN() || ViewUp.ContainsNaN() || !FMath::IsFinite(BodyLengthCm)
		|| BodyLengthCm < 0 || !FMath::IsFinite(BodyWidthCm) || BodyWidthCm <= 0 || !FMath::IsFinite(Scale) || Scale <= 0) { return false; }
	const FVector Normal = -ViewForward.GetSafeNormal();
	if (Normal.IsNearlyZero()) { return false; }
	// Over the rear half, measured along the ground: a car standing on its nose keeps the marker straight overhead.
	const FVector Back = -HolderForward.GetSafeNormal2D();
	const FVector Anchor = RoofCentre + Back * (double(BodyLengthCm) * Config.HoldMarkerBackLengthFraction)
		+ FVector(0, 0, double(BodyWidthCm) * Config.HoldMarkerLiftWidthFraction);
	// The arrow (+V of the quad) points from there at the middle of the car, as that line lies on the screen.
	FVector Down = FVector::VectorPlaneProject(RoofCentre - Anchor, Normal);
	// Seen exactly along that line there is no direction on screen: point down the screen.
	if (!Down.Normalize(1.)) { Down = FVector::VectorPlaneProject(-ViewUp, Normal); }
	if (!Down.Normalize()) { return false; }
	// The quad mesh is 100 cm square with U along its X and V along its Y.
	const double Size = double(BodyWidthCm) * Config.HoldRoofSizeWidthFraction * .01 * Scale;
	OutQuad = FTransform(FMatrix(Down ^ Normal, Down, Normal, FVector::ZeroVector).ToQuat(), Anchor, FVector(Size, Size, 1.));
	return true;
}

bool HALBallComicFX::TrailWedgeQuad(const FHALBallComicFXConfig& Config, const FVector& Centre, float DrawnRadiusCm, const FVector& Velocity,
	FTransform& OutQuad, float& OutAspect, FVector2f* OutBall, double LengthLimitCm, double LengthOverrideCm)
{
	if (Centre.ContainsNaN() || Velocity.ContainsNaN() || !FMath::IsFinite(DrawnRadiusCm) || DrawnRadiusCm <= 0) { return false; }
	// The quad lies level: only the travel along the ground gives it a direction.
	const FVector Ground(Velocity.X, Velocity.Y, 0.);
	const double Speed = Ground.Size();
	if (Speed <= KINDA_SMALL_NUMBER || Speed < Config.TrailWedgeMinSpeed) { return false; }
	const double Diameter = 2. * DrawnRadiusCm;
	const double Width = Diameter * Config.TrailWidthDiameterFraction;
	double Length = FMath::Clamp(Speed * Config.TrailWedgeLengthSeconds, Diameter * Config.TrailWedgeMinLengthDiameters,
		FMath::Max(Diameter * Config.TrailWedgeMaxLengthDiameters, Diameter * Config.TrailWedgeMinLengthDiameters));
	if (LengthOverrideCm >= 0.) { Length = LengthOverrideCm; }
	if (LengthLimitCm >= 0.) { Length = FMath::Min(Length, LengthLimitCm); }
	// Under a centimetre there is nothing to draw yet (the first frame after a launch or a bounce).
	if (Width <= KINDA_SMALL_NUMBER || Length < 1.) { return false; }
	const FVector Back = -Ground / Speed;
	// The lead reaches ahead of the ball and lengthens the quad by as much, so the trail behind keeps its length.
	const double Lead = DrawnRadiusCm * FMath::Max(Config.TrailWedgeLeadRadiusFraction, 0.f);
	const double Front = DrawnRadiusCm * Config.TrailWedgeStartRadiusFraction - Lead;
	const double QuadLength = Length + Lead;
	// The quad mesh is 100 cm square with U along its X and V along its Y; the material draws base at V = 0, tip at V = 1.
	OutQuad = FTransform(FMatrix(Back ^ FVector::UpVector, Back, FVector::UpVector, FVector::ZeroVector).ToQuat(),
		Centre + Back * (Front + .5 * QuadLength), FVector(Width * .01, QuadLength * .01, 1.));
	OutAspect = float(QuadLength / Width);
	if (OutBall) { *OutBall = FVector2f(float(-Front / (.5 * Width)), float(DrawnRadiusCm / (.5 * Width))); }
	return true;
}

double HALBallComicFX::TrailLength(const FHALBallComicFXConfig& Config, float DrawnRadiusCm, const FVector& Velocity)
{
	if (Velocity.ContainsNaN() || !FMath::IsFinite(DrawnRadiusCm) || DrawnRadiusCm <= 0) { return -1.; }
	const double Speed = FVector(Velocity.X, Velocity.Y, 0.).Size();
	if (Speed <= KINDA_SMALL_NUMBER || Speed < Config.TrailWedgeMinSpeed) { return -1.; }
	const double Diameter = 2. * DrawnRadiusCm;
	return FMath::Clamp(Speed * Config.TrailWedgeLengthSeconds, Diameter * Config.TrailWedgeMinLengthDiameters,
		FMath::Max(Diameter * Config.TrailWedgeMaxLengthDiameters, Diameter * Config.TrailWedgeMinLengthDiameters));
}

bool HALBallComicFX::TrailPathSegmentQuad(const FHALBallComicFXConfig& Config, const FVector& Point, const FVector& BackDirection, float DrawnRadiusCm,
	double StartCm, double TotalLengthCm, FTransform& OutQuad, float& OutAspect, FVector2f& OutPath)
{
	if (Point.ContainsNaN() || BackDirection.ContainsNaN() || !FMath::IsFinite(DrawnRadiusCm) || DrawnRadiusCm <= 0 || !FMath::IsFinite(StartCm)
		|| !FMath::IsFinite(TotalLengthCm) || StartCm < 0) { return false; }
	const FVector Flat(BackDirection.X, BackDirection.Y, 0.);
	const double Width = 2. * DrawnRadiusCm * Config.TrailWidthDiameterFraction;
	const double Length = TotalLengthCm - StartCm;
	if (Flat.IsNearlyZero() || Width <= KINDA_SMALL_NUMBER || Length < 1.) { return false; }
	const FVector Back = Flat.GetUnsafeNormal();
	OutQuad = FTransform(FMatrix(Back ^ FVector::UpVector, Back, FVector::UpVector, FVector::ZeroVector).ToQuat(),
		Point + Back * (.5 * Length), FVector(Width * .01, Length * .01, 1.));
	OutAspect = float(Length / Width);
	OutPath = FVector2f(float(StartCm / (.5 * Width)), float(TotalLengthCm / (.5 * Width)));
	return true;
}

bool HALBallComicFX::IsTrailBounce(const FHALBallComicFXConfig& Config, const FVector& PreviousDirection, const FVector& Velocity)
{
	if (PreviousDirection.ContainsNaN() || Velocity.ContainsNaN()) { return false; }
	const FVector Before(PreviousDirection.X, PreviousDirection.Y, 0.);
	const FVector Now(Velocity.X, Velocity.Y, 0.);
	if (Before.IsNearlyZero() || Now.IsNearlyZero()) { return false; }
	return (Before.GetUnsafeNormal() | Now.GetUnsafeNormal()) < FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Config.TrailBounceAngleDegrees, 1.f, 180.f)));
}

float HALBallComicFX::TrailFade(float AgeSeconds, float DurationSeconds)
{
	if (!FMath::IsFinite(AgeSeconds) || !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0) { return 0.f; }
	return FMath::Clamp(1.f - AgeSeconds / DurationSeconds, 0.f, 1.f);
}

bool HALBallComicFX::TrailShellTransform(const FHALBallComicFXConfig& Config, const FVector& Centre, float DrawnRadiusCm, const FVector& Velocity,
	FTransform& OutShell)
{
	if (Centre.ContainsNaN() || Velocity.ContainsNaN() || !FMath::IsFinite(DrawnRadiusCm) || DrawnRadiusCm <= 0) { return false; }
	const FVector Ground(Velocity.X, Velocity.Y, 0.);
	const double Speed = Ground.Size();
	if (Speed <= KINDA_SMALL_NUMBER || Speed < Config.TrailWedgeMinSpeed) { return false; }
	const double Front = DrawnRadiusCm * Config.TrailShellFrontRadii, Back = DrawnRadiusCm * Config.TrailShellBackRadii;
	const double Side = DrawnRadiusCm * Config.TrailShellSideRadii;
	if (Front <= 0 || Back <= 0 || Side <= 0) { return false; }
	const FVector Forward = Ground / Speed;
	// The mesh is a 100 cm sphere: scale is each full axis over 100. The centre sits between the two tips.
	OutShell = FTransform(FMatrix(Forward, FVector::UpVector ^ Forward, FVector::UpVector, FVector::ZeroVector).ToQuat(),
		Centre + Forward * (.5 * (Front - Back)), FVector((Front + Back) * .01, Side * .02, Side * .02));
	return true;
}

float HALBallComicFX::LaunchRingAge(const FHALBallComicFXConfig& Config, int32 RingIndex, float BurstSeconds)
{
	if (RingIndex < 0 || RingIndex >= Config.LaunchRingCount || !FMath::IsFinite(BurstSeconds) || Config.LaunchRingSeconds <= 0) { return -1.f; }
	const float Seconds = BurstSeconds - RingIndex * FMath::Max(Config.LaunchRingStaggerSeconds, 0.f);
	return Seconds >= 0 && Seconds < Config.LaunchRingSeconds ? Seconds / Config.LaunchRingSeconds : -1.f;
}

bool HALBallComicFX::LaunchBurstRunning(const FHALBallComicFXConfig& Config, float BurstSeconds)
{
	return FMath::IsFinite(BurstSeconds) && Config.LaunchRingCount > 0 && Config.LaunchRingSeconds > 0
		&& BurstSeconds < Config.LaunchRingSeconds + (Config.LaunchRingCount - 1) * FMath::Max(Config.LaunchRingStaggerSeconds, 0.f);
}

bool HALBallComicFX::LaunchRingQuad(const FHALBallComicFXConfig& Config, const FVector& LaunchPoint, const FVector& Direction, float DrawnRadiusCm,
	int32 RingIndex, float Age, const FVector& ViewForward, const FVector& ViewUp, FTransform& OutQuad)
{
	if (LaunchPoint.ContainsNaN() || Direction.ContainsNaN() || ViewForward.ContainsNaN() || ViewUp.ContainsNaN() || !FMath::IsFinite(DrawnRadiusCm)
		|| DrawnRadiusCm <= 0 || !FMath::IsFinite(Age) || RingIndex < 0 || Config.LaunchRingQuadFill <= 0) { return false; }
	const FVector Forward = FVector(Direction.X, Direction.Y, 0.).GetSafeNormal();
	const FVector Normal = -ViewForward.GetSafeNormal();
	if (Forward.IsNearlyZero() || Normal.IsNearlyZero()) { return false; }
	const double Alpha = FMath::Clamp(Age, 0.f, 1.f);
	// Opens fast, then settles.
	const double Grown = 1. - FMath::Pow(1. - Alpha, double(FMath::Max(Config.LaunchRingEasePower, 1.f)));
	const double Share = FMath::Pow(double(FMath::Clamp(Config.LaunchRingNextScale, 0.f, 1.f)), double(RingIndex));
	const double Diameter = 2. * DrawnRadiusCm;
	const double RingHeight = Diameter * FMath::Lerp(double(Config.LaunchRingStartDiameters), double(Config.LaunchRingEndDiameters), Grown) * Share;
	const FVector Centre = LaunchPoint + Forward * (DrawnRadiusCm * Config.LaunchRingStartOffsetRadii + Diameter * Config.LaunchRingTravelDiameters * Grown * Share);
	// The shot as it lies on the screen is the ring's short axis.
	FVector Along = FVector::VectorPlaneProject(Forward, Normal);
	double Squash = FMath::Clamp(Config.LaunchRingSquash, 0.f, 1.f);
	if (!Along.Normalize(.05))
	{
		Along = FVector::VectorPlaneProject(ViewUp, Normal);
		Squash = 1.;
		if (!Along.Normalize()) { return false; }
	}
	// The quad mesh is 100 cm square; the material draws the ring line at the fill share of its half size.
	const double Size = RingHeight / Config.LaunchRingQuadFill * .01;
	if (Size <= KINDA_SMALL_NUMBER) { return false; }
	OutQuad = FTransform(FMatrix(Along, Normal ^ Along, Normal, FVector::ZeroVector).ToQuat(), Centre, FVector(Size * Squash, Size, 1.));
	return true;
}

float HALBallComicFX::RecoilRingAge(const FHALBallComicFXConfig& Config, float Seconds)
{
	return FMath::IsFinite(Seconds) && Config.RecoilRingSeconds > 0 && Seconds >= 0 && Seconds < Config.RecoilRingSeconds
		? Seconds / Config.RecoilRingSeconds : -1.f;
}

bool HALBallComicFX::RecoilRingQuad(const FHALBallComicFXConfig& Config, const FVector& BodyCentre, const FVector& BodyForward,
	float BodyLengthCm, float BodyWidthCm, float Age, const FVector& ViewForward, const FVector& ViewUp, FTransform& OutQuad)
{
	if (BodyCentre.ContainsNaN() || BodyForward.ContainsNaN() || ViewForward.ContainsNaN() || ViewUp.ContainsNaN() || !FMath::IsFinite(BodyLengthCm)
		|| !FMath::IsFinite(BodyWidthCm) || BodyLengthCm <= 0 || BodyWidthCm <= 0 || !FMath::IsFinite(Age) || Config.RecoilRingQuadFill <= 0) { return false; }
	// The shot leaves along the body's flattened forward, so the kick is drawn along it too; the leaning visual is never read.
	const FVector Forward = FVector(BodyForward.X, BodyForward.Y, 0.).GetSafeNormal();
	const FVector Normal = -ViewForward.GetSafeNormal();
	if (Forward.IsNearlyZero() || Normal.IsNearlyZero()) { return false; }
	const double Alpha = FMath::Clamp(Age, 0.f, 1.f);
	const double Grown = 1. - FMath::Pow(1. - Alpha, double(FMath::Max(Config.RecoilRingEasePower, 1.f)));
	const double RingHeight = BodyWidthCm * FMath::Lerp(double(Config.RecoilRingStartWidths), double(Config.RecoilRingEndWidths), Grown);
	const FVector Centre = BodyCentre + Forward * (BodyLengthCm * FMath::Lerp(double(Config.RecoilRingStartLengths), double(Config.RecoilRingEndLengths), Grown));
	FVector Along = FVector::VectorPlaneProject(Forward, Normal);
	double Squash = FMath::Clamp(Config.RecoilRingSquash, 0.f, 1.f);
	if (!Along.Normalize(.05))
	{
		Along = FVector::VectorPlaneProject(ViewUp, Normal);
		Squash = 1.;
		if (!Along.Normalize()) { return false; }
	}
	// The quad mesh is 100 cm square; the material draws the ring line at the fill share of its half size.
	const double Size = RingHeight / Config.RecoilRingQuadFill * .01;
	if (Size <= KINDA_SMALL_NUMBER) { return false; }
	OutQuad = FTransform(FMatrix(Along, Normal ^ Along, Normal, FVector::ZeroVector).ToQuat(), Centre, FVector(Size * Squash, Size, 1.));
	return true;
}

float HALBallComicFX::HoldBallHalfSize(const FHALBallComicFXConfig& Config, float DrawnRadiusCm, float Scale)
{
	if (!FMath::IsFinite(DrawnRadiusCm) || !FMath::IsFinite(Scale)) { return 0.f; }
	return FMath::Max(DrawnRadiusCm, 0.f) * Config.HoldBallSizeDiameterFraction * FMath::Max(Scale, 0.f);
}

bool HALBallComicFX::HoldBallQuad(const FVector& Centre, float HalfSizeCm, const FVector& HolderRight, const FVector& ViewForward,
	const FVector& ViewUp, FTransform& OutQuad)
{
	if (Centre.ContainsNaN() || HolderRight.ContainsNaN() || ViewForward.ContainsNaN() || ViewUp.ContainsNaN() || !FMath::IsFinite(HalfSizeCm) || HalfSizeCm <= 0)
	{ return false; }
	// The quad faces the camera; only its roll follows the car.
	const FVector Normal = -ViewForward.GetSafeNormal();
	if (Normal.IsNearlyZero()) { return false; }
	// Long axis of the rings: the holder's right, as it lies on the screen.
	FVector Across = FVector::VectorPlaneProject(HolderRight, Normal);
	// A car seen exactly side-on has no right on screen: fall back to screen right rather than spin on noise.
	if (!Across.Normalize(.05)) { Across = FVector::VectorPlaneProject(ViewUp ^ ViewForward, Normal); }
	if (!Across.Normalize()) { return false; }
	FVector Down = Normal ^ Across;
	// The half of each ring that passes behind the ball is the one further up the screen, whichever way the car drives.
	if ((Down | ViewUp) > 0) { Across = -Across; Down = -Down; }
	// The quad mesh is 100 cm square with U along its X and V along its Y.
	const double Size = 2. * HalfSizeCm * .01;
	OutQuad = FTransform(FMatrix(Across, Down, Normal, FVector::ZeroVector).ToQuat(), Centre, FVector(Size, Size, 1.));
	return true;
}

float HALBallComicFX::DrawnBallRadius(float PhysicsRadiusCm, const FVector& VisualBoundsExtent)
{
	const float Physics = FMath::IsFinite(PhysicsRadiusCm) ? FMath::Max(PhysicsRadiusCm, 0.f) : 0.f;
	if (VisualBoundsExtent.ContainsNaN()) { return Physics; }
	// The box of a sphere has its radius on every axis; the horizontal ones are what a top-down camera sees.
	return FMath::Max(Physics, float(FMath::Max(VisualBoundsExtent.X, VisualBoundsExtent.Y)));
}

FVector HALBallComicFX::UnrotatedExtent(const UPrimitiveComponent& Visual)
{
	// World bounds are the axis aligned box of the rotated local box: once the ball has rolled, that box is up to
	// the square root of three times wider than the ball. Size comes from the local box and the scale alone.
	return Visual.CalcBounds(FTransform(FQuat::Identity, FVector::ZeroVector, Visual.GetComponentScale().GetAbs())).BoxExtent;
}

bool HALBallComicFX::AimAnchor(const FHALBallComicFXConfig& Config, const FTransform& HolderBody, const FVector& HolderExtent,
	const FVector& BallCentre, float BallRadiusCm, float PopScale, FTransform& OutQuad)
{
	FVector Forward = HolderBody.GetUnitAxis(EAxis::X);
	Forward.Z = 0;
	if (HolderBody.GetLocation().ContainsNaN() || HolderExtent.ContainsNaN() || BallCentre.ContainsNaN() || !FMath::IsFinite(BallRadiusCm)
		|| HolderExtent.Y <= 0 || !Forward.Normalize(.05f)) { return false; }
	const float Scale = FMath::IsFinite(PopScale) ? FMath::Max(PopScale, 0.f) : 1.f;
	const double BodyWidth = 2. * HolderExtent.Y;
	const double Length = BodyWidth * Config.AimLengthWidthFraction;
	// Past the nose and past the far edge of the ball as drawn, then a clear gap: the arrow never sits under the ball.
	const double BallFarEdge = FVector::DotProduct(BallCentre - HolderBody.GetLocation(), Forward) + FMath::Max(BallRadiusCm, 0.f);
	const double Distance = FMath::Max(FMath::Max(HolderExtent.X, 0.), BallFarEdge) + BodyWidth * Config.AimGapWidthFraction + Length * .5;
	FVector Location = HolderBody.GetLocation() + Forward * Distance;
	Location.Z = HolderBody.GetLocation().Z - FMath::Max(HolderExtent.Z, 0.) + Config.AimGroundLiftCm;
	// The quad mesh is 100 cm square, so a scale of one hundredth of the size keeps real centimetres.
	OutQuad = FTransform(Forward.Rotation(), Location, FVector(Length * .01 * Scale, BodyWidth * Config.AimWidthWidthFraction * .01 * Scale, 1.));
	return true;
}

UHALBallComicFXComponent::UHALBallComicFXComponent()
{
	// Ticks only while an arrow or a hold ring is on screen; the trail is a Niagara component and needs none.
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

const FHALBallComicFXConfig* UHALBallComicFXComponent::GetComicConfig() const
{
	return bReady ? &GetDefault<UHALBallComicFXSettings>()->Comic : nullptr;
}

void UHALBallComicFXComponent::BeginPlay()
{
	Super::BeginPlay();
	Ball = Cast<ABasicBallActor>(GetOwner());
	const FHALBallComicFXConfig& Settings = GetDefault<UHALBallComicFXSettings>()->Comic;
	FString Error;
	if (!Ball.IsValid() || !Settings.bEnabled || GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender()) { return; }
	if (!Settings.Validate(Error))
	{
		UE_LOG(LogTemp, Warning, TEXT("HAL BallComicFX: disabled, settings invalid: %s"), *Error);
		return;
	}
	MagnetBeam = Ball->FindComponentByClass<UHALMagnetBeamPresentationComponent>();
	AddTickPrerequisiteComponent(Ball->GetBallPresentation());
	// Resolved once outside the state path; a state change never loads an asset synchronously.
	if (Settings.bTrail && !Settings.TrailSystem.IsNull()) { TrailSystem = Settings.TrailSystem.LoadSynchronous(); }
	if (Settings.bTrail && !Settings.TrailWedgeMaterial.IsNull())
	{
		TrailWedgeMaterial = Settings.TrailWedgeMaterial.LoadSynchronous();
		TrailWedgeMesh = Settings.TrailWedgeMesh.LoadSynchronous();
	}
	if (Settings.bTrail && !Settings.TrailShellMaterial.IsNull())
	{
		TrailShellMaterial = Settings.TrailShellMaterial.LoadSynchronous();
		TrailShellMesh = Settings.TrailShellMesh.LoadSynchronous();
	}
	if (Settings.bLaunchBurst && !Settings.LaunchRingMaterial.IsNull())
	{
		LaunchRingMaterial = Settings.LaunchRingMaterial.LoadSynchronous();
		LaunchRingMesh = Settings.LaunchRingMesh.LoadSynchronous();
	}
	if (Settings.bLaunchRecoil && !Settings.RecoilRingMaterial.IsNull())
	{
		RecoilRingMaterial = Settings.RecoilRingMaterial.LoadSynchronous();
		RecoilRingMesh = Settings.RecoilRingMesh.LoadSynchronous();
	}
	if (Settings.bAim && !Settings.AimMaterial.IsNull())
	{
		AimMaterial = Settings.AimMaterial.LoadSynchronous();
		AimMesh = Settings.AimMesh.LoadSynchronous();
	}
	if (Settings.bHoldRings)
	{
		if (!Settings.HoldBallMaterial.IsNull()) { HoldBallMaterial = Settings.HoldBallMaterial.LoadSynchronous(); }
		if (!Settings.HoldRoofMaterial.IsNull()) { HoldRoofMaterial = Settings.HoldRoofMaterial.LoadSynchronous(); }
		if (!Settings.HoldOutlineMaterial.IsNull()) { HoldOutlineMaterial = Settings.HoldOutlineMaterial.LoadSynchronous(); }
		// One quad mesh serves both quad marks, so it loads when either is configured (the ball rings alone included).
		if (IsValid(HoldBallMaterial) || IsValid(HoldRoofMaterial)) { HoldRoofMesh = Settings.HoldRoofMesh.LoadSynchronous(); }
		// The rings say whose ball it is, so the beam arc stops saying it too. Only once a mark really loaded:
		// a missing asset must not leave the held ball with no ownership mark at all.
		if (Settings.bHoldReplacesBeam && MagnetBeam.IsValid()
			&& (IsValid(HoldOutlineMaterial) || (IsValid(HoldRoofMesh) && (IsValid(HoldBallMaterial) || IsValid(HoldRoofMaterial)))))
		{ MagnetBeam->SetBeamRibbonSuppressed(true); }
	}
	bReady = true;
	if (Settings.bIncomingWarning) { UHALIncomingBallHUDSubsystem::EnsureForWorld(GetWorld()); }
	SyncToBallState(Ball->GetBallRepState());
	SyncElectricCharge();
}

void UHALBallComicFXComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	StopTrail(true);
	StopLaunchBurst();
	StopRecoil();
	StopAim();
	StopHold(nullptr, true);
	bElectricChargeHintActive=false;
	if (ElectricChargeHint) { ElectricChargeHint->DestroyComponent(); ElectricChargeHint=nullptr; }
	Super::EndPlay(Reason);
}

FLinearColor UHALBallComicFXComponent::ResolveColor(const AActor* Pawn, int32 PlayerId) const
{
	// One identity colour for holder, beam, trail and arrow: all of them ask the magnet beam.
	return MagnetBeam.IsValid() ? MagnetBeam->ResolveIdentityColor(Pawn, PlayerId) : FLinearColor::White;
}

void UHALBallComicFXComponent::SyncToBallState(const FBallRepState& State)
{
	const FHALBallComicFXConfig* ComicConfig = GetComicConfig();
	if (!ComicConfig || !Ball.IsValid() || !Ball->AllowsNormalLaunch()) { return; }
	const FHALBallComicFXTransition Transition = HALBallComicFX::ResolveTransition(Seen, State);
	// The first snapshot of a ball already in flight (this machine joined late) is not a launch seen here.
	const bool bSawLaunch = Seen.bValid;
	// A shot by the car that held the ball kicks that car; a ball sent on its way any other way kicks nobody.
	const bool bShotByHolder = Seen.bValid && Seen.State == EBasicBallState::Controlled && Seen.Holder.IsValid() && Seen.Holder.Get() == State.LastLauncherPawn.Get();
	Seen.bValid = true;
	Seen.State = State.State;
	Seen.Sequence = State.StateSequence;
	Seen.Holder = State.Holder.Get();
	Seen.LauncherPlayerId = State.LastLauncherPlayerId;
	if (Transition.bStopTrail) { StopTrail(ComicConfig->bCutTrailImmediately || Transition.bStartTrail); }
	if (Transition.bStartTrail && Ball->UsesStandardFlight())
	{
		StartTrail(*ComicConfig, State);
		if (bSawLaunch) { StartLaunchBurst(*ComicConfig, ResolveColor(State.LastLauncherPawn, State.LastLauncherPlayerId)); }
		if (bShotByHolder) { StartRecoil(*ComicConfig, State.LastLauncherPawn, ResolveColor(State.LastLauncherPawn, State.LastLauncherPlayerId)); }
	}
	if (Transition.bStopAim)
	{
		StopAim();
		// A steal restarts on the new holder in this same call, so the old marks are cut instead of shrinking.
		StopHold(ComicConfig, Transition.bStartAim);
	}
	if (Transition.bStartAim)
	{
		StartAim(*ComicConfig, State);
		StartHold(*ComicConfig, State);
	}
	if (CVarHALBallComicFXLog.GetValueOnGameThread() && (Transition.bStartTrail || Transition.bStopTrail || Transition.bStartAim || Transition.bStopAim))
	{
		UE_LOG(LogTemp, Display, TEXT("HAL BallComicFX: %s Seq=%u State=%d Trail=%d Aim=%d Hold=%d"), *GetNameSafe(GetOwner()),
			State.StateSequence, int32(State.State), bTrailActive ? 1 : 0, bAimActive ? 1 : 0, int32(HoldPhase));
	}
}

void UHALBallComicFXComponent::StartTrail(const FHALBallComicFXConfig& ComicConfig, const FBallRepState& State)
{
	USphereComponent* Root = Ball.IsValid() ? Ball->GetPhysicsRoot() : nullptr;
	if (!Root) { return; }
	const FLinearColor Colour = ResolveColor(State.LastLauncherPawn, State.LastLauncherPlayerId);
	TrailColour = Colour;
	TrailRunCm = 0;
	bTrailHasDirection = false;
	bTrailLengthValid = false;
	ReleaseTrailPath(0.f);
	if (IsValid(TrailWedgeMaterial) && IsValid(TrailWedgeMesh))
	{
		if (!IsValid(TrailWedgeComponent))
		{
			TrailWedgeComponent = CreateTrailMesh(Root, TrailWedgeMesh);
			if (TrailWedgeComponent) { TrailWedgeInstance = TrailWedgeComponent->CreateDynamicMaterialInstance(0, TrailWedgeMaterial); }
		}
		if (IsValid(TrailWedgeInstance))
		{
			TrailWedgeInstance->SetVectorParameterValue(ComicConfig.TrailWedgeColorParameter, Colour);
			bTrailWedgeActive = true;
		}
	}
	if (IsValid(TrailShellMaterial) && IsValid(TrailShellMesh))
	{
		if (!IsValid(TrailShellComponent))
		{
			TrailShellComponent = CreateTrailMesh(Root, TrailShellMesh);
			if (TrailShellComponent) { TrailShellInstance = TrailShellComponent->CreateDynamicMaterialInstance(0, TrailShellMaterial); }
		}
		if (IsValid(TrailShellInstance))
		{
			TrailShellInstance->SetVectorParameterValue(ComicConfig.TrailWedgeColorParameter, Colour);
			bTrailWedgeActive = true;
		}
	}
	if (bTrailWedgeActive)
	{
		bTrailActive = true;
		RefreshTick();
		UpdateTrailWedge(ComicConfig);
	}
	if (!IsValid(TrailSystem) || !GetWorld() || !GetWorld()->FXSystem.IsValid()) { return; }
	if (!IsValid(TrailComponent))
	{
		TrailComponent = UNiagaraFunctionLibrary::SpawnSystemAttached(TrailSystem, Root, NAME_None, FVector::ZeroVector,
			FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, false, false, ENCPoolMethod::None, false);
		if (!TrailComponent) { return; }
		// The ball spins; the ribbon must only follow its position.
		TrailComponent->SetUsingAbsoluteRotation(true);
		TrailComponent->SetUsingAbsoluteScale(true);
	}
	TrailComponent->SetVariableLinearColor(ComicConfig.TrailColorParameter, Colour);
	FVector DrawnCentre;
	float DrawnRadius = Root->GetScaledSphereRadius();
	ResolveDrawnBall(DrawnCentre, DrawnRadius);
	TrailComponent->SetVariableFloat(ComicConfig.TrailWidthParameter, 2.f * DrawnRadius * ComicConfig.TrailWidthDiameterFraction);
	TrailComponent->Activate(true);
	bTrailActive = true;
}

UStaticMeshComponent* UHALBallComicFXComponent::CreateTrailMesh(USceneComponent* Root, UStaticMesh* Mesh)
{
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(GetOwner());
	if (!Component) { return nullptr; }
	Component->SetupAttachment(Root);
	// Placed in world space every frame from the ball's velocity, never from the spinning ball.
	Component->SetUsingAbsoluteLocation(true);
	Component->SetUsingAbsoluteRotation(true);
	Component->SetUsingAbsoluteScale(true);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetGenerateOverlapEvents(false);
	Component->SetCastShadow(false);
	Component->bReceivesDecals = false;
	Component->SetCanEverAffectNavigation(false);
	Component->SetStaticMesh(Mesh);
	Component->SetVisibility(false);
	Component->RegisterComponent();
	return Component;
}

void UHALBallComicFXComponent::StopTrail(bool bImmediate)
{
	if (IsValid(TrailComponent))
	{
		// A trail that outlives the Launched state would keep calling a harmless ball dangerous.
		if (bImmediate) { TrailComponent->DeactivateImmediate(); } else { TrailComponent->Deactivate(); }
	}
	// The live trail goes with the state. Unless it is cut, a copy stays where it was and dissolves: it no longer follows
	// the ball, so it marks where the shot ended instead of calling a harmless ball dangerous.
	const FHALBallComicFXConfig* ComicConfig = GetComicConfig();
	const float FadeSeconds = !bImmediate && ComicConfig ? ComicConfig->TrailFadeSeconds : 0.f;
	if (FadeSeconds > 0)
	{
		SpawnTrailGhost(*ComicConfig, FadeSeconds);
		BeginShellFade(*ComicConfig, FadeSeconds);
	}
	else if (IsValid(TrailShellComponent))
	{
		TrailShellComponent->SetVisibility(false);
		bShellFading = false;
	}
	ReleaseTrailPath(FadeSeconds);
	if (IsValid(TrailWedgeComponent)) { TrailWedgeComponent->SetVisibility(false); }
	bTrailWedgeActive = false;
	bTrailActive = false;
	RefreshTick();
}

int32 UHALBallComicFXComponent::AcquireTrailGhost(const FHALBallComicFXConfig& ComicConfig)
{
	USceneComponent* Root = Ball.IsValid() ? Ball->GetRootComponent() : nullptr;
	if (!Root || !IsValid(TrailWedgeMaterial) || !IsValid(TrailWedgeMesh)) { return INDEX_NONE; }
	for (int32 Index = 0; Index < TrailGhosts.Num(); ++Index)
	{
		if (TrailGhosts[Index].IsFree()) { return Index; }
	}
	if (TrailGhostComponents.Num() < FMath::Max(ComicConfig.TrailGhostMax, 1))
	{
		UStaticMeshComponent* Component = CreateTrailMesh(Root, TrailWedgeMesh);
		UMaterialInstanceDynamic* Instance = Component ? Component->CreateDynamicMaterialInstance(0, TrailWedgeMaterial) : nullptr;
		if (!Instance) { return INDEX_NONE; }
		TrailGhostComponents.Add(Component);
		TrailGhostInstances.Add(Instance);
		return TrailGhosts.AddDefaulted();
	}
	// All busy: the piece nearest its end goes. A dissolving piece always goes before a leg of the live path.
	int32 Oldest = INDEX_NONE;
	double OldestScore = -1.;
	for (int32 Index = 0; Index < TrailGhosts.Num(); ++Index)
	{
		const FHALBallTrailGhost& Ghost = TrailGhosts[Index];
		const double Score = Ghost.bPath ? Ghost.PathStartCm * 1.e-6 : 1. + double(Ghost.Age / FMath::Max(Ghost.Duration, KINDA_SMALL_NUMBER));
		if (Score > OldestScore) { OldestScore = Score; Oldest = Index; }
	}
	if (TrailGhosts.IsValidIndex(Oldest)) { TrailGhosts[Oldest] = FHALBallTrailGhost(); }
	return Oldest;
}

void UHALBallComicFXComponent::SpawnTrailGhost(const FHALBallComicFXConfig& ComicConfig, float Seconds)
{
	if (Seconds <= 0 || !IsValid(TrailWedgeComponent) || !TrailWedgeComponent->IsVisible()) { return; }
	const int32 Slot = AcquireTrailGhost(ComicConfig);
	if (!TrailGhosts.IsValidIndex(Slot) || !IsValid(TrailGhostComponents[Slot]) || !IsValid(TrailGhostInstances[Slot])) { return; }
	UMaterialInstanceDynamic* Instance = TrailGhostInstances[Slot];
	TrailGhostComponents[Slot]->SetWorldTransform(TrailWedgeComponent->GetComponentTransform());
	Instance->SetVectorParameterValue(ComicConfig.TrailWedgeColorParameter, TrailColour);
	Instance->SetScalarParameterValue(ComicConfig.TrailWedgeAspectParameter, TrailQuadAspect);
	if (!ComicConfig.TrailWedgeBallParameter.IsNone())
	{
		Instance->SetVectorParameterValue(ComicConfig.TrailWedgeBallParameter, FLinearColor(TrailQuadBall.X, TrailQuadBall.Y, 0.f, 0.f));
	}
	if (!ComicConfig.TrailWedgePathParameter.IsNone())
	{
		Instance->SetVectorParameterValue(ComicConfig.TrailWedgePathParameter, FLinearColor(TrailQuadPath.X, TrailQuadPath.Y, TrailQuadJoin, 0.f));
	}
	if (!ComicConfig.TrailWedgeFadeParameter.IsNone()) { Instance->SetScalarParameterValue(ComicConfig.TrailWedgeFadeParameter, 1.f); }
	TrailGhostComponents[Slot]->SetVisibility(true);
	TrailGhosts[Slot].Age = 0;
	TrailGhosts[Slot].Duration = Seconds;
	bTrailGhosts = true;
}

void UHALBallComicFXComponent::BreakPortalTrail()
{
	ReleaseTrailPath(0.f);
	bTrailHasDirection = false;
	bTrailLengthValid = false;
	TrailRunCm = 0.;
	if (TrailComponent && TrailComponent->IsActive()) { TrailComponent->ReinitializeSystem(); }
}
void UHALBallComicFXComponent::ReleaseTrailPath(float Seconds)
{
	for (int32 Index = 0; Index < TrailGhosts.Num(); ++Index)
	{
		FHALBallTrailGhost& Ghost = TrailGhosts[Index];
		if (!Ghost.bPath) { continue; }
		Ghost.bPath = false;
		const bool bShown = IsValid(TrailGhostComponents[Index]) && TrailGhostComponents[Index]->IsVisible();
		if (Seconds > 0 && bShown)
		{
			Ghost.Age = 0;
			Ghost.Duration = Seconds;
			bTrailGhosts = true;
		}
		else
		{
			Ghost.Duration = 0;
			if (IsValid(TrailGhostComponents[Index])) { TrailGhostComponents[Index]->SetVisibility(false); }
		}
	}
}

bool UHALBallComicFXComponent::HasOlderPathLeg(double StartCm) const
{
	for (const FHALBallTrailGhost& Ghost : TrailGhosts)
	{
		if (Ghost.bPath && Ghost.PathStartCm > StartCm) { return true; }
	}
	return false;
}

void UHALBallComicFXComponent::UpdateTrailPath(const FHALBallComicFXConfig& ComicConfig, float DrawnRadius, double PathRunCm)
{
	for (int32 Index = 0; Index < TrailGhosts.Num(); ++Index)
	{
		FHALBallTrailGhost& Ghost = TrailGhosts[Index];
		if (!Ghost.bPath) { continue; }
		UStaticMeshComponent* Component = TrailGhostComponents[Index];
		UMaterialInstanceDynamic* Instance = TrailGhostInstances[Index];
		FTransform Quad;
		float Aspect = 1;
		FVector2f Path = FVector2f::ZeroVector;
		if (!IsValid(Component) || !IsValid(Instance) || !HALBallComicFX::TrailPathSegmentQuad(ComicConfig, Ghost.Point, Ghost.Back, DrawnRadius,
			PathRunCm + Ghost.PathStartCm, TrailLengthCm, Quad, Aspect, Path))
		{
			// The ball has travelled this leg away.
			Ghost = FHALBallTrailGhost();
			if (IsValid(Component)) { Component->SetVisibility(false); }
			continue;
		}
		Component->SetWorldTransform(Quad);
		Instance->SetVectorParameterValue(ComicConfig.TrailWedgeColorParameter, TrailColour);
		Instance->SetScalarParameterValue(ComicConfig.TrailWedgeAspectParameter, Aspect);
		if (!ComicConfig.TrailWedgeBallParameter.IsNone()) { Instance->SetVectorParameterValue(ComicConfig.TrailWedgeBallParameter, FLinearColor(0.f, 0.f, 0.f, 0.f)); }
		if (!ComicConfig.TrailWedgePathParameter.IsNone())
		{
			const float Join = HasOlderPathLeg(Ghost.PathStartCm) ? 1.f : 0.f;
			Instance->SetVectorParameterValue(ComicConfig.TrailWedgePathParameter, FLinearColor(Path.X, Path.Y, Join, 0.f));
		}
		if (!ComicConfig.TrailWedgeFadeParameter.IsNone()) { Instance->SetScalarParameterValue(ComicConfig.TrailWedgeFadeParameter, 1.f); }
		Component->SetVisibility(true);
	}
}

void UHALBallComicFXComponent::BeginShellFade(const FHALBallComicFXConfig& ComicConfig, float Seconds)
{
	if (!IsValid(TrailShellComponent) || !IsValid(TrailShellInstance) || !TrailShellComponent->IsVisible() || bShellFading) { return; }
	if (Seconds <= 0 || ComicConfig.TrailWedgeFadeParameter.IsNone())
	{
		TrailShellComponent->SetVisibility(false);
		return;
	}
	bShellFading = true;
	ShellFadeAge = 0;
	ShellFadeDuration = Seconds;
}

void UHALBallComicFXComponent::UpdateTrailFades(const FHALBallComicFXConfig& ComicConfig, float DeltaTime)
{
	bTrailGhosts = false;
	for (int32 Index = 0; Index < TrailGhosts.Num(); ++Index)
	{
		FHALBallTrailGhost& Ghost = TrailGhosts[Index];
		if (Ghost.bPath || Ghost.Duration <= 0) { continue; }
		Ghost.Age += DeltaTime;
		const float Fade = HALBallComicFX::TrailFade(Ghost.Age, Ghost.Duration);
		if (Fade <= 0 || !IsValid(TrailGhostComponents[Index]) || !IsValid(TrailGhostInstances[Index]) || ComicConfig.TrailWedgeFadeParameter.IsNone())
		{
			if (IsValid(TrailGhostComponents[Index])) { TrailGhostComponents[Index]->SetVisibility(false); }
			Ghost = FHALBallTrailGhost();
			continue;
		}
		TrailGhostInstances[Index]->SetScalarParameterValue(ComicConfig.TrailWedgeFadeParameter, Fade);
		bTrailGhosts = true;
	}
	if (bShellFading)
	{
		ShellFadeAge += DeltaTime;
		const float Fade = HALBallComicFX::TrailFade(ShellFadeAge, ShellFadeDuration);
		if (Fade <= 0 || !IsValid(TrailShellComponent) || !IsValid(TrailShellInstance))
		{
			if (IsValid(TrailShellComponent)) { TrailShellComponent->SetVisibility(false); }
			bShellFading = false;
		}
		else { TrailShellInstance->SetScalarParameterValue(ComicConfig.TrailWedgeFadeParameter, Fade); }
	}
}

void UHALBallComicFXComponent::UpdateTrailWedge(const FHALBallComicFXConfig& ComicConfig, float DeltaTime)
{
	if (!Ball.IsValid()) { return; }
	FVector DrawnCentre;
	float DrawnRadius = 0;
	const bool bDrawn = ResolveDrawnBall(DrawnCentre, DrawnRadius);
	const FVector Velocity = Ball->GetBallPresentation()->GetDisplayedVelocity();
	const bool bQuad = IsValid(TrailWedgeComponent) && IsValid(TrailWedgeInstance);
	// Only a ball above the trail's speed gate has a direction worth keeping. The trail starts in the frame the state turns
	// Launched, when the ball can still be all but at rest; the direction of that drift, compared with the shot one frame
	// later, read as a bounce at the launch point and drew a leg off at an angle.
	const bool bMoving = bDrawn && HALBallComicFX::TrailLength(ComicConfig, DrawnRadius, Velocity) >= 0.;
	// A bounce: the trail is one path that bends here. What is drawn so far becomes an old leg that starts at this point;
	// the leg the ball is on starts again from nothing and the two always meet at the bounce point.
	if (bMoving && bTrailHasDirection && HALBallComicFX::IsTrailBounce(ComicConfig, TrailDirection, Velocity))
	{
		for (FHALBallTrailGhost& Ghost : TrailGhosts)
		{
			if (Ghost.bPath) { Ghost.PathStartCm += TrailRunCm; }
		}
		const int32 Slot = bQuad && bDrawn ? AcquireTrailGhost(ComicConfig) : INDEX_NONE;
		if (TrailGhosts.IsValidIndex(Slot))
		{
			TrailGhosts[Slot].bPath = true;
			TrailGhosts[Slot].Point = DrawnCentre;
			TrailGhosts[Slot].Back = -TrailDirection;
			TrailGhosts[Slot].PathStartCm = 0;
		}
		TrailRunCm = 0;
	}
	const FVector Ground(Velocity.X, Velocity.Y, 0.);
	if (!Velocity.ContainsNaN() && !Ground.IsNearlyZero())
	{
		if (bMoving)
		{
			TrailDirection = Ground.GetUnsafeNormal();
			bTrailHasDirection = true;
		}
		TrailRunCm += Ground.Size() * FMath::Max(DeltaTime, 0.f);
	}
	if (IsValid(TrailShellComponent) && IsValid(TrailShellInstance))
	{
		FTransform Shell;
		if (bDrawn && HALBallComicFX::TrailShellTransform(ComicConfig, DrawnCentre, DrawnRadius, Velocity, Shell))
		{
			TrailShellComponent->SetWorldTransform(Shell);
			// Back from a dissolve (a relaunch, or the ball sped up again): whole once more.
			if (bShellFading || !TrailShellComponent->IsVisible())
			{
				bShellFading = false;
				if (!ComicConfig.TrailWedgeFadeParameter.IsNone()) { TrailShellInstance->SetScalarParameterValue(ComicConfig.TrailWedgeFadeParameter, 1.f); }
			}
			TrailShellComponent->SetVisibility(true);
		}
		// Too slow to have a direction: it dissolves where it is, rather than pointing somewhere arbitrary.
		else { BeginShellFade(ComicConfig, ComicConfig.bCutTrailImmediately ? 0.f : ComicConfig.TrailFadeSeconds); }
	}
	if (!bQuad) { return; }
	// The whole trail's length follows the speed over a moment, so a wall that takes speed does not snap the trail shorter.
	const double TargetLength = bDrawn ? HALBallComicFX::TrailLength(ComicConfig, DrawnRadius, Velocity) : -1.;
	if (TargetLength >= 0.)
	{
		TrailLengthCm = bTrailLengthValid && ComicConfig.TrailLengthBlendSpeed > 0
			? FMath::FInterpTo(TrailLengthCm, TargetLength, FMath::Max(DeltaTime, 0.f), ComicConfig.TrailLengthBlendSpeed) : TargetLength;
		bTrailLengthValid = true;
	}
	// The leg the ball is on ends exactly at the bounce point (the quad starts a little behind the ball's centre).
	const double PathRunCm = FMath::Max(TrailRunCm - double(DrawnRadius) * ComicConfig.TrailWedgeStartRadiusFraction, 0.);
	FTransform Quad;
	float Aspect = 1;
	FVector2f BallOnQuad = FVector2f::ZeroVector;
	if (TargetLength >= 0. && HALBallComicFX::TrailWedgeQuad(ComicConfig, DrawnCentre, DrawnRadius, Velocity, Quad, Aspect, &BallOnQuad, PathRunCm, TrailLengthCm))
	{
		const double HalfWidth = double(DrawnRadius) * ComicConfig.TrailWidthDiameterFraction;
		TrailWedgeComponent->SetWorldTransform(Quad);
		TrailWedgeInstance->SetScalarParameterValue(ComicConfig.TrailWedgeAspectParameter, Aspect);
		if (!ComicConfig.TrailWedgeBallParameter.IsNone())
		{
			TrailWedgeInstance->SetVectorParameterValue(ComicConfig.TrailWedgeBallParameter, FLinearColor(BallOnQuad.X, BallOnQuad.Y, 0.f, 0.f));
		}
		TrailQuadAspect = Aspect;
		TrailQuadBall = BallOnQuad;
		TrailQuadPath = FVector2f(0.f, HalfWidth > KINDA_SMALL_NUMBER ? float(TrailLengthCm / HalfWidth) : 0.f);
		// Until the ball has bounced, nothing lies behind this leg: its back edge is the launch point and must fade.
		TrailQuadJoin = HasOlderPathLeg(-1.) ? 1.f : 0.f;
		if (!ComicConfig.TrailWedgePathParameter.IsNone())
		{
			TrailWedgeInstance->SetVectorParameterValue(ComicConfig.TrailWedgePathParameter, FLinearColor(TrailQuadPath.X, TrailQuadPath.Y, TrailQuadJoin, 0.f));
		}
		TrailWedgeComponent->SetVisibility(true);
	}
	else if (TargetLength >= 0.)
	{
		// Fast enough, but nothing of this leg to draw yet (the frame of a launch or a bounce).
		TrailWedgeComponent->SetVisibility(false);
	}
	else
	{
		// Too slow to have a direction: nothing live, rather than a trail pointing somewhere arbitrary. What was drawn dissolves in place.
		const float FadeSeconds = ComicConfig.bCutTrailImmediately ? 0.f : ComicConfig.TrailFadeSeconds;
		SpawnTrailGhost(ComicConfig, FadeSeconds);
		ReleaseTrailPath(FadeSeconds);
		TrailWedgeComponent->SetVisibility(false);
		return;
	}
	UpdateTrailPath(ComicConfig, DrawnRadius, PathRunCm);
}

void UHALBallComicFXComponent::StartLaunchBurst(const FHALBallComicFXConfig& ComicConfig, const FLinearColor& Colour)
{
	USphereComponent* Root = Ball.IsValid() ? Ball->GetPhysicsRoot() : nullptr;
	if (!ComicConfig.bLaunchBurst || !Root || !IsValid(LaunchRingMaterial) || !IsValid(LaunchRingMesh)) { return; }
	StopLaunchBurst();
	if (!ResolveDrawnBall(LaunchPoint, LaunchRadius)) { return; }
	while (LaunchRingComponents.Num() < ComicConfig.LaunchRingCount)
	{
		UStaticMeshComponent* Component = CreateTrailMesh(Root, LaunchRingMesh);
		UMaterialInstanceDynamic* Instance = Component ? Component->CreateDynamicMaterialInstance(0, LaunchRingMaterial) : nullptr;
		if (!Instance) { return; }
		if (!ComicConfig.LaunchRingSeedParameter.IsNone()) { Instance->SetScalarParameterValue(ComicConfig.LaunchRingSeedParameter, float(LaunchRingComponents.Num() + 1)); }
		LaunchRingComponents.Add(Component);
		LaunchRingInstances.Add(Instance);
	}
	for (UMaterialInstanceDynamic* Instance : LaunchRingInstances)
	{
		if (IsValid(Instance)) { Instance->SetVectorParameterValue(ComicConfig.TrailWedgeColorParameter, Colour); }
	}
	LaunchSeconds = 0;
	bLaunchHasDirection = false;
	bLaunchBurst = true;
	RefreshTick();
	UpdateLaunchBurst(ComicConfig, 0.f);
}

void UHALBallComicFXComponent::StopLaunchBurst()
{
	for (UStaticMeshComponent* Component : LaunchRingComponents)
	{
		if (IsValid(Component)) { Component->SetVisibility(false); }
	}
	bLaunchBurst = false;
	bLaunchHasDirection = false;
}

void UHALBallComicFXComponent::UpdateLaunchBurst(const FHALBallComicFXConfig& ComicConfig, float DeltaTime)
{
	if (!bLaunchBurst) { return; }
	LaunchSeconds += FMath::Max(DeltaTime, 0.f);
	if (!bLaunchHasDirection)
	{
		// The state can turn Launched a frame before the ball has its speed; the rings wait for the shot's real direction
		// rather than guess it. The same speed gate as the trail decides that the ball is under way.
		const FVector Velocity = Ball.IsValid() ? Ball->GetBallPresentation()->GetDisplayedVelocity() : FVector::ZeroVector;
		if (HALBallComicFX::TrailLength(ComicConfig, LaunchRadius, Velocity) >= 0.)
		{
			LaunchDirection = FVector(Velocity.X, Velocity.Y, 0.).GetSafeNormal();
			bLaunchHasDirection = true;
			LaunchSeconds = 0;
		}
		else if (LaunchSeconds > ComicConfig.LaunchRingWaitSeconds) { StopLaunchBurst(); return; }
		else { return; }
	}
	if (!HALBallComicFX::LaunchBurstRunning(ComicConfig, LaunchSeconds)) { StopLaunchBurst(); return; }
	// This machine's own view; a top-down one stands in where there is none (nothing is drawn there anyway).
	FVector ViewLocation;
	FRotator ViewRotation(-90, 0, 0);
	if (const APlayerController* Viewer = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr) { Viewer->GetPlayerViewPoint(ViewLocation, ViewRotation); }
	const FRotationMatrix View(ViewRotation);
	for (int32 Index = 0; Index < LaunchRingComponents.Num(); ++Index)
	{
		UStaticMeshComponent* Component = LaunchRingComponents[Index];
		UMaterialInstanceDynamic* Instance = LaunchRingInstances.IsValidIndex(Index) ? LaunchRingInstances[Index].Get() : nullptr;
		if (!IsValid(Component)) { continue; }
		const float Age = HALBallComicFX::LaunchRingAge(ComicConfig, Index, LaunchSeconds);
		FTransform Quad;
		const bool bPlaced = Age >= 0 && IsValid(Instance) && HALBallComicFX::LaunchRingQuad(ComicConfig, LaunchPoint, LaunchDirection, LaunchRadius, Index, Age,
			View.GetUnitAxis(EAxis::X), View.GetUnitAxis(EAxis::Z), Quad);
		if (bPlaced)
		{
			Component->SetWorldTransform(Quad);
			Instance->SetScalarParameterValue(ComicConfig.LaunchRingAgeParameter, Age);
		}
		Component->SetVisibility(bPlaced);
	}
}

void UHALBallComicFXComponent::StartRecoil(const FHALBallComicFXConfig& ComicConfig, AActor* Launcher, const FLinearColor& Colour)
{
	USphereComponent* Root = Ball.IsValid() ? Ball->GetPhysicsRoot() : nullptr;
	if (!ComicConfig.bLaunchRecoil || !Root || !IsValid(Launcher) || !IsValid(RecoilRingMaterial) || !IsValid(RecoilRingMesh)) { return; }
	if (!IsValid(RecoilRingComponent))
	{
		RecoilRingComponent = CreateTrailMesh(Root, RecoilRingMesh);
		RecoilRingInstance = RecoilRingComponent ? RecoilRingComponent->CreateDynamicMaterialInstance(0, RecoilRingMaterial) : nullptr;
	}
	if (!IsValid(RecoilRingInstance)) { return; }
	RecoilRingInstance->SetVectorParameterValue(ComicConfig.TrailWedgeColorParameter, Colour);
	RecoilCar = Launcher;
	RecoilSeconds = 0;
	bRecoil = true;
	RefreshTick();
	UpdateRecoil(ComicConfig, 0.f);
}

void UHALBallComicFXComponent::StopRecoil()
{
	if (IsValid(RecoilRingComponent)) { RecoilRingComponent->SetVisibility(false); }
	RecoilCar.Reset();
	bRecoil = false;
}

void UHALBallComicFXComponent::UpdateRecoil(const FHALBallComicFXConfig& ComicConfig, float DeltaTime)
{
	if (!bRecoil) { return; }
	RecoilSeconds += FMath::Max(DeltaTime, 0.f);
	const float Age = HALBallComicFX::RecoilRingAge(ComicConfig, RecoilSeconds);
	const AActor* Car = RecoilCar.Get();
	const UPrimitiveComponent* Body = Car ? Cast<UPrimitiveComponent>(Car->GetRootComponent()) : nullptr;
	// Car gone: no ring, rather than one left hanging where the car used to be.
	if (Age < 0 || !Body || !IsValid(RecoilRingComponent) || !IsValid(RecoilRingInstance)) { StopRecoil(); return; }
	// This machine's own view; a top-down one stands in where there is none (nothing is drawn there anyway).
	FVector ViewLocation = Body->Bounds.Origin + FVector(0, 0, 1000);
	FRotator ViewRotation(-90, 0, 0);
	if (const APlayerController* Viewer = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr) { Viewer->GetPlayerViewPoint(ViewLocation, ViewRotation); }
	const FRotationMatrix View(ViewRotation);
	// Local bounds times scale are the car's own length and width whichever way it faces.
	const FVector Extent = Body->CalcBounds(FTransform::Identity).BoxExtent * Body->GetComponentScale().GetAbs();
	FTransform Quad;
	const bool bPlaced = HALBallComicFX::RecoilRingQuad(ComicConfig, Body->Bounds.Origin, Body->GetComponentTransform().GetUnitAxis(EAxis::X),
		float(2. * Extent.X), float(2. * Extent.Y), Age, View.GetUnitAxis(EAxis::X), View.GetUnitAxis(EAxis::Z), Quad);
	if (bPlaced)
	{
		RecoilRingComponent->SetWorldTransform(Quad);
		RecoilRingInstance->SetScalarParameterValue(ComicConfig.RecoilRingAgeParameter, Age);
		if (!ComicConfig.RecoilRingFloorParameter.IsNone())
		{
			RecoilRingInstance->SetScalarParameterValue(ComicConfig.RecoilRingFloorParameter,
				float(ViewLocation.Z - (Body->Bounds.Origin.Z - Body->Bounds.BoxExtent.Z)));
		}
	}
	RecoilRingComponent->SetVisibility(bPlaced);
}

void UHALBallComicFXComponent::StartAim(const FHALBallComicFXConfig& ComicConfig, const FBallRepState& State)
{
	USceneComponent* Root = Ball.IsValid() ? Ball->GetRootComponent() : nullptr;
	if (!IsValid(AimMaterial) || !IsValid(AimMesh) || !Root || !IsValid(State.Holder)) { return; }
	if (!IsValid(AimComponent))
	{
		AimComponent = NewObject<UStaticMeshComponent>(GetOwner());
		if (!AimComponent) { return; }
		AimComponent->SetupAttachment(Root);
		// Placed in world space every frame from the holder's physics body, never from the spinning ball.
		AimComponent->SetUsingAbsoluteLocation(true);
		AimComponent->SetUsingAbsoluteRotation(true);
		AimComponent->SetUsingAbsoluteScale(true);
		AimComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		AimComponent->SetGenerateOverlapEvents(false);
		AimComponent->SetCastShadow(false);
		AimComponent->bReceivesDecals = false;
		AimComponent->SetCanEverAffectNavigation(false);
		AimComponent->SetStaticMesh(AimMesh);
		AimComponent->SetVisibility(false);
		AimComponent->RegisterComponent();
		AimInstance = AimComponent->CreateDynamicMaterialInstance(0, AimMaterial);
	}
	if (!IsValid(AimInstance)) { return; }
	AimInstance->SetVectorParameterValue(ComicConfig.AimColorParameter, ResolveColor(State.Holder, INDEX_NONE));
	AimInstance->SetScalarParameterValue(ComicConfig.AimAspectParameter, ComicConfig.AimLengthWidthFraction / ComicConfig.AimWidthWidthFraction);
	AimHolder = State.Holder;
	AimSeconds = FMath::Max(0.f, Ball->GetCaptureAge());
	bAimActive = true;
	RefreshTick();
	UpdateAim(ComicConfig);
}

void UHALBallComicFXComponent::StopAim()
{
	if (IsValid(AimComponent)) { AimComponent->SetVisibility(false); }
	AimHolder.Reset();
	bAimActive = false;
	RefreshTick();
}

void UHALBallComicFXComponent::RefreshTick()
{
	SetComponentTickEnabled(bElectricChargeHintActive || bAimActive || bTrailWedgeActive || bTrailGhosts || bShellFading || bLaunchBurst || bRecoil
		|| HoldPhase != EHALBallHoldRingPhase::Off);
}

void UHALBallComicFXComponent::StartHold(const FHALBallComicFXConfig& ComicConfig, const FBallRepState& State)
{
	USceneComponent* Root = Ball.IsValid() ? Ball->GetRootComponent() : nullptr;
	const bool bRoof = IsValid(HoldRoofMaterial) && IsValid(HoldRoofMesh);
	const bool bBall = IsValid(HoldBallMaterial) && IsValid(HoldRoofMesh);
	const bool bOutline = IsValid(HoldOutlineMaterial);
	if (!ComicConfig.bHoldRings || !Root || !IsValid(State.Holder) || (!bBall && !bRoof && !bOutline)) { return; }
	// Both marks are owned by the ball and placed in world space every frame: every vehicle class gets them
	// without wiring, and each ball owns its own pair once there is more than one ball in play.
	const auto Detach = [](UPrimitiveComponent* Mark)
	{
		Mark->SetUsingAbsoluteLocation(true);
		Mark->SetUsingAbsoluteRotation(true);
		Mark->SetUsingAbsoluteScale(true);
		Mark->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mark->SetGenerateOverlapEvents(false);
		Mark->SetCastShadow(false);
		Mark->bReceivesDecals = false;
		Mark->SetCanEverAffectNavigation(false);
		Mark->SetVisibility(false);
	};
	if (bBall && !IsValid(HoldBallComponent))
	{
		// A quad rather than a billboard: it faces the camera too, but its roll has to follow the holder's heading.
		HoldBallComponent = NewObject<UStaticMeshComponent>(GetOwner());
		if (HoldBallComponent)
		{
			HoldBallComponent->SetupAttachment(Root);
			Detach(HoldBallComponent);
			HoldBallComponent->SetStaticMesh(HoldRoofMesh);
			HoldBallComponent->RegisterComponent();
			HoldBallInstance = HoldBallComponent->CreateDynamicMaterialInstance(0, HoldBallMaterial);
		}
	}
	if (bRoof && !IsValid(HoldRoofComponent))
	{
		HoldRoofComponent = NewObject<UStaticMeshComponent>(GetOwner());
		if (HoldRoofComponent)
		{
			HoldRoofComponent->SetupAttachment(Root);
			Detach(HoldRoofComponent);
			HoldRoofComponent->SetStaticMesh(HoldRoofMesh);
			HoldRoofComponent->RegisterComponent();
			HoldRoofInstance = HoldRoofComponent->CreateDynamicMaterialInstance(0, HoldRoofMaterial);
		}
	}
	const FLinearColor Colour = ResolveColor(State.Holder, INDEX_NONE);
	HoldColour = Colour;
	if (IsValid(HoldBallInstance))
	{
		HoldBallInstance->SetVectorParameterValue(ComicConfig.HoldColorParameter, Colour);
		// The ball as drawn fills one over the size fraction of the sprite's half extent.
		HoldBallInstance->SetScalarParameterValue(ComicConfig.HoldBallRadiusParameter, 1.f / ComicConfig.HoldBallSizeDiameterFraction);
	}
	if (IsValid(HoldRoofInstance)) { HoldRoofInstance->SetVectorParameterValue(ComicConfig.HoldColorParameter, Colour); }
	HoldHolder = State.Holder;
	HoldSeconds = FMath::Max(0.f, Ball->GetCaptureAge());
	HoldPhase = EHALBallHoldRingPhase::Shown;
	RefreshTick();
	UpdateHold(ComicConfig);
}

void UHALBallComicFXComponent::StopHold(const FHALBallComicFXConfig* ComicConfig, bool bImmediate)
{
	if (HoldPhase == EHALBallHoldRingPhase::Shown && !bImmediate && ComicConfig && ComicConfig->HoldShrinkSeconds > 0)
	{
		HoldPhase = EHALBallHoldRingPhase::Leaving;
		HoldSeconds = 0;
		return;
	}
	if (bImmediate || HoldPhase == EHALBallHoldRingPhase::Shown) { HideHold(); }
}

void UHALBallComicFXComponent::HideHold()
{
	if (IsValid(HoldBallComponent)) { HoldBallComponent->SetVisibility(false); }
	if (IsValid(HoldRoofComponent)) { HoldRoofComponent->SetVisibility(false); }
	if (UWorld* World = GetWorld()) { if (auto* Outline = World->GetSubsystem<UHALHoldOutlineSubsystem>()) { Outline->Hide(this); } }
	HoldHolder.Reset();
	HoldPhase = EHALBallHoldRingPhase::Off;
	RefreshTick();
}

void UHALBallComicFXComponent::UpdateHold(const FHALBallComicFXConfig& ComicConfig)
{
	const float Scale = HALBallComicFX::HoldRingScale(ComicConfig, HoldPhase, HoldSeconds);
	if (HoldPhase == EHALBallHoldRingPhase::Off || (HoldPhase == EHALBallHoldRingPhase::Leaving && Scale <= 0)) { HideHold(); return; }
	const AActor* Holder = HoldHolder.Get();
	const UPrimitiveComponent* Body = Holder ? Cast<UPrimitiveComponent>(Holder->GetRootComponent()) : nullptr;
	// This machine's own view; a top-down one stands in where there is none (nothing is drawn there anyway).
	FVector ViewLocation;
	FRotator ViewRotation(-90, 0, 0);
	if (const APlayerController* Viewer = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr) { Viewer->GetPlayerViewPoint(ViewLocation, ViewRotation); }
	const FRotationMatrix View(ViewRotation);
	const FVector ViewForward = View.GetUnitAxis(EAxis::X);
	const FVector ViewUp = View.GetUnitAxis(EAxis::Z);
	if (IsValid(HoldBallComponent))
	{
		FVector DrawnCentre;
		float DrawnRadius = 0;
		FTransform Quad;
		// The rings stay square to the holder's heading: their long axis is the car's right as seen on screen.
		const bool bPlaced = Body && ResolveDrawnBall(DrawnCentre, DrawnRadius) && HALBallComicFX::HoldBallQuad(DrawnCentre,
			HALBallComicFX::HoldBallHalfSize(ComicConfig, DrawnRadius, Scale), Body->GetComponentTransform().GetUnitAxis(EAxis::Y), ViewForward, ViewUp, Quad);
		if (bPlaced) { HoldBallComponent->SetWorldTransform(Quad); }
		HoldBallComponent->SetVisibility(bPlaced);
	}
	if (IsValid(HoldRoofComponent))
	{
		FTransform Quad;
		bool bPlaced = false;
		if (Body)
		{
			// Local bounds times scale are the car's own length and width whichever way it faces; world bounds give the roof.
			const FVector Extent = Body->CalcBounds(FTransform::Identity).BoxExtent * Body->GetComponentScale().GetAbs();
			bPlaced = HALBallComicFX::HoldMarkerQuad(ComicConfig, Body->Bounds.Origin + FVector(0, 0, FMath::Max(Body->Bounds.BoxExtent.Z, 0.)),
				Body->GetComponentTransform().GetUnitAxis(EAxis::X), float(2. * Extent.X), float(2. * Extent.Y), ViewForward, ViewUp, Scale, Quad);
		}
		if (bPlaced) { HoldRoofComponent->SetWorldTransform(Quad); }
		// Holder gone: no marker, rather than one left hanging where the car used to be.
		HoldRoofComponent->SetVisibility(bPlaced);
	}
	if (IsValid(HoldOutlineMaterial))
	{
		// The outline follows the same pop and shrink; the subsystem finds the holder's meshes and its place on screen.
		auto* Outline = GetWorld() ? GetWorld()->GetSubsystem<UHALHoldOutlineSubsystem>() : nullptr;
		if (Outline && Holder) { Outline->Show(this, HoldHolder.Get(), HoldOutlineMaterial, HoldColour, Scale); }
		else if (Outline) { Outline->Hide(this); }
	}
}

void UHALBallComicFXComponent::UpdateAim(const FHALBallComicFXConfig& ComicConfig)
{
	const AActor* Holder = AimHolder.Get();
	const UPrimitiveComponent* Body = Holder ? Cast<UPrimitiveComponent>(Holder->GetRootComponent()) : nullptr;
	FTransform Quad;
	FVector DrawnCentre;
	float DrawnRadius = 0;
	if (!IsValid(AimComponent) || !Body || !ResolveDrawnBall(DrawnCentre, DrawnRadius) || !HALBallComicFX::AimAnchor(ComicConfig, Body->GetComponentTransform(),
		Body->CalcBounds(FTransform::Identity).BoxExtent * Body->GetComponentScale().GetAbs(), DrawnCentre, DrawnRadius,
		HALBallComicFX::AimPopScale(ComicConfig, AimSeconds), Quad))
	{
		// Holder gone or standing on its nose: draw nothing rather than an arrow that lies about the shot.
		if (IsValid(AimComponent)) { AimComponent->SetVisibility(false); }
		return;
	}
	AimComponent->SetWorldTransform(Quad);
	AimComponent->SetVisibility(true);
}

bool UHALBallComicFXComponent::ResolveDrawnBall(FVector& OutCentre, float& OutRadius) const
{
	const USphereComponent* Root = Ball.IsValid() ? Ball->GetPhysicsRoot() : nullptr;
	if (!Root) { return false; }
	OutCentre = Root->GetComponentLocation();
	OutRadius = Root->GetScaledSphereRadius();
	// The visual mesh is what the player sees: it may be bigger than the physics sphere, and on a client a held
	// ball is drawn from a holder-relative sample rather than at the physics root.
	if (const UStaticMeshComponent* Visual = Ball->GetVisualMesh(); Visual && Visual->GetStaticMesh() && Visual->IsVisible())
	{
		OutCentre = Visual->Bounds.Origin;
		OutRadius = HALBallComicFX::DrawnBallRadius(OutRadius, HALBallComicFX::UnrotatedExtent(*Visual));
	}
	return true;
}

void UHALBallComicFXComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	const FHALBallComicFXConfig* ComicConfig = GetComicConfig();
	if (!ComicConfig) { SetComponentTickEnabled(false); return; }
	if (bElectricChargeHintActive) { UpdateElectricChargeHint(*ComicConfig); }
	if (bTrailWedgeActive) { UpdateTrailWedge(*ComicConfig, DeltaTime); }
	if (bTrailGhosts || bShellFading) { UpdateTrailFades(*ComicConfig, DeltaTime); }
	if (bLaunchBurst) { UpdateLaunchBurst(*ComicConfig, DeltaTime); }
	if (bRecoil) { UpdateRecoil(*ComicConfig, DeltaTime); }
	const float CaptureAge = Ball.IsValid() ? Ball->GetCaptureAge() : -1.f;
	if (bAimActive)
	{
		AimSeconds = CaptureAge >= 0.f ? CaptureAge : AimSeconds + DeltaTime;
		UpdateAim(*ComicConfig);
	}
	if (HoldPhase != EHALBallHoldRingPhase::Off)
	{
		HoldSeconds = HoldPhase == EHALBallHoldRingPhase::Shown && CaptureAge >= 0.f ? CaptureAge : HoldSeconds + DeltaTime;
		UpdateHold(*ComicConfig);
	}
	RefreshTick();
}

void UHALBallComicFXComponent::SyncElectricCharge()
{
	const auto* Config=GetComicConfig();
	bElectricChargeHintActive=Config && Config->bElectricChargeHint && Ball.IsValid() && Ball->IsElectrified();
	if (bElectricChargeHintActive)
	{
		if (!ElectricChargeHint)
		{
			ElectricChargeHint=NewObject<UTextRenderComponent>(Ball.Get(),TEXT("ElectricChargeHint"));
			Ball->AddInstanceComponent(ElectricChargeHint);
			ElectricChargeHint->SetupAttachment(Ball->GetRootComponent());
			ElectricChargeHint->SetAbsolute(true,true,true);
			ElectricChargeHint->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			ElectricChargeHint->SetGenerateOverlapEvents(false);
			ElectricChargeHint->SetCastShadow(false);
			ElectricChargeHint->SetHorizontalAlignment(EHTA_Center);
			ElectricChargeHint->SetVerticalAlignment(EVRTA_TextCenter);
			ElectricChargeHint->RegisterComponent();
		}
		ElectricChargeHint->SetText(FText::FromString(FString::Printf(TEXT("CHARGED +%g"),Ball->GetElectricCharge().BonusDamage)));
		ElectricChargeHint->SetTextRenderColor(Config->ElectricChargeHintColor);
		UpdateElectricChargeHint(*Config);
	}
	else if (ElectricChargeHint) { ElectricChargeHint->SetVisibility(false); }
	RefreshTick();
}
void UHALBallComicFXComponent::UpdateElectricChargeHint(const FHALBallComicFXConfig& Config)
{
	if (!ElectricChargeHint) { return; }
	FVector Centre; float Radius=0;
	const bool bPlaced=Ball.IsValid() && Ball->IsElectrified() && Config.bElectricChargeHint && ResolveDrawnBall(Centre,Radius);
	ElectricChargeHint->SetVisibility(bPlaced);
	if (!bPlaced) { bElectricChargeHintActive=false; return; }
	FVector ViewLocation; FRotator ViewRotation(-90,0,0);
	if (GetWorld())
	{
		for (auto It=GetWorld()->GetPlayerControllerIterator();It;++It)
		{ if (const auto* PC=It->Get(); PC && PC->IsLocalController()) { PC->GetPlayerViewPoint(ViewLocation,ViewRotation); break; } }
	}
	const FRotationMatrix View(ViewRotation);
	const FVector Up=View.GetUnitAxis(EAxis::Z);
	ElectricChargeHint->SetWorldLocationAndRotation(Centre+Up*(Radius*Config.ElectricChargeHintLiftRadiusFraction),
		FRotationMatrix::MakeFromXZ(-View.GetUnitAxis(EAxis::X),Up).Rotator());
	ElectricChargeHint->SetWorldSize(FMath::Max(12.f,Radius*Config.ElectricChargeHintSizeRadiusFraction));
}
