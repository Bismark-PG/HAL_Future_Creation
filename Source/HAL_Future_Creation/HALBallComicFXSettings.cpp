#include "HALBallComicFXSettings.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraSystem.h"
#include "Misc/PackageName.h"

bool FHALBallComicFXConfig::Validate(FString& Error) const
{
	Error.Reset();
	if (!bEnabled) { return true; }
	if (bElectricChargeHint && (!FMath::IsFinite(ElectricChargeHintSizeRadiusFraction) || ElectricChargeHintSizeRadiusFraction<.1f
		|| ElectricChargeHintSizeRadiusFraction>2 || !FMath::IsFinite(ElectricChargeHintLiftRadiusFraction)
		|| ElectricChargeHintLiftRadiusFraction<0 || ElectricChargeHintLiftRadiusFraction>5))
	{ Error=TEXT("Electric charge text size must be [.1,2] and screen-up offset [0,5] visible-ball radii."); return false; }
	if (bTrail && !TrailSystem.IsNull())
	{
		if (TrailColorParameter.IsNone() || TrailWidthParameter.IsNone())
		{ Error = TEXT("Ink trail colour and width parameter names must be set while a trail system is assigned."); return false; }
		if (!FMath::IsFinite(TrailWidthDiameterFraction) || TrailWidthDiameterFraction <= 0)
		{ Error = TEXT("Ink trail width fraction must be positive."); return false; }
	}
	if (bTrail && !TrailWedgeMaterial.IsNull())
	{
		if (TrailWedgeMesh.IsNull()) { Error = TEXT("Triangle trail needs a quad mesh while a material is assigned."); return false; }
		if (!FMath::IsFinite(TrailWidthDiameterFraction) || TrailWidthDiameterFraction <= 0 || !FMath::IsFinite(TrailWedgeLengthSeconds)
			|| TrailWedgeLengthSeconds <= 0 || !FMath::IsFinite(TrailWedgeMaxLengthDiameters) || TrailWedgeMaxLengthDiameters <= 0
			|| !FMath::IsFinite(TrailWedgeMinLengthDiameters) || TrailWedgeMinLengthDiameters < 0
			|| TrailWedgeMinLengthDiameters > TrailWedgeMaxLengthDiameters || !FMath::IsFinite(TrailWedgeMinSpeed) || TrailWedgeMinSpeed < 0 || !FMath::IsFinite(TrailWedgeStartRadiusFraction)
			|| TrailWedgeStartRadiusFraction < 0 || !FMath::IsFinite(TrailWedgeLeadRadiusFraction) || TrailWedgeLeadRadiusFraction < 0)
		{ Error = TEXT("Triangle trail width, length time and longest length must be positive; shortest length, speed gate and start offset must not be negative, and shortest must not exceed longest."); return false; }
		if (TrailWedgeColorParameter.IsNone() || TrailWedgeAspectParameter.IsNone()) { Error = TEXT("Triangle trail parameter names must be set."); return false; }
	}
	if (bTrail && !TrailShellMaterial.IsNull())
	{
		if (TrailShellMesh.IsNull()) { Error = TEXT("Flame shell needs a sphere mesh while a material is assigned."); return false; }
		if (!FMath::IsFinite(TrailShellFrontRadii) || TrailShellFrontRadii <= 1 || !FMath::IsFinite(TrailShellBackRadii) || TrailShellBackRadii <= 1
			|| !FMath::IsFinite(TrailShellSideRadii) || TrailShellSideRadii <= 1 || !FMath::IsFinite(TrailWedgeMinSpeed) || TrailWedgeMinSpeed < 0)
		{ Error = TEXT("Flame shell front, back and side sizes must be larger than the ball (above one radius)."); return false; }
		if (TrailWedgeColorParameter.IsNone()) { Error = TEXT("Flame shell colour parameter name must be set."); return false; }
	}
	if (bTrail && (!TrailWedgeMaterial.IsNull() || !TrailShellMaterial.IsNull())
		&& (!FMath::IsFinite(TrailFadeSeconds) || TrailFadeSeconds < 0 || !FMath::IsFinite(TrailLengthBlendSpeed) || TrailLengthBlendSpeed < 0
			|| !FMath::IsFinite(TrailBounceAngleDegrees) || TrailBounceAngleDegrees <= 0 || TrailBounceAngleDegrees > 180 || TrailGhostMax < 1))
	{ Error = TEXT("Trail dissolve time and length blend speed must not be negative, the bounce angle must be within (0, 180] degrees and at least one left-behind trail must be allowed."); return false; }
	if (bLaunchBurst && !LaunchRingMaterial.IsNull())
	{
		if (LaunchRingMesh.IsNull()) { Error = TEXT("Launch burst needs a quad mesh while a material is assigned."); return false; }
		if (LaunchRingCount < 1 || !FMath::IsFinite(LaunchRingSeconds) || LaunchRingSeconds <= 0 || !FMath::IsFinite(LaunchRingStaggerSeconds)
			|| LaunchRingStaggerSeconds < 0 || !FMath::IsFinite(LaunchRingNextScale) || LaunchRingNextScale <= 0 || LaunchRingNextScale > 1
			|| !FMath::IsFinite(LaunchRingStartDiameters) || LaunchRingStartDiameters <= 0 || !FMath::IsFinite(LaunchRingEndDiameters)
			|| LaunchRingEndDiameters < LaunchRingStartDiameters || !FMath::IsFinite(LaunchRingSquash) || LaunchRingSquash <= 0 || LaunchRingSquash > 1
			|| !FMath::IsFinite(LaunchRingStartOffsetRadii) || !FMath::IsFinite(LaunchRingTravelDiameters) || LaunchRingTravelDiameters < 0
			|| !FMath::IsFinite(LaunchRingEasePower) || LaunchRingEasePower < 1 || !FMath::IsFinite(LaunchRingQuadFill) || LaunchRingQuadFill <= 0
			|| LaunchRingQuadFill >= 1 || !FMath::IsFinite(LaunchRingWaitSeconds) || LaunchRingWaitSeconds < 0 || !FMath::IsFinite(TrailWedgeMinSpeed)
			|| TrailWedgeMinSpeed < 0)
		{ Error = TEXT("Launch burst needs at least one ring, a positive life and sizes with the end no smaller than the start, a squash and next ring scale within (0, 1], a quad fill within (0, 1), and stagger, travel and wait times that are not negative."); return false; }
		if (TrailWedgeColorParameter.IsNone() || LaunchRingAgeParameter.IsNone()) { Error = TEXT("Launch burst colour and age parameter names must be set."); return false; }
	}
	if (bLaunchRecoil && !RecoilRingMaterial.IsNull())
	{
		if (RecoilRingMesh.IsNull()) { Error = TEXT("Launch recoil needs a quad mesh while a material is assigned."); return false; }
		if (!FMath::IsFinite(RecoilRingSeconds) || RecoilRingSeconds <= 0 || !FMath::IsFinite(RecoilRingStartWidths) || RecoilRingStartWidths <= 0
			|| !FMath::IsFinite(RecoilRingEndWidths) || RecoilRingEndWidths < RecoilRingStartWidths || !FMath::IsFinite(RecoilRingSquash)
			|| RecoilRingSquash <= 0 || RecoilRingSquash > 1 || !FMath::IsFinite(RecoilRingStartLengths) || !FMath::IsFinite(RecoilRingEndLengths)
			|| RecoilRingEndLengths > RecoilRingStartLengths || !FMath::IsFinite(RecoilRingEasePower) || RecoilRingEasePower < 1
			|| !FMath::IsFinite(RecoilRingQuadFill) || RecoilRingQuadFill <= 0 || RecoilRingQuadFill >= 1)
		{ Error = TEXT("Launch recoil needs a positive life, sizes with the end no smaller than the start, an end place no further ahead than the start, a squash within (0, 1] and a quad fill within (0, 1)."); return false; }
		if (TrailWedgeColorParameter.IsNone() || RecoilRingAgeParameter.IsNone()) { Error = TEXT("Launch recoil colour and age parameter names must be set."); return false; }
	}
	if (bAim && !AimMaterial.IsNull())
	{
		if (AimMesh.IsNull()) { Error = TEXT("Aim arrow needs a quad mesh while a material is assigned."); return false; }
		if (!FMath::IsFinite(AimLengthWidthFraction) || AimLengthWidthFraction <= 0 || !FMath::IsFinite(AimWidthWidthFraction) || AimWidthWidthFraction <= 0
			|| !FMath::IsFinite(AimGapWidthFraction) || AimGapWidthFraction < 0 || !FMath::IsFinite(AimGroundLiftCm) || AimGroundLiftCm < 0)
		{ Error = TEXT("Aim arrow size must be positive and its offsets must not be negative."); return false; }
		if (!FMath::IsFinite(AimPopSeconds) || AimPopSeconds < 0 || !FMath::IsFinite(AimPopOvershoot) || AimPopOvershoot < 1)
		{ Error = TEXT("Aim arrow pop time must not be negative and its overshoot must be at least one."); return false; }
		if (AimColorParameter.IsNone() || AimAspectParameter.IsNone()) { Error = TEXT("Aim arrow colour and aspect parameter names must be set."); return false; }
	}
	if (bHoldRings && !HoldOutlineMaterial.IsNull() && (HoldOutlineFirstStencil < 1 || HoldOutlineFirstStencil > 252
		|| !FMath::IsFinite(HoldOutlineReachWidths) || HoldOutlineReachWidths <= 0 || !FMath::IsFinite(HoldOutlineDepthToleranceCm)
		|| HoldOutlineDepthToleranceCm < 0 || HoldOutlineDepthToleranceParameter.IsNone()))
	{ Error = TEXT("Holder outline needs four stencil values within 1 to 255, a positive reach, a depth tolerance that is not negative and its parameter name."); return false; }
	if (bHoldRings && (!HoldBallMaterial.IsNull() || !HoldRoofMaterial.IsNull() || !HoldOutlineMaterial.IsNull()))
	{
		if (HoldRoofMesh.IsNull() && (!HoldBallMaterial.IsNull() || !HoldRoofMaterial.IsNull()))
		{ Error = TEXT("Hold rings and holder marker need a quad mesh while a material is assigned."); return false; }
		// At one diameter or less the sprite has no room outside the ball for the rings.
		if (!FMath::IsFinite(HoldBallSizeDiameterFraction) || HoldBallSizeDiameterFraction <= 1 || !FMath::IsFinite(HoldRoofSizeWidthFraction)
			|| HoldRoofSizeWidthFraction <= 0 || !FMath::IsFinite(HoldMarkerLiftWidthFraction) || HoldMarkerLiftWidthFraction < 0
			|| !FMath::IsFinite(HoldMarkerBackLengthFraction) || HoldMarkerBackLengthFraction < 0)
		{ Error = TEXT("Hold ring sizes must be positive, the ball sprite must be wider than the ball, and the roof lift must not be negative."); return false; }
		if (!FMath::IsFinite(HoldPopSeconds) || HoldPopSeconds < 0 || !FMath::IsFinite(HoldPopOvershoot) || HoldPopOvershoot < 1
			|| !FMath::IsFinite(HoldShrinkSeconds) || HoldShrinkSeconds < 0)
		{ Error = TEXT("Hold ring pop and shrink times must not be negative and the overshoot must be at least one."); return false; }
		if (HoldColorParameter.IsNone() || HoldBallRadiusParameter.IsNone()) { Error = TEXT("Hold ring parameter names must be set."); return false; }
	}
	if (bIncomingWarning && (!FMath::IsFinite(IncomingMaximumSeconds) || IncomingMaximumSeconds <= 0 || !FMath::IsFinite(IncomingMissDistanceCm)
		|| IncomingMissDistanceCm <= 0 || !FMath::IsFinite(IncomingMinimumSpeed) || IncomingMinimumSpeed < 0
		|| !FMath::IsFinite(IncomingArrowScreenFraction) || IncomingArrowScreenFraction <= 0 || !FMath::IsFinite(IncomingEdgeInsetFraction)
		|| IncomingEdgeInsetFraction < 0 || !FMath::IsFinite(IncomingConfirmSeconds) || IncomingConfirmSeconds < 0
		|| !FMath::IsFinite(IncomingMinimumShowSeconds) || IncomingMinimumShowSeconds < 0 || IncomingMaximumArrows <= 0
		|| !FMath::IsFinite(IncomingPopSeconds) || IncomingPopSeconds < 0 || !FMath::IsFinite(IncomingBoilFps) || IncomingBoilFps < 0
		|| !FMath::IsFinite(IncomingWobbleDegrees) || IncomingWobbleDegrees < 0))
	{ Error = TEXT("Incoming warning window, distances, sizes and counts must be finite and positive."); return false; }
	return true;
}

