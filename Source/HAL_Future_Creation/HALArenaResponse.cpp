#include "HALArenaResponse.h"

#include "BasicBallActor.h"
#include "HALFeverStageLighting.h"
#include "HALMeteorBall.h"
#include "HALSpecialBallPad.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TestVehiclePawn.h"

namespace
{
	// A fixed material layout. The four reservations never compete with the four transient hits.
	const FName HitKeys[] = {TEXT("StageHit0"), TEXT("StageHit1"), TEXT("StageHit2"), TEXT("StageHit3")};
	const FName HitColors[] = {TEXT("StageHit0RGB"), TEXT("StageHit1RGB"), TEXT("StageHit2RGB"), TEXT("StageHit3RGB")};
	const FName PadKeys[] = {TEXT("StagePad0"), TEXT("StagePad1"), TEXT("StagePad2"), TEXT("StagePad3")};
	const FName PadColors[] = {TEXT("StagePad0RGB"), TEXT("StagePad1RGB"), TEXT("StagePad2RGB"), TEXT("StagePad3RGB")};
}

FLinearColor FHALArenaResponse::BallTint(EHALPadBall Kind)
{
	// Linear primaries from M_SpecialBallPad. Timed and homing use the body hue, not the moving accent.
	switch (Kind)
	{
	case EHALPadBall::None:      return FLinearColor(1.f, .73f, .28f);
	case EHALPadBall::Explosive: return FLinearColor(1.f, .30f, .035f);
	case EHALPadBall::BlackHole: return FLinearColor(.48f, .13f, 1.f);
	case EHALPadBall::Meteor:    return FLinearColor(1.f, .14f, .055f);
	case EHALPadBall::TimedBomb: return FLinearColor(.91f, .026f, .07f);
	case EHALPadBall::Homing:    return FLinearColor(.025f, .82f, .78f);
	default: return FLinearColor::Transparent;
	}
}

FColor FHALArenaResponse::HitTint(const AActor* Source)
{
	if (!Source) { return FColor::Transparent; }
	if (Source->IsA<AHALMeteorStrike>()) { return BallTint(EHALPadBall::Meteor).ToFColor(true); }
	if (const auto* Special = Cast<AHALSpecialBall>(Source))
	{
		const auto Kind = HALSpecialBall::KindOf(*Special);
		return Kind == EHALPadBall::None ? FColor::Transparent : BallTint(Kind).ToFColor(true);
	}
	return Source->IsA<ABasicBallActor>() ? BallTint(EHALPadBall::None).ToFColor(true) : FColor::Transparent;
}

FHALArenaResponse* FHALArenaResponse::Find(UWorld* InWorld)
{
	if (InWorld && InWorld->GetNetMode() != NM_DedicatedServer)
	{
		for (TActorIterator<AHALFeverStageLighting> Rig(InWorld); Rig; ++Rig)
		{
			if (Rig->Response.World.IsValid()) { return &Rig->Response; }
		}
	}
	return nullptr;
}

void FHALArenaResponse::Begin(UWorld& InWorld, AStaticMeshActor* Net, const FHALArenaResponseStyle& InStyle)
{
	if (!InStyle.bEnabled || !IsValid(Net)) { return; }
	Style = InStyle;
	Pivot = Net->GetActorLocation();
	// Reuse the MID already animated by the downbeat. The two channels write different parameters.
	FLinearColor Value;
	auto* NetMesh = Net->GetStaticMeshComponent();
	for (int32 i = 0; i < NetMesh->GetNumMaterials(); ++i)
	{
		auto* MID = Cast<UMaterialInstanceDynamic>(NetMesh->GetMaterial(i));
		if (MID && MID->GetVectorParameterValue(TEXT("StageLap"), Value)) { Shield = MID; break; }
	}
	// Both pieces use world position relative to the common pivot. Bind by material contract, not level labels.
	for (TActorIterator<AStaticMeshActor> It(&InWorld); It; ++It)
	{
		if (FVector::DistSquared2D(Pivot, It->GetActorLocation()) > 1.) { continue; }
		auto* Mesh = It->GetStaticMeshComponent();
		for (int32 i = 0; i < Mesh->GetNumMaterials(); ++i)
		{
			UMaterialInterface* Original = Mesh->GetMaterial(i);
			if (!Original || !Original->GetVectorParameterValue(HitKeys[0], Value)) { continue; }
			if (auto* MID = Mesh->CreateDynamicMaterialInstance(i, Original))
			{
				Surfaces.Add({Mesh, Original, MID, i});
			}
		}
	}
	World = &InWorld;
	if (Surfaces.IsEmpty() || !Shield.IsValid())
	{
		UE_LOG(LogTemp, Warning, TEXT("Arena response missing fixtures: deck pieces=%d, shield=%d"), Surfaces.Num(), Shield.IsValid());
	}
	// Replicated level actors can begin play before the rig.
	for (TActorIterator<AHALSpecialBallPad> It(&InWorld); It; ++It)
	{
		if (It->GetWarning().Ball != EHALPadBall::None) { Warning(**It); }
	}
}

