#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayEffectTypes.h"
#include "TimerManager.h"
#include "HALSideShiftAbility.h"
#include "HALSideShiftComponent.generated.h"

class UHALAbilitySystemComponent;
class UNiagaraComponent;
class UDynamicMeshComponent;
struct FOnAttributeChangeData;

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALSideShiftView
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) bool bConfigured = false;
	UPROPERTY(BlueprintReadOnly) int32 Charges = 0;
	UPROPERTY(BlueprintReadOnly) int32 MaximumCharges = 0;
	UPROPERTY(BlueprintReadOnly) float RechargeSeconds = 0;
	UPROPERTY(BlueprintReadOnly) double NextRechargeServerTime = -1;
};
USTRUCT()
struct FHALSideShiftVisualState
{
	GENERATED_BODY()
	UPROPERTY() FGuid Activation;
	UPROPERTY() FHALSideShiftFX FX;
	UPROPERTY() double StartServerTime = -1;
	UPROPERTY() float ShiftSeconds = 0;
	UPROPERTY() float DriftSeconds = 0;
	UPROPERTY() FVector Direction = FVector::ZeroVector;
	UPROPERTY() FVector_NetQuantize10 Origin = FVector::ZeroVector;
	UPROPERTY() bool bArc = false;
	UPROPERTY() int8 Side = 0;
	UPROPERTY() bool bDriving = false;
};

/** Side-shift input, motion and cosmetics. Charge cells are a view of the owner's ultimate energy. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALSideShiftComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UHALSideShiftComponent();
	void Initialize(UHALAbilitySystemComponent& ASC,UHALSideShiftConfig& Config);
	void Shutdown();
	bool UsesPrimary() const;
	/** Input intent only; the server chooses direction from its own vehicle pose and executes GAS. */
	bool Request(float Steering,bool bHandbrake=false);
	/** Preserve the release edge across the separate continuous-input transport. GT-only. */
	void ObserveHandbrake(bool bHeld);
	bool CanStart() const;
	bool CanStartWithDirection() const;
	bool Start();
	void Stop();
	UFUNCTION(BlueprintPure, Category="Side Shift") FHALSideShiftView GetChargeView() const;
	UFUNCTION(BlueprintPure, Category="Side Shift") float GetRechargeRemaining() const;
	const FHALTireSkidConfig* GetActiveTireMarks() const;
	float GetTireFXPlayRate() const { return IsSkidActive()?Visual.FX.TireFXPlayRate:1.f; }
	bool IsSkidActive() const;
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
	virtual void TickComponent(float DeltaTime,ELevelTick TickType,FActorComponentTickFunction* Function) override;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALSideShiftTestAccess;
#endif
	UFUNCTION(Server,Reliable) void ServerRequest(int8 Side,uint32 Sequence,bool bHandbrake,int32 OwnerServerFrame);
	UFUNCTION(Server,Reliable) void ServerReleaseDrift(uint32 Sequence);
	void ProcessRequest(int8 Side,uint32 Sequence,bool bHandbrake=false,int32 OwnerServerFrame=INDEX_NONE);
	void ProcessDriftRelease(uint32 Sequence);
	void WatchActive(UWorld* World,ELevelTick TickType,float DeltaTime);
	void TagChanged(FGameplayTag Tag,int32 Count);
	void HealthChanged(const FOnAttributeChangeData& Change);
	bool HasUsablePose() const;
	UFUNCTION() void OnRep_Visual();
	double ServerTime() const;
	void UpdateParticles();
	void ClearParticles(bool bImmediate);
	void UpdateWake(float Age);
	void ResetWake();
	UPROPERTY(Transient) TObjectPtr<UDynamicMeshComponent> MotionWake;
	TArray<FVector> WakePoints;
	bool bDrawingArc=false;
	UPROPERTY(Transient) TObjectPtr<UHALSideShiftConfig> Config;
	TWeakObjectPtr<UHALAbilitySystemComponent> BoundASC;
	FActiveGameplayEffectHandle ActiveEffect;
	FDelegateHandle StunHandle, ActiveTagHandle, HealthHandle, WorldHandle;
	FTimerHandle EndTimer;
	uint32 NextRequest=0, LastRequest=0;
	int8 PendingSide=0;
	int32 PendingOwnerFrame=INDEX_NONE;
	bool bPendingDrift=false, bAwaitingDriftRelease=false;
	double ReadyAt=-1;
	bool bStopping=false;
	UPROPERTY(Replicated) bool bConfigured = false;
	UPROPERTY(ReplicatedUsing=OnRep_Visual) FHALSideShiftVisualState Visual;
	FGuid DrawActivation;
	UPROPERTY(Transient) TArray<TObjectPtr<UNiagaraComponent>> Jets;
	struct FFadingJet { TWeakObjectPtr<UNiagaraComponent> Component; double Deadline=0; };
	TArray<FFadingJet> FadingJets;
	TSet<FName> WarnedMounts;
};
