#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALMatchBallLifecycle.h"
#include "../HALMeteorBall.h"
#include "../HALPolicePursuitAbility.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "PhysicsEngine/BodySetup.h"

namespace
{
	class FCheckOutgoingBodies final : public IAutomationLatentCommand
	{
		FAutomationTestBase& Test;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> Bodies;
		FVector Origin;
		double DriveRadius;
		double Start;
		double LargestRadius=0;
	public:
		FCheckOutgoingBodies(FAutomationTestBase& InTest,UWorld& World,const FVector& InOrigin,double InDriveRadius)
			: Test(InTest), Origin(InOrigin), DriveRadius(InDriveRadius), Start(World.GetTimeSeconds())
		{
			// Launch a ball and a chassis across a panel joint or face at actual Chaos speeds.
			for(int32 I=0;I<4;++I)
			{
				const FVector D=FRotator(0,11.25*I+((I&1)?360./256:0.),0).Vector();
				auto* Actor=World.SpawnActor<AActor>();
				UPrimitiveComponent* Body;
				if(I&1) { auto* Box=NewObject<UBoxComponent>(Actor); Box->SetBoxExtent(FVector(110,65,42)); Body=Box; }
				else { auto* Sphere=NewObject<USphereComponent>(Actor); Sphere->InitSphereRadius(40); Body=Sphere; }
				Actor->AddInstanceComponent(Body); Actor->SetRootComponent(Body);
				Body->SetCollisionProfileName(TEXT("PhysicsActor")); Body->BodyInstance.bUseCCD=true;
				Body->SetWorldLocation(Origin+D*(DriveRadius-500.)+FVector(0,0,450.+600.*I));
				Body->SetEnableGravity(false); Body->SetSimulatePhysics(true); Body->RegisterComponent();
				Body->SetPhysicsLinearVelocity(D*9000.); Bodies.Add(Body);
			}
		}
		virtual bool Update() override
		{
			UWorld* World=nullptr;
			for(const auto& Weak:Bodies) if(auto* Body=Weak.Get())
			{
				World=Body->GetWorld();
				LargestRadius=FMath::Max(LargestRadius,FVector::Dist2D(Body->GetComponentLocation(),Origin));
			}
			if(World && World->GetTimeSeconds()-Start<.45) { return false; }
			Test.TestTrue(TEXT("Fast CCD bodies reach the side barrier and remain within the driving disc"),LargestRadius>DriveRadius-250. && LargestRadius<DriveRadius);
			for(const auto& Weak:Bodies) if(auto* Body=Weak.Get()) { Body->GetOwner()->Destroy(); }
			Test.AddInfo(FString::Printf(TEXT("Four 90 m/s outward launches, maximum radius %.1f cm"),LargestRadius));
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALMatchDeckTest,"HAL.GameSmoke.MatchDeck.BoundaryAndGroundWarnings",
	EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::EngineFilter)
bool FHALMatchDeckTest::RunTest(const FString&)
{
	UWorld* W=nullptr;
	for(const auto& C:GEngine->GetWorldContexts())
	{
		if(C.World() && C.World()->IsGameWorld() && C.World()->GetMapName().EndsWith(TEXT("MVPB_Match"))) { W=C.World(); break; }
	}
	if(!TestNotNull(TEXT("Launch in the saved MVPB_Match game world"),W)) { return false; }
	UStaticMeshComponent *Floor=nullptr, *Boundary=nullptr;
	UStaticMeshComponent* CenterSteel=nullptr;
	double DeckTop=-DBL_MAX;
	int32 TopMeshes=0;
	for(TActorIterator<AActor> It(W);It;++It)
	{
		const auto* A=*It; TInlineComponentArray<UStaticMeshComponent*> Meshes(A);
		for(auto* C:Meshes)
		{
			if(!C->GetStaticMesh()) { continue; }
			const FString Name=C->GetStaticMesh()->GetName();
			if(Name==TEXT("SM_ArenaDeck_FlatDriveSurface")) { Floor=C; }
			if(Name==TEXT("SM_ArenaDeck_UpperBoundary")) { Boundary=C; }
			if(Name==TEXT("SM_ArenaDeck_CenterSteel")) { CenterSteel=C; }
			if(C==CenterSteel || Name==TEXT("SM_ArenaDeck_InsetLamp"))
			{ DeckTop=FMath::Max(DeckTop,C->Bounds.GetBox().Max.Z); ++TopMeshes; }
		}
	}
	if(!TestNotNull(TEXT("Saved flat driving surface"),Floor) || !TestNotNull(TEXT("Saved perimeter actor"),Boundary)) { return false; }
	if(!TestNotNull(TEXT("Saved visible center steel"),CenterSteel)) { return false; }
	FVector Center=Floor->Bounds.Origin; Center.Z=Floor->Bounds.GetBox().Max.Z;
	const double DriveRadius=Floor->Bounds.BoxExtent.X;
	const FString Map=UWorld::RemovePIEPrefix(W->GetOutermost()->GetName());
	const auto* Arena=GetDefault<UHALMatchBallSettings>()->Arenas.FindByPredicate(
		[&Map](const FHALMatchBallArena& Entry) { return Entry.MatchMap.ToSoftObjectPath().GetLongPackageName()==Map; });
	if (!TestNotNull(TEXT("The match has ball boundary settings"),Arena)) { return false; }
	TestTrue(TEXT("Ball recovery follows the saved driving disc"),Center.Equals(Arena->FloorCenter,.1) && FMath::IsNearlyEqual(DriveRadius,double(Arena->PlayableRadius),.1));
	TestTrue(TEXT("Center steel sits flush with the driving surface"),FMath::IsNearlyEqual(CenterSteel->Bounds.GetBox().Max.Z,Center.Z,0.1));
	const auto* Police=LoadObject<UHALPolicePursuitConfig>(nullptr,TEXT("/Game/Data/Abilities/DA_Ability_Car06_PolicePursuit.DA_Ability_Car06_PolicePursuit"));
	const auto* Meteor=LoadObject<UHALMeteorBallDefinition>(nullptr,TEXT("/Game/Data/Balls/DA_Ball_Meteor.DA_Ball_Meteor"));
	if(!TestNotNull(TEXT("Police config"),Police)||!TestNotNull(TEXT("Meteor config"),Meteor)) { return false; }
	AddInfo(FString::Printf(TEXT("Deck relief %.2f cm, scan %.2f cm, meteor %.2f cm, sampled meshes %d"),
		DeckTop-Center.Z,Police->FX.GroundLift,Meteor->GroundWarningLift,TopMeshes));
	TestTrue(TEXT("Both ground warnings clear the highest deck panels and lamps"),TopMeshes>1 &&
		Center.Z+FMath::Min(Police->FX.GroundLift,Meteor->GroundWarningLift)>DeckTop+1.);
	TestTrue(TEXT("Boundary is invisible and allows the camera through"),!Boundary->IsVisible() && Boundary->GetCollisionResponseToChannel(ECC_Camera)==ECR_Ignore);
	const int32 Panels=Boundary->GetBodySetup()->AggGeom.BoxElems.Num();
	if(!TestTrue(TEXT("Closed ring has enough simple collision panels"),Panels>=64)) { return false; }
	FHitResult Hit;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(TestMatchBoundary));
	int32 Blocked=0;
	for(double Height:{350.,1400.,2800.}) for(int32 I=0;I<2*Panels;++I)
	{
		const FVector D=FRotator(0,I*180./Panels,0).Vector();
		const FVector Axis=Center+FVector(0,0,Height);
		const bool bChassis=(I&1)!=0;
		if(W->SweepSingleByChannel(Hit,Axis+D*(DriveRadius-500.),Axis+D*(DriveRadius+500.),D.ToOrientationQuat(),bChassis?ECC_Pawn:ECC_PhysicsBody,
			bChassis?FCollisionShape::MakeBox(FVector(110,65,42)):FCollisionShape::MakeSphere(40.f),Query)
			&& Hit.GetComponent()==Boundary) { ++Blocked; }
	}
	TestEqual(TEXT("Vehicle and ball sweeps block on every panel and joint at three heights"),Blocked,6*Panels);
	TestFalse(TEXT("Interior of the ring has no floor or ceiling"),Boundary->LineTraceComponent(Hit,Center-FVector(0,0,100),Center+FVector(0,0,4000),Query));
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCheckOutgoingBodies>(*this,*W,Center,DriveRadius));
	return true;
}
#endif
