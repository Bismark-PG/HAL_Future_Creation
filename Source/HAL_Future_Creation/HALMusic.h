#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "HALMusic.generated.h"

class UAudioComponent;
class UHALRoomComponent;
class USoundWave;

USTRUCT(BlueprintType)
struct HAL_FUTURE_CREATION_API FHALMusicTrack
{
	GENERATED_BODY()

	/** Import a stereo Sound Wave. Enable Looping for beds only. Leave optional one-shots empty to skip them. */
	UPROPERTY(EditAnywhere, Category="Music") TObjectPtr<USoundWave> Sound;
	/** Linear gain relative to Master Volume. */
	UPROPERTY(EditAnywhere, Category="Music", meta=(ClampMin="0", ClampMax="2"))
	float Volume = 1.f;
};

/** One local score for the whole game. Tracks can be replaced individually without editing any map or widget. */
UCLASS(BlueprintType)
class HAL_FUTURE_CREATION_API UHALMusicDefinition : public UDataAsset
{
	GENERATED_BODY()
public:
	/** Linear music gain. Zero mutes all six slots without muting game sounds. */
	UPROPERTY(EditAnywhere, Category="Mix", meta=(ClampMin="0", ClampMax="1"))
	float MasterVolume = .42f;

	/** Title screen, vehicle selection and practice room share a continuous loop. */
	UPROPERTY(EditAnywhere, Category="Front End", meta=(DisplayName="Title and Selection (Loop)"))
	FHALMusicTrack Title;

	/** Starts when driving is released at the end of the countdown. */
	UPROPERTY(EditAnywhere, Category="Race", meta=(DisplayName="Match (Loop)"))
	FHALMusicTrack Match;
	/** Start on the same bar as Match. An empty slot keeps the match track playing. */
	UPROPERTY(EditAnywhere, Category="Race", meta=(DisplayName="Fever (Loop)"))
	FHALMusicTrack Fever;
	/** Optional pickup and impact. The impact falls on the first beat of Fever. */
	UPROPERTY(EditAnywhere, Category="Race", meta=(DisplayName="Fever In (One Shot)"))
	FHALMusicTrack FeverIn;
	/** Quarter notes per minute in 4/4. Aligns the transition and the venue accents. */
	UPROPERTY(EditAnywhere, Category="Race", meta=(ClampMin="30", ClampMax="240", DisplayName="Tempo (BPM)"))
	float TempoBPM = 120.f;
	/** Time between the start of Fever In and its impact. Set to zero for an immediate hit. */
	UPROPERTY(EditAnywhere, Category="Race", meta=(ClampMin="0", ClampMax="2", Units="s"))
	float FeverLeadSeconds = .5f;
	/** For a stand-alone replacement, disable to start Fever from its beginning instead of matching the current bar. */
	UPROPERTY(EditAnywhere, Category="Race")
	bool bMatchFeverPosition = true;

	/** Optional one-shot when the champion is revealed. */
	UPROPERTY(EditAnywhere, Category="Results", meta=(DisplayName="Awards (One Shot)"))
	FHALMusicTrack Awards;
	/** Repeats after Awards until leaving the standings. */
	UPROPERTY(EditAnywhere, Category="Results", meta=(DisplayName="Results (Loop)"))
	FHALMusicTrack Results;

	double BarSeconds() const { return 240. / FMath::Clamp(TempoBPM,30.f,240.f); }
	double FeverDownbeat(double Start, double Trigger, double Scheduled = -1.) const;
};

/** Local, event-driven score. Only the title voice persists through a map change. */
UCLASS()
class HAL_FUTURE_CREATION_API UHALMusicPlayer : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	virtual void Deinitialize() override;
	void ShowTitle();
	void FollowRoom(UHALRoomComponent* Room);
	void LeaveRoom(UHALRoomComponent* Room);

private:
	enum class ESection : uint8 { Silent, Title, Match, Fever, Results };
	UFUNCTION() void Refresh();
	bool LoadScore();
	void ChangeSection(ESection Next, float Fade);
	void BeginFever();
	void DropFever();
	void RevealResults();
	void StartLoop(const FHALMusicTrack& Track, double Position, float FadeIn = 0.f);
	void LoopFinished(UAudioComponent* Component);
	UAudioComponent* Play(const FHALMusicTrack& Track, double Offset, float FadeIn, bool bLoop, bool bMuted = false);
	double ServerTime() const;

	UPROPERTY(Transient) TObjectPtr<UHALMusicDefinition> Score;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> Bed;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> Standby;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> Accent;
	TWeakObjectPtr<UHALRoomComponent> BoundRoom;
	FTimerHandle CueTimer;
	ESection Section = ESection::Silent;
	double RaceStart = 0.;
	double DropTime = 0.;
};
