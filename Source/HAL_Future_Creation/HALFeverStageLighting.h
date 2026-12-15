#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HALArenaResponse.h"
#include "HALFeverStageLighting.generated.h"

class AGameStateBase;
class APointLight;
class ASpotLight;
class AStaticMeshActor;
class UHALMatchFeverDefinition;
class UHALRoomComponent;
class ULightComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMeshComponent;

/** One sample of the venue's musical accent, shared by stage lighting and the match HUD. */
struct FHALFeverBeat
{
	double SecondsFromPeak = 0.;
	float Weight = 0.f;
	double NextLightUpdate = 0.;
};

/** Drives only the assigned arena fixtures, using the round's shared Fever downbeat. */
UCLASS()
class HAL_FUTURE_CREATION_API AHALFeverStageLighting : public AActor
{
	GENERATED_BODY()
public:
	AHALFeverStageLighting();

	/** Call on local music start or seek. Position is seconds since the beginning of the track.
	    A negative value returns to the server's Fever timeline. */
	UFUNCTION(BlueprintCallable, Category="Fever|Music")
	void SynchronizeMusicPlayback(double PositionSeconds);
	/** The game score provides an absolute first downbeat and bar length, including its pickup. */
	void SynchronizeScore(double FirstBarServerTime, double BarSeconds);
	/** A local music seek applies only to the round that initiated it. Also usable on the class defaults in unlit arenas. */
	FHALFeverBeat SampleBeat(double ServerNow, double RoundFeverStart) const;

#if !UE_BUILD_SHIPPING
	/** Direct-map lighting preview; formal rounds use the authoritative room state. */
	void SetPreviewActive(bool bActive);
	double GetPreviewStartedAt() const { return PreviewStartedAt; }
#endif

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	friend struct FHALFeverNetworkTestAccess;
	friend struct FHALArenaResponse;

	UPROPERTY(EditInstanceOnly, Category="Arena|Response", meta=(ShowOnlyInnerProperties))
	FHALArenaResponseStyle ResponseStyle;
	FHALArenaResponse Response;

	UPROPERTY(EditInstanceOnly, Category="Fever|Fixtures") TArray<TObjectPtr<ASpotLight>> VioletStandLights;
	UPROPERTY(EditInstanceOnly, Category="Fever|Fixtures") TArray<TObjectPtr<ASpotLight>> TealStandLights;
	UPROPERTY(EditInstanceOnly, Category="Fever|Fixtures") TArray<TObjectPtr<APointLight>> DeckLights;
	UPROPERTY(EditInstanceOnly, Category="Fever|Fixtures") TArray<TObjectPtr<AStaticMeshActor>> DeckLenses;
	UPROPERTY(EditInstanceOnly, Category="Fever|Fixtures") TObjectPtr<AStaticMeshActor> SidelineNet;

	/** Tempo shared by the arena fixtures until a Fever track is assigned. */
	UPROPERTY(EditAnywhere, Category="Fever|Music", meta=(ClampMin="30", ClampMax="240", DisplayName="Tempo (BPM)"))
	float TempoBPM = 120.f;
	/** Number of beats between accents. */
	UPROPERTY(EditAnywhere, Category="Fever|Music", meta=(ClampMin="4", ClampMax="64"))
	int32 BeatsPerAccent = 4;
	/** Time of the first accent peak relative to the start of Fever or the track. */
	UPROPERTY(EditAnywhere, Category="Fever|Music", meta=(ClampMin="0", ClampMax="30", Units="s"))
	float FirstDownbeatSeconds = .9f;

	// Peak colors are linear RGB. Rest colors and emission levels come from the placed fixtures.
	UPROPERTY(EditAnywhere, Category="Fever|Accent Colors") FLinearColor VioletStandAccent{1.f, .29f, .64f, 1.f};
	UPROPERTY(EditAnywhere, Category="Fever|Accent Colors") FLinearColor TealStandAccent{.08f, .78f, 1.f, 1.f};
	UPROPERTY(EditAnywhere, Category="Fever|Accent Colors") FLinearColor DeckLightAccent{.90f, .35f, .88f, 1.f};
	UPROPERTY(EditAnywhere, Category="Fever|Accent Colors") FLinearColor LensAccent{1.f, .38f, .80f, 1.f};
	UPROPERTY(EditAnywhere, Category="Fever|Accent Colors") FLinearColor NetAccent{.88f, .42f, 1.f, 1.f};

	/** Emission of the inset lamp lenses at the downbeat, relative to their own rest material. */
	UPROPERTY(EditAnywhere, Category="Fever|Accent Colors", meta=(ClampMin="1", ClampMax="8"))
	float LensPeakEmissionMultiplier = 3.f;
	/** Glow of the sideline mesh at the downbeat, relative to its breathing material. */
	UPROPERTY(EditAnywhere, Category="Fever|Accent Colors", meta=(ClampMin="1", ClampMax="8"))
	float NetPeakGlowMultiplier = 2.4f;

	struct FLightTarget
	{
		TWeakObjectPtr<ULightComponent> Light;
		FLinearColor Rest, Accent;
	};
	struct FMaterialTarget
	{
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		TWeakObjectPtr<UMaterialInterface> Original;
		TWeakObjectPtr<UMaterialInstanceDynamic> Instance;
		int32 Slot;
		FName Tint, Emission;
		FLinearColor Rest, Accent;
		float RestEmission, PeakEmission;
	};
	TArray<FLightTarget> Lights;
	TArray<FMaterialTarget> Materials;
	TWeakObjectPtr<UHALRoomComponent> BoundRoom;
	FTimerHandle AccentTimer;
	double FeverStartedAt = -1.;
	TOptional<double> MusicStartedAt;
	double ScoreBarSeconds = 0.;
	float LastWeight = 0.f;
	bool bFixturesReady = false;

	UPROPERTY(ReplicatedUsing=RefreshFever) double PreviewStartedAt = -1.;
	UFUNCTION() void RefreshFever();
	void BindGameState(AGameStateBase* GameState);
	void OnFeverChanged(const UHALMatchFeverDefinition*);
	void AddMaterial(AStaticMeshActor* Actor, FName Tint, FName Emission, FLinearColor Accent, float PeakMultiplier);
	void UpdateAccent();
	void ApplyWeight(float Weight);
	double ServerTime() const;
};
