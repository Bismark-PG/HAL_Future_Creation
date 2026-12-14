#include "HALMatchAudio.h"
#include "HALMatchGameState.h"
#include "HALPlayerController.h"
#include "Engine/Engine.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALMatchAudio,Log,All);
static TAutoConsoleVariable<int32> CVarAudioTrace(TEXT("hal.MatchAudio.Trace"),0,TEXT("Log locally consumed match audio events."));

bool UHALMatchAudio::DoesSupportWorldType(EWorldType::Type Type) const
{
	return Type == EWorldType::Game || Type == EWorldType::PIE || Type == EWorldType::GamePreview;
}

void UHALMatchAudio::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (GetWorld()->GetNetMode() == NM_DedicatedServer) { return; }
	Library = GetDefault<UHALMatchAudioSettings>()->Library.LoadSynchronous();
	if (Library)
	{
		for (const UHALSoundProfile* Profile : Library->SkillProfiles)
		{
			if (!Profile) { continue; }
			for (const auto& Pair : Profile->Audio) { SkillDefaults.Add(Pair.Key,Profile); }
		}
	}
}

void UHALMatchAudio::Deinitialize()
{
	GetWorld()->GetTimerManager().ClearTimer(Cleanup);
	GetWorld()->GetTimerManager().ClearTimer(RestoreMixTimer);
	for (auto& Pair : Loops)
	{
		if (auto* Voice = Pair.Value.Component.Get()) { Voice->Stop(); }
	}
	Loops.Reset();
	Super::Deinitialize();
}

double UHALMatchAudio::Clock(const UWorld* World)
{
	const auto* GS = World ? World->GetGameState() : nullptr;
	return GS ? GS->GetServerWorldTimeSeconds() : World ? World->GetTimeSeconds() : 0.;
}

const FHALMatchSoundSlot* UHALMatchAudio::Resolve(EHALMatchSound Id,const UHALSoundProfile* Profile) const
{
	if (Profile)
	{
		if (const auto* Slot = Profile->Audio.Find(Id)) { return Slot; }
	}
	if (const auto* Owner = SkillDefaults.Find(Id); Owner && Owner->IsValid())
	{
		if (const auto* Slot = Owner->Get()->Audio.Find(Id)) { return Slot; }
	}
	return Library ? Library->Audio.Find(Id) : nullptr;
}

USoundAttenuation* UHALMatchAudio::Attenuation(const FHALMatchSoundSlot& Slot)
{
	const TPair<float,float> Key(Slot.InnerRadius,Slot.Falloff);
	if (auto* Found = Attenuations.Find(Key)) { return *Found; }
	auto* Object = NewObject<USoundAttenuation>(this);
	Object->Attenuation.AttenuationShapeExtents = FVector(Slot.InnerRadius);
	Object->Attenuation.FalloffDistance = Slot.Falloff;
	AttenuationObjects.Add(Object);
	Attenuations.Add(Key,Object);
	return Object;
}

void UHALMatchAudio::Prune()
{
	for (auto It=Loops.CreateIterator(); It; ++It)
	{
		if (!It.Key().Key.IsValid())
		{
			if (auto* Voice=It.Value().Component.Get()) { Voice->FadeOut(It.Value().Fade,0); }
			It.RemoveCurrent();
		}
	}
	for (auto It=LastPhase.CreateIterator(); It; ++It) { if (!It.Key().Key.IsValid()) { It.RemoveCurrent(); } }
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It=LastShot.CreateIterator(); It; ++It)
	{
		if (!It.Key().Key.IsValid() || Now-It.Value()>30.) { It.RemoveCurrent(); }
	}
}

float UHALMatchAudio::MixScale(EHALMatchSound Id, const AActor* Source) const
{
	if (!bThreatMix) { return 1.f; }
	if (Id==EHALMatchSound::CrowdLoop || Id==EHALMatchSound::CrowdReaction) { return .62f; }
	const bool bMotor = Id == EHALMatchSound::EngineLoop || Id == EHALMatchSound::EngineIdleLoop
		|| Id == EHALMatchSound::EngineHighLoop || Id == EHALMatchSound::ReverseLoop;
	return bMotor && !HALSound::IsListener(Source) ? .72f : 1.f;
}

void UHALMatchAudio::SetThreatMix(bool bActive)
{
	if (bThreatMix==bActive) { return; }
	bThreatMix=bActive;
	for (auto& Pair : Loops)
	{
		if (auto* Component=Pair.Value.Component.Get())
		{
			Component->SetVolumeMultiplier(Pair.Value.BaseGain*MixScale(Pair.Key.Value,Pair.Key.Key.Get()));
		}
	}
}

