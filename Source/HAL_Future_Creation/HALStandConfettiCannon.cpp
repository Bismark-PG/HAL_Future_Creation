#include "HALStandConfettiCannon.h"
#include "HALMatchAudio.h"
#include "HALMatchGameState.h"
#include "HALMeteorBall.h"
#include "HALPlayerIdentitySettings.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "UDynamicMesh.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"

DEFINE_LOG_CATEGORY_STATIC(LogHALStandShow, Log, All);

namespace
{
	/** Pieces leave the mouth over this long, so a volley reads as a puff and not as one frame. */
	constexpr float ConfettiBirthSeconds = .16f;
	constexpr float BurstFlashSeconds = .14f;

	const FHALStandShowConfig& StandShowConfig() { return GetDefault<UHALStandShowSettings>()->Show; }

	/** Closed form flight under linear drag: a fast start that settles to a steady fall. */
	FVector StandFly(const FVector& Origin, const FVector& Velocity, float Drag, float FallSpeed, float Time)
	{
		const FVector Terminal(0., 0., -FallSpeed);
		return Origin + (Velocity - Terminal) * ((1. - FMath::Exp(-Drag * Time)) / Drag) + Terminal * Time;
	}

	UDynamicMeshComponent* MakeStandLayer(AActor& Owner, const TCHAR* Name)
	{
		auto* Layer = Owner.CreateDefaultSubobject<UDynamicMeshComponent>(Name);
		Layer->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Layer->SetGenerateOverlapEvents(false);
		Layer->SetCastShadow(false);
		Layer->SetCanEverAffectNavigation(false);
		return Layer;
	}

	void ClearStandLayer(UDynamicMeshComponent& Layer)
	{
		if (Layer.GetDynamicMesh()->GetTriangleCount() > 0) { Layer.SetMesh(UE::Geometry::FDynamicMesh3()); }
	}

	struct FStandQuadWriter
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		UE::Geometry::FDynamicMeshColorOverlay* Colors = nullptr;
		FStandQuadWriter()
		{
			Mesh.EnableAttributes();
			Mesh.Attributes()->EnablePrimaryColors();
			Colors = Mesh.Attributes()->PrimaryColors();
		}
		void Add(const FVector& A, const FVector& B, const FVector& C, const FVector& D,
			const FVector4f& CA, const FVector4f& CB, const FVector4f& CC, const FVector4f& CD)
		{
			using namespace UE::Geometry;
			const int32 VA = Mesh.AppendVertex(A), VB = Mesh.AppendVertex(B), VC = Mesh.AppendVertex(C), VD = Mesh.AppendVertex(D);
			const int32 EA = Colors->AppendElement(CA), EB = Colors->AppendElement(CB), EC = Colors->AppendElement(CC), ED = Colors->AppendElement(CD);
			Colors->SetTriangle(Mesh.AppendTriangle(VA, VB, VD), FIndex3i(EA, EB, ED));
			Colors->SetTriangle(Mesh.AppendTriangle(VB, VC, VD), FIndex3i(EB, EC, ED));
		}
		/** Round glow: Core at the centre, Rim on the circle. */
		void AddDisc(const FVector& Center, const FVector& Right, const FVector& Up, float Radius, const FVector4f& Core, const FVector4f& Rim)
		{
			using namespace UE::Geometry;
			constexpr int32 Segments = 14;
			const int32 Middle = Mesh.AppendVertex(Center), MiddleColor = Colors->AppendElement(Core);
			int32 Ring[Segments], RingColor[Segments];
			for (int32 Index = 0; Index < Segments; ++Index)
			{
				const float Angle = UE_TWO_PI * Index / Segments;
				Ring[Index] = Mesh.AppendVertex(Center + (Right * FMath::Cos(Angle) + Up * FMath::Sin(Angle)) * Radius);
				RingColor[Index] = Colors->AppendElement(Rim);
			}
			for (int32 Index = 0; Index < Segments; ++Index)
			{
				const int32 Next = (Index + 1) % Segments;
				Colors->SetTriangle(Mesh.AppendTriangle(Middle, Ring[Index], Ring[Next]), FIndex3i(MiddleColor, RingColor[Index], RingColor[Next]));
			}
		}
	};
}

