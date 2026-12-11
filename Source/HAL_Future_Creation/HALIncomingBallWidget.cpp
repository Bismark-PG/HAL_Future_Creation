#include "HALIncomingBallWidget.h"
#include "HALMatchAudio.h"
#include "BasicBallActor.h"
#include "HALBallPresentationComponent.h"
#include "HALGameFlowPermissions.h"
#include "HALHomingBall.h"
#include "HALMatchBallLifecycle.h"
#include "HALSpecialBallPad.h"
#include "HALMatchGameState.h"
#include "HALPlayerController.h"
#include "HALPlayerIdentitySettings.h"
#include "HALPlayerState.h"
#include "HALRoomComponent.h"
#include "HALSmokeScreenTypes.h"
#include "HALVehiclePresentationComponent.h"
#include "ConvexVolume.h"
#include "TestVehiclePawn.h"
#include "HALBallComicFXSettings.h"
#include "HALMagnetBeamPresentationComponent.h"
#include "VehicleHealthComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/App.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "SceneView.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "HAL/IConsoleManager.h"

// Off by default. A single player cannot be shot at by someone else, so this is the only way to look at the arrow
// alone: it also announces this player's own shots and balls that are still on screen. Presentation only.
static TAutoConsoleVariable<int32> CVarHALIncomingBallDebug(TEXT("hal.IncomingBallDebug"), 0,
	TEXT("1 = the incoming ball arrow also shows for the local player's own launched balls and for balls on screen."));

bool HALIncomingBall::IsIncoming(const FHALBallComicFXConfig& Config, const FVector& BallLocation, const FVector& BallVelocity,
	const FVector& VehicleLocation, float& OutSecondsToArrival)
{
	OutSecondsToArrival = 0;
	if (BallLocation.ContainsNaN() || BallVelocity.ContainsNaN() || VehicleLocation.ContainsNaN()) { return false; }
	const FVector2D Offset(VehicleLocation.X - BallLocation.X, VehicleLocation.Y - BallLocation.Y);
	const FVector2D Velocity(BallVelocity.X, BallVelocity.Y);
	const double SpeedSquared = Velocity.SizeSquared();
	if (SpeedSquared < FMath::Square(double(Config.IncomingMinimumSpeed))) { return false; }
	const double Seconds = FVector2D::DotProduct(Offset, Velocity) / SpeedSquared;
	if (Seconds <= 0 || Seconds > Config.IncomingMaximumSeconds) { return false; }
	if ((Offset - Velocity * Seconds).SizeSquared() > FMath::Square(double(Config.IncomingMissDistanceCm))) { return false; }
	OutSecondsToArrival = float(Seconds);
	return true;
}

FVector2D HALIncomingBall::EdgePoint(const FVector2D& Direction, float InsetFraction)
{
	const double Half = .5 - FMath::Clamp(double(InsetFraction), 0., .45);
	const FVector2D Unit = Direction.GetSafeNormal();
	if (Unit.IsNearlyZero()) { return FVector2D(.5, .5); }
	// Scale the ray until it touches the inset frame on whichever axis it reaches first.
	const double Scale = Half / FMath::Max(FMath::Abs(Unit.X), FMath::Abs(Unit.Y));
	return FVector2D(.5, .5) + Unit * Scale;
}

TSharedRef<SWidget> UHALIncomingBallWidget::RebuildWidget() { return SNew(SBox); }

void UHALIncomingBallWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UHALIncomingBallWidget::BeginSupplyNotice(const AHALSpecialBall& Ball, FVector DropCenter, double ServerTime, uint32 DeliverySequence)
{
	if (ServerTime < SupplyTime) { return; }
	SupplyTime = ServerTime;
	SupplyBall.Reset();
	const ULocalPlayer* Player = GetOwningLocalPlayer();
	FSceneViewProjectionData View;
	if (!HALGameFlow::Permissions(GetWorld()).bWorldInteractions || !Player || !Player->ViewportClient || !Player->ViewportClient->Viewport
		|| !Player->GetProjectionData(Player->ViewportClient->Viewport, View)) { return; }
	// Decide once in this camera. Panning away from a drop that was visible must never open a new edge notice.
	const float Width = GetDefault<UHALMatchBallSettings>()->SupplyNoticeScreenFraction;
	if (FHALPrimaryBallIndicator::Project(View.ComputeViewProjectionMatrix(), View.GetConstrainedViewRect().Size(),
		DropCenter, Ball.GetConfiguredSphereRadius(), Width, false))
	{
		SupplyBall = &Ball;
		SupplySequence = DeliverySequence;
	}
}

void UHALIncomingBallWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	const FHALBallComicFXConfig& Settings = GetDefault<UHALBallComicFXSettings>()->Comic;
	const APlayerController* PC = GetOwningPlayer();
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	const UVehicleHealthComponent* Health = Pawn ? Pawn->FindComponentByClass<UVehicleHealthComponent>() : nullptr;
	const bool bWarn = Settings.bEnabled && Settings.bIncomingWarning && Pawn
		&& (!Health || !Health->IsHealthReady() || Health->GetCurrentHP() > 0);
	UWorld* World = GetWorld();
	const auto* Match = World ? World->GetGameState<AHALMatchGameState>() : nullptr;
	const FHALFlowPermissions Flow = HALGameFlow::Permissions(World);
	const bool bLocatePrimary = Flow.bWorldInteractions && (!Match || Match->GetMatchPhase() != EHALMatchPhase::Finished);
	PrimaryIndicator.Reset();
	SpecialIndicators.Reset();
	SupplyIndicator.Reset();
	LocalCarMarker.Reset();
	const auto* Player = PC ? PC->GetLocalPlayer() : nullptr;
	FSceneViewProjectionData View;
	if (!World || !Player || !Player->ViewportClient || !Player->ViewportClient->Viewport
		|| !Player->GetProjectionData(Player->ViewportClient->Viewport, View) || View.GetConstrainedViewRect().IsEmpty())
	{ Arrows.Reset(); SupplyBall.Reset(); Opponents.Reset(); return; }
	UpdateLocalCarMarker(View);
	if (!bLocatePrimary && !bWarn) { Arrows.Reset(); SupplyBall.Reset(); Opponents.Reset(); return; }
	if (!bWarn) { Arrows.Reset(); }
	const FIntPoint ViewSize = View.GetConstrainedViewRect().Size();
	const int32 ViewX = ViewSize.X, ViewY = ViewSize.Y;
	const FIntRect LocalRect(FIntPoint::ZeroValue,ViewSize);
	const FMatrix ViewProjection = View.ComputeViewProjectionMatrix();
	const UHALMatchBallSettings* BallSettings = GetDefault<UHALMatchBallSettings>();
	const bool bShowScoreStrip = Flow.bRoomEnabled && Match && Match->GetMatchPhase() == EHALMatchPhase::Playing;
	const double ServerNow = Match ? Match->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
	const double SupplyAge = ServerNow - SupplyTime;
	if (!bLocatePrimary || BallSettings->SupplyNoticeSeconds <= 0.f || SupplyAge >= BallSettings->SupplyNoticeSeconds)
	{ SupplyBall.Reset(); }
	const float BadgeWidth = FMath::Clamp(BallSettings->SpecialBadgeScreenFraction, .025f, .07f);
	const ABasicBallActor* Primary = nullptr;
	int32 MarkedCount = 0;
	const int32 OwnPlayerId = PC->PlayerState ? PC->PlayerState->GetPlayerId() : INDEX_NONE;
	const bool bDebug = CVarHALIncomingBallDebug.GetValueOnGameThread() != 0;
	for (FHALIncomingBallArrow& Arrow : Arrows) { Arrow.SecondsToArrival = -1; }
	for (TActorIterator<ABasicBallActor> It(World); It; ++It)
	{
		const ABasicBallActor* Ball = *It;
		if (Ball->IsActorBeingDestroyed()) { continue; }
		if (bLocatePrimary && Ball->IsPrimaryMatchBall()) { Primary = Ball; ++MarkedCount; }
		if (bLocatePrimary && !Ball->IsHidden())
		{
			const auto* Special = Cast<AHALSpecialBall>(Ball);
			if (Special && Special->IsActiveForPresentation())
			{
				const auto Kind = HALSpecialBall::KindOf(*Special);
				const bool bFree = Ball->GetBallState() == EBasicBallState::Free;
				const float MarkScale = FHALSpecialBallIndicator::WorldScale(Kind, Ball->GetBallState());
				const FVector Center = Ball->GetVisualMesh()->GetComponentLocation();
				const float Radius = Ball->GetConfiguredSphereRadius();
				if (MarkScale > 0.f)
				{
					auto Mark = FHALSpecialBallIndicator::AboveBall(Kind, ViewProjection, ViewSize, View.ViewRotationMatrix.GetColumn(1),
						Center, Radius, BadgeWidth*MarkScale, bShowScoreStrip);
					if (Mark) { SpecialIndicators.Add(*Mark); }
				}
				if (Special == SupplyBall.Get())
				{
					const auto Edge = FHALPrimaryBallIndicator::Project(ViewProjection, ViewSize, Center, Radius,
						BallSettings->SupplyNoticeScreenFraction, bShowScoreStrip);
					if (!bFree || !Edge || Ball->GetBallStateSequence() != SupplySequence) { SupplyBall.Reset(); }
					else
					{
						SupplyIndicator = FHALSpecialBallIndicator{Kind, Edge->Position, Edge->SizeFraction, Edge->Direction,
							FHALSpecialBallIndicator::SupplyBrightness(SupplyAge, BallSettings->SupplyNoticePulseHz,
								BallSettings->SupplyNoticeMinBrightness)};
					}
				}
			}
		}
		if (!bWarn) { continue; }
		const FBallRepState State = Ball->GetBallRepState();
		const USphereComponent* Root = Ball->GetPhysicsRoot();
		const bool bOwnShot = State.LastLauncherPawn.Get() == Pawn || (OwnPlayerId != INDEX_NONE && State.LastLauncherPlayerId == OwnPlayerId);
		if (State.State != EBasicBallState::Launched || !Root || (bOwnShot && !bDebug)) { continue; }
		const auto* Missile = Cast<AHALHomingBall>(Ball);
		const FVector Center = Missile ? Missile->GetVisualMesh()->GetComponentLocation() : Ball->GetActorLocation();
		float Seconds = 0;
		if (Missile)
		{
			if (Missile->GetLockedVehicle() != Pawn || !Missile->GetHomingType()) { continue; }
			Seconds = FVector::Dist2D(Center, Pawn->GetActorLocation()) /
				FMath::Max(double(Missile->GetHomingType()->InitialSpeed), Missile->GetBallPresentation()->GetDisplayedVelocity().Size2D());
		}
		else if (!HALIncomingBall::IsIncoming(Settings, Ball->GetActorLocation(), Root->GetComponentVelocity(), Pawn->GetActorLocation(), Seconds))
		{
			if (!bDebug) { continue; }
			Seconds = 0;
		}
		FVector2D Screen = FVector2D::ZeroVector;
		const bool bProjected = FSceneView::ProjectWorldToScreen(Center, LocalRect, ViewProjection, Screen);
		const FVector2D Fraction(Screen.X / ViewX, Screen.Y / ViewY);
		if ((Missile || !bDebug) && bProjected && Fraction.X >= 0 && Fraction.X <= 1 && Fraction.Y >= 0 && Fraction.Y <= 1) { continue; }
		FVector2D OwnScreen;
		if (!FSceneView::ProjectWorldToScreen(Pawn->GetActorLocation(), LocalRect, ViewProjection, OwnScreen)) { continue; }
		FVector2D EdgeDirection = Fraction - FVector2D(.5, .5);
		FVector2D Bearing = (Screen - OwnScreen).GetSafeNormal();
		if (!bProjected)
		{
			if (!Missile) { continue; }
			FVector Eye;
			FRotator Rotation;
			PC->GetPlayerViewPoint(Eye, Rotation);
			const FVector InView = Rotation.UnrotateVector(Center - Eye);
			Bearing = FVector2D(InView.Y, -InView.Z).GetSafeNormal();
			if (Bearing.IsNearlyZero()) { Bearing = FVector2D(0., 1.); }
			EdgeDirection = FVector2D(Bearing.X / ViewX, Bearing.Y / ViewY);
		}
		FHALIncomingBallArrow* Arrow = Arrows.FindByPredicate([Ball](const FHALIncomingBallArrow& Item) { return Item.Ball.Get() == Ball; });
		if (!Arrow) { Arrow = &Arrows.AddDefaulted_GetRef(); Arrow->Ball = Ball; }
		Arrow->Direction = Bearing;
		Arrow->Position = HALIncomingBall::EdgePoint(EdgeDirection, Settings.IncomingEdgeInsetFraction);
		Arrow->SecondsToArrival = Seconds;
		if (Missile)
		{
			const auto& Type = *Missile->GetHomingType();
			if (Missile->GetLockedVehicle()==Pawn && HALSound::IsListener(Pawn))
			{
				if (auto* Mixer=HALSound::Get(Missile)) { Mixer->Shot(Missile,EHALMatchSound::MissileOffscreenWarning,FVector::ZeroVector,1.f,true,&Type); }
			}
			Arrow->bMissileLock = true;
			Arrow->bShown = true;
			Arrow->Color = Type.CoronaColor;
			Arrow->MissileSize = Type.WarningScreenFraction;
			// Follow the same bearing around the bottom-centre energy meter; taper back to the normal frame at its sides.
			const double CentreWeight = 1. - FMath::SmoothStep(.11, .22, FMath::Abs(Arrow->Position.X - .5));
			const double Bottom = 1. - CentreWeight * (Type.WarningBottomInset + Type.WarningScreenFraction * .65);
			if (Arrow->Position.Y > Bottom)
			{
				const FVector2D Centre(.5, .5);
				Arrow->Position = Centre + (Arrow->Position - Centre) * ((Bottom - .5) / (Arrow->Position.Y - .5));
			}
			const float Urgency = 1.f - FMath::Clamp(Seconds / Type.WarningApproachSeconds, 0.f, 1.f);
			Arrow->PulsePhase = FMath::Frac(Arrow->PulsePhase + InDeltaTime * (1.4f + 3.f * Urgency));
			continue;
		}
		const auto* Beam = Ball->FindComponentByClass<UHALMagnetBeamPresentationComponent>();
		Arrow->Color = Beam ? Beam->ResolveIdentityColor(State.LastLauncherPawn, State.LastLauncherPlayerId) : FLinearColor::White;
	}
	for (int32 Index = Arrows.Num() - 1; Index >= 0; --Index)
	{
		FHALIncomingBallArrow& Arrow = Arrows[Index];
		const bool bHolds = Arrow.SecondsToArrival >= 0 && Arrow.Ball.IsValid();
		if (bHolds) { Arrow.ConfirmedSeconds += InDeltaTime; }
		if (Arrow.bShown) { Arrow.ShownSeconds += InDeltaTime; }
		// Hysteresis: confirm before showing, then stay for a minimum time, so a grazing ball never flickers.
		if (!Arrow.bShown && bHolds && Arrow.ConfirmedSeconds >= Settings.IncomingConfirmSeconds) { Arrow.bShown = true; Arrow.ShownSeconds = 0; }
		if (!bHolds && (Arrow.bMissileLock || !Arrow.bShown || Arrow.ShownSeconds >= Settings.IncomingMinimumShowSeconds || !Arrow.Ball.IsValid())) { Arrows.RemoveAt(Index); }
	}
	// Soonest first; only the most urgent few are drawn.
	Arrows.Sort([](const FHALIncomingBallArrow& A, const FHALIncomingBallArrow& B)
	{
		if (A.bMissileLock != B.bMissileLock) { return A.bMissileLock; }
		return (A.SecondsToArrival < 0 ? MAX_flt : A.SecondsToArrival) < (B.SecondsToArrival < 0 ? MAX_flt : B.SecondsToArrival);
	});
	if (MarkedCount == 1)
	{
		const auto* Mesh = Primary->GetVisualMesh();
		const FVector Center = Mesh ? Mesh->Bounds.Origin : Primary->GetActorLocation();
		PrimaryIndicator = FHALPrimaryBallIndicator::Project(ViewProjection,ViewSize,Center,Primary->GetPhysicsRoot()->GetScaledSphereRadius(),
			GetDefault<UHALMatchBallSettings>()->PrimaryArrowScreenFraction, bShowScoreStrip);
	}
	if (PrimaryIndicator)
	{
		// Keep a nearby danger arrow readable. Slide the ball medallion inward on its own bearing.
		const FVector2D Pixels(ViewSize);
		const double IconRadius = .73 * FMath::Min(ViewX,ViewY) * PrimaryIndicator->SizeFraction;
		int32 NormalWarnings = 0;
		for (const FHALIncomingBallArrow& Warning : Arrows)
		{
			if (!Warning.bShown) { continue; }
			if (!Warning.bMissileLock && ++NormalWarnings > Settings.IncomingMaximumArrows) { break; }
			const double WarningRadius = ViewY * (Warning.bMissileLock ? Warning.MissileSize : Settings.IncomingArrowScreenFraction) * .85;
			const FVector2D Delta = (PrimaryIndicator->Position - Warning.Position) * Pixels;
			const double Gap = IconRadius + WarningRadius + 2.;
			if (Delta.SizeSquared() < Gap * Gap)
			{
				const FVector2D Dir = PrimaryIndicator->Direction;
				PrimaryIndicator->Position -= Dir * (Gap + FVector2D::DotProduct(Delta,Dir)) / Pixels;
			}
		}
	}
	if (SupplyIndicator)
	{
		const FVector2D Pixels(ViewSize);
		const double Short = FMath::Min(ViewX, ViewY);
		auto Overlaps = [&](FVector2D Position, double Radius)
		{
			return ((SupplyIndicator->Position - Position)*Pixels).Size() < Short*SupplyIndicator->SizeFraction*.84 + Radius + 3.;
		};
		bool bCrowded = PrimaryIndicator && Overlaps(PrimaryIndicator->Position, Short*PrimaryIndicator->SizeFraction*.73);
		int32 NormalWarnings = 0;
		for (const FHALIncomingBallArrow& Warning : Arrows)
		{
			if (!Warning.bShown) { continue; }
			if (!Warning.bMissileLock && ++NormalWarnings > Settings.IncomingMaximumArrows) { break; }
			bCrowded |= Overlaps(Warning.Position, ViewY*(Warning.bMissileLock ? Warning.MissileSize : Settings.IncomingArrowScreenFraction)*.85);
		}
		if (bCrowded) { SupplyIndicator.Reset(); }
	}
	const auto* Room = bLocatePrimary && Match ? Match->GetRoom() : nullptr;
	UpdateOpponents(Room ? &Room->GetData() : nullptr, ViewProjection, ViewSize, Settings, InDeltaTime);
}

