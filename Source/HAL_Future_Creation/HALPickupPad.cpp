#include "HALPickupPad.h"
#include "HALGameFlowPermissions.h"
#include "HALMatchBallLifecycle.h"
#include "HALMatchGameState.h"
#include "HALPickupProjectionComponent.h"
#include "HALSpecialBall.h"
#include "BasicBallActor.h"
#include "TestVehiclePawn.h"
#include "Algo/RandomShuffle.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALPickupSupply, Log, All);

namespace
{
	constexpr float PickupRetrySeconds = .25f;
	/** Landing floor may sit this far from the arena's floor height, cm; stands, ramps and holes fall outside it. */
	constexpr double ArenaFloorTolerance = 60.;
	constexpr double FallbackFloorTolerance = 150.;
	/** Landing checks look down from this far above the floor, cm, however low the throw itself flies. */
	constexpr double LandingProbeHeight = 1800.;
	bool Between(float Value, float Low, float High) { return FMath::IsFinite(Value) && Value >= Low && Value <= High; }
}

bool UHALPickupSupplyDefinition::IsValid() const
{
	return Between(FirstDropSeconds, .1f, 600.f) && Between(DropInterval, .1f, 600.f) && Between(BlockedGrace, 0.f, 10.f)
		&& Between(FlightSeconds, .3f, 10.f) && Between(ArcHeight, 100.f, 20000.f) && Between(LaunchOutside, 0.f, 20000.f)
		&& Between(LaunchHeight, 0.f, 10000.f) && Between(LaunchSpread, 0.f, 80.f)
		&& CandidateCount >= 1 && CandidateCount <= 128 && Between(CrowdBias, 0.f, 1.f) && Between(CrowdRadius, 100.f, 20000.f)
		&& Between(MinVehicleDistance, 0.f, 5000.f) && Between(EdgeMargin, 0.f, 5000.f)
		&& Between(FallbackSearchRadius, 500.f, 20000.f) && Between(SpawnClearance, 3.f, 50.f);
}

AHALPickupPad::AHALPickupPad()
{
	PrimaryActorTick.bCanEverTick = false;
	auto* Anchor = CreateDefaultSubobject<USceneComponent>(TEXT("FloorAnchor"));
	Anchor->SetMobility(EComponentMobility::Static); SetRootComponent(Anchor);
	Surface = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PadSurface")); Surface->SetupAttachment(Anchor);
	Surface->SetMobility(EComponentMobility::Movable); Surface->SetCollisionProfileName(TEXT("NoCollision"));
	Surface->SetGenerateOverlapEvents(false); Surface->SetCanEverAffectNavigation(false); Surface->SetCastShadow(false);
	Preview = CreateDefaultSubobject<UHALPickupProjectionComponent>(TEXT("PadPreview")); Preview->SetupAttachment(Anchor);
	Preview->SetPreview(false); Preview->SetIdle(true);
	SetActorEnableCollision(false);
}
void AHALPickupPad::BeginPlay()
{
	Super::BeginPlay();
	// A ring where nothing ever drops would mislead players.
	Preview->SetProjectionShown(false); Surface->SetVisibility(false);
}

float UHALPickupSupply::CrowdScore(const FVector& Point, TConstArrayView<FVector> Players, float Radius)
{
	if (!(Radius > 0.f)) { return 0.f; }
	float Score = 0.f;
	for (const FVector& Player : Players)
	{
		const double Fraction = FVector::DistSquared2D(Point, Player) / FMath::Square(double(Radius));
		if (Fraction < 1.) { Score += float(FMath::Square(1. - Fraction)); }
	}
	return Score;
}
FVector UHALPickupSupply::LaunchPoint(const FVector& Center, double Radius, const FVector& Landing, double Outside, double Height, double Yaw)
{
	FVector Out = (Landing - Center).GetSafeNormal2D();
	if (Out.IsNearlyZero()) { Out = FVector::ForwardVector; }
	Out = Out.RotateAngleAxis(Yaw, FVector::UpVector);
	FVector Point = Center + Out * (Radius + Outside); Point.Z = Center.Z + Height;
	return Point;
}

