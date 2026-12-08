#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "GameFramework/Actor.h"
#include "HALStandConfettiCannon.generated.h"

class UDynamicMeshComponent;
class UMaterialInterface;

/** Shared look of the grandstand reactions. Presentation only: no rule, damage or match result reads this. */
USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALStandShowConfig
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Grandstand Show") bool bEnabled = true;
	/** A cue older than this on arrival is dropped instead of being played late. */
	UPROPERTY(EditAnywhere, Category="Grandstand Show", meta=(ClampMin="0.1", ClampMax="2", Units="s")) float MaximumEventAge = .6f;

	/** Unlit two sided material that draws the vertex colour. None keeps the confetti off. */
	UPROPERTY(EditAnywhere, Category="Confetti") TSoftObjectPtr<UMaterialInterface> ConfettiMaterial;
	/** HP a ball hit must remove before the stand answers. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="0", ClampMax="1000")) float ConfettiMinimumDamage = 1.f;
	/** One cannon rests this long between two volleys, so rapid hits do not stack. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="0", ClampMax="10", Units="s")) float ConfettiCooldownSeconds = .9f;
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="16", ClampMax="400")) int32 ConfettiPieces = 220;
	/** Width of the cannon mouth along the seat row. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="0", ClampMax="2000", Units="cm")) float ConfettiMouthWidth = 420.f;
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="100", ClampMax="6000", Units="cm/s")) float ConfettiSpeed = 2800.f;
	/** Angle of the volley above the ground, towards the infield (the cannon's local +X). */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="10", ClampMax="85", Units="deg")) float ConfettiElevation = 52.f;
	/** Angle used for a hit right in front of the stand; the volley flattens towards Confetti Elevation as the hit moves away. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="10", ClampMax="85", Units="deg")) float ConfettiNearElevation = 40.f;
	/** Weakest volley, as a share of Confetti Speed. The speed is otherwise chosen so the front of the volley arrives over the hit. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="0.05", ClampMax="1")) float ConfettiMinimumSpeedShare = .3f;
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="0", ClampMax="60", Units="deg")) float ConfettiSpread = 20.f;
	/** Air resistance per second: higher stops the burst sooner and starts the flutter earlier. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="0.2", ClampMax="8")) float ConfettiDrag = 1.5f;
	/** Speed the pieces settle to while they flutter down. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="10", ClampMax="1000", Units="cm/s")) float ConfettiFallSpeed = 190.f;
	/** Long side of one piece. Larger than life on purpose: the match camera sees the stand from tens of metres away. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="2", ClampMax="120", Units="cm")) float ConfettiPieceSize = 42.f;
	/** Longest time one piece stays in the air. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="0.5", ClampMax="6", Units="s")) float ConfettiSeconds = 3.2f;
	/** Share of the pieces drawn white or gold instead of the launcher's colour. */
	UPROPERTY(EditAnywhere, Category="Confetti", meta=(ClampMin="0", ClampMax="1")) float ConfettiAccentShare = .3f;

	/** Off keeps the fireworks over the stands silent on a knockout; the confetti is not affected. */
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks") bool bKnockoutFireworksEnabled = true;
	/** Unlit additive material that draws the vertex colour. None keeps the knockout fireworks off. */
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks") TSoftObjectPtr<UMaterialInterface> FireworkMaterial;
	/** Height of the burst above the cannon. */
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="100", ClampMax="6000", Units="cm")) float FireworkHeight = 1100.f;
	/** How far towards the infield the shell drifts before it bursts. */
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="0", ClampMax="4000", Units="cm")) float FireworkInfieldOffset = 500.f;
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="0.05", ClampMax="2", Units="s")) float FireworkRiseSeconds = .4f;
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="16", ClampMax="400")) int32 FireworkStreaks = 180;
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="100", ClampMax="6000", Units="cm/s")) float FireworkSpeed = 1900.f;
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="0.2", ClampMax="8")) float FireworkDrag = 2.4f;
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="0", ClampMax="1000", Units="cm/s")) float FireworkFallSpeed = 130.f;
	/** Longest time one streak of the burst glows. */
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="0.3", ClampMax="4", Units="s")) float FireworkSeconds = 1.5f;
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="1", ClampMax="60", Units="cm")) float FireworkStreakWidth = 16.f;
	/** Delay between two neighbouring cannons, by their Show Order. */
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks", meta=(ClampMin="0", ClampMax="1", Units="s")) float FireworkStaggerSeconds = .09f;
	/** Used when nobody is credited with the knockout (a gimmick, a self inflicted hit). */
	UPROPERTY(EditAnywhere, Category="Knockout Fireworks") FLinearColor FireworkNeutralColor = FLinearColor(1.f, .62f, .12f);
	bool Validate(FString& Error) const;
};

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Grandstand Show"))
class HAL_FUTURE_CREATION_API UHALStandShowSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UPROPERTY(Config, EditAnywhere, Category="Grandstand Show") FHALStandShowConfig Show;
	virtual FName GetCategoryName() const override { return TEXT("Game"); }