void UHALIncomingBallWidget::UpdateOpponents(const FHALRoomData* Room, const FMatrix& ViewProjection, FIntPoint ViewSize,
	const FHALBallComicFXConfig& Settings, float DeltaSeconds)
{
	const auto* PC = Cast<AHALPlayerController>(GetOwningPlayer());
	const auto* Local = PC ? PC->GetPlayerState<AHALPlayerState>() : nullptr;
	if (!Room || Room->Phase != EHALRoomPhase::Playing || !Room->Match.bActive || Room->Match.bComplete ||
		!Local || PC->IsRoundSpectating() || !PC->GetPawn() || Local->GetRoomData().ReadyAvatar != PC->GetPawn())
	{ Opponents.Reset(); return; }
	const auto* Driver = Room->Match.Find(Local->GetRoomData().PlayerKey);
	if (!Driver || Driver->Life != EHALRoundLife::Alive) { Opponents.Reset(); return; }

	const auto* Style = GetDefault<UHALPlayerIdentitySettings>();
	FConvexVolume Frustum;
	GetViewFrustumBounds(Frustum, ViewProjection, true);
	TArray<FGuid, TInlineAllocator<4>> Present;
	for (const AHALPlayerState* Member : Room->Members)
	{
		if (!IsValid(Member) || Member == Local) { continue; }
		const auto& Identity = Member->GetRoomData();
		const auto* Seat = Room->Match.Find(Identity.PlayerKey);
		const auto* Avatar = Cast<ATestVehiclePawn>(Identity.ReadyAvatar);
		if (!Seat || Seat->Life != EHALRoundLife::Alive || !IsValid(Avatar) || Avatar->IsActorBeingDestroyed() ||
			Avatar->IsHidden() || Avatar->GetWorld() != GetWorld()) { continue; }
		const auto* Body = Avatar->FindComponentByClass<UHALVehiclePresentationComponent>();
		const FBox Bounds = Body ? Body->GetVisibleVehicleBounds() : FBox(ForceInit);
		if (!Bounds.IsValid) { continue; }
		const auto Bearing = FHALOpponentIndicator::OffscreenBearing(Frustum, ViewProjection, ViewSize, Bounds);
		auto* Mark = Opponents.FindByPredicate([Seat](const auto& Existing){ return Existing.PlayerKey == Seat->PlayerKey; });
		if ((!Mark && !Bearing) || HALSmoke::IsConcealed(Avatar)) { continue; }
		if (!Mark) { Mark = &Opponents.AddDefaulted_GetRef(); Mark->PlayerKey = Seat->PlayerKey; }
		Mark->Number = Seat->Number;
		Mark->Color = Seat->Color;
		Mark->Update(Bearing, DeltaSeconds, Style->OpponentFadeInSeconds, Style->OpponentFadeOutSeconds);
		if (Bearing || Mark->Opacity > 0.f) { Present.Add(Seat->PlayerKey); }
	}
	Opponents.RemoveAll([&Present](const auto& Mark){ return !Present.Contains(Mark.PlayerKey); });
	if (Opponents.IsEmpty()) { return; }

	const FVector2D Pixels(ViewSize);
	const double Short = FMath::Min(ViewSize.X, ViewSize.Y);
	const double Height = Short * Style->OpponentPlateScreenFraction;
	TArray<FBox2D, TInlineAllocator<16>> Occupied;
	// Player-screen footprints of the regular score strip, timer, local status and action prompt.
	auto ReserveHUD = [&](FVector2D Min, FVector2D Max) { Occupied.Emplace(Min * Pixels, Max * Pixels); };
	ReserveHUD({.083,.055}, {.44,.114});
	ReserveHUD({.454,.029}, {.546,.114});
	ReserveHUD({.56,.055}, {.917,.114});
	ReserveHUD({.012,.755}, {.29,.945});
	ReserveHUD({.877,.927}, {.914,.975});
	auto ReserveBadge = [&](FVector2D Position, double Radius)
	{
		const FVector2D Center = Position * Pixels;
		Occupied.Emplace(Center - FVector2D(Radius), Center + FVector2D(Radius));
	};
	if (PrimaryIndicator) { ReserveBadge(PrimaryIndicator->Position, Short * PrimaryIndicator->SizeFraction * .73); }
	if (SupplyIndicator) { ReserveBadge(SupplyIndicator->Position, Short * SupplyIndicator->SizeFraction * .84); }
	for (const auto& Mark : SpecialIndicators) { ReserveBadge(Mark.Position, Short * Mark.SizeFraction * .73); }
	int32 NormalWarnings = 0;
	for (const auto& Warning : Arrows)
	{
		if (!Warning.bShown) { continue; }
		if (!Warning.bMissileLock && ++NormalWarnings > Settings.IncomingMaximumArrows) { break; }
		ReserveBadge(Warning.Position, ViewSize.Y * (Warning.bMissileLock ? Warning.MissileSize : Settings.IncomingArrowScreenFraction) * .85);
	}
	// Replication arrival order is not a layout priority.
	Opponents.Sort([](const auto& A, const auto& B){ return A.Number < B.Number; });
	for (auto& Mark : Opponents)
	{
		if (Mark.Place(Pixels, Height, Occupied))
		{
			const FBox2D Shape = Mark.Footprint(Height);
			const FVector2D Center = Mark.Position * Pixels;
			Occupied.Emplace(Center + Shape.Min, Center + Shape.Max);
		}
	}
}