bool FHALStandShowConfig::Validate(FString& Error) const
{
	Error.Reset();
	const auto Positive = [](float Value) { return FMath::IsFinite(Value) && Value > 0.f; };
	if (!bEnabled) { return true; }
	if (!Positive(MaximumEventAge)) { Error = TEXT("Grandstand show maximum event age must be positive."); return false; }
	if (!ConfettiMaterial.IsNull() && (ConfettiPieces < 1 || !Positive(ConfettiSpeed) || !Positive(ConfettiDrag) || !Positive(ConfettiFallSpeed)
		|| !Positive(ConfettiPieceSize) || !Positive(ConfettiSeconds) || !FMath::IsFinite(ConfettiMinimumDamage) || ConfettiMinimumDamage < 0.f
		|| !FMath::IsFinite(ConfettiCooldownSeconds) || ConfettiCooldownSeconds < 0.f))
	{ Error = TEXT("Confetti count, speed, drag, fall speed, piece size and time must be positive; damage gate and cooldown must not be negative."); return false; }
	if (!FireworkMaterial.IsNull() && (FireworkStreaks < 1 || !Positive(FireworkHeight) || !Positive(FireworkRiseSeconds) || !Positive(FireworkSpeed)
		|| !Positive(FireworkDrag) || !Positive(FireworkSeconds) || !Positive(FireworkStreakWidth)
		|| !FMath::IsFinite(FireworkStaggerSeconds) || FireworkStaggerSeconds < 0.f))
	{ Error = TEXT("Knockout firework count, height, rise time, speed, drag, glow time and streak width must be positive; stagger must not be negative."); return false; }
	return true;
}

#if WITH_EDITOR
bool UHALStandShowSettings::CollectCookPackages(TArray<FName>& Packages, FString& Error) const
{
	if (!Show.Validate(Error)) { return false; }
	if (!Show.bEnabled) { return true; }
	for (const TSoftObjectPtr<UMaterialInterface>* Material : { &Show.ConfettiMaterial, &Show.FireworkMaterial })
	{
		if (Material->IsNull()) { continue; }
		const FString Package = Material->ToSoftObjectPath().GetLongPackageName();
		if (!FPackageName::IsValidLongPackageName(Package) || !Material->LoadSynchronous())
		{ Error = FString::Printf(TEXT("Grandstand show material %s: missing package or wrong asset class."), *Material->ToString()); return false; }
		Packages.AddUnique(FName(*Package));
	}
	return true;
}
#endif

AHALStandConfettiCannon::AHALStandConfettiCannon()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	ConfettiMesh = MakeStandLayer(*this, TEXT("Confetti"));
	SetRootComponent(ConfettiMesh);
	FireworkMesh = MakeStandLayer(*this, TEXT("Firework"));
	FireworkMesh->SetupAttachment(ConfettiMesh);
}

void AHALStandConfettiCannon::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer || !StandShowConfig().bEnabled) { return; }
	// Two small materials; loaded up front so the first hit of a match does not hitch.
	ConfettiMesh->SetMaterial(0, StandShowConfig().ConfettiMaterial.LoadSynchronous());
	FireworkMesh->SetMaterial(0, StandShowConfig().FireworkMaterial.LoadSynchronous());
}

AHALStandConfettiCannon* AHALStandConfettiCannon::Nearest(UWorld* World, const FVector& Point)
{
	if (!World) { return nullptr; }
	AHALStandConfettiCannon* Best = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	for (TActorIterator<AHALStandConfettiCannon> It(World); It; ++It)
	{
		if (It->bPreviewOnly) { continue; }
		const double Distance = FVector::DistSquared2D(It->GetActorLocation(), Point);
		// Equal distances resolve by name, never by iteration order.
		if (Distance < BestDistance || (Distance == BestDistance && Best && It->GetFName().LexicalLess(Best->GetFName())))
		{
			Best = *It;
			BestDistance = Distance;
		}
	}
	return Best;
}

