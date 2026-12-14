#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/DeveloperSettings.h"
#include "Subsystems/WorldSubsystem.h"
#include "HALMatchAudio.generated.h"

class UAudioComponent;
class UHALMusicDefinition;
class USceneComponent;
class USoundAttenuation;
class USoundBase;
class APawn;

UENUM(BlueprintType)
enum class EHALMatchSound : uint8
{
	EngineLoop,
	SkidLoop,
	BodyImpact,
	Landing,
	DamageTaken,
	Eliminated,
	RecoveryTap,
	RecoveryFlip,

	OilLayLoop,
	BoostStart,
	TopStart,
	TopSpinLoop,
	TopContact,
	ChargeStart,
	RamHit,
	TornadoGather,
	TornadoLoop,
	TornadoLift,
	PursuitWarning,
	ArrestClasp,
	ShiftJet,
	SmokeVentLoop,
	SmokeObscured,
	WaterJetLoop,
	WaterContactLoop,
	HookCast,
	HookLatch,
	HookThrow,
	HookReel,
	DartThrow,
	DartPin,
	PinnedWarning,
	DartBurst,

	BallCapture,
	BallDrop,
	BallLaunch,
	BallBounce,
	BallHit,
	BallArrival,
	BallExpire,
	BallCharged,
	ExplosiveBurst,
	BlackHoleSeedHit,
	MeteorMark,
	MeteorFall,
	MeteorImpact,
	BombMount,
	BombTransfer,
	FuseBeat,
	TimedBombBurst,
	MissileMotorLoop,
	MissileOffscreenWarning,
	MissileImpact,

	PunchWindup,
	PunchExtend,
	PunchHit,
	ElectricWallLoop,
	ElectricDischarge,
	ElectricFieldOpen,
	ElectricFieldLoop,
	VortexOpen,
	GravityLoop,
	GravityPulse,
	OilSpread,
	SlickContact,
	HealFieldOpen,
	HealingReceived,
	ForecastRoll,
	ForecastLock,
	SupplyIncoming,
	PortalEnter,
	PortalExit,
	PortalBlocked,

	CrowdLoop,
	CrowdReaction,
	FireworkLaunch,
	FireworkCrackle,

	// Append only. These keys are serialized in the shipped sound profiles.
	OilOpen,
	OilClose,
	TopStop,
	ChargeDriveLoop,
	ChargeStop,
	TornadoEnd,
	SmokeOpen,
	SmokeClose,
	WaterOpen,
	WaterClose,
	WaterHitFirst,
	WaterHitNext,
	WaterHitLast,
	WaterWall,
	HookSwing,

	// Vehicle presentation profiles. EngineLoop is the middle RPM band.
	Ignition,
	EngineIdleLoop,
	EngineHighLoop,
	ReverseLoop,
	TireRollLoop,
	GearShift,
	ThrottleLift,
	BrakeRelease,

	// Arena and supply cues. Keep existing serialized IDs stable.
	PulseCharge,
	PulseFire,
	PulseHit,
	PickupHeal,
	PickupEnergy,
	PickupGuard,
	PickupBoost,
};

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALMatchSoundSlot
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Audio") TObjectPtr<USoundBase> Sound;
	UPROPERTY(EditAnywhere, Category="Audio", meta=(ClampMin="0", ClampMax="2")) float Volume = .62f;
	UPROPERTY(EditAnywhere, Category="Audio", meta=(ClampMin="0", Units="cm")) float InnerRadius = 280.f;
	UPROPERTY(EditAnywhere, Category="Audio", meta=(ClampMin="1", Units="cm")) float Falloff = 2600.f;
	/** Minimum gap for successive one-shots from this source. */
	UPROPERTY(EditAnywhere, Category="Audio", meta=(ClampMin="0", Units="s")) float RetriggerSeconds = .08f;
	UPROPERTY(EditAnywhere, Category="Audio", meta=(ClampMin="0.01", Units="s")) float FadeSeconds = .12f;
};

/** Each source can override just its own sounds. An authored empty slot mutes that sound. */
UCLASS(BlueprintType)
class HAL_FUTURE_CREATION_API UHALSoundProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="Audio") TMap<EHALMatchSound,FHALMatchSoundSlot> Audio;
};

