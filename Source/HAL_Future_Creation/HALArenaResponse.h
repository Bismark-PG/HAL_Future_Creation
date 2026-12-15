#pragma once

#include "CoreMinimal.h"
#include "HALArenaResponse.generated.h"

class AHALSpecialBallPad;
class AStaticMeshActor;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMeshComponent;
enum class EHALPadBall : uint8;

/** Lighting only. Timings never reschedule damage, supply or music. */
USTRUCT()
struct FHALArenaResponseStyle
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Stage")
	bool bEnabled = true;
	/** Total lifetime of a scoring hit, including the tail. */
	UPROPERTY(EditAnywhere, Category="Stage", meta=(ClampMin=".10", ClampMax=".50", Units="s"))
	float HitSeconds = .20f;
	UPROPERTY(EditAnywhere, Category="Stage", meta=(ClampMin="650", ClampMax="2000", Units="cm"))
	float HitRadius = 1150.f;
	/** Final part of the existing pad warning. */
	UPROPERTY(EditAnywhere, Category="Stage", meta=(ClampMin=".12", ClampMax=".80", Units="s"))
	float GatherSeconds = .30f;
	UPROPERTY(EditAnywhere, Category="Stage", meta=(ClampMin="800", ClampMax="2400", Units="cm"))
	float GatherRadius = 1680.f;
	UPROPERTY(EditAnywhere, Category="Stage", meta=(ClampMin=".40", ClampMax="1.5", Units="s"))
	float KnockoutSeconds = .86f;
	UPROPERTY(EditAnywhere, Category="Stage", meta=(ClampMin=".5", ClampMax="2", Units="s"))
	float FeverLapSeconds = .94f;
};

/** Per-venue presentation. Vectors are stamped on events, the materials advance in local game time. */
struct FHALArenaResponse
{
	static FHALArenaResponse* Find(UWorld* World);
	/** None means the ordinary match ball. Transparent is reserved for non-ball damage. */
	static FLinearColor BallTint(EHALPadBall Kind);
	static FColor HitTint(const AActor* Source);

	void Begin(UWorld& World, AStaticMeshActor* Net, const FHALArenaResponseStyle& Style);
	void End();
	void Hit(const FVector& Point, FColor Tint, double At);
	void Warning(const AHALSpecialBallPad& Pad);
	void Knockout(const FVector& Point, double At);
	void Fever(double StartedAt);

private:
	friend class FHALArenaResponseTest;
	struct FSurface
	{
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		TWeakObjectPtr<UMaterialInterface> Original;
		TWeakObjectPtr<UMaterialInstanceDynamic> Material;
		int32 Slot = INDEX_NONE;
	};
	struct FReservation
	{
		TWeakObjectPtr<const AHALSpecialBallPad> Pad;
		double Until = -1.;
	};
	static constexpr int32 Capacity = 4;
	FReservation Reservations[Capacity];
	int32 NextHit = 0;
	FHALArenaResponseStyle Style;
	TWeakObjectPtr<UWorld> World;
	TArray<FSurface> Surfaces;
	TWeakObjectPtr<UMaterialInstanceDynamic> Shield;
	FVector Pivot = FVector::ZeroVector;
	double LastKnockout = -1.;
	float KnockoutTurn = 0.f;
	double FeverStart = -1.;
	float Until = 0.f;

	double ServerNow() const;
	float LocalStamp(double At) const;
	void Send(FName Key, FLinearColor Value, bool bShield = false);
	void Arm(float EndTime);
	void UpdateLap();
};