bool AHALStandConfettiCannon::IsSpecialBallSource(const AActor* Source)
{
	return Source && (Source->IsA<AHALSpecialBall>() || Source->IsA<AHALMeteorStrike>());
}

void AHALStandConfettiCannon::NotifyBallDamage(const AActor& Target, const AActor* Source, const AActor* Instigator, int32 InstigatorPlayerId, float ActualDamage)
{
	UWorld* World = Target.GetWorld();
	const FHALStandShowConfig& Config = StandShowConfig();
	if (!World || !Target.HasAuthority() || !Config.bEnabled || !IsSpecialBallSource(Source) || !FMath::IsFinite(ActualDamage) || ActualDamage < Config.ConfettiMinimumDamage) { return; }
	FLinearColor Color;
	// A ball nobody launched (a supply drop, a gimmick) has no colour to celebrate in.
	if (!UHALPlayerIdentitySettings::ResolvePlayerColor(World, Instigator, InstigatorPlayerId, Color)) { return; }
	if (auto* State = World->GetGameState<AHALMatchGameState>())
	{ State->MulticastStandConfetti(Target.GetActorLocation(), Color.ToFColor(true), State->GetServerWorldTimeSeconds()); }
}

AHALStandConfettiCannon* AHALStandConfettiCannon::PlayConfetti(UWorld* World, const FVector& Point, const FLinearColor& Color, double ServerTime)
{
	const FHALStandShowConfig& Config = StandShowConfig();
	if (!World || World->GetNetMode() == NM_DedicatedServer || !Config.bEnabled || Config.ConfettiMaterial.IsNull()) { return nullptr; }
	const double Now = UHALMatchAudio::Clock(World);
	if (!FMath::IsFinite(ServerTime) || Now - ServerTime > Config.MaximumEventAge) { return nullptr; }
	auto* Cannon = Nearest(World, Point);
	return Cannon && Cannon->FireConfetti(Color, Now, FVector::Dist2D(Cannon->GetActorLocation(), Point)) ? Cannon : nullptr;
}

int32 AHALStandConfettiCannon::PlayKnockout(UWorld* World, const FLinearColor& Color, double ServerStart)
{
	const FHALStandShowConfig& Config = StandShowConfig();
	if (!World || World->GetNetMode() == NM_DedicatedServer || !Config.bEnabled || !Config.bKnockoutFireworksEnabled || Config.FireworkMaterial.IsNull()
		|| !FMath::IsFinite(ServerStart) || ServerStart < 0.) { return 0; }
	const double Now = UHALMatchAudio::Clock(World);
	int32 Accepted = 0;
	for (TActorIterator<AHALStandConfettiCannon> It(World); It; ++It)
	{
		if (!It->bPreviewOnly) { Accepted += It->FireKnockout(Color, ServerStart, Now); }
	}
	return Accepted;
}

