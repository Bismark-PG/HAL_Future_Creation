#include "HALStageSparkFountain.h"
#include "HALMatchAudio.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"

AHALStageSparkFountain::AHALStageSparkFountain()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	Jet = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("SparkJet"));
	SetRootComponent(Jet);
	Jet->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Jet->SetGenerateOverlapEvents(false);
	Jet->SetCastShadow(false);
}

void AHALStageSparkFountain::Celebrate(UWorld* World,double ServerStart,bool bFever)
{
	if (!World || World->GetNetMode()==NM_DedicatedServer || ServerStart < 0) { return; }
	const double Now = UHALMatchAudio::Clock(World);
	for (TActorIterator<AHALStageSparkFountain> It(World); It; ++It)
	{
		auto* Point=*It;
		const double StartAt=ServerStart+(bFever ? Point->Pair*.42 : 0.);
		if (Now-StartAt > Point->JetSeconds+1.25 || (Point->Start==StartAt && bFever==Point->bFeverShow)) { continue; }
		Point->Start=StartAt;
		Point->bFeverShow=bFever;
		Point->bLaunched=false;
		Point->bCrackled=false;
		Point->Jet->SetMaterial(0,Point->SparkMaterial);
		Point->SetActorTickEnabled(true);
	}
}

void AHALStageSparkFountain::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Age=UHALMatchAudio::Clock(GetWorld())-Start;
	if (Age<0) { return; }
	if (!bLaunched)
	{
		bLaunched=true;
		if (Age<.45f) { HALSound::At(this,EHALMatchSound::FireworkLaunch,GetActorLocation(),bFeverShow ? .92f : .72f); }
	}
	if (!bCrackled && Age>=.23f)
	{
		bCrackled=true;
		if (Age<JetSeconds) { HALSound::At(this,EHALMatchSound::FireworkCrackle,GetActorLocation(),bFeverShow ? .85f : .65f); }
	}
	DrawJet(Age);
	if (Age>JetSeconds+1.25f) { SetActorTickEnabled(false); }
}

void AHALStageSparkFountain::DrawJet(float Age)
{
	UE::Geometry::FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	auto* Colors=Mesh.Attributes()->PrimaryColors();
	FRandomStream Pattern(PatternSeed+(bFeverShow ? 101 : 0));
	const FVector Axis=FRotator(Elevation,0,0).Vector();
	for (int32 I=0; I<220; ++I)
	{
		const float Born=Pattern.FRandRange(0,JetSeconds);
		const float End=Pattern.FRandRange(.42f,1.14f);
		const FVector Velocity=Axis*SparkSpeed*Pattern.FRandRange(.66f,1.08f)
			+FVector(0,Pattern.FRandRange(-105.f,105.f),Pattern.FRandRange(-115.f,115.f));
		const float Width=Pattern.FRandRange(1.8f,4.7f);
		const float Trail=Pattern.FRandRange(.016f,.045f);
		const float Gold=Pattern.FRandRange(.40f,.86f);
		const float T=Age-Born;
		if (T<0 || T>=End) { continue; }
		auto Position=[&](float Time) { return Velocity*Time+FVector(0,0,-470.f*Time*Time); };
		const FVector Head=Position(T), Tail=Position(FMath::Max(0.f,T-Trail));
		const FVector Side(0,Width,0);
		const float Fade=1.f-FMath::SmoothStep(.55f,1.f,T/End);
		const int32 A=Mesh.AppendVertex(Head+Side), B=Mesh.AppendVertex(Head-Side), C=Mesh.AppendVertex(Tail);
		const int32 Face=Mesh.AppendTriangle(A,B,C);
		const FVector4f Hot(1.f,Gold+.09f,.26f,Fade), Tip(1.f,.29f,.045f,Fade*.32f);
		const int32 CA=Colors->AppendElement(Hot), CB=Colors->AppendElement(Hot), CC=Colors->AppendElement(Tip);
		Colors->SetTriangle(Face,UE::Geometry::FIndex3i(CA,CB,CC));
	}
	Jet->SetMesh(MoveTemp(Mesh));
}
