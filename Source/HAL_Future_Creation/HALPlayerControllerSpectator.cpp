#include "HALPlayerController.h"
#include "HALPlayerState.h"
#include "HALMatchGameState.h"
#include "HALRoomComponent.h"
#include "TestVehiclePawn.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"

namespace
{
	const UHALRoomComponent* SpectatorRoom(const AHALPlayerController* PC)
	{ const auto* S=PC->GetWorld()?PC->GetWorld()->GetGameState<AHALMatchGameState>():nullptr; return S?S->GetRoom():nullptr; }
	TArray<AHALPlayerState*> Candidates(const UHALRoomComponent* R)
	{
		TArray<AHALPlayerState*> Result;
		if (!R) { return Result; }
		for (const auto& P:R->GetData().Match.Players)
		{
			if (P.Life!=EHALRoundLife::Alive) { continue; }
			for (const auto& PS:R->GetData().Members)
			{ if (PS && PS->GetRoomData().PlayerKey==P.PlayerKey && IsValid(PS->GetPawn())) { Result.Add(PS); break; } }
		}
		Result.Sort([](const auto& A,const auto& B){ return A.GetRoomData().Number<B.GetRoomData().Number; });
		return Result;
	}
}
bool AHALPlayerController::IsRoundSpectating() const
{
	const auto* R=SpectatorRoom(this); const auto* PS=GetPlayerState<AHALPlayerState>();
	if (!IsLocalController() || !R || !PS || !R->GetData().Match.bActive
		|| (R->GetData().Phase!=EHALRoomPhase::Playing && R->GetData().Phase!=EHALRoomPhase::Results)) { return false; }
	const auto* P=R->GetData().Match.Find(PS->GetRoomData().PlayerKey);
	return P && (P->Life==EHALRoundLife::Eliminated || P->Life==EHALRoundLife::Forfeited);
}
void AHALPlayerController::CycleSpectatedPlayer(int32 Direction)
{
	if (!IsRoundSpectating() || IsWatchingElimination() || !Direction) { return; }
	const auto* R=SpectatorRoom(this); if (R->GetData().Phase!=EHALRoomPhase::Playing) { return; }
	const auto List=Candidates(R); if (List.IsEmpty()) { return; }
	const int32 I=List.IndexOfByPredicate([this](const auto* P){ return P->GetRoomData().PlayerKey==SpectatedKey; });
	const auto* Next=List[I==INDEX_NONE?0:(I+(Direction<0?-1:1)+List.Num())%List.Num()];
	SpectatedKey=Next->GetRoomData().PlayerKey; SpectatedNumber=Next->GetRoomData().Number;
}
bool AHALPlayerController::IsWatchingElimination() const
{
	const auto* State=GetWorld()?GetWorld()->GetGameState<AHALMatchGameState>():nullptr;
	const auto* PS=GetPlayerState<AHALPlayerState>();
	if (!IsLocalController() || !State || !PS) { return false; }
	const auto& Room=State->GetRoom()->GetData();
	const auto* P=Room.Match.Find(PS->GetRoomData().PlayerKey);
	const double End=FMath::Max(RecallRound==Room.RoundId?RecallEnd:-1.,P?P->RecallEndsAt:-1.);
	return End>State->GetServerWorldTimeSeconds();
}

bool AHALPlayerController::EnsureRoundCamera(const FVector& Location, const FRotator& Rotation, float FOV)
{
	if (!RoundSpectatorCamera)
	{
		FActorSpawnParameters P; P.ObjectFlags|=RF_Transient; P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		RoundSpectatorCamera=GetWorld()->SpawnActor<ACameraActor>(Location,Rotation,P);
		if (!RoundSpectatorCamera) { return false; }
		RoundSpectatorCamera->SetReplicates(false);
		RoundSpectatorCamera->GetCameraComponent()->SetFieldOfView(FOV);
	}
	bAutoManageActiveCameraTarget=false;
	if (GetViewTarget()!=RoundSpectatorCamera) { SetViewTarget(RoundSpectatorCamera); }
	return true;
}

void AHALPlayerController::BeginEliminationView(const FHALVehicleRecallCue& Cue)
{
	const auto* PS=GetPlayerState<AHALPlayerState>();
	if (!IsLocalController() || !PS || PS->GetRoomData().PlayerKey!=Cue.Driver) { return; }
	RecallRound=Cue.Round; RecallStart=Cue.StartTime; RecallEnd=Cue.EndTime();
	RecallDrift=FVector(Cue.Velocity.X,Cue.Velocity.Y,0).GetClampedToMaxSize(1050.)*.35;
	if (!bHasDrivingView && PlayerCameraManager)
	{
		DrivingEye=PlayerCameraManager->GetCameraLocation(); DrivingViewRotation=PlayerCameraManager->GetCameraRotation();
		DrivingFOV=PlayerCameraManager->GetFOVAngle(); bHasDrivingView=true;
	}
	if (bHasDrivingView) { EnsureRoundCamera(DrivingEye,DrivingViewRotation,DrivingFOV); }
}