bool AHALStandConfettiCannon::FireConfetti(const FLinearColor& Color, double Now, double Reach)
{
	const FHALStandShowConfig& Config = StandShowConfig();
	if (bHasFiredConfetti && Now - LastConfettiAt < Config.ConfettiCooldownSeconds) { return false; }
	// Ground covered at full speed by the time the shortest lived pieces fade, for a given launch angle.
	const auto FullReach = [&Config](float Angle)
	{
		return Config.ConfettiSpeed * FMath::Cos(FMath::DegreesToRadians(Angle)) / Config.ConfettiDrag
			* (1.f - FMath::Exp(-Config.ConfettiDrag * Config.ConfettiSeconds * .6f));
	};
	// A hit close to the stand gets a weaker, steeper volley; a far one the full flat shot.
	const float Far = FMath::Clamp(float(Reach) / FMath::Max(1.f, FullReach(Config.ConfettiElevation)), 0.f, 1.f);
	const float Elevation = FMath::Lerp(Config.ConfettiNearElevation, Config.ConfettiElevation, Far);
	const float Speed = Config.ConfettiSpeed * FMath::Clamp(float(Reach) / FMath::Max(1.f, FullReach(Elevation)), Config.ConfettiMinimumSpeedShare, 1.f);
	bHasFiredConfetti = true;
	LastConfettiAt = ConfettiStart = Now;
	FRandomStream Random(PatternSeed * 7919 + ++Volley);
	const int32 Count = FMath::Clamp(Config.ConfettiPieces, 16, 400);
	const FLinearColor Accents[] = { FLinearColor(1.f, 1.f, 1.f), FLinearColor(1.f, .72f, .18f) };
	Confetti.Reset(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FPiece& Piece = Confetti.AddDefaulted_GetRef();
		const FRotator Aim(Elevation + Random.FRandRange(-Config.ConfettiSpread, Config.ConfettiSpread),
			Random.FRandRange(-Config.ConfettiSpread * 1.5f, Config.ConfettiSpread * 1.5f), 0.);
		Piece.Origin = FVector(0., Random.FRandRange(-.5f, .5f) * Config.ConfettiMouthWidth, 0.);
		Piece.Velocity = Aim.Vector() * Speed * Random.FRandRange(.45f, 1.1f);
		Piece.Axis = Random.VRand();
		Piece.Side = FVector::CrossProduct(Piece.Axis, Random.VRand()).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		Piece.Birth = Random.FRand() * ConfettiBirthSeconds;
		Piece.Life = Config.ConfettiSeconds * Random.FRandRange(.6f, 1.f);
		Piece.Size = Config.ConfettiPieceSize * Random.FRandRange(.7f, 1.25f);
		Piece.Spin = Random.FRandRange(7.f, 19.f) * (Random.FRand() < .5f ? -1.f : 1.f);
		Piece.Phase = Random.FRandRange(0.f, UE_TWO_PI);
		Piece.Color = Random.FRand() < Config.ConfettiAccentShare ? Accents[Index % UE_ARRAY_COUNT(Accents)] : Color;
	}
	SetActorTickEnabled(true);
	UE_LOG(LogHALStandShow, Verbose, TEXT("%s confetti at %.3f reach=%.0f speed=%.0f elevation=%.1f"), *GetName(), Now, Reach, Speed, Elevation);
	return true;
}

bool AHALStandConfettiCannon::FireKnockout(const FLinearColor& Color, double ServerStart, double Now)
{
	const FHALStandShowConfig& Config = StandShowConfig();
	const double StartAt = ServerStart + ShowOrder * double(Config.FireworkStaggerSeconds);
	// A repeated or older cue never restarts the shell; one that is already over is not played late.
	if (ServerStart <= LastKnockoutCue || Now - StartAt > Config.FireworkRiseSeconds + Config.FireworkSeconds) { return false; }
	LastKnockoutCue = ServerStart;
	FireworkStart = StartAt;
	ShellColor = Color;
	FRandomStream Random(PatternSeed * 104729 + 17);
	const int32 Count = FMath::Clamp(Config.FireworkStreaks, 16, 400);
	Sparks.Reset(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FPiece& Spark = Sparks.AddDefaulted_GetRef();
		// Three in four form the shell; the rest fill its inside.
		const bool bShell = Index % 4 != 0;
		Spark.Origin = FVector::ZeroVector;
		Spark.Velocity = Random.VRand() * Config.FireworkSpeed * (bShell ? Random.FRandRange(.86f, 1.f) : Random.FRandRange(.3f, .7f));
		Spark.Axis = Spark.Side = FVector::ZeroVector;
		Spark.Birth = 0.f;
		Spark.Life = Config.FireworkSeconds * Random.FRandRange(.62f, 1.f);
		Spark.Size = Config.FireworkStreakWidth * Random.FRandRange(.7f, 1.3f);
		Spark.Spin = 0.f;
		// Trail length in seconds of flight.
		Spark.Phase = Random.FRandRange(.1f, .2f);
		Spark.Color = Index % 3 == 0 ? FMath::Lerp(Color, FLinearColor::White, .6f) : Color;
	}
	ClearStandLayer(*FireworkMesh);
	SetActorTickEnabled(true);
	UE_LOG(LogHALStandShow, Verbose, TEXT("%s knockout shell at %.3f"), *GetName(), StartAt);
	return true;
}