void FHALArenaResponse::End()
{
	for (const auto& Floor : Surfaces)
	{
		if (Floor.Mesh.IsValid() && Floor.Material.IsValid() && Floor.Mesh->GetMaterial(Floor.Slot) == Floor.Material.Get())
		{
			Floor.Mesh->SetMaterial(Floor.Slot, Floor.Original.Get());
		}
	}
	*this = FHALArenaResponse{};
}

double FHALArenaResponse::ServerNow() const
{
	const auto* State = World->GetGameState();
	return State ? State->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
}

float FHALArenaResponse::LocalStamp(double At) const
{
	return float(World->GetTimeSeconds() + (At - ServerNow()));
}

void FHALArenaResponse::Send(FName Key, FLinearColor Value, bool bShield)
{
	for (const auto& Floor : Surfaces)
	{
		if (auto* MID = Floor.Material.Get()) { MID->SetVectorParameterValue(Key, Value); }
	}
	if (bShield && Shield.IsValid()) { Shield->SetVectorParameterValue(Key, Value); }
}

void FHALArenaResponse::Arm(float EndTime)
{
	if (EndTime <= Until) { return; }
	Until = EndTime;
	for (const auto& Floor : Surfaces)
	{
		if (auto* MID = Floor.Material.Get()) { MID->SetScalarParameterValue(TEXT("StageUntil"), Until); }
	}
}

void FHALArenaResponse::Hit(const FVector& Point, FColor Tint, double At)
{
	if (!World.IsValid() || !Tint.A || !FMath::IsFinite(At) || Point.ContainsNaN()) { return; }
	const float Life = FMath::Clamp(Style.HitSeconds, .10f, .50f);
	const double Now = ServerNow();
	if (Now - At >= Life || At - Now > .25) { return; }
	const int32 Slot = NextHit;
	NextHit = (NextHit + 1) % Capacity;
	const FVector Local = Point - Pivot;
	const float Start = LocalStamp(FMath::Min(At, Now));
	FLinearColor Color = FLinearColor::FromSRGBColor(Tint);
	Color.A = FMath::Clamp(Style.HitRadius, 650.f, 2000.f);
	Send(HitColors[Slot], Color);
	Send(HitKeys[Slot], FLinearColor(Local.X, Local.Y, Start, Life));
	Arm(Start + Life);
}

#if !UE_BUILD_SHIPPING
namespace
{
	FAutoConsoleCommandWithWorldAndArgs ArenaResponsePreview(TEXT("hal.ArenaResponse"),
		TEXT("Local floor preview at your car: hal.ArenaResponse [Main|Explosive|BlackHole|Meteor|TimedBomb|Homing|KO]. No damage."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			auto* Stage = FHALArenaResponse::Find(World);
			if (!Stage || Args.Num() > 1) { return; }
			const FString Key = Args.IsEmpty() ? TEXT("Main") : Args[0];
			const bool bKO = Key.Equals(TEXT("KO"), ESearchCase::IgnoreCase);
			const int64 Id = Key.Equals(TEXT("Main"), ESearchCase::IgnoreCase) ? 0 : StaticEnum<EHALPadBall>()->GetValueByNameString(Key);
			if (!bKO && (Id < 0 || Id > int64(EHALPadBall::Homing))) { return; }
			const auto* State = World->GetGameState();
			const double Now = State ? State->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
			for (TActorIterator<ATestVehiclePawn> It(World); It; ++It)
			{
				if (!It->IsLocallyControlled()) { continue; }
				if (bKO) { Stage->Knockout(It->GetActorLocation(), Now); }
				else { Stage->Hit(It->GetActorLocation(), FHALArenaResponse::BallTint(EHALPadBall(Id)).ToFColor(true), Now); }
				break;
			}
		}));
}
#endif