void AHALPlayerController::FrameFinalContact(const FHALVehicleRecallCue& Cue)
{
	const auto* PS=GetPlayerState<AHALPlayerState>();
	if (!IsLocalController() || !PS || !PlayerCameraManager || Cue.SlowSeconds<=0.f) { return; }
	if (PS->GetRoomData().PlayerKey==Cue.Driver)
	{
		// An earlier cue in a simultaneous batch may have framed the other finalist.
		if (bHasDrivingView && RoundSpectatorCamera) { RoundSpectatorCamera->SetActorLocationAndRotation(DrivingEye,DrivingViewRotation); }
		FinishCameraRound=Cue.Round;
		return;
	}
	if (FinishCameraRound==Cue.Round) { return; }
	FinishCameraRound=Cue.Round;
	const FVector Point=Cue.Body.GetLocation();
	FVector2D Pixel; int32 Width=0, Height=0; GetViewportSize(Width,Height);
	if (Width<=0 || Height<=0 || (ProjectWorldLocationToScreen(Point,Pixel,true)
		&& Pixel.X>Width*.09 && Pixel.X<Width*.91 && Pixel.Y>Height*.12 && Pixel.Y<Height*.88)) { return; }
	const FRotator Rotation=PlayerCameraManager->GetCameraRotation();
	const FVector Eye=PlayerCameraManager->GetCameraLocation();
	const FVector Look=Rotation.Vector();
	if (Look.Z>=-.1) { return; }
	// Reframe an off-screen hit at the same eye height and pitch used by this local player.
	const FVector Framed=Point-Look*FMath::Max(300.,(Point.Z-Eye.Z)/Look.Z);
	if (EnsureRoundCamera(Framed,Rotation,PlayerCameraManager->GetFOVAngle()))
	{ RoundSpectatorCamera->SetActorLocationAndRotation(Framed,Rotation); }
}