void AHALStandConfettiCannon::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const FHALStandShowConfig& Config = StandShowConfig();
	const double Now = UHALMatchAudio::Clock(GetWorld());
	if (ConfettiStart >= 0.)
	{
		const float Age = Now - ConfettiStart;
		if (Age > Config.ConfettiSeconds + ConfettiBirthSeconds) { ConfettiStart = -1.; Confetti.Reset(); ClearStandLayer(*ConfettiMesh); }
		else { DrawConfetti(Age); }
	}
	if (FireworkStart >= 0.)
	{
		const float Age = Now - FireworkStart;
		if (Age > Config.FireworkRiseSeconds + Config.FireworkSeconds) { FireworkStart = -1.; Sparks.Reset(); ClearStandLayer(*FireworkMesh); }
		else if (Age >= 0.f) { DrawFirework(Age); }
	}
	if (!IsPlaying()) { SetActorTickEnabled(false); }
}

int32 AHALStandConfettiCannon::GetVisibleTriangleCount() const
{
	return ConfettiMesh->GetDynamicMesh()->GetTriangleCount() + FireworkMesh->GetDynamicMesh()->GetTriangleCount();
}

FVector AHALStandConfettiCannon::LocalEye() const
{
	const auto* Local = GetWorld()->GetFirstLocalPlayerFromController();
	const auto* Camera = Local && Local->PlayerController ? Local->PlayerController->PlayerCameraManager.Get() : nullptr;
	return Camera ? GetActorTransform().InverseTransformPosition(Camera->GetCameraLocation()) : FVector(0., 0., 5000.);
}

void AHALStandConfettiCannon::DrawConfetti(float Age)
{
	const FHALStandShowConfig& Config = StandShowConfig();
	FStandQuadWriter Quads;
	for (const FPiece& Piece : Confetti)
	{
		const float T = Age - Piece.Birth;
		if (T <= 0.f || T >= Piece.Life) { continue; }
		// The flutter grows as the burst gives way to the fall.
		const float Settled = FMath::Min(1.f, T * Config.ConfettiDrag * .5f);
		const FVector Center = StandFly(Piece.Origin, Piece.Velocity, Config.ConfettiDrag, Config.ConfettiFallSpeed, T)
			+ FVector(FMath::Sin(Piece.Phase + T * 4.3f), FMath::Cos(Piece.Phase * 1.7f + T * 3.1f), 0.) * (14. * Settled);
		const float Angle = Piece.Phase + Piece.Spin * T;
		const FVector Across = Piece.Side * FMath::Cos(Angle) + FVector::CrossProduct(Piece.Axis, Piece.Side) * FMath::Sin(Angle);
		const float Scale = Piece.Size * (1.f - FMath::SmoothStep(.82f, 1.f, T / Piece.Life));
		const FVector Long = Piece.Axis * (Scale * .5f), Short = Across * (Scale * .28f);
		// A tumbling piece catches the stadium light as it turns towards the sky.
		const float Glint = .5f + .5f * FMath::Abs(FVector::CrossProduct(Piece.Axis, Across).Z);
		const FVector4f Tint(Piece.Color.R * Glint, Piece.Color.G * Glint, Piece.Color.B * Glint, 1.f);
		Quads.Add(Center + Long + Short, Center + Long - Short, Center - Long - Short, Center - Long + Short, Tint, Tint, Tint, Tint);
	}
	ConfettiMesh->SetMesh(MoveTemp(Quads.Mesh));
}

