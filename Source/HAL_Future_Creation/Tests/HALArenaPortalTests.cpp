#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "../HALArenaPortal.h"
#include "../BallControlComponent.h"
#include "../HALBatarang.h"
#include "../HALBatarangAbility.h"
#include "../HALBlackHoleBall.h"
#include "../HALElectricSphereGimmick.h"
#include "../HALElectricWallGimmick.h"
#include "../HALHomingBall.h"
#include "../HALMatchGameState.h"
#include "../HALMeteorBall.h"
#include "../HALPlayerController.h"
#include "../HALTimedBombBall.h"
#include "../HALTornado.h"
#include "../HALTornadoAbility.h"
#include "../TestVehiclePawn.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "UnrealClient.h"

namespace
{
	UClass* const* PortalBallTypes()
	{
		static UClass* Types[] = {LoadClass<ABasicBallActor>(nullptr,TEXT("/Game/Blueprints/Balls/BP_BasicBall.BP_BasicBall_C")),AHALExplosiveBall::StaticClass(),AHALBlackHoleBall::StaticClass(),
			AHALMeteorBall::StaticClass(),AHALTimedBombBall::StaticClass(),AHALHomingBall::StaticClass()};
		return Types;
	}
	void StageBody(AActor& Actor, const FVector& Location, FRotator Rotation, FVector Velocity=FVector::ZeroVector)
	{
		auto* Body = CastChecked<UPrimitiveComponent>(Actor.GetRootComponent());
		Body->SetWorldLocationAndRotation(Location,Rotation,false,nullptr,ETeleportType::TeleportPhysics);
		Body->SetPhysicsLinearVelocity(Velocity);
		Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
	}
	const TArray<float>& ArtData(AHALArenaPortal& Gate, const TCHAR* Part)
	{
		return CastChecked<UStaticMeshComponent>(Gate.GetDefaultSubobjectByName(FName(Part)))->GetCustomPrimitiveData().Data;
	}
	FVector LatestPulse(AHALArenaPortal& Gate)
	{
		const auto& Data = ArtData(Gate, TEXT("HoneycombMembrane"));
		FVector Latest(-100., 0., 0.);
		for (int32 I = 0; I < 16 && I+2 < Data.Num(); I += 4)
			if (Data[I] > Latest.X) { Latest = FVector(Data[I], Data[I+1], Data[I+2]); }
		return Latest;
	}
	bool PairedPulse(AHALArenaPortal& A, AHALArenaPortal& B, double Since)
	{
		const FVector P = LatestPulse(A), Q = LatestPulse(B);
		return P.X >= Since && P.X == Q.X
			&& FMath::IsNearlyEqual(P.Y*A.OpeningRadius, Q.Y*B.OpeningRadius, .25)
			&& FMath::IsNearlyEqual(P.Z*A.OpeningRadius+A.AxisHeight, Q.Z*B.OpeningRadius+B.AxisHeight, .25);
	}
	class FPortalFredRun : public IAutomationLatentCommand
	{
	public:
		explicit FPortalFredRun(FAutomationTestBase& In, bool bArtOnly=false) : Test(In), bPresentationOnly(bArtOnly) {}
		virtual bool Update() override;
	private:
		FAutomationTestBase& Test;
		const bool bPresentationOnly;
		double Deadline = FPlatformTime::Seconds()+110., Since = -1., Observed = -1.;
		int32 Stage = 0;
		int32 TravellerRoute = 0;
		TWeakObjectPtr<AActor> Probe;
		TWeakObjectPtr<ATestVehiclePawn> Car;
		TWeakObjectPtr<ABasicBallActor> Cargo;
		TOptional<FTransform> RemoteTravellerStart;
		uint32 Sequence = 0;
		bool Driven = false, Started = false, SeenPairedPulse = false;
		int32 PhotoGate = 0, PhotoStep = 0;
		double BeforeBlock = -100.;
		TSet<UClass*> SeenTypes;
		bool SeenCar = false, SeenWind = false, SeenDart = false, SeenOwnedCar = false;
	};
	bool FPortalFredRun::Update()
	{
		if (FPlatformTime::Seconds()>Deadline)
		{
			Test.AddError(FString::Printf(TEXT("Fred portal timeout stage=%d route=%d driven=%d actor=%s xyz=%s chassis=%s held=%s, observed types=%d car=%d wind=%d dart=%d"),
				Stage,TravellerRoute,Driven,*GetNameSafe(Probe.Get()),Probe.IsValid()?*Probe->GetActorLocation().ToCompactString():TEXT("-"),
				Car.IsValid()?*Car->GetActorLocation().ToCompactString():TEXT("-"),*GetNameSafe(Cargo.IsValid()?Cargo->GetControlledBy():nullptr),SeenTypes.Num(),SeenCar,SeenWind,SeenDart));
			return true;
		}
		UWorld* W=nullptr;
		for (const auto& C : GEngine->GetWorldContexts())
			if (C.World() && C.World()->IsGameWorld() && C.World()->GetMapName().EndsWith(TEXT("Fred_TestScene"))) { W=C.World(); break; }
		if (!W) { return false; }
		AHALArenaPortal* A=nullptr; int32 Count=0;
		for (TActorIterator<AHALArenaPortal> It(W);It;++It) { ++Count; if (It->GetActorLocation().Y>0.) { A=*It; } }
		if (!A || !A->OtherGate || A->OtherGate->OtherGate!=A || Count!=2) { Test.AddError(TEXT("Expected exactly one reciprocal pair in Fred")); return true; }
		auto* B=A->OtherGate.Get();
		const bool bTestTravellerRoutes = !bPresentationOnly && (Stage < 6 || (Stage >= 12 && Stage < 15));
		if (TravellerRoute >= 2) { Swap(A,B); }
		const bool bYellow = TravellerRoute % 2 == 1;
		const double ApproachSide = bYellow ? -1. : 1.;
		const FVector Entry=A->GetActorLocation(), Exit=B->GetActorLocation();
		const FVector N=A->GetActorForwardVector()*ApproachSide, Right=A->GetActorRightVector()*ApproachSide;
		const auto* DestinationMark = CastChecked<UStaticMeshComponent>(B->GetDefaultSubobjectByName(TEXT("FloorMark")));
		const FVector OutArrow = DestinationMark->GetForwardVector()*-ApproachSide;
		const FString Route = FString::Printf(TEXT("%s %s"),TravellerRoute < 2 ? TEXT("A->B") : TEXT("B->A"),bYellow ? TEXT("yellow") : TEXT("blue"));
		const FRotator Forward=(-N).Rotation(); const double Now=W->GetTimeSeconds();
		if (Since>=0. && Now-Since>9.) { Deadline=0.; return false; }
		if (W->IsNetMode(NM_Client))
		{
			SeenPairedPulse |= PairedPulse(*A, *B, FMath::Max(0., Now-.55));
			if (bPresentationOnly)
			{
				if (SeenPairedPulse && LatestPulse(*A).Z*A->OpeningRadius+A->AxisHeight>190.)
				{
					Test.AddInfo(TEXT("Client observed the airborne return on both films at the same local time."));
					return true;
				}
				return false;
			}
			if (const auto* Local=W->GetFirstPlayerController())
				if (const APawn* Pawn=Local->GetPawn())
				{
					const FVector Offset = Pawn->GetActorLocation()-Exit;
					SeenOwnedCar |= Offset.Size2D()<480. && (Offset|B->GetActorForwardVector())<0.
						&& (Pawn->GetActorForwardVector()|B->GetActorForwardVector())<-.85;
				}
			for (TActorIterator<ABasicBallActor> It(W);It;++It)
				if (FVector::Dist2D(It->GetActorLocation(),Exit)<850.)
				{
					for(int32 K=1;K<6;++K) if(It->IsA(PortalBallTypes()[K])) { SeenTypes.Add(PortalBallTypes()[K]); }
					SeenCar |= It->GetBallState()==EBasicBallState::Controlled && IsValid(It->GetControlledBy())
						&& It->GetControlledBy()->GetClass()->GetName().Contains(TEXT("Car_04"))
						&& FVector::Dist2D(It->GetControlledBy()->GetActorLocation(),Exit)<850.;
				}
			for(TActorIterator<AHALTornado> It(W);It;++It) { SeenWind |= It->GetState().PortalSequence>0 && FVector::Dist2D(It->GetActorLocation(),Exit)<900.; }
			for(TActorIterator<AHALBatarang> It(W);It;++It) { SeenDart |= It->GetState().WakeStartFraction>0.; }
			bool SeenReturn = false;
			if (SeenDart)
				for(TActorIterator<ABasicBallActor> It(W);It;++It)
					if (It->IsA(PortalBallTypes()[0]) && FVector::Dist2D(It->GetActorLocation(),Entry)<700.
						&& (It->GetPhysicsRoot()->GetPhysicsLinearVelocity()|N)>700.) { SeenReturn=true; break; }
			if (SeenTypes.Num()==5 && SeenCar && SeenWind && SeenDart && SeenOwnedCar && SeenReturn && SeenPairedPulse)
			{
				Test.AddInfo(TEXT("Client received both membrane pulses in one frame at matching gate-local contact positions."));
				Test.AddInfo(TEXT("Client observed five special ball types, Car04 with cargo, wind and dart, its own car at B and the main ball returning to A."));
				return true;
			}
			return false;
		}
		auto* PC=W->GetFirstPlayerController();
		auto* Driver=PC?Cast<ATestVehiclePawn>(PC->GetPawn()):nullptr;
		auto* GS=W->GetGameState<AHALMatchGameState>();
		if(!Driver || !GS) { return false; }
		if(!Started && W->IsNetMode(NM_ListenServer))
		{
			if(GS->PlayerArray.Num()<2) { return false; }
			if (GS->GetMatchPhase()==EHALMatchPhase::WaitingForPlayers)
				if(auto* Host=Cast<AHALPlayerController>(PC)) { Host->HALStartMatch(); }
		}
		if(!Started && GS->GetMatchPhase()!=EHALMatchPhase::Playing) { return false; }
		if (!Started)
		{
			for (auto* Gate : {A,B})
			{
				const FVector Center=Gate->GetActorLocation()+FVector::UpVector*Gate->AxisHeight;
				const auto* Mark = CastChecked<UStaticMeshComponent>(Gate->GetDefaultSubobjectByName(TEXT("FloorMark")));
				const auto* ExitMark = CastChecked<UStaticMeshComponent>(Gate->OtherGate->GetDefaultSubobjectByName(TEXT("FloorMark")));
				for (float ArrowSign : {-1.f,1.f})
				{
					const FVector In = Mark->GetForwardVector()*ArrowSign, Out = ExitMark->GetForwardVector()*ArrowSign;
					FHALPortalCrossing Pass;
					Test.TestTrue(ArrowSign>0.f ? TEXT("Entering in the orange arrow's direction exits along orange") : TEXT("Entering in the blue arrow's direction exits along blue"),
						Gate->CrossSegment(Center-In*30.,Center+In*30.,0.f,Pass) && Pass.EntrySide==-ArrowSign
						&& (Pass.Map.TransformVectorNoScale(In)|Out)>.999
						&& ((Pass.Map.TransformPosition(Pass.Intersection)-ExitMark->GetComponentLocation())|Out)>0.);
				}
			}
			Test.TestTrue(TEXT("Both placed gates have a configured membrane"), A->MembraneMaterial && B->MembraneMaterial);
			Started=true;
		}
		FActorSpawnParameters Spawn;
		Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Spawn.Owner=Driver;
		auto Next = [&]()
		{
			if(Probe.IsValid()) { Probe->Destroy(); }
			if(Cargo.IsValid()) { Cargo->Destroy(); }
			if(Car.IsValid()) { Car->Destroy(); }
			Probe.Reset(); Cargo.Reset(); Car.Reset();
			Driven=false; Since=Observed=-1.;
			if (bTestTravellerRoutes && ++TravellerRoute < 4) { return; }
			TravellerRoute=0; ++Stage;
			if (bPresentationOnly && Stage==1) { Stage=11; }   // Blocked approach and an off-centre pass.
			if (bPresentationOnly && Stage==12) { Stage=17; }  // Reverse entry, then the render captures.
		};
		auto Passed = [&](const FString& What)
		{
			if (Observed<0.) { Observed=Now; Test.AddInfo(What); UE_LOG(LogTemp,Display,TEXT("Portal test: %s"),*What); }
			// Allow at least one replication update plus the simulated network delay before removing the actor.
			if (Now-Observed>.50) { Next(); }
		};
		if (Stage<6)
		{
			if (Since<0.)
			{
				auto* Ball=W->SpawnActor<ABasicBallActor>(PortalBallTypes()[Stage],Entry+N*135.+FVector(0,0,130),Forward,Spawn);
				if(!Test.TestNotNull(TEXT("Spawn ball"),Ball)) { return true; }
				Ball->GetPhysicsRoot()->SetPhysicsLinearVelocity(-N*1500.);
				Sequence=Ball->GetBallStateSequence(); Probe=Ball; Since=Now;
			}
			else if (Observed>=0. || (Probe.IsValid() && FVector::Dist2D(Probe->GetActorLocation(),Exit)<350.))
			{
				if(Observed<0.)
				{
					auto* Ball=CastChecked<ABasicBallActor>(Probe.Get());
					Test.TestEqual(TEXT("Transport preserves ball state sequence"),Ball->GetBallStateSequence(),Sequence);
					Test.TestTrue(TEXT("Successful passage lights both films together at the crossing"),PairedPulse(*A,*B,Since));
					Test.TestTrue(TEXT("Ball leaves on the matching arrow side and heading: ") + Route,
						((Ball->GetActorLocation()-Exit)|OutArrow)>0. && (Ball->GetPhysicsRoot()->GetPhysicsLinearVelocity().GetSafeNormal2D()|OutArrow)>.80);
				}
				Passed(FString::Printf(TEXT("Physics crossed: %s %s"),*PortalBallTypes()[Stage]->GetName(),*Route));
			}
			return false;
		}
		if (Stage<11)
		{
			// Fred uses the 400 cm kit. Its roof clearance and a 115 cm held ball together
			// exclude the truck's 45-degree footprint. Keep the 45-degree pilot case for the 560 cm kit.
			const float CarryAngle = FMath::Min(A->OpeningRadius,B->OpeningRadius) >= 560.f ? 45.f : 30.f;
			const float Angles[] = {0.f,45.f,-45.f,CarryAngle,-CarryAngle};
			const bool WithBall=Stage>=9;
			const float Yaw=Angles[Stage-6];
			if(Since<0.)
			{
				const TCHAR* Kind=WithBall?TEXT("04"):TEXT("05");
				const FString Path=FString::Printf(TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_%s.BP_VehiclePawn_Car_%s_C"),Kind,Kind);
				auto* Class=LoadClass<ATestVehiclePawn>(nullptr,*Path);
				Car=W->SpawnActor<ATestVehiclePawn>(Class,Entry+N*470.+FVector(0,0,105),Forward+FRotator(0,Yaw,0),Spawn);
				if(!Test.TestNotNull(TEXT("Production car for clearance"),Car.Get())) { return true; }
				if(WithBall)
				{
					FTransform Target; Car->FindComponentByClass<UBallControlComponent>()->GetControlTargetWorldTransform(Target);
					// Drive diagonally through the opening, centred on the combined truck/ball width.
					const FVector Heading = Car->GetActorForwardVector();
					auto* Body = CastChecked<UPrimitiveComponent>(Car->GetRootComponent());
					const FQuat LocalRotation = A->GetActorQuat().Inverse()*Body->GetComponentQuat();
					const FBox Box = Body->CalcBounds(FTransform(LocalRotation,FVector::ZeroVector,Body->GetComponentScale())).GetBox();
					const double SlotY = (Target.GetLocation()-Car->GetActorLocation()) | Right;
					const double BallRadius = PortalBallTypes()[0]->GetDefaultObject<ABasicBallActor>()->GetPhysicsRoot()->GetScaledSphereRadius();
					const double Middle = .5*(FMath::Min(Box.Min.Y,SlotY-BallRadius)+FMath::Max(Box.Max.Y,SlotY+BallRadius));
					const double DriftToPlane = 470.*(Heading|Right) / -(Heading|N);
					const FVector Offset = -Right*(Middle+DriftToPlane);
					StageBody(*Car, Car->GetActorLocation()+Offset, Car->GetActorRotation());
					Target.AddToTranslation(Offset);
					Cargo=W->SpawnActor<ABasicBallActor>(LoadClass<ABasicBallActor>(nullptr,TEXT("/Game/Blueprints/Balls/BP_BasicBall.BP_BasicBall_C")),Target.GetLocation(),Forward,Spawn);
				}
				Since=Now;
			}
			if(!Car.IsValid()) { return false; }
			if(!Driven && Now-Since>.45 && (!WithBall || (Cargo.IsValid() && Cargo->GetControlledBy()==Car.Get())))
			{
				Driven=true;
				if(WithBall) { Sequence=Cargo->GetBallStateSequence(); }
				const FVector V=(WithBall ? Car->GetActorForwardVector() : -N)*2350.;
				CastChecked<UPrimitiveComponent>(Car->GetRootComponent())->SetPhysicsLinearVelocity(V);
				if(Cargo.IsValid()) { Cargo->GetPhysicsRoot()->SetPhysicsLinearVelocity(V); }
			}
			if(Observed>=0. || (Driven && FVector::Dist2D(Car->GetActorLocation(),Exit)<480.))
			{
				if (Observed<0.)
				{
					const FVector ExpectedNose=(-B->GetActorForwardVector()).RotateAngleAxis(Yaw,FVector::UpVector);
					Test.TestTrue(TEXT("The car preserves its chassis heading relative to the destination's blue arrow"),
						(Car->GetActorForwardVector()|ExpectedNose)>.95 && (Car->GetVelocity()|B->GetActorForwardVector())<0.);
				}
				if(WithBall && Observed<0.)
				{
					Test.TestTrue(TEXT("Car04 and ball cross together"),Cargo.IsValid() && Cargo->GetControlledBy()==Car.Get()
						&& Cargo->GetBallStateSequence()==Sequence && FVector::Dist2D(Cargo->GetActorLocation(),Exit)<800.);
				}
				Passed(FString::Printf(TEXT("Chassis clearance: %s entry yaw %.0f"),*Car->GetClass()->GetName(),Yaw));
			}
			return false;
		}
		if (Stage==11)
		{
			if(Since<0.)
			{
				auto* Cls=LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_VehiclePawn_Car_04.BP_VehiclePawn_Car_04_C"));
				Car=W->SpawnActor<ATestVehiclePawn>(Cls,Exit+FVector(0,0,110),B->GetActorRotation(),Spawn);
				Probe=W->SpawnActor<ABasicBallActor>(AHALExplosiveBall::StaticClass(),Entry+N*95.+FVector(0,0,110),Forward,Spawn);
				if (!Car.IsValid() || !Probe.IsValid()) { Test.AddError(TEXT("Could not stage the occupied exit")); return true; }
				auto* Sphere = CastChecked<ABasicBallActor>(Probe.Get())->GetPhysicsRoot();
				const auto* Chassis = CastChecked<UPrimitiveComponent>(Car->GetRootComponent());
				const double HalfWidth = Chassis->CalcBounds(FTransform(FQuat::Identity,FVector::ZeroVector,Chassis->GetComponentScale())).BoxExtent.Y;
				// The truck's near side blocks the centre ray but leaves room opposite it for the production sphere.
				const double ParkOffset = HalfWidth + .35 * Sphere->GetScaledSphereRadius();
				StageBody(*Car,Car->GetActorLocation()-B->GetActorRightVector()*ParkOffset,B->GetActorRotation());
				Sphere->SetPhysicsLinearVelocity(-N*1600.);
				BeforeBlock=LatestPulse(*B).X;
				Since=Now;
			}
			else if(!Driven && Now-Since>.33)
			{
				if(!Probe.IsValid()) { Test.AddError(TEXT("Blocked Free ball disappeared")); return true; }
				Test.TestTrue(TEXT("Parked vehicle physically blocks this exit lane"),FVector::Dist2D(Probe->GetActorLocation(),Entry)<125.);
				const auto& Warning=ArtData(*A,TEXT("FloorMark"));
				Test.TestTrue(TEXT("Blocked attempt marks only the approached face; neither film pulses"),
					Warning.Num()>=3 && Warning[1]>=Since && Warning[2]==1.f && LatestPulse(*A).X==BeforeBlock && LatestPulse(*B).X==BeforeBlock);
				const double Radius = CastChecked<ABasicBallActor>(Probe.Get())->GetPhysicsRoot()->GetScaledSphereRadius();
				const double OpenLane = .8 * (FMath::Min(A->OpeningRadius, B->OpeningRadius) - Radius);
				StageBody(*Probe,Entry+Right*OpenLane+N*120.+FVector(0,0,125),Forward,-N*1500.);
				Driven=true;
			}
			else if(Driven && Probe.IsValid() && (Observed>=0. || FVector::Dist2D(Probe->GetActorLocation(),Exit)<550.))
			{ Passed(TEXT("The same ball passed through the gap beside the parked car.")); }
			return false;
		}
		if (Stage<15)
		{
			if(Since<0.)
			{
				const bool MissileCase=Stage==12;
				// Launch the dart on the centerline so its curved outbound leg enters the 400 cm bore.
				const FVector Approach=Stage==13 ? N*720.-Right*100. : N*490.;
				StageBody(*Driver,Entry+Approach+FVector(0,0,100),Forward);
				if (MissileCase)
				{
					auto* Cls=LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_SkillTestDummy.BP_SkillTestDummy_C"));
					Car=W->SpawnActor<ATestVehiclePawn>(Cls,Entry-N*440.+FVector(0,0,100),Forward,Spawn);
				}
				Since=Now; return false;
			}
			if (!Driven && Now-Since>.38)
			{
				if (Stage==12)
				{
					// Fred's generator sometimes electrifies the exit. A missile detonates there immediately.
					// Launch in a clear interval so we can observe it still flying after dropping the lock.
					for (TActorIterator<AHALElectricSphereGimmick> It(W); It; ++It)
					{
						if (auto* Field=It->GetEnergizedSurface())
						{
							FVector Closest;
							const float Distance=Field->GetClosestPointOnCollision(Exit+FVector(0,0,175),Closest);
							if (Distance>=0.f && Distance<150.f) { Since=Now; return false; }
						}
					}
				}
				Driven=true;
				if(Stage==12)
				{
					auto* Missile=W->SpawnActor<AHALHomingBall>(Entry+N*115.+FVector(0,0,175),Forward,Spawn);
					Probe=Missile;
					if (Car.IsValid() && Missile)
					{
						// A valid lock must be far enough past the plane that the sphere clears the entrance before contact.
						const auto* Chassis = CastChecked<UPrimitiveComponent>(Car->GetRootComponent());
						const double HalfLength = Chassis->CalcBounds(FTransform(FQuat::Identity,FVector::ZeroVector,Chassis->GetComponentScale())).BoxExtent.X;
						FVector Target = Entry - N * (HalfLength + 1.5 * Missile->GetPhysicsRoot()->GetScaledSphereRadius());
						Target.Z = Car->GetActorLocation().Z;
						StageBody(*Car,Target,Forward);
					}
					if(!Test.TestTrue(TEXT("Live missile launch acquired the opponent beyond the entrance"),Car.IsValid() && Missile && Missile->BeginControl(Driver)
						&& Missile->LaunchFromControl(Driver,Driver,-N*1800.) && Missile->GetLockedVehicle()==Car.Get())) { return true; }
					Sequence=Missile->GetBallStateSequence();
				}
				if(Stage==13)
				{
					auto* Wind=W->SpawnActor<AHALTornado>(Entry,Forward,Spawn); Probe=Wind;
					auto* Config=LoadObject<UHALTornadoConfig>(nullptr,TEXT("/Game/Data/Abilities/DA_Ability_Car05_Tornado.DA_Ability_Car05_Tornado"));
					if(!Test.TestTrue(TEXT("Start production tornado"),Wind && Config && Wind->Start(*Config,Entry+N*100.))) { return true; }
				}
				if(Stage==14)
				{
					auto* Dart=W->SpawnActor<AHALBatarang>(Entry,Forward,Spawn); Probe=Dart;
					auto* Config=LoadObject<UHALBatarangConfig>(nullptr,TEXT("/Game/Data/Abilities/DA_Ability_Car12_Batarang.DA_Ability_Car12_Batarang"));
					if(!Test.TestTrue(TEXT("Start production dart"),Dart && Config && Dart->Start(*Config,1))) { return true; }
				}
			}
			bool Crossed=false;
			if(auto* Missile=Cast<AHALHomingBall>(Probe.Get()))
				Crossed=Missile->GetBallState()==EBasicBallState::Launched && Missile->GetBallStateSequence()==Sequence
					&& !Missile->GetLockedVehicle() && FVector::Dist2D(Missile->GetActorLocation(),Exit)<500.;
			if(auto* Wind=Cast<AHALTornado>(Probe.Get()))
				Crossed=Wind->GetState().PortalSequence==1 && !Wind->GetState().bStopped && FVector::Dist2D(Wind->GetActorLocation(),Exit)<500.;
			if(auto* Dart=Cast<AHALBatarang>(Probe.Get()))
				Crossed=Dart->GetState().WakeStartFraction>0. && FVector::Dist2D(Dart->FlightPoint(Dart->GetState().WakeStartFraction),Exit)<600.;
			if(Observed>=0. || Crossed)
			{
				const TCHAR* Names[] = {TEXT("homing missile"),TEXT("tornado eye"),TEXT("batarang")};
				if (Observed<0.)
				{
					Test.TestTrue(TEXT("Independent flight lights both portal films"),PairedPulse(*A,*B,Since));
					FVector Point=Probe->GetActorLocation(), Travel=Probe->GetVelocity();
					if (auto* Wind=Cast<AHALTornado>(Probe.Get())) { Travel=Wind->GetState().Direction; }
					if (auto* Dart=Cast<AHALBatarang>(Probe.Get()))
					{
						const float Crossing=Dart->GetState().WakeStartFraction;
						Point=Dart->FlightPoint(Crossing);
						Travel=Dart->FlightPoint(Crossing+.001f)-Point;
					}
					Test.TestTrue(FString::Printf(TEXT("%s exits on the matching arrow side and heading: %s"),Names[Stage-12],*Route),
						((Point-Exit)|OutArrow)>0. && (Travel.GetSafeNormal2D()|OutArrow)>0.);
				}
				Passed(FString::Printf(TEXT("Live skill crossed: %s %s"),Names[Stage-12],*Route));
			}
			return false;
		}
		if (Stage==15)
		{
			auto* Traveller=Driver;
			if (W->IsNetMode(NM_ListenServer))
				for (auto It=W->GetPlayerControllerIterator();It;++It)
					if (auto* Peer=It->Get(); Peer && !Peer->IsLocalController()) { Traveller=Cast<ATestVehiclePawn>(Peer->GetPawn()); break; }
			if (!Traveller) { return false; }
			if (Since<0.)
			{
				if (Traveller!=Driver) { RemoteTravellerStart=Traveller->GetActorTransform(); }
				StageBody(*Traveller,Entry+N*350.+FVector(0,0,110),Forward);
				const FVector Middle=FMath::Lerp(Entry,Exit,.67);
				auto* Wall=W->SpawnActor<AHALElectricWallGimmick>(Middle,FRotator::ZeroRotator,Spawn);
				Probe=Wall;
				FHitResult Sentinel;
				const FVector Lift(0,0,90);
				if (!Test.TestTrue(TEXT("The disjoint portal mouths straddle a live electric curtain"),Wall && Wall->GetEnergizedSurface()
					&& Wall->GetEnergizedSurface()->LineTraceComponent(Sentinel,Entry+Lift,Exit+Lift,FCollisionQueryParams::DefaultQueryParam))) { return true; }
				Since=Now;
			}
			if (!Driven && Now-Since>.5)
			{
				Sequence=CastChecked<AHALElectricWallGimmick>(Probe.Get())->GetAcceptedContactCount();
				CastChecked<UPrimitiveComponent>(Traveller->GetRootComponent())->SetPhysicsLinearVelocity(-N*2200.);
				Driven=true;
			}
			if (Observed>=0. || (Driven && FVector::Dist2D(Traveller->GetActorLocation(),Exit)<480.))
			{
				if (Observed>=0. && Now-Observed>.50)
				{
					Test.TestEqual(TEXT("Crossing did not touch the electricity between A and B"),CastChecked<AHALElectricWallGimmick>(Probe.Get())->GetAcceptedContactCount(),Sequence);
					// The next case sends a different car through this mouth. Clear the previous client's test car.
					if (RemoteTravellerStart.IsSet() && Traveller!=Driver)
					{
						StageBody(*Traveller,RemoteTravellerStart->GetLocation(),RemoteTravellerStart->Rotator());
						Traveller->ForceNetUpdate();
						RemoteTravellerStart.Reset();
					}
				}
				Passed(TEXT("Possessed player car traversed A to B."));
			}
			return false;
		}
		if (Stage==16)
		{
			if (Since<0.)
			{
				StageBody(*Driver,Entry+N*800.+Right*200.+FVector(0,0,100),Right.Rotation());
				auto* Cls=LoadClass<ATestVehiclePawn>(nullptr,TEXT("/Game/Blueprints/Vehicles/BP_SkillTestDummy.BP_SkillTestDummy_C"));
				Car=W->SpawnActor<ATestVehiclePawn>(Cls,Entry+N*240.+FVector(0,0,100),Forward,Spawn);
				Since=Now;
			}
			if (!Driven && Now-Since>.5)
			{
				auto* Missile=W->SpawnActor<AHALHomingBall>(Entry+N*800.+Right*540.+FVector(0,0,155),Right.Rotation(),Spawn);
				Probe=Missile;
				if (!Test.TestTrue(TEXT("Launched missile locked the car about to enter"),Car.IsValid() && Missile && Missile->BeginControl(Driver)
					&& Missile->LaunchFromControl(Driver,Driver,Right*1800.) && Missile->GetLockedVehicle()==Car.Get())) { return true; }
				Sequence=Missile->GetBallStateSequence();
				CastChecked<UPrimitiveComponent>(Car->GetRootComponent())->SetPhysicsLinearVelocity(-N*2400.);
				Driven=true;
			}
			if (Observed>=0. || (Driven && Car.IsValid() && FVector::Dist2D(Car->GetActorLocation(),Exit)<430.))
			{
				if (Observed<0.)
				{
					auto* Missile=Cast<AHALHomingBall>(Probe.Get());
					Test.TestTrue(TEXT("Crossing target drops lock while the missile remains on its original leg"),Missile && !Missile->GetLockedVehicle()
						&& Missile->GetBallStateSequence()==Sequence && ((Missile->GetActorLocation()-Entry)|N)>400.);
				}
				Passed(TEXT("Target crossing independently broke the live missile lock."));
			}
			return false;
		}
		if (Stage==17)
		{
			const FVector Back=B->GetActorForwardVector();
			if (Since<0.)
			{
				auto* Ball=W->SpawnActor<ABasicBallActor>(PortalBallTypes()[0],Exit-Back*120.+FVector(0,0,230),Back.Rotation(),Spawn);
				if (!Test.TestNotNull(TEXT("Main ball approaching B from behind"),Ball)) { return true; }
				// Identical ball above the arch: both experience the DA's angular drag for the same physics steps.
				Cargo=W->SpawnActor<ABasicBallActor>(PortalBallTypes()[0],Ball->GetActorLocation()+FVector(0,0,1250),Back.Rotation(),Spawn);
				if (!Test.TestNotNull(TEXT("Airborne spin control"),Cargo.Get())) { return true; }
				const FVector Velocity=Back*1800.+B->GetActorRightVector()*400.;
				for (auto* Sphere : {Ball,Cargo.Get()})
				{
					Sphere->GetPhysicsRoot()->SetPhysicsLinearVelocity(Velocity);
					Sphere->GetPhysicsRoot()->SetPhysicsAngularVelocityInRadians(FVector(0,0,8.));
				}
				Probe=Ball; Since=Now;
			}
			else if (Probe.IsValid() && (Observed>=0. || FVector::Dist2D(Probe->GetActorLocation(),Entry)<450.))
			{
				if (Observed<0.)
				{
					const auto* Body=CastChecked<ABasicBallActor>(Probe.Get())->GetPhysicsRoot();
					const FVector V=Body->GetPhysicsLinearVelocity();
					Test.TestTrue(TEXT("Oblique reverse entry keeps planar speed and lateral drift"),
						FMath::IsNearlyEqual(V.Size2D(),FMath::Sqrt(1800.*1800.+400.*400.),75.) && (V.GetSafeNormal2D()|(N*1800.+Right*400.).GetSafeNormal())>.99);
					const double AfterSpin=Body->GetPhysicsAngularVelocityInRadians().Z;
					const double ControlSpin=Cargo->GetPhysicsRoot()->GetPhysicsAngularVelocityInRadians().Z;
					Test.TestTrue(FString::Printf(TEXT("Reverse passage matches the freely spinning control: %.2f vs %.2f rad/s"),AfterSpin,ControlSpin),
						ControlSpin>1. && FMath::IsNearlyEqual(AfterSpin,ControlSpin,.10));
					Test.TestTrue(TEXT("The airborne ball retains its height"),Body->GetComponentLocation().Z>195.);
					Test.TestTrue(TEXT("Both films respond to a rear-face, off-centre return"),PairedPulse(*A,*B,Since));
				}
				Passed(TEXT("Main ball crossed B to A from the back with horizontal drift, spin and height."));
			}
			return false;
		}
		if (!FParse::Param(FCommandLine::Get(),TEXT("HALPortalPhoto")) || !FApp::CanEverRender() || PhotoGate>=2) { return true; }
		auto& Gate=PhotoGate==0 ? *A : *B;
		const FString Prefix=FPaths::ProjectSavedDir()/TEXT("PortalPilot")/(PhotoGate==0 ? TEXT("Honeycomb_A_") : TEXT("Honeycomb_B_"));
		if (PhotoStep==0)
		{
			const double R=Gate.OpeningRadius;
			const FVector Look=Gate.GetActorLocation()+FVector(0,0,R*.64);
			const float Side=PhotoGate==0 ? 1.f : -1.f;
			const FVector Eye=Look+((Gate.GetActorForwardVector()*2.7+Gate.GetActorRightVector()*1.30)*Side+FVector::UpVector*2.0)*R;
			auto* Camera=W->SpawnActor<ACameraActor>(Eye,(Look-Eye).Rotation(),Spawn);
			Camera->GetCameraComponent()->SetFieldOfView(63.f);
			PC->SetViewTarget(Camera);
			Probe=Camera; Since=Now; ++PhotoStep;
		}
		else if (PhotoStep==1 && Now-Since>.85)
		{
			FScreenshotRequest::RequestScreenshot(Prefix+TEXT("Idle.png"),false,false);
			Since=Now; ++PhotoStep;
		}
		else if (PhotoStep==2 && Now-Since>.2 && !FScreenshotRequest::IsScreenshotRequested())
		{
			Cargo=W->SpawnActor<ABasicBallActor>(PortalBallTypes()[0],Entry+N*130.+Right*(A->OpeningRadius*.22)+FVector(0,0,170),Forward,Spawn);
			if (!Test.TestNotNull(TEXT("Ball for the rendered crossing"),Cargo.Get())) { return true; }
			Cargo->GetPhysicsRoot()->SetPhysicsLinearVelocity(-N*1250.);
			Since=Now; ++PhotoStep;
		}
		else if (PhotoStep==3 && PairedPulse(*A,*B,Since) && Now-LatestPulse(Gate).X>.09)
		{
			FScreenshotRequest::RequestScreenshot(Prefix+TEXT("Transit.png"),false,false);
			Since=Now; ++PhotoStep;
		}
		else if (PhotoStep==4 && Now-Since>.3 && !FScreenshotRequest::IsScreenshotRequested())
		{
			PC->SetViewTarget(Driver); Probe->Destroy(); Cargo->Destroy(); Probe.Reset(); Cargo.Reset();
			++PhotoGate; PhotoStep=0;
		}
		return false;
	}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPortalFredTest,"HAL.Portal.Fred.PairedTransit",
	EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALPortalFredTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPortalFredRun>(*this));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPortalFilmTest,"HAL.Portal.Fred.HoneycombPresentation",
	EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALPortalFilmTest::RunTest(const FString&)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPortalFredRun>(*this,true));
	return true;
}
#endif