void AHALPlayerController::UpdateRoundSpectator(float Dt)
{
	if (!IsLocalController() || !GetLocalPlayer() || GetWorld()->bIsTearingDown) { return; }
	const auto* R=SpectatorRoom(this);
	const auto* S=GetWorld()->GetGameState<AHALMatchGameState>();
	const auto* PS=GetPlayerState<AHALPlayerState>();
	const auto* Local=R && PS ? R->GetData().Match.Find(PS->GetRoomData().PlayerKey) : nullptr;
	const double Now=S?S->GetServerWorldTimeSeconds():0.;
	if (R && FinishCameraRound==R->GetData().RoundId && RoundSpectatorCamera && !IsWatchingElimination()
		&& (R->GetData().Phase==EHALRoomPhase::Playing || R->GetData().Phase==EHALRoomPhase::Results)) { return; }
	if (Local && Local->RecallEndsAt>0 && RecallRound!=R->GetData().RoundId)
	{
		RecallRound=R->GetData().RoundId; RecallEnd=Local->RecallEndsAt; RecallStart=Now;
	}
	// Pawn retirement, match replication and the cue use independent actor channels.
	const bool bAwaitingDeath=Local && Local->Life==EHALRoundLife::Alive && !GetPawn() && R->GetData().Phase==EHALRoomPhase::Playing;
	if (bHasDrivingView && (IsWatchingElimination() || bAwaitingDeath))
	{
		if (EnsureRoundCamera(DrivingEye,DrivingViewRotation,DrivingFOV))
		{
			HandoffEye=DrivingEye+(RecallStart>=0?FMath::Max(0.,Now-RecallStart):0.)*RecallDrift;
			RoundSpectatorCamera->SetActorLocationAndRotation(HandoffEye,DrivingViewRotation);
			bBlendingFromRecall=RecallEnd>0;
		}
		return;
	}
	if (!IsRoundSpectating())
	{
		if (RoundSpectatorCamera) { ClearRoundSpectator(); if (GetPawn()) { SetViewTarget(GetPawn()); } }
		if (auto* Vehicle=Cast<ATestVehiclePawn>(GetPawn()); Vehicle && PlayerCameraManager && Local && Local->Life==EHALRoundLife::Alive)
		{
			LastSpectatorFocus=Vehicle->GetActorLocation(); bHasSpectatorFocus=true;
			DrivingEye=PlayerCameraManager->GetCameraLocation(); DrivingViewRotation=PlayerCameraManager->GetCameraRotation();
			DrivingFOV=PlayerCameraManager->GetFOVAngle(); bHasDrivingView=true;
		}
		return;
	}
	if (R->GetData().Phase==EHALRoomPhase::Results && RecallEnd>0 && RoundSpectatorCamera)
	{
		if (bDistantHandoff && PlayerCameraManager) { PlayerCameraManager->StopCameraFade(); bDistantHandoff=false; }
		return;
	}
	const auto List=Candidates(R);
	const auto* Selected=List.FindByPredicate([this](const auto* P){ return P->GetRoomData().PlayerKey==SpectatedKey; });
	if (!Selected && !List.IsEmpty())
	{
		Selected=&List[0];
		if (bBlendingFromRecall && bHasSpectatorFocus)
		{
			for (const auto& Candidate:List)
			{
				if (FVector::DistSquared2D(Candidate->GetPawn()->GetActorLocation(),LastSpectatorFocus)
					< FVector::DistSquared2D((*Selected)->GetPawn()->GetActorLocation(),LastSpectatorFocus)) { Selected=&Candidate; }
			}
		}
	}
	if (Selected)
	{ LastSpectatorFocus=(*Selected)->GetPawn()->GetActorLocation(); bHasSpectatorFocus=true;
		SpectatedKey=(*Selected)->GetRoomData().PlayerKey; SpectatedNumber=(*Selected)->GetRoomData().Number; }
	else { SpectatedKey.Invalidate(); SpectatedNumber=0; }
	const auto& Rules=R->GetData().Match.Rules;
	const FRotator Rotation(Rules.SpectatorPitch,0,0);
	const FVector Location=(bHasSpectatorFocus?LastSpectatorFocus:GetFocalLocation())-Rotation.Vector()*Rules.SpectatorDistance;
	if (!EnsureRoundCamera(Location,Rotation,Rules.SpectatorFOV)) { return; }
	if (bBlendingFromRecall)
	{
		const float Duration=S->GetRecallStyle()?FMath::Clamp(S->GetRecallStyle()->CameraBlendSeconds,.1f,1.f):.32f;
		const float Alpha=FMath::SmoothStep(0.f,1.f,float((Now-RecallEnd)/Duration));
		if (!bDistantHandoff && FVector::DistSquared2D(HandoffEye,Location)>FMath::Square(Rules.SpectatorDistance*1.4f)) { bDistantHandoff=true; }
		const float Travel=bDistantHandoff?(Alpha>=.5f?1.f:0.f):Alpha;
		if (bDistantHandoff && PlayerCameraManager) { PlayerCameraManager->SetManualCameraFade(1.f-FMath::Abs(2.f*Alpha-1.f),FLinearColor::Black,false); }
		RoundSpectatorCamera->SetActorLocationAndRotation(FMath::Lerp(HandoffEye,Location,Travel),FQuat::Slerp(DrivingViewRotation.Quaternion(),Rotation.Quaternion(),Travel));
		RoundSpectatorCamera->GetCameraComponent()->SetFieldOfView(FMath::Lerp(DrivingFOV,Rules.SpectatorFOV,Travel));
		if (Alpha<1.f) { return; }
		if (bDistantHandoff && PlayerCameraManager) { PlayerCameraManager->StopCameraFade(); }
		bBlendingFromRecall=false; bDistantHandoff=false;
	}
	RoundSpectatorCamera->SetActorLocationAndRotation(FMath::VInterpTo(RoundSpectatorCamera->GetActorLocation(),Location,Dt,8),Rotation);
	RoundSpectatorCamera->GetCameraComponent()->SetFieldOfView(Rules.SpectatorFOV);
}
void AHALPlayerController::ClearRoundSpectator()
{
	if (bDistantHandoff && PlayerCameraManager) { PlayerCameraManager->StopCameraFade(); }
	bBlendingFromRecall=false; bDistantHandoff=false; bHasDrivingView=false;
	RecallStart=-1.; RecallEnd=-1.; RecallRound=INDEX_NONE; FinishCameraRound=INDEX_NONE; RecallDrift=FVector::ZeroVector;
	if (RoundSpectatorCamera) { RoundSpectatorCamera->Destroy(); RoundSpectatorCamera=nullptr; }
	bAutoManageActiveCameraTarget=true; SpectatedKey.Invalidate(); SpectatedNumber=0;
}