int32 UHALIncomingBallWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 Base = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	const FHALBallComicFXConfig& Settings = GetDefault<UHALBallComicFXSettings>()->Comic;
	const FVector2D LocalSize = AllottedGeometry.GetLocalSize();
	const FVector2f Size(float(LocalSize.X), float(LocalSize.Y));
	if ((!LocalCarMarker && !PrimaryIndicator && Arrows.IsEmpty() && SpecialIndicators.IsEmpty() && !SupplyIndicator && Opponents.IsEmpty()) || Size.X <= 0 || Size.Y <= 0) { return Base; }
	const FSlateResourceHandle Resource = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush"));
	if (LocalCarMarker) { DrawLocalCarMarker(AllottedGeometry, OutDrawElements, Base+1, Resource); }
	const float OpponentHeight = GetDefault<UHALPlayerIdentitySettings>()->OpponentPlateScreenFraction;
	for (const auto& Mark : Opponents) { Mark.Draw(AllottedGeometry, OutDrawElements, Base+1, Resource, OpponentHeight); }
	const int32 BallLayer = Base+4;
	for (const FHALSpecialBallIndicator& Mark : SpecialIndicators) { Mark.Draw(AllottedGeometry, OutDrawElements, BallLayer, Resource); }
	if (SupplyIndicator) { SupplyIndicator->Draw(AllottedGeometry, OutDrawElements, BallLayer, Resource); }
	if (PrimaryIndicator) { PrimaryIndicator->Draw(AllottedGeometry,OutDrawElements,BallLayer,Resource); }
	const float Length = Size.Y * Settings.IncomingArrowScreenFraction;
	// A fat doodle arrow pointing along +X, in units of its length: tail slab then head.
	static const FVector2f Outline[] = { {-.5f, -.2f}, {.02f, -.2f}, {.02f, -.46f}, {.5f, 0.f}, {.02f, .46f}, {.02f, .2f}, {-.5f, .2f} };
	static const int32 Triangles[] = { 0, 1, 5, 0, 5, 6, 2, 3, 4 };
	// Look constants of the doodle arrow, in units of its own length.
	constexpr float InkGrow = 1.22f;       // contour pass scale: the black outline around the fill
	constexpr float HeavyInkShift = .06f;  // down-right offset of the heavy ink side
	constexpr float PopStartScale = .3f;   // pop-in: from this scale ...
	constexpr float PopPeakScale = 1.2f;   // ... up to this one, then snap to 1
	constexpr float ColorLift = .15f;      // identity colour lifted toward white, as on the world space doodles
	constexpr int32 PoseCount = 3;
	// Drawn "on twos": the pose changes a few times a second instead of every frame.
	const int32 Pose = int32(FApp::GetCurrentTime() * Settings.IncomingBoilFps) % PoseCount;
	int32 Drawn = 0;
	for (const FHALIncomingBallArrow& Arrow : Arrows)
	{
		if (!Arrow.bShown) { continue; }
		if (!Arrow.bMissileLock && ++Drawn > Settings.IncomingMaximumArrows) { break; }
		if (Arrow.bMissileLock)
		{
			const float Pulse = .5f + .5f * FMath::Cos(UE_TWO_PI * Arrow.PulsePhase);
			const float Icon = Size.Y * Arrow.MissileSize * (.92f + .13f * Pulse);
			const FVector2f Centre(Arrow.Position.X * Size.X, Arrow.Position.Y * Size.Y);
			const FVector2f Forward(Arrow.Direction), Across(-Forward.Y, Forward.X);
			TArray<FSlateVertex> Verts;
			TArray<SlateIndex> Indices;
			auto Triangle = [&](FVector2f A, FVector2f B, FVector2f C, FLinearColor Tint)
			{
				for (FVector2f P : {A, B, C})
				{
					Indices.Add(Verts.Num());
					Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(AllottedGeometry.GetAccumulatedRenderTransform(),
						Centre + Icon * (Forward * P.X + Across * P.Y), FVector2f(.5f), Tint.ToFColor(true)));
				}
			};
			// Dark badge, twin fins, porcelain nose, and a pulsing two-tone nozzle.
			for (float S : {-1.f, 1.f})
			{
				Triangle({.64f,0.f},{-.10f,.50f*S},{-.64f,0.f},FLinearColor(.023f,.032f,.060f));
				Triangle({.49f,0.f},{-.11f,.17f*S},{-.34f,0.f},FLinearColor(.96f,.96f,.85f));
				Triangle({-.02f,.11f*S},{-.35f,.31f*S},{-.25f,.07f*S},Arrow.Color);
			}
			Triangle({-.25f,.08f},{-.25f,-.08f},{-.40f-.16f*Pulse,0.f},Arrow.Color*(.7f+.5f*Pulse));
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, BallLayer+2, Resource, Verts, Indices, nullptr, 0, 0);
			continue;
		}
		const float Pop = Settings.IncomingPopSeconds > 0 ? FMath::Clamp(Arrow.ShownSeconds / Settings.IncomingPopSeconds, 0.f, 1.f) : 1.f;
		const float Scale = Length * (Pop < 1 ? FMath::Lerp(PopStartScale, PopPeakScale, Pop) : 1.f);
		const float Wobble = FMath::DegreesToRadians(float(Pose - 1) * Settings.IncomingWobbleDegrees);
		const FVector2f Unit(Arrow.Direction.GetSafeNormal());
		const FVector2f AxisX(Unit.X * FMath::Cos(Wobble) - Unit.Y * FMath::Sin(Wobble), Unit.X * FMath::Sin(Wobble) + Unit.Y * FMath::Cos(Wobble));
		const FVector2f AxisY(-AxisX.Y, AxisX.X);
		const FVector2f Centre(float(Arrow.Position.X) * Size.X, float(Arrow.Position.Y) * Size.Y);
		// Three passes: heavy ink side, ink contour, flat fill. Same language as the world space doodles.
		const struct { float Grow; FVector2f Shift; FLinearColor Color; } Passes[] = {
			{ InkGrow, FVector2f(Length * HeavyInkShift, Length * HeavyInkShift), FLinearColor::Black },
			{ InkGrow, FVector2f::ZeroVector, FLinearColor::Black },
			{ 1.f, FVector2f::ZeroVector, FLinearColor::LerpUsingHSV(Arrow.Color, FLinearColor::White, ColorLift) } };
		for (int32 PassIndex = 0; PassIndex < 3; ++PassIndex)
		{
			TArray<FSlateVertex> Vertices;
			TArray<SlateIndex> Indices;
			const FColor Tint = Passes[PassIndex].Color.ToFColor(true);
			for (const FVector2f& Point : Outline)
			{
				const FVector2f Local = Centre + Passes[PassIndex].Shift + (AxisX * Point.X + AxisY * Point.Y) * Scale * Passes[PassIndex].Grow;
				Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(AllottedGeometry.GetAccumulatedRenderTransform(), Local, FVector2f(.5f), Tint));
			}
			for (const int32 Index : Triangles) { Indices.Add(SlateIndex(Index)); }
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, BallLayer + PassIndex, Resource, Vertices, Indices, nullptr, 0, 0);
		}
	}
	return BallLayer + 3;
}