void FHALArenaResponse::Warning(const AHALSpecialBallPad& Pad)
{
	if (!World.IsValid()) { return; }
	const auto& Cue = Pad.GetWarning();
	const double Now = ServerNow();
	const double Due = Cue.StartedAt + Cue.Duration;
	int32 Slot = INDEX_NONE;
	for (int32 i = 0; i < Capacity; ++i)
	{
		if (Reservations[i].Pad.Get() == &Pad) { Slot = i; break; }
		if (Slot == INDEX_NONE && (!Reservations[i].Pad.IsValid() || Reservations[i].Until <= Now)) { Slot = i; }
	}
	if (Slot == INDEX_NONE) { return; }
	if (Cue.Ball == EHALPadBall::None || Due <= Now || Cue.Duration <= 0.f)
	{
		if (Reservations[Slot].Pad.Get() == &Pad)
		{
			Reservations[Slot] = {};
			Send(PadKeys[Slot], FLinearColor::Transparent);
		}
		return;
	}
	Reservations[Slot] = {&Pad, Due};
	const float Life = FMath::Min(Cue.Duration, FMath::Clamp(Style.GatherSeconds, .12f, .80f));
	const float EndTime = LocalStamp(Due);
	const FVector Local = Pad.GetActorLocation() - Pivot;
	FLinearColor Hue = BallTint(Cue.Ball);
	Hue.A = FMath::Clamp(Style.GatherRadius, 800.f, 2400.f);
	Send(PadColors[Slot], Hue);
	Send(PadKeys[Slot], FLinearColor(Local.X, Local.Y, EndTime - Life, Life));
	Arm(EndTime);
}

void FHALArenaResponse::Knockout(const FVector& Point, double At)
{
	if (!World.IsValid() || !FMath::IsFinite(At) || Point.ContainsNaN() || At <= LastKnockout) { return; }
	const float Life = FMath::Clamp(Style.KnockoutSeconds, .4f, 1.5f);
	if (ServerNow() - At >= Life) { return; }
	LastKnockout = At;
	FVector Local = Point - Pivot;
	// Directly over the centre disc, use the +X stand as a deterministic tie-break.
	if (Local.SizeSquared2D() < 1.) { Local.X = 1.; }
	KnockoutTurn = float(FMath::Atan2(Local.Y, Local.X) / UE_TWO_PI);
	const float Start = LocalStamp(At);
	Send(TEXT("StageKnockout"), FLinearColor(Local.X, Local.Y, Start, Life), true);
	Arm(Start + Life);
	if (FeverStart >= 0. && FMath::Abs(FeverStart - At) < .15) { UpdateLap(); }
}

void FHALArenaResponse::Fever(double StartedAt)
{
	if (!World.IsValid() || FeverStart == StartedAt) { return; }
	FeverStart = StartedAt;
	UpdateLap();
}

void FHALArenaResponse::UpdateLap()
{
	// Room replication and the recall multicast can arrive in either order.
	const bool bRelay = LastKnockout >= 0. && FMath::Abs(FeverStart - LastKnockout) < .15;
	const double Origin = FeverStart + (bRelay ? .34 * FMath::Clamp(Style.KnockoutSeconds, .4f, 1.5f) : 0.);
	const float Life = FMath::Clamp(Style.FeverLapSeconds, .50f, 2.f);
	if (FeverStart < 0. || ServerNow() >= Origin + Life)
	{
		Send(TEXT("StageLap"), FLinearColor::Transparent, true);
		return;
	}
	const float Start = LocalStamp(Origin);
	Send(TEXT("StageLap"), FLinearColor(bRelay ? KnockoutTurn : 0.f, Start, Life, 1.f), true);
	Arm(Start + Life);
}