void UHALMatchAudio::RestoreMix() { SetThreatMix(false); }

void UHALMatchAudio::Shot(const AActor* Source,EHALMatchSound Id,FVector Point,float Volume,bool bScreen,const UHALSoundProfile* Profile,float Pitch)
{
	const auto* Slot = Resolve(Id,Profile);
	if (!Source || !Slot || !Slot->Sound || Slot->Volume<=0 || Volume<=0) { return; }
	const FVoiceKey Key(Source,Id);
	const double Now = GetWorld()->GetTimeSeconds();
	if (const double* Last = LastShot.Find(Key); Last && Now-*Last < Slot->RetriggerSeconds) { return; }
	LastShot.Add(Key,Now);
	bool bForeground=bScreen && (Id==EHALMatchSound::MissileOffscreenWarning || Id==EHALMatchSound::PursuitWarning || Id==EHALMatchSound::PinnedWarning);
	if (Id==EHALMatchSound::FuseBeat || Id==EHALMatchSound::PunchWindup || Id==EHALMatchSound::PulseCharge)
	{
		const auto* PC=GEngine ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr;
		const APawn* Listener=PC ? PC->GetPawn() : nullptr;
		bForeground=Listener && FVector::DistSquared(Listener->GetActorLocation(),Point)<FMath::Square(1150.);
	}
	if (bForeground)
	{
		SetThreatMix(true);
		GetWorld()->GetTimerManager().SetTimer(RestoreMixTimer,this,&ThisClass::RestoreMix,.40f,false);
	}
	Volume*=MixScale(Id,Source);
	if (!Cleanup.IsValid()) { GetWorld()->GetTimerManager().SetTimer(Cleanup,this,&ThisClass::Prune,3.f,true); }
	if (CVarAudioTrace.GetValueOnGameThread())
	{
		UE_LOG(LogHALMatchAudio,Display,TEXT("Shot %s source=%s screen=%d sound=%s"),*UEnum::GetValueAsString(Id),*GetNameSafe(Source),bScreen,*GetNameSafe(Slot->Sound.Get()));
	}
	if (bScreen) { UGameplayStatics::PlaySound2D(GetWorld(),Slot->Sound,Volume*Slot->Volume,Pitch); }
	else { UGameplayStatics::PlaySoundAtLocation(GetWorld(),Slot->Sound,Point,FRotator::ZeroRotator,Volume*Slot->Volume,Pitch,0,Attenuation(*Slot)); }
}

void UHALMatchAudio::Phase(const AActor* Source,EHALMatchSound Id,double Stamp,FVector Point,const UHALSoundProfile* Profile,bool bScreen)
{
	if (!Source || Stamp<0) { return; }
	const FVoiceKey Key(Source,Id);
	if (const auto* Last=LastPhase.Find(Key); Last && *Last>=Stamp) { return; }
	LastPhase.Add(Key,Stamp);
	if (Clock(GetWorld())-Stamp <= .85) { Shot(Source,Id,Point,1,bScreen,Profile); }
}

