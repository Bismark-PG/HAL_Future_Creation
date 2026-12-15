#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "HALDamageFeedbackConfig.h"
#include "HALVehicleRecall.h"
#include "HALDamageFeedbackComponent.generated.h"

/** Authority combat-result adapter. No HP observer, collision callback, GA Tick or client hit request. */
UCLASS(ClassGroup=(Vehicle))
class HAL_FUTURE_CREATION_API UHALDamageFeedbackComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UHALDamageFeedbackComponent();
	void NotifyResolvedDamage(const FGuid& Attack,uint32 Pulse,float ActualDamage,int32 InstigatorPlayerId=INDEX_NONE,
		const AActor* BallSource=nullptr);
	/** Authority only: player credited with the most recent accepted damage, INDEX_NONE for a gimmick. Presentation credit, never a rule input. */
	int32 GetLastInstigatorPlayerId() const { return LastInstigatorPlayerId; }
	void RememberLethalContact(const struct FVehicleHitContext& Hit);
	TOptional<FHALFinalContact> TakeLethalContact() { auto Result = LethalContact; LethalContact.Reset(); return Result; }
	void ClearPresentation();
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	uint32 GetReceivedPulseCount() const { return ReceivedCount; }
private:
	UFUNCTION(NetMulticast,Unreliable) void MulticastPulse(FHALDamageFeedbackPulse Pulse);
	uint32 NextSequence=0,LastSequence=0,ReceivedCount=0;
	int32 LastInstigatorPlayerId=INDEX_NONE;
	TOptional<FHALFinalContact> LethalContact;
	bool bReceived=false;
};
