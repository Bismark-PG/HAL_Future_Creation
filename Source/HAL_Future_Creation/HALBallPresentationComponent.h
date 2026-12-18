#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "HALBallPresentationTypes.h"
#include "HALBallPresentationComponent.generated.h"

class ABasicBallActor;
class APawn;
class UStaticMeshComponent;
class FHALBallPoseCapture;
namespace Chaos { class FPBDRigidsSolver; }

/** Held-ball relative poses and sequenced fast-flight presentation for simulated proxies. */
UCLASS(ClassGroup=(Ball))
class HAL_FUTURE_CREATION_API UHALBallPresentationComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UHALBallPresentationComponent();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void OnUnregister() override;
	virtual void TickComponent(float DeltaTime,ELevelTick TickType,FActorComponentTickFunction* TickFunction) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
	void Configure(const FHALBallPresentationConfig& InConfig);
	/** Called at the existing authority state commit, before a holder's physics body can be removed. */
	void NotifyStateChanged();
	void ResetPortalDisplay(uint32 LastEntrySegment, uint32 EntryCaptureSequence = 0);
	/** Predict only the mesh, then match the input to the vehicle's sequenced reply. */
	bool PredictLocalShot(const APawn& Holder, uint32 Request, const FVector& Velocity);
	void ResolveLocalShot(uint32 Request, bool bAccepted, const FHALBallFlightSample& Sample);
	void PublishLaunch(const FVector& Velocity);
	void PublishGuidance(const FHALBallFlightSample& Sample, bool bNewSegment);
	void ReceiveFlight(const FHALBallFlightSample& Sample);
	void ReceiveRelativePose(const FHALBallRelativePose& Sample);
	bool HasMotionPriority(double Now) const { return bObserveFastFlight || Now <= MotionPriorityUntil; }
	void PrioritizeTransition(double Now) { MotionPriorityUntil = Now + Config.PriorityTailSeconds; }
	bool HasFlightAfter(uint32 Sequence) const { return AcceptedFlight.Segment && int32(AcceptedFlight.StateSequence - Sequence) > 0; }
	const FHALBallFlightSample& GetFlightSample() const { return ReplicatedFlight; }
	FVector GetDisplayedVelocity() const;
	EHALBallVisualMode GetVisualMode() const { return Mode; }
	uint32 GetPublishedSampleCount() const { return PublishedCount; }
	uint32 GetReceivedSampleCount() const { return ReceivedCount; }
	uint32 GetRelativeDisplayFrames() const { return RelativeFrames; }
	int32 GetLastSampleFrame() const { return AcceptedPose.PhysicsFrame; }
	float GetSampleAge() const { return SampleAge; }
	FTransform GetDisplayedRootPose() const { return DisplayPose; }
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALBallPresentationTestAccess;
	friend struct FHALBallRelativeNetworkAccess;
#endif
	void StartCapture();
	void StopCapture();
	void PollCapture();
	void UpdateClient(float DeltaTime);
	void ApplyVisualFacing();
	void BlendRelativeSample(const FTransform& HolderPose, bool bContinuingPossession, float DeltaTime, float CaptureAge);
	void BridgeCapturePosition(const FVector& Previous, const FVector& TargetVelocity, bool bNewTarget, float DeltaTime);
	void RestoreVisual();
	void ApplyDisplayPose();
	void SampleAuthorityFlight();
	void PublishFlight(FHALBallFlightSample Sample, bool bNewSegment);
	bool UpdateFlight(float DeltaTime, const FTransform& PhysicsPose);
	FVector ProjectFlight(const FHALBallFlightSample& Sample, float Age, const AActor* Ignore, FVector& OutVelocity, bool& bClipped) const;
	UFUNCTION() void OnRep_Flight();
	void SetMode(EHALBallVisualMode Next);
	UFUNCTION() void OnRep_RelativePose();
	UPROPERTY(ReplicatedUsing=OnRep_RelativePose) FHALBallRelativePose ReplicatedPose;
	UPROPERTY(ReplicatedUsing=OnRep_Flight) FHALBallFlightSample ReplicatedFlight;
	UPROPERTY(Transient) FHALBallRelativePose AcceptedPose;
	FHALBallPresentationConfig Config;
	TWeakObjectPtr<ABasicBallActor> Ball;
	TWeakObjectPtr<UStaticMeshComponent> Visual;
	TWeakObjectPtr<AActor> CaptureHolder, DisplayHolder;
	FHALBallPoseCapture* Capture=nullptr;
	Chaos::FPBDRigidsSolver* CaptureSolver=nullptr;
	uint32 CaptureSequence=0, DisplaySequence=0;
	bool bSentCaptureMotion = false;
	uint32 LastPortalCaptureSequence = 0;
	uint32 PublishedCount=0, ReceivedCount=0, RelativeFrames=0;
	float LastPublishSeconds=-1, LastReceiveSeconds=-1, SampleAge=0, HandoffAge=0, LogAge=0;
	EHALBallVisualMode Mode=EHALBallVisualMode::Physics;
	FTransform AuthoredVisual=FTransform::Identity, DisplayPose=FTransform::Identity, RelativePose=FTransform::Identity;
	FTransform HandoffStart=FTransform::Identity;
	FTransform EntryStartRelative=FTransform::Identity;
	// Negative once caught up. RelativePose itself always stays in the current holder's frame.
	float CaptureCorrectionRemaining = -1.f;
	float EntryAge=0;
	bool bVisualOverride=false, bAuthoredAbsoluteLocation=false, bAuthoredAbsoluteRotation=false;
	bool bHadVisualFacing = false;
	FVector PreviousFlightVelocity = FVector::ZeroVector;
	bool bObserveFastFlight = false;
	double FlightBurstEnd = -1.;
	double MotionPriorityUntil = -1.;
	FHALBallFlightSample AcceptedFlight, PredictedFlight;
	uint32 PendingShot = 0, SeededSegment = 0, DisplayedFlightSegment = 0, PortalBarrier = 0;
	TWeakObjectPtr<const APawn> PredictedHolder;
	double PredictionStart = -1., FlightReceiveTime = -1.;
	float ReceivedFlightAge = 0.f;
	FVector DisplayVelocity = FVector::ZeroVector, FlightOffset = FVector::ZeroVector;
	bool bReconcileFlight = false;
};