#if WITH_EDITOR
	/** Cook-only synchronous validation; roots the two soft referenced materials. */
	bool CollectCookPackages(TArray<FName>& Packages, FString& Error) const;
#endif
};

/**
 * Fixed cosmetic cannon on a grandstand. Local +X points at the infield.
 * A ball hit fires confetti in the launcher's colour from the cannon nearest to the hit; a knockout sends one shell
 * up from every cannon in the colour of the player credited with it. Local playback only, never replicated itself.
 */
UCLASS()
class HAL_FUTURE_CREATION_API AHALStandConfettiCannon : public AActor
{
	GENERATED_BODY()
public:
	AHALStandConfettiCannon();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	/** Authority entry: a ball removed HP from Target. Sends the confetti cue when a player launched a special ball; ordinary balls stay quiet. */
	static void NotifyBallDamage(const AActor& Target, const AActor* Source, const AActor* Instigator, int32 InstigatorPlayerId, float ActualDamage);
	/** True for a special ball and for the strike a meteor ball turns into. */
	static bool IsSpecialBallSource(const AActor* Source);
	/** Local playback on the cannon nearest to Point. Returns the cannon that fired, or null. */
	static AHALStandConfettiCannon* PlayConfetti(UWorld* World, const FVector& Point, const FLinearColor& Color, double ServerTime);
	/** Local playback on every cannon. Returns how many accepted the cue. */
	static int32 PlayKnockout(UWorld* World, const FLinearColor& Color, double ServerStart);
	static AHALStandConfettiCannon* Nearest(UWorld* World, const FVector& Point);
	bool IsPlaying() const { return ConfettiStart >= 0. || FireworkStart >= 0.; }
	int32 GetVisibleTriangleCount() const;

	/** Knockout order: cannon N fires N stagger steps after the first. */
	UPROPERTY(EditAnywhere, Category="Show", meta=(ClampMin="0", ClampMax="32")) int32 ShowOrder = 0;
	UPROPERTY(EditAnywhere, Category="Show") int32 PatternSeed = 1;
#if !UE_BUILD_SHIPPING
	static void Preview(const TArray<FString>& Args, UWorld* World);
#endif
private:
	struct FPiece
	{
		FVector Origin, Velocity, Axis, Side;
		float Birth, Life, Size, Spin, Phase;
		FLinearColor Color;
	};
	/** Reach is the ground distance the front of the volley should cover. */
	bool FireConfetti(const FLinearColor& Color, double Now, double Reach);
	bool FireKnockout(const FLinearColor& Color, double ServerStart, double Now);
	void DrawConfetti(float Age);
	void DrawFirework(float Age);
	FVector LocalEye() const;
	UPROPERTY(VisibleAnywhere, Category="Show") TObjectPtr<UDynamicMeshComponent> ConfettiMesh;
	UPROPERTY(VisibleAnywhere, Category="Show") TObjectPtr<UDynamicMeshComponent> FireworkMesh;
	TArray<FPiece> Confetti;
	TArray<FPiece> Sparks;
	FLinearColor ShellColor = FLinearColor::White;
	/** Negative while idle. */
	double ConfettiStart = -1.;
	double FireworkStart = -1.;
	bool bHasFiredConfetti = false;
	double LastConfettiAt = 0.;
	double LastKnockoutCue = -1.;
	int32 Volley = 0;
	bool bPreviewOnly = false;
};