#if WITH_EDITOR
bool UHALBallComicFXSettings::CollectCookPackages(TArray<FName>& Packages, FString& Error) const
{
	Error.Reset();
	if (!Comic.Validate(Error)) { return false; }
	if (!Comic.bEnabled) { return true; }
	const auto Root = [&Packages, &Error](const FSoftObjectPath& Path, bool bLoaded, const TCHAR* Label)
	{
		const FString Package = Path.GetLongPackageName();
		if (!FPackageName::IsValidLongPackageName(Package) || !bLoaded)
		{ Error = FString::Printf(TEXT("%s %s: missing package or wrong asset class."), Label, *Path.ToString()); return false; }
		Packages.AddUnique(FName(*Package));
		return true;
	};
	if (Comic.bTrail && !Comic.TrailSystem.IsNull()
		&& !Root(Comic.TrailSystem.ToSoftObjectPath(), Comic.TrailSystem.LoadSynchronous() != nullptr, TEXT("Ball ink trail system"))) { return false; }
	if (Comic.bTrail && !Comic.TrailWedgeMaterial.IsNull()
		&& (!Root(Comic.TrailWedgeMaterial.ToSoftObjectPath(), Comic.TrailWedgeMaterial.LoadSynchronous() != nullptr, TEXT("Ball triangle trail material"))
			|| !Root(Comic.TrailWedgeMesh.ToSoftObjectPath(), Comic.TrailWedgeMesh.LoadSynchronous() != nullptr, TEXT("Ball triangle trail mesh")))) { return false; }
	if (Comic.bTrail && !Comic.TrailShellMaterial.IsNull()
		&& (!Root(Comic.TrailShellMaterial.ToSoftObjectPath(), Comic.TrailShellMaterial.LoadSynchronous() != nullptr, TEXT("Ball flame shell material"))
			|| !Root(Comic.TrailShellMesh.ToSoftObjectPath(), Comic.TrailShellMesh.LoadSynchronous() != nullptr, TEXT("Ball flame shell mesh")))) { return false; }
	if (Comic.bLaunchBurst && !Comic.LaunchRingMaterial.IsNull()
		&& (!Root(Comic.LaunchRingMaterial.ToSoftObjectPath(), Comic.LaunchRingMaterial.LoadSynchronous() != nullptr, TEXT("Ball launch ring material"))
			|| !Root(Comic.LaunchRingMesh.ToSoftObjectPath(), Comic.LaunchRingMesh.LoadSynchronous() != nullptr, TEXT("Ball launch ring mesh")))) { return false; }
	if (Comic.bLaunchRecoil && !Comic.RecoilRingMaterial.IsNull()
		&& (!Root(Comic.RecoilRingMaterial.ToSoftObjectPath(), Comic.RecoilRingMaterial.LoadSynchronous() != nullptr, TEXT("Ball recoil ring material"))
			|| !Root(Comic.RecoilRingMesh.ToSoftObjectPath(), Comic.RecoilRingMesh.LoadSynchronous() != nullptr, TEXT("Ball recoil ring mesh")))) { return false; }
	if (Comic.bAim && !Comic.AimMaterial.IsNull()
		&& (!Root(Comic.AimMaterial.ToSoftObjectPath(), Comic.AimMaterial.LoadSynchronous() != nullptr, TEXT("Ball aim arrow material"))
			|| !Root(Comic.AimMesh.ToSoftObjectPath(), Comic.AimMesh.LoadSynchronous() != nullptr, TEXT("Ball aim arrow mesh")))) { return false; }
	if (Comic.bHoldRings && !Comic.HoldBallMaterial.IsNull()
		&& !Root(Comic.HoldBallMaterial.ToSoftObjectPath(), Comic.HoldBallMaterial.LoadSynchronous() != nullptr, TEXT("Ball hold ring material"))) { return false; }
	if (Comic.bHoldRings && !Comic.HoldOutlineMaterial.IsNull()
		&& !Root(Comic.HoldOutlineMaterial.ToSoftObjectPath(), Comic.HoldOutlineMaterial.LoadSynchronous() != nullptr, TEXT("Holder outline material"))) { return false; }
	if (Comic.bHoldRings && !Comic.HoldRoofMaterial.IsNull()
		&& (!Root(Comic.HoldRoofMaterial.ToSoftObjectPath(), Comic.HoldRoofMaterial.LoadSynchronous() != nullptr, TEXT("Holder marker material"))
			|| !Root(Comic.HoldRoofMesh.ToSoftObjectPath(), Comic.HoldRoofMesh.LoadSynchronous() != nullptr, TEXT("Holder marker mesh")))) { return false; }
	return true;
}
#endif