/** Groups the official skill profiles for events which replicate a result rather than a DA. */
UCLASS(BlueprintType)
class HAL_FUTURE_CREATION_API UHALMatchSoundLibrary : public UHALSoundProfile
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="Audio") TArray<TObjectPtr<UHALSoundProfile>> SkillProfiles;
};

UCLASS(Config=Game,DefaultConfig,meta=(DisplayName="HAL Match Audio"))
class HAL_FUTURE_CREATION_API UHALMatchAudioSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UPROPERTY(Config,EditAnywhere,Category="Audio") TSoftObjectPtr<UHALMatchSoundLibrary> Library;
	UPROPERTY(Config,EditAnywhere,Category="Audio") TSoftObjectPtr<UHALMusicDefinition> Music;
};

/** Local mixer for one-shots and moving loops. Authoritative events never depend on audio availability. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALMatchAudio : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
	const FHALMatchSoundSlot* Resolve(EHALMatchSound Id, const UHALSoundProfile* Profile=nullptr) const;
	void Shot(const AActor* Source,EHALMatchSound Id,FVector Point,float Volume=1.f,bool bScreen=false,const UHALSoundProfile* Profile=nullptr,float Pitch=1.f);
	void UpdateLoop(AActor* Source,EHALMatchSound Id,float Volume,float Pitch=1.f,bool bScreen=false,const UHALSoundProfile* Profile=nullptr,USceneComponent* AttachTo=nullptr);
	/** Phase notifications can come both from replication and BeginPlay, or every visual frame. */
	void Phase(const AActor* Source,EHALMatchSound Id,double AtServerTime,FVector Point,const UHALSoundProfile* Profile=nullptr,bool bScreen=false);
	static double Clock(const UWorld* World);
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FHALVehicleAbilityTestAccess;
#endif
	using FVoiceKey = TPair<TWeakObjectPtr<const AActor>,EHALMatchSound>;
	struct FVoice
	{
		TWeakObjectPtr<UAudioComponent> Component;
		float Fade = .12f;
		float BaseGain = 1.f;
	};
	void Prune();
	void SetThreatMix(bool bActive);
	void RestoreMix();
	float MixScale(EHALMatchSound Id, const AActor* Source) const;
	USoundAttenuation* Attenuation(const FHALMatchSoundSlot& Slot);
	TMap<FVoiceKey,FVoice> Loops;
	TMap<FVoiceKey,double> LastShot, LastPhase;
	TMap<TPair<float,float>,USoundAttenuation*> Attenuations;
	UPROPERTY(Transient) TArray<TObjectPtr<USoundAttenuation>> AttenuationObjects;
	UPROPERTY(Transient) TObjectPtr<UHALMatchSoundLibrary> Library;
	TMap<EHALMatchSound,TWeakObjectPtr<const UHALSoundProfile>> SkillDefaults;
	FTimerHandle Cleanup, RestoreMixTimer;
	bool bThreatMix = false;
};

namespace HALSound
{
	HAL_FUTURE_CREATION_API UHALMatchAudio* Get(const AActor* Source);
	HAL_FUTURE_CREATION_API bool IsListener(const AActor* Vehicle);
	HAL_FUTURE_CREATION_API void At(const AActor* Source,EHALMatchSound Id,FVector Point,float Volume=1.f,const UHALSoundProfile* Profile=nullptr);
	HAL_FUTURE_CREATION_API void Private(const AActor* Vehicle,EHALMatchSound Id,float Volume=1.f);
	HAL_FUTURE_CREATION_API void Loop(AActor* Source,EHALMatchSound Id,float Volume,float Pitch=1.f,bool bScreen=false,const UHALSoundProfile* Profile=nullptr,USceneComponent* AttachTo=nullptr);
	HAL_FUTURE_CREATION_API void Phase(const AActor* Source,EHALMatchSound Id,double Started,FVector Point,const UHALSoundProfile* Profile=nullptr);
	/** Publish a short, confirmed contact. A recipient makes it private to the currently possessed pawn. */
	HAL_FUTURE_CREATION_API void Broadcast(AActor* Source,EHALMatchSound Id,FVector Point,float Volume=1.f,APawn* Recipient=nullptr,UHALSoundProfile* Profile=nullptr);
}
