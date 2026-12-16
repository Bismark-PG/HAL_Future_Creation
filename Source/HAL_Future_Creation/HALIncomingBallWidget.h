#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "HALOpponentIndicator.h"
#include "HALPrimaryBallIndicator.h"
#include "HALSpecialBallIndicator.h"
#include "HALIncomingBallWidget.generated.h"

class ABasicBallActor;
class AHALSpecialBall;
class AHALBatarang;
struct FHALBallComicFXConfig;
struct FHALRoomData;
struct FSceneViewProjectionData;

/** One screen edge arrow, in viewport fractions so the widget never depends on DPI scale. */
struct FHALIncomingBallArrow
{
	TWeakObjectPtr<const ABasicBallActor> Ball;
	FVector2D Position = FVector2D::ZeroVector;
	FVector2D Direction = FVector2D(1, 0);
	FLinearColor Color = FLinearColor::White;
	float SecondsToArrival = 0;
	/** Seconds the entry condition has held; the arrow is drawn once this passes the confirm time. */
	float ConfirmedSeconds = 0;
	float ShownSeconds = 0;
	bool bShown = false;
	bool bMissileLock = false;
	float MissileSize = 0.f;
	float PulsePhase = 0.f;
};

namespace HALIncomingBall
{
	/** Horizontal closest approach of a launched ball to a car. True when it will pass within the miss distance
	 * inside the time window. Pure presentation heuristic: it never feeds back into any hit or damage decision. */
	HAL_FUTURE_CREATION_API bool IsIncoming(const FHALBallComicFXConfig& Config, const FVector& BallLocation, const FVector& BallVelocity,
		const FVector& VehicleLocation, float& OutSecondsToArrival);
	/** Clamps a direction from the viewport centre onto the inset frame; all values in viewport fractions. */
	HAL_FUTURE_CREATION_API FVector2D EdgePoint(const FVector2D& Direction, float InsetFraction);
}

/**
 * Local player-screen HUD for the driver's car, balls, incoming shots and offscreen opponents.
 */
UCLASS()
class HAL_FUTURE_CREATION_API UHALIncomingBallWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	const TArray<FHALIncomingBallArrow>& GetArrows() const { return Arrows; }
	const TOptional<FHALPrimaryBallIndicator>& GetPrimaryIndicator() const { return PrimaryIndicator; }
	const TArray<FHALSpecialBallIndicator>& GetSpecialIndicators() const { return SpecialIndicators; }
	const TOptional<FHALSpecialBallIndicator>& GetSupplyIndicator() const { return SupplyIndicator; }
	const TArray<FHALOpponentIndicator>& GetOpponentIndicators() const { return Opponents; }
	const TOptional<FVector2D>& GetLocalCarMarker() const { return LocalCarMarker; }
	const AHALBatarang* GetLocalPin() const;
private:
	friend class UHALIncomingBallHUDSubsystem;
	void UpdateLocalCarMarker(const FSceneViewProjectionData& View);
	void DrawLocalCarMarker(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
		const FSlateResourceHandle& Resource) const;
	TOptional<FVector2D> LocalCarMarker;
	FVector2D LocalBodyHalfSize=FVector2D::ZeroVector;
	TArray<TWeakObjectPtr<const AHALBatarang>> Pins;
	void BeginSupplyNotice(const AHALSpecialBall& Ball, FVector DropCenter, double ServerTime, uint32 DeliverySequence);
	void UpdateOpponents(const FHALRoomData* Room, const FMatrix& ViewProjection, FIntPoint ViewSize,
		const FHALBallComicFXConfig& Settings, float DeltaSeconds);
	TArray<FHALOpponentIndicator> Opponents;
	TArray<FHALIncomingBallArrow> Arrows;
	TOptional<FHALPrimaryBallIndicator> PrimaryIndicator;
	TArray<FHALSpecialBallIndicator> SpecialIndicators;
	TOptional<FHALSpecialBallIndicator> SupplyIndicator;
	TWeakObjectPtr<const AHALSpecialBall> SupplyBall;
	double SupplyTime = -1.;
	uint32 SupplySequence = 0;
};

/** One non-interactive overlay per local player; cleared on world teardown. */
UCLASS()
class UHALIncomingBallHUDSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()
public:
	static void EnsureForWorld(UWorld* World);
	void TrackPin(const AHALBatarang& Shot);
	static void OnSupplyDelivered(const AHALSpecialBall& Ball, FVector DropCenter, double ServerTime, uint32 DeliverySequence);
	virtual void Deinitialize() override;
private:
	void CleanupWorld(UWorld* World, bool, bool);
	UPROPERTY(Transient) TObjectPtr<UHALIncomingBallWidget> Widget;
	FDelegateHandle Cleanup;
};