void AHALStandConfettiCannon::DrawFirework(float Age)
{
	const FHALStandShowConfig& Config = StandShowConfig();
	const FVector Eye = LocalEye();
	const FVector Burst(Config.FireworkInfieldOffset, 0., Config.FireworkHeight);
	FStandQuadWriter Quads;
	const auto Streak = [&Quads, &Eye](const FVector& Head, const FVector& Tail, float Width, const FVector4f& Hot, const FVector4f& Cool)
	{
		const FVector Axis = Head - Tail;
		const FVector Side = FVector::CrossProduct(Axis, Eye - Head).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector) * Width;
		const FVector Shoulder = Head - Axis * .22;
		Quads.Add(Head, Shoulder + Side, Tail, Shoulder - Side, Hot, Hot, Cool, Hot);
	};
	const FVector4f Shell(ShellColor.R, ShellColor.G, ShellColor.B, 1.f);
	if (Age < Config.FireworkRiseSeconds)
	{
		// The shell slows as it climbs.
		const auto Climb = [&](float Time) { const float A = FMath::Clamp(Time / Config.FireworkRiseSeconds, 0.f, 1.f); return Burst * (1. - FMath::Square(1. - A)); };
		Streak(Climb(Age), Climb(Age - .09f), Config.FireworkStreakWidth * 1.6f, FVector4f(1.f, 1.f, 1.f, 1.f), FVector4f(Shell.X, Shell.Y, Shell.Z, .1f));
	}
	else
	{
		const float Since = Age - Config.FireworkRiseSeconds;
		if (Since < BurstFlashSeconds)
		{
			const FVector ToEye = (Eye - Burst).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
			const FVector Right = FVector::CrossProduct(ToEye, FVector::ForwardVector).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
			const FVector Up = FVector::CrossProduct(Right, ToEye);
			const float Left = 1.f - Since / BurstFlashSeconds;
			Quads.AddDisc(Burst, Right, Up, Config.FireworkSpeed * .16f * (1.3f - Left), FVector4f(1.f, 1.f, 1.f, Left), FVector4f(Shell.X, Shell.Y, Shell.Z, 0.f));
		}
		for (const FPiece& Spark : Sparks)
		{
			if (Since >= Spark.Life) { continue; }
			const FVector Head = StandFly(Burst, Spark.Velocity, Config.FireworkDrag, Config.FireworkFallSpeed, Since);
			FVector Tail = StandFly(Burst, Spark.Velocity, Config.FireworkDrag, Config.FireworkFallSpeed, FMath::Max(0.f, Since - Spark.Phase));
			// A slowing spark keeps a streak shape instead of collapsing into a blob.
			const double Shortest = Spark.Size * 4.;
			if (Since > Spark.Phase && FVector::DistSquared(Head, Tail) < FMath::Square(Shortest))
			{ Tail = Head - (Head - Tail).GetSafeNormal(UE_SMALL_NUMBER, Spark.Velocity.GetSafeNormal()) * Shortest; }
			const float Fade = 1.f - FMath::SmoothStep(.45f, 1.f, Since / Spark.Life);
			Streak(Head, Tail, Spark.Size, FVector4f(Spark.Color.R, Spark.Color.G, Spark.Color.B, Fade), FVector4f(Shell.X, Shell.Y, Shell.Z, .05f * Fade));
		}
	}
	FireworkMesh->SetMesh(MoveTemp(Quads.Mesh));
}

#if !UE_BUILD_SHIPPING
namespace
{
	FAutoConsoleCommandWithWorldAndArgs StandShowPreview(TEXT("hal.StandShow"),
		TEXT("hal.StandShow [confetti|all|ko] [1-4|neutral]. Local preview of the grandstand cannons: confetti from the nearest stand or from all of them, or the knockout fireworks, in the view target's colour, a seat colour or the neutral one. A level without cannons gets a temporary ring round the camera focus."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&AHALStandConfettiCannon::Preview));
}