UHALPickupSupply::UHALPickupSupply() { PrimaryComponentTick.bCanEverTick = false; }
bool UHALPickupSupply::CanSupply() const
{
	const auto* State=Cast<AHALMatchGameState>(GetOwner());
	return bRunning && Settings && State && State->HasAuthority() && State->GetMatchPhase()==EHALMatchPhase::Playing
		&& !GetWorld()->bIsTearingDown && !GetWorld()->IsInSeamlessTravel() && HALGameFlow::Permissions(GetWorld()).bWorldInteractions;
}
const FHALPickupExtraMap* UHALPickupSupply::FindExtraMap() const
{
	const FString Map=UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName());
	return GetDefault<UHALPickupSupplySettings>()->ExtraMaps.FindByPredicate([&Map](const FHALPickupExtraMap& Entry)
	{ return Entry.Map.ToSoftObjectPath().GetLongPackageName()==Map; });
}
const FHALMatchBallArena* UHALPickupSupply::FindArena() const
{
	const auto Registered=[](const FString& Map)
	{
		return GetDefault<UHALMatchBallSettings>()->Arenas.FindByPredicate([&Map](const FHALMatchBallArena& Entry)
		{ return Entry.IsValid() && Entry.MatchMap.ToSoftObjectPath().GetLongPackageName()==Map; });
	};
	if (const auto* Own=Registered(UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName()))) { return Own; }
	const auto* Extra=FindExtraMap();
	return Extra && !Extra->ArenaOf.IsNull() ? Registered(Extra->ArenaOf.ToSoftObjectPath().GetLongPackageName()) : nullptr;
}
void UHALPickupSupply::ClearSupply()
{
	GetWorld()->GetTimerManager().ClearTimer(Timer);
	const auto Owned=MoveTemp(SpawnedPickups); SpawnedPickups.Reset();
	for (const auto& Item:Owned) { if (Item.IsValid()) { Item->Destroy(); } }
	Bag.Reset(); LastDelivered.Reset(); Settings=nullptr;
	SpawnRadius=0; RetryUntil=0; bRunning=false;
}
void UHALPickupSupply::SetPlaying(bool bPlaying)
{
	if (!GetOwner()->HasAuthority() || (bPlaying && bRunning)) { return; }
	ClearSupply(); if (!bPlaying) { return; }
	const FString Map=UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName());
	const bool bArena=FindArena()!=nullptr;
	const auto* Extra=FindExtraMap();
	if (!bArena && !Extra) { return; }
	if (!bArena && !Extra->ArenaOf.IsNull())
	{ UE_LOG(LogHALPickupSupply,Warning,TEXT("Map %s borrows the arena of %s, which has no valid Match Ball entry; dropping around the players."),*Map,*Extra->ArenaOf.ToString()); }
	Settings=GetDefault<UHALPickupSupplySettings>()->Supply.LoadSynchronous();
	if (!Settings || !Settings->IsValid())
	{ UE_LOG(LogHALPickupSupply,Warning,TEXT("Map %s takes pickup drops but has no valid configured supply DA."),*Map); Settings=nullptr; return; }
	Random.Initialize(FMath::Rand());
	bRunning=true; ScheduleCycle(Settings->FirstDropSeconds);
}
void UHALPickupSupply::ScheduleCycle(float SecondsToLanding)
{
	if (!bRunning || !Settings) { return; }
	GetWorld()->GetTimerManager().SetTimer(Timer,this,&ThisClass::BeginCycle,FMath::Max(.001f,SecondsToLanding-Settings->FlightSeconds));
}
void UHALPickupSupply::BeginCycle()
{
	if (!CanSupply()) { if (bRunning && Settings) { ScheduleCycle(Settings->DropInterval); } return; }
	if (Bag.IsEmpty())
	{
		TSet<EHALVehiclePickupKind> Added;
		for (const auto Class:Settings->PickupPool)
		{
			const auto* Item=Class && !Class->HasAnyClassFlags(CLASS_Abstract) ? Class->GetDefaultObject<AHALVehiclePickup>() : nullptr;
			if (!Item || !Item->GetPickupConfig().IsValid() || Added.Contains(Item->GetPickupConfig().Kind)) { continue; }
			Added.Add(Item->GetPickupConfig().Kind); Bag.Add(Class);
		}
		if (Bag.IsEmpty()) { UE_LOG(LogHALPickupSupply,Warning,TEXT("No valid distinct pickup kinds in the supply pool; stopped.")); return; }
		Algo::RandomShuffle(Bag);
		if (Bag.Num()>1 && LastDelivered.IsSet() && Bag.Last()->GetDefaultObject<AHALVehiclePickup>()->GetPickupConfig().Kind==LastDelivered.GetValue())
		{ Bag.Swap(0,Bag.Num()-1); }
	}
	SpawnRadius=Bag.Last()->GetDefaultObject<AHALVehiclePickup>()->GetPickupConfig().Radius;
	RetryUntil=GetWorld()->GetTimeSeconds()+Settings->BlockedGrace; Launch();
}
void UHALPickupSupply::Launch()
{
	if (!CanSupply() || Bag.IsEmpty()) { if (bRunning && Settings) { ScheduleCycle(Settings->DropInterval); } return; }
	FVector Ground,From;
	if (ChooseLanding(LivePlayers(),Ground,From))
	{
		FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn; Spawn.bDeferConstruction=true;
		auto* Item=GetWorld()->SpawnActor<AHALVehiclePickup>(Bag.Last(),Ground,FRotator::ZeroRotator,Spawn);
		if (IsValid(Item) && Item->BeginDelivery(From,Settings->FlightSeconds,Settings->ArcHeight))
		{
			Item->FinishSpawning(FTransform(Ground));
			LastDelivered=Item->GetPickupConfig().Kind; Bag.Pop();
			SpawnedPickups.RemoveAll([](const auto& Entry) { return !Entry.IsValid(); }); SpawnedPickups.Add(Item);
			UE_LOG(LogHALPickupSupply,Log,TEXT("Drop %s Kind=%s Landing=%s From=%s"),*Item->GetName(),
				*UEnum::GetValueAsString(LastDelivered.GetValue()),*Ground.ToCompactString(),*From.ToCompactString());
			ScheduleCycle(Settings->FlightSeconds+Settings->DropInterval); return;
		}
		if (IsValid(Item)) { Item->FinishSpawning(FTransform(Ground)); Item->Destroy(); }
	}
	if (GetWorld()->GetTimeSeconds()<RetryUntil)
	{ GetWorld()->GetTimerManager().SetTimer(Timer,this,&ThisClass::Launch,PickupRetrySeconds); return; }
	UE_LOG(LogHALPickupSupply,Verbose,TEXT("No free landing spot; skipped without consuming the bag."));
	ScheduleCycle(Settings->DropInterval);
}
bool UHALPickupSupply::ResolveArea(TConstArrayView<FVector> Players, FArea& Out) const
{
	if (const auto* Arena=FindArena())
	{
		Out.Center=Arena->FloorCenter; Out.Radius=Arena->PlayableRadius; Out.FloorZ=Arena->FloorCenter.Z; Out.bArena=true; return true;
	}
	// Without an arena entry the floor is wherever the players drive.
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(HALPickupFloor),false);
	for (const FVector& Player:Players)
	{
		FHitResult Floor;
		if (GetWorld()->LineTraceSingleByObjectType(Floor,Player,Player-FVector::UpVector*1000.,FCollisionObjectQueryParams(ECC_WorldStatic),Query))
		{
			FVector Middle=FVector::ZeroVector; for (const FVector& Each:Players) { Middle+=Each; } Middle/=Players.Num();
			Out.Center=FVector(Middle.X,Middle.Y,Floor.ImpactPoint.Z); Out.FloorZ=Floor.ImpactPoint.Z;
			Out.Radius=Settings->FallbackSearchRadius; Out.bArena=false; return true;
		}
	}
	return false;
}
bool UHALPickupSupply::FindLanding(const FArea& Area, const FVector& XY, TConstArrayView<FVector> Players, FVector& Ground) const
{
	const double Reach=Area.Radius-(Area.bArena ? Settings->EdgeMargin : 0.);
	if (Reach<=0. || FVector::DistSquared2D(XY,Area.Center)>FMath::Square(Reach)) { return false; }
	for (const FVector& Player:Players) { if (FVector::DistSquared2D(Player,XY)<FMath::Square(double(Settings->MinVehicleDistance))) { return false; } }
	// From well above, so a stand or a roof over the spot is found first and rejected by its height.
	const double Tolerance=Area.bArena ? ArenaFloorTolerance : FallbackFloorTolerance;
	const FVector Top(XY.X,XY.Y,Area.FloorZ+LandingProbeHeight), Bottom(XY.X,XY.Y,Area.FloorZ-Tolerance-10.);
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(HALPickupLanding),false);
	FHitResult Floor;
	if (!GetWorld()->LineTraceSingleByObjectType(Floor,Top,Bottom,FCollisionObjectQueryParams(ECC_WorldStatic),Query)
		|| Floor.bStartPenetrating || Floor.ImpactNormal.Z<.9 || FMath::Abs(Floor.ImpactPoint.Z-Area.FloorZ)>Tolerance) { return false; }
	const auto* Body=Floor.GetComponent();
	if (!Body || Body->IsSimulatingPhysics() || Body->GetCollisionResponseToChannel(ECC_PhysicsBody)!=ECR_Block) { return false; }
	// The pickup's origin goes on the floor; the free-space check is a sphere resting just above it.
	Ground=Floor.ImpactPoint;
	const FVector Space=Ground+FVector::UpVector*(SpawnRadius+Settings->SpawnClearance);
	if (GetWorld()->OverlapBlockingTestByChannel(Space,FQuat::Identity,ECC_PhysicsBody,FCollisionShape::MakeSphere(SpawnRadius+2.f),Query)) { return false; }
	// Pickups are query-only, so a blocking query alone cannot reserve their interaction volumes, nor those still in the air.
	for (TActorIterator<AHALVehiclePickup> It(GetWorld());It;++It)
	{
		if (!It->IsCollected() && !It->IsActorBeingDestroyed()
			&& FVector::DistSquared(It->GetActorLocation(),Ground)<=FMath::Square(SpawnRadius+It->GetPickupConfig().Radius+2.f)) { return false; }
	}
	for (TActorIterator<ABasicBallActor> It(GetWorld());It;++It)
	{
		if (!It->IsActorBeingDestroyed() && FVector::DistSquared(It->GetActorLocation(),Space)
			<=FMath::Square(SpawnRadius+It->GetPhysicsRoot()->GetScaledSphereRadius()+2.f)) { return false; }
	}
	return true;
}
TArray<FVector> UHALPickupSupply::LivePlayers() const
{
	TArray<FVector> Players;
	for (TActorIterator<ATestVehiclePawn> It(GetWorld());It;++It)
	{ if (!It->IsActorBeingDestroyed() && HALSpecialBall::IsLiveOpponent(*It)) { Players.Add(It->GetActorLocation()); } }
	return Players;
}
bool UHALPickupSupply::ChooseLanding(TConstArrayView<FVector> Players, FVector& OutGround, FVector& OutLaunch)
{
	FArea Area;
	if (!ResolveArea(Players,Area)) { return false; }
	const double Reach=FMath::Max(0.,Area.Radius-(Area.bArena ? Settings->EdgeMargin : 0.));
	const auto* Extra=FindExtraMap();
	// A map can keep every drop around the players: spread evenly over the ring between the cars' keep-clear distance and its radius.
	const bool bOnlyNearPlayers=Extra && Extra->bDropNearPlayers && !Players.IsEmpty();
	const double Inner=Settings->MinVehicleDistance, Outer=bOnlyNearPlayers ? FMath::Max(double(Extra->NearPlayersRadius),Inner+1.) : 0.;
	struct FSpot { FVector Ground; float Crowd; };
	TArray<FSpot> Spots;
	for (int32 Index=0;Index<Settings->CandidateCount;++Index)
	{
		// Odd tries look around a random player so a crowd far from the middle still gets candidates.
		const bool bNearPlayer=bOnlyNearPlayers || (Index%2==1 && !Players.IsEmpty());
		const FVector Around=bNearPlayer ? Players[Random.RandHelper(Players.Num())] : Area.Center;
		const double Distance=bOnlyNearPlayers ? FMath::Sqrt(FMath::Lerp(Inner*Inner,Outer*Outer,double(Random.GetFraction())))
			: (bNearPlayer ? Settings->CrowdRadius : Reach)*FMath::Sqrt(Random.GetFraction());
		const double Angle=Random.FRandRange(0.f,float(UE_TWO_PI));
		FVector Ground;
		if (FindLanding(Area,Around+FVector(FMath::Cos(Angle),FMath::Sin(Angle),0.)*Distance,Players,Ground))
		{ Spots.Add({Ground,CrowdScore(Ground,Players,Settings->CrowdRadius)}); }
	}
	if (Spots.IsEmpty()) { return false; }
	float Most=0.f; for (const auto& Spot:Spots) { Most=FMath::Max(Most,Spot.Crowd); }
	TArray<double> Weights; double Total=0.;
	for (const auto& Spot:Spots)
	{
		const double Weight=FMath::Lerp(1.,Most>0.f ? FMath::Square(double(Spot.Crowd/Most)) : 1.,double(Settings->CrowdBias));
		Weights.Add(Weight); Total+=Weight;
	}
	int32 Chosen=Spots.Num()-1;
	if (Total>0.)
	{
		double Pick=Random.GetFraction()*Total;
		for (int32 Index=0;Index<Spots.Num();++Index) { Pick-=Weights[Index]; if (Pick<0.) { Chosen=Index; break; } }
	}
	OutGround=Spots[Chosen].Ground;
	const FVector Center(Area.Center.X,Area.Center.Y,Area.FloorZ);
	// The throw leaves from the side its landing spot is on, unless this map fixes the side.
	const FVector Side=Extra && Extra->bFixedEntrySide && FMath::IsFinite(Extra->EntrySideYaw)
		? Center+FRotator(0.,Extra->EntrySideYaw,0.).Vector() : OutGround;
	OutLaunch=LaunchPoint(Center,Area.Radius,Side,Settings->LaunchOutside,Settings->LaunchHeight,
		Random.FRandRange(-Settings->LaunchSpread,Settings->LaunchSpread));
	return true;
}
void UHALPickupSupply::EndPlay(EEndPlayReason::Type Reason)
{
	if (GetOwner()->HasAuthority()) { ClearSupply(); } Super::EndPlay(Reason);
}
