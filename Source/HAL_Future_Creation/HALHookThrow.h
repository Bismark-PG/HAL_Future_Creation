#pragma once
#include "GameFramework/Actor.h"
#include "GameplayEffectTypes.h"
#include "HALHookThrowTypes.h"
#include "HALHookThrow.generated.h"

class ATestVehiclePawn;
class UHALHookThrowConfig;
class UHALAbilitySystemComponent;
class UInstancedStaticMeshComponent;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class UNiagaraComponent;
class UHALHookDirectionPromptWidget;

USTRUCT()
struct FHALHookState
{
	GENERATED_BODY()
	UPROPERTY() FGuid Activation;
	UPROPERTY() uint32 Revision=0;
	UPROPERTY() EHALHookPhase Phase=EHALHookPhase::Finished;
	UPROPERTY() double StartTime=0;
	UPROPERTY() double PhaseTime=0;
	UPROPERTY() FVector Point=FVector::ZeroVector;
	UPROPERTY() FVector Forward=FVector::ForwardVector;
	UPROPERTY() FVector Right=FVector::RightVector;
	/** Signed steering accepted by the server for this swing. */
	UPROPERTY() int8 SwingSide=0;
	UPROPERTY() TObjectPtr<ATestVehiclePawn> Target;
	UPROPERTY() FVector TargetOffset=FVector::ZeroVector;
};

/** Authority sweep/claim/lifecycle; clients only reconstruct the chain and hook from server time. */
UCLASS()
class HAL_FUTURE_CREATION_API AHALHookThrow : public AActor
{
	GENERATED_BODY()
public:
	AHALHookThrow();
	static bool CanStart(const ATestVehiclePawn& Pawn);
	bool Start(const UHALHookThrowConfig& Config);
	void AcceptDirection(FGuid Activation,uint32 Sequence,float Value);
	void Interrupt(bool OwnerExit);
	void TargetLost();
	bool LocksCaster() const;
	EHALHookPhase GetPhase() const { return State.Phase; }
	const FVector& GetChoiceRight() const { return State.Right; }
	float GetChoiceThreshold() const { return Rules.DirectionThreshold; }
	FGuid GetActivation() const { return State.Activation; }
	double ServerTime() const;
	FVector TipAt(double Now) const;
	FVector Outlet() const;
	virtual void Tick(float Delta) override;
	virtual void Destroyed() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALHookTestAccess;
	friend class FHALHookMetalRenderTest;
#endif
	bool CasterValid() const;
	bool IsInterrupted() const;
	bool Capture(ATestVehiclePawn& Target,const FVector& Point);
	void StartSwing(int32 Side);
	void ReleaseTarget(bool Throw);
	void Return(bool Interrupted);
	void ClearCaster();
	void Cleanup();
	void Sweep(const FVector& From,const FVector& To);
	FVector ResolveCastDirection(const FVector& Origin, const FVector& Bearing) const;
	bool FirstHeadContact(const FVector& From, const FVector& To, const FVector& Forward, FHitResult& OutHit,
		const AActor* IgnoredTarget = nullptr) const;
	void DrawHeadBounds(const FVector& Tip) const;
	void CasterStun(FGameplayTag Tag,int32 Count);
	void UpdateVisual();
	void RefreshDirectionPrompt(double Now);
	UFUNCTION(NetMulticast,Reliable) void MulticastCaptureSparks(FVector_NetQuantize10 Point,FVector_NetQuantizeNormal Normal,FHALHookCaptureSparks Settings);
	UNiagaraComponent* SpawnCaptureSparks(const FVector& Point,const FVector& Normal,const FHALHookCaptureSparks& Settings);
	void PublishState(bool Reliable=false);
	void AcceptReplicatedState(const FHALHookState& Value);
	UFUNCTION(NetMulticast,Reliable) void MulticastPhase(FHALHookState Value);
	UFUNCTION() void OnRep_State();
	UPROPERTY(ReplicatedUsing=OnRep_State) FHALHookState State;
	UPROPERTY(Transient) FHALHookState AcceptedState;
	UPROPERTY(Replicated) FHALHookRules Rules;
	UPROPERTY(Replicated) FHALHookFX FX;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Chain;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Hook;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Metal;
	UPROPERTY(Transient) TObjectPtr<UHALHookDirectionPromptWidget> DirectionPrompt;
	TWeakObjectPtr<UHALAbilitySystemComponent> CasterASC,TargetASC;
	FActiveGameplayEffectHandle CastingEffect,CaptureEffect;
	FDelegateHandle StunHandle;
	FVector PreviousTip=FVector::ZeroVector,TargetAnchor=FVector::ZeroVector,CapturePivot=FVector::ZeroVector;
	uint32 LastDirectionSequence=0;
	bool bDirectionArmed=false,bCleaning=false;
};
