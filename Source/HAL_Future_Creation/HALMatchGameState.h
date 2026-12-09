// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "HALMatchAudio.h"
#include "HALVehicleRecall.h"
#include "HALMatchGameState.generated.h"

class UHALRoomComponent;
class UHALMatchBallLifecycle;
class UHALSpecialBallSupply;
class UHALPickupSupply;

UENUM(BlueprintType)
enum class EHALMatchPhase : uint8
{
	WaitingForPlayers,
	Playing,
	Finished
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FHALMatchPhaseChanged, EHALMatchPhase, NewPhase);

/** Replicated public match phase. Only the authoritative GameMode changes it. */
UCLASS(Config=Game)
class HAL_FUTURE_CREATION_API AHALMatchGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	AHALMatchGameState();
	UFUNCTION(BlueprintPure, Category="Room") UHALRoomComponent* GetRoom() const { return Room; }
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	EHALMatchPhase GetMatchPhase() const { return MatchPhase; }
	void SetMatchPhase(EHALMatchPhase NewPhase);
	UFUNCTION(NetMulticast, Unreliable) void MulticastMatchSound(EHALMatchSound Id, FVector_NetQuantize Point, float Volume, AActor* Source, const TSoftObjectPtr<UHALSoundProfile>& OverrideProfile);
	/** All fixed infield nozzles play once at the authoritative elimination batch time. */
	UFUNCTION(NetMulticast, Reliable) void MulticastEliminationFireworks(double ServerStart);
	/** The grandstand cannon nearest to Point answers a ball hit in the launcher's colour. Cosmetic; a lost cue is not resent. */
	UFUNCTION(NetMulticast, Unreliable) void MulticastStandConfetti(FVector_NetQuantize Point, FColor Color, double ServerTime);
	/** Every grandstand cannon sends up one shell for a knockout batch. Zero alpha means nobody is credited. */
	UFUNCTION(NetMulticast, Reliable) void MulticastKnockoutSkyShow(FColor Color, double ServerStart);
	/** Capture the hit pose before retiring the pawn. Returns the server end time, or -1 if no cue was sent. */
	double StartVehicleRecall(ATestVehiclePawn& Vehicle, const FGuid& Driver, int64 RoundId, const FHALFinalContact* FinalContact = nullptr);
	UFUNCTION(NetMulticast, Reliable) void MulticastVehicleRecall(const FHALVehicleRecallCue& Cue);
	const UHALVehicleRecallStyle* GetRecallStyle() const { return LoadedRecallStyle; }
	FSoftObjectPath GetRecallStylePath() const { return RecallStyle.ToSoftObjectPath(); }

	UPROPERTY(BlueprintAssignable, Category = "Match")
	FHALMatchPhaseChanged OnMatchPhaseChanged;

protected:
	UPROPERTY(Config) TSoftObjectPtr<UHALVehicleRecallStyle> RecallStyle;
	UPROPERTY(Transient) TObjectPtr<UHALVehicleRecallStyle> LoadedRecallStyle;
	UPROPERTY(VisibleAnywhere, Category="Room") TObjectPtr<UHALRoomComponent> Room;
	UPROPERTY(VisibleAnywhere, Category="Match|Ball") TObjectPtr<UHALMatchBallLifecycle> MatchBall;
	UPROPERTY(VisibleAnywhere, Category="Match|Ball") TObjectPtr<UHALSpecialBallSupply> SpecialBallSupply;
	UPROPERTY(VisibleAnywhere, Category="Match|Pickups") TObjectPtr<UHALPickupSupply> PickupSupply;
	UPROPERTY(ReplicatedUsing = OnRep_MatchPhase, BlueprintReadOnly, Category = "Match")
	EHALMatchPhase MatchPhase = EHALMatchPhase::WaitingForPlayers;

	UPROPERTY(ReplicatedUsing=OnRep_PlayingStartedAt) double PlayingStartedAt = -1.;
	UFUNCTION() void OnRep_PlayingStartedAt();
	UFUNCTION()
	void OnRep_MatchPhase();
};