void UHALMatchAudio::UpdateLoop(AActor* Source,EHALMatchSound Id,float Volume,float Pitch,bool bScreen,const UHALSoundProfile* Profile,USceneComponent* AttachTo)
{
	if (!Source) { return; }
	const FVoiceKey Key(Source,Id);
	auto* Voice = Loops.Find(Key);
	const auto* Slot = Volume>.001f ? Resolve(Id,Profile) : nullptr;
	if (!Slot || !Slot->Sound || Slot->Volume<=0)
	{
		if (Voice)
		{
			if (auto* Component=Voice->Component.Get()) { Component->FadeOut(Voice->Fade,0); }
			UE_CLOG(CVarAudioTrace.GetValueOnGameThread(),LogHALMatchAudio,Display,TEXT("Stop %s source=%s"),*UEnum::GetValueAsString(Id),*GetNameSafe(Source));
			Loops.Remove(Key);
		}
		return;
	}
	if (!GetWorld()->bAllowAudioPlayback || !GEngine || !GEngine->UseSound() || !GetWorld()->GetAudioDeviceRaw()) { return; }
	const float BaseGain = Slot->Volume*Volume;
	const float Gain = BaseGain*MixScale(Id,Source);
	if (Voice)
	{
		if (auto* Component=Voice->Component.Get(); Component && Component->Sound==Slot->Sound)
		{
			Voice->BaseGain=BaseGain;
			if (!FMath::IsNearlyEqual(Component->VolumeMultiplier,Gain,.01f)) { Component->SetVolumeMultiplier(Gain); }
			if (!FMath::IsNearlyEqual(Component->PitchMultiplier,Pitch,.008f)) { Component->SetPitchMultiplier(Pitch); }
			return;
		}
		if (auto* Old=Voice->Component.Get()) { Old->FadeOut(Voice->Fade,0); }
		Loops.Remove(Key);
	}
	if (!AttachTo) { AttachTo=Source->GetRootComponent(); }
	if (!bScreen && !AttachTo) { return; }
	auto* Component = NewObject<UAudioComponent>(Source);
	Component->bAutoActivate = false;
	Component->bAutoDestroy = true;
	Component->bStopWhenOwnerDestroyed = true;
	Component->bIsUISound = bScreen;
	Component->bAllowSpatialization = !bScreen;
	if (!bScreen)
	{
		Component->SetupAttachment(AttachTo);
		Component->AttenuationSettings = Attenuation(*Slot);
	}
	Component->SetSound(Slot->Sound);
	Component->SetVolumeMultiplier(Gain);
	Component->SetPitchMultiplier(Pitch);
	Component->RegisterComponent();
	Component->FadeIn(Slot->FadeSeconds);
	Loops.Add(Key,{Component,Slot->FadeSeconds,BaseGain});
	if (!Cleanup.IsValid()) { GetWorld()->GetTimerManager().SetTimer(Cleanup,this,&ThisClass::Prune,3.f,true); }
	if (CVarAudioTrace.GetValueOnGameThread())
	{
		UE_LOG(LogHALMatchAudio,Display,TEXT("Loop %s source=%s screen=%d sound=%s"),*UEnum::GetValueAsString(Id),*GetNameSafe(Source),bScreen,*GetNameSafe(Slot->Sound.Get()));
	}
}

UHALMatchAudio* HALSound::Get(const AActor* Source)
{
	const auto* World=Source ? Source->GetWorld() : nullptr;
	return World && !World->bIsTearingDown && World->GetNetMode()!=NM_DedicatedServer ? World->GetSubsystem<UHALMatchAudio>() : nullptr;
}
bool HALSound::IsListener(const AActor* Vehicle)
{
	const auto* Pawn=Cast<APawn>(Vehicle);
	const auto* PC=Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	return PC && PC->IsLocalController() && PC->GetLocalPlayer() && PC->GetPawn()==Pawn;
}
void HALSound::At(const AActor* Source,EHALMatchSound Id,FVector Point,float Volume,const UHALSoundProfile* Profile)
{
	if (auto* Mixer=Get(Source)) { Mixer->Shot(Source,Id,Point,Volume,false,Profile); }
}
void HALSound::Private(const AActor* Vehicle,EHALMatchSound Id,float Volume)
{
	if (IsListener(Vehicle)) { if (auto* Mixer=Get(Vehicle)) { Mixer->Shot(Vehicle,Id,FVector::ZeroVector,Volume,true); } }
}
void HALSound::Loop(AActor* Source,EHALMatchSound Id,float Volume,float Pitch,bool bScreen,const UHALSoundProfile* Profile,USceneComponent* AttachTo)
{
	if (auto* Mixer=Get(Source)) { Mixer->UpdateLoop(Source,Id,Volume,Pitch,bScreen,Profile,AttachTo); }
}
void HALSound::Phase(const AActor* Source,EHALMatchSound Id,double Started,FVector Point,const UHALSoundProfile* Profile)
{
	if (auto* Mixer=Get(Source)) { Mixer->Phase(Source,Id,Started,Point,Profile); }
}
void HALSound::Broadcast(AActor* Source,EHALMatchSound Id,FVector Point,float Volume,APawn* Recipient,UHALSoundProfile* Profile)
{
	if (!Source || !Source->HasAuthority()) { return; }
	if (Recipient)
	{
		if (auto* PC=Cast<AHALPlayerController>(Recipient->GetController())) { PC->ClientPrivateMatchSound(Recipient,Id,Volume); }
		else { Private(Recipient,Id,Volume); }
		return;
	}
	if (auto* Game=Source->GetWorld()->GetGameState<AHALMatchGameState>())
	{
		// Only authored overrides travel across the network. Static assets use a stable
		// soft path across seamless travel, including when the emitting ball has expired.
		TSoftObjectPtr<UHALSoundProfile> OverrideProfile;
		if (Profile && Profile->Audio.Contains(Id)) { OverrideProfile = Profile; }
		Game->MulticastMatchSound(Id,Point,Volume,Source->GetIsReplicated()?Source:nullptr,OverrideProfile);
	}
	else { At(Source,Id,Point,Volume,Profile); }
}
