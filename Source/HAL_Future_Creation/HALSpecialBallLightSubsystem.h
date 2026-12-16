#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HALSpecialBallLightSubsystem.generated.h"

class AHALSpecialBall;
class UPointLightComponent;

/** Local spill only. One pool per game world, independent of arena events and authority. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALSpecialBallLightSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	void Track(AHALSpecialBall& Ball);
	void Forget(AHALSpecialBall& Ball);

private:
	friend class FHALSpecialBallLightTest;
	static constexpr int32 MaxLights = 4;
	TArray<TWeakObjectPtr<AHALSpecialBall>> Balls;
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> Pool;
	FTimerHandle RefreshTimer;

	void Refresh();
	void RefreshForView(const FMatrix& ViewProjection, const FVector& Focus);
	UPointLightComponent* Acquire();
	static void Release(UPointLightComponent& Light);
};