void UHALIncomingBallHUDSubsystem::EnsureForWorld(UWorld* World)
{
	if (!World || !FApp::CanEverRender() || World->GetNetMode() == NM_DedicatedServer) { return; }
	for (auto It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		ULocalPlayer* Player = PC && PC->IsLocalController() ? PC->GetLocalPlayer() : nullptr;
		UHALIncomingBallHUDSubsystem* Subsystem = Player ? Player->GetSubsystem<UHALIncomingBallHUDSubsystem>() : nullptr;
		if (!Subsystem) { continue; }
		// A new world or a replaced controller (travel) gets a fresh overlay bound to the current one.
		if (Subsystem->Widget && (Subsystem->Widget->GetWorld() != World || Subsystem->Widget->GetOwningPlayer() != PC))
		{ Subsystem->Widget->RemoveFromParent(); Subsystem->Widget = nullptr; }
		if (!Subsystem->Widget)
		{
			Subsystem->Widget = CreateWidget<UHALIncomingBallWidget>(PC, UHALIncomingBallWidget::StaticClass());
			if (Subsystem->Widget) { Subsystem->Widget->AddToPlayerScreen(GetDefault<UHALBallComicFXSettings>()->Comic.IncomingZOrder); }
			if (!Subsystem->Cleanup.IsValid()) { Subsystem->Cleanup = FWorldDelegates::OnWorldCleanup.AddUObject(Subsystem, &ThisClass::CleanupWorld); }
		}
	}
}

void UHALIncomingBallHUDSubsystem::OnSupplyDelivered(const AHALSpecialBall& Ball, FVector DropCenter, double ServerTime, uint32 DeliverySequence)
{
	UWorld* World = Ball.GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer || !World->GetGameInstance()) { return; }
	for (const ULocalPlayer* Local : World->GetGameInstance()->GetLocalPlayers())
	{
		const auto* Subsystem = Local ? Local->GetSubsystem<UHALIncomingBallHUDSubsystem>() : nullptr;
		if (Subsystem && Subsystem->Widget && Subsystem->Widget->GetWorld() == World)
		{
			Subsystem->Widget->BeginSupplyNotice(Ball, DropCenter, ServerTime, DeliverySequence);
		}
	}
}

void UHALIncomingBallHUDSubsystem::CleanupWorld(UWorld* World, bool, bool)
{
	if (Widget && Widget->GetWorld() == World) { Widget->RemoveFromParent(); Widget = nullptr; }
}

void UHALIncomingBallHUDSubsystem::Deinitialize()
{
	if (Widget) { Widget->RemoveFromParent(); Widget = nullptr; }
	FWorldDelegates::OnWorldCleanup.Remove(Cleanup);
	Super::Deinitialize();
}