void AHALStandConfettiCannon::Preview(const TArray<FString>& Args, UWorld* World)
{
	if (!World || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer) { return; }
	const FString Mode = Args.IsEmpty() ? TEXT("confetti") : Args[0].ToLower();
	const FString Tint = Args.Num() > 1 ? Args[1].ToLower() : FString();
	const int32 Seat = Tint.IsNumeric() ? FCString::Atoi(*Tint) : 0;
	if (Args.Num() > 2 || (Mode != TEXT("confetti") && Mode != TEXT("all") && Mode != TEXT("ko"))
		|| (!Tint.IsEmpty() && Tint != TEXT("neutral") && (Seat < 1 || Seat > 4)))
	{
		UE_LOG(LogHALStandShow, Display, TEXT("Usage: hal.StandShow [confetti|all|ko] [1-4|neutral]"));
		return;
	}
	if (Mode == TEXT("ko") && !StandShowConfig().bKnockoutFireworksEnabled)
	{
		UE_LOG(LogHALStandShow, Display, TEXT("Knockout fireworks are switched off in Project Settings > Game > Grandstand Show."));
		return;
	}
	const auto* Local = World->GetFirstLocalPlayerFromController();
	const auto* Camera = Local && Local->PlayerController ? Local->PlayerController->PlayerCameraManager.Get() : nullptr;
	const AActor* Target = Camera ? Camera->GetViewTarget() : nullptr;
	if (!Target) { return; }
	const FVector Focus = Target->GetActorLocation();
	FLinearColor Color;
	if (Seat > 0) { Color = UHALPlayerIdentitySettings::SeatColor(Seat - 1); }
	else if (Tint == TEXT("neutral")) { Color = StandShowConfig().FireworkNeutralColor; }
	else if (!UHALPlayerIdentitySettings::ResolvePlayerColor(World, Target, INDEX_NONE, Color)) { Color = UHALPlayerIdentitySettings::SeatColor(0); }

	TArray<AHALStandConfettiCannon*> Placed, Ring;
	for (TActorIterator<AHALStandConfettiCannon> It(World); It; ++It) { (It->bPreviewOnly ? Ring : Placed).Add(*It); }
	if (Placed.IsEmpty())
	{
		constexpr int32 RingCount = 8;
		constexpr double RingRadius = 1800.;
		for (int32 Index = Ring.Num(); Index < RingCount; ++Index)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			auto* Cannon = World->SpawnActor<AHALStandConfettiCannon>(Focus, FRotator::ZeroRotator, Params);
			if (!Cannon) { return; }
			Cannon->bPreviewOnly = true;
			Cannon->ShowOrder = Index;
			Cannon->PatternSeed = Index + 1;
			Ring.Add(Cannon);
		}
		for (int32 Index = 0; Index < Ring.Num(); ++Index)
		{
			const FRotator Outward(0., 360. * Index / Ring.Num(), 0.);
			Ring[Index]->SetActorLocationAndRotation(Focus + Outward.Vector() * RingRadius, FRotator(0., Outward.Yaw + 180., 0.));
			Ring[Index]->SetLifeSpan(12.f);
		}
	}
	const TArray<AHALStandConfettiCannon*>& Cannons = Placed.IsEmpty() ? Ring : Placed;
	const double Now = UHALMatchAudio::Clock(World);
	int32 Fired = 0;
	if (Mode == TEXT("ko"))
	{
		for (auto* Cannon : Cannons) { Fired += Cannon->FireKnockout(Color, Now, Now); }
	}
	else if (Mode == TEXT("all"))
	{
		for (auto* Cannon : Cannons) { Fired += Cannon->FireConfetti(Color, Now, FVector::Dist2D(Cannon->GetActorLocation(), Focus)); }
	}
	else
	{
		AHALStandConfettiCannon* Best = nullptr;
		for (auto* Cannon : Cannons)
		{
			if (!Best || FVector::DistSquared2D(Cannon->GetActorLocation(), Focus) < FVector::DistSquared2D(Best->GetActorLocation(), Focus)) { Best = Cannon; }
		}
		Fired += Best && Best->FireConfetti(Color, Now, FVector::Dist2D(Best->GetActorLocation(), Focus));
	}
	UE_LOG(LogHALStandShow, Display, TEXT("Local grandstand preview: %s, %d of %d cannon(s) fired%s"), *Mode, Fired, Cannons.Num(),
		Placed.IsEmpty() ? TEXT(" (temporary ring)") : TEXT(""));
}
#endif
