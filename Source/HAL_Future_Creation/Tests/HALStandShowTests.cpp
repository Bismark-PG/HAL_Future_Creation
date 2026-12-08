#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALStandConfettiCannon.h"
#include "../HALMatchGameState.h"
#include "../HALDamageFeedbackComponent.h"
#include "../HALSpecialBall.h"
#include "../HALMeteorBall.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

namespace
{
	struct FStandShowWorld
	{
		UWorld* W;
		FStandShowWorld()
		{
			const auto V = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
				.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
			W = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &V);
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(W);
			W->SetGameState(W->SpawnActor<AHALMatchGameState>());
			W->TimeSeconds = 10.;
		}
		~FStandShowWorld() { W->DestroyWorld(false); GEngine->DestroyWorldContext(W); }
		AHALStandConfettiCannon* Cannon(const TCHAR* Name, const FVector& Location, int32 Order) const
		{
			FActorSpawnParameters Params;
			Params.Name = Name;
			auto* Result = W->SpawnActor<AHALStandConfettiCannon>(Location, FRotator::ZeroRotator, Params);
			Result->ShowOrder = Order;
			return Result;
		}
		double Now() const { return W->GetGameState()->GetServerWorldTimeSeconds(); }
		static int32 Triangles(AHALStandConfettiCannon* Cannon)
		{
			if (Cannon->IsActorTickEnabled()) { Cannon->Tick(0.f); }
			return Cannon->GetVisibleTriangleCount();
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALStandShowTest, "HAL.FutureCreation.StandShow.ConfettiAndKnockout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALStandShowTest::RunTest(const FString&)
{
	const FHALStandShowConfig& Config = GetDefault<UHALStandShowSettings>()->Show;
	FString Error;
	TestTrue(TEXT("Project grandstand configuration is valid"), Config.Validate(Error));
	TestTrue(TEXT("Both show materials are configured"), !Config.ConfettiMaterial.IsNull() && !Config.FireworkMaterial.IsNull());
	FHALStandShowConfig Broken = Config;
	Broken.ConfettiDrag = 0.f;
	TestFalse(TEXT("Zero drag is rejected instead of dividing by it"), Broken.Validate(Error));

	FStandShowWorld World;
	auto* East = World.Cannon(TEXT("Cannon_B_East"), FVector(1000., 0., 0.), 0);
	auto* West = World.Cannon(TEXT("Cannon_A_West"), FVector(-1000., 0., 0.), 1);
	auto* North = World.Cannon(TEXT("Cannon_C_North"), FVector(0., 3000., 0.), 2);
	const FLinearColor Pink(.82f, .01f, .26f);

	TestEqual(TEXT("The nearest cannon answers"), AHALStandConfettiCannon::Nearest(World.W, FVector(600., 100., 0.)), East);
	TestEqual(TEXT("An exact tie resolves by name"), AHALStandConfettiCannon::Nearest(World.W, FVector::ZeroVector), West);

	TestNull(TEXT("A stale hit cue is dropped"), AHALStandConfettiCannon::PlayConfetti(World.W, FVector(600., 0., 0.), Pink, World.Now() - Config.MaximumEventAge - .1));
	TestEqual(TEXT("A fresh hit fires the nearest cannon"), AHALStandConfettiCannon::PlayConfetti(World.W, FVector(600., 0., 0.), Pink, World.Now()), East);
	World.W->TimeSeconds += .3;
	TestTrue(TEXT("Only that cannon draws confetti"), FStandShowWorld::Triangles(East) > 0 && !FStandShowWorld::Triangles(West) && !FStandShowWorld::Triangles(North));
	TestNull(TEXT("A second hit inside the cooldown does not restart the volley"), AHALStandConfettiCannon::PlayConfetti(World.W, FVector(600., 0., 0.), Pink, World.Now()));
	World.W->TimeSeconds += Config.ConfettiCooldownSeconds;
	TestEqual(TEXT("The cannon answers again after its cooldown"), AHALStandConfettiCannon::PlayConfetti(World.W, FVector(600., 0., 0.), Pink, World.Now()), East);
	World.W->TimeSeconds += Config.ConfettiSeconds + 1.;
	TestTrue(TEXT("A finished volley clears its mesh and stops ticking"), !FStandShowWorld::Triangles(East) && !East->IsActorTickEnabled());

	// The project may ship with the sky show switched off; the playback itself is still covered here.
	bool& bSkyShow = GetMutableDefault<UHALStandShowSettings>()->Show.bKnockoutFireworksEnabled;
	const TGuardValue<bool> RestoreSkyShow(bSkyShow, false);
	TestEqual(TEXT("A switched off sky show ignores the knockout cue"), AHALStandConfettiCannon::PlayKnockout(World.W, Pink, World.Now()), 0);
	bSkyShow = true;
	const double Knockout = World.Now();
	TestEqual(TEXT("Every cannon accepts a knockout cue"), AHALStandConfettiCannon::PlayKnockout(World.W, Pink, Knockout), 3);
	TestEqual(TEXT("A repeated knockout cue is ignored"), AHALStandConfettiCannon::PlayKnockout(World.W, Pink, Knockout), 0);
	World.W->TimeSeconds += Config.FireworkStaggerSeconds * .5;
	TestTrue(TEXT("Shells leave in show order"), FStandShowWorld::Triangles(East) > 0 && !FStandShowWorld::Triangles(West));
	World.W->TimeSeconds += Config.FireworkStaggerSeconds * 2. + Config.FireworkRiseSeconds + .1;
	TestTrue(TEXT("All three shells have burst"), FStandShowWorld::Triangles(East) > 2 && FStandShowWorld::Triangles(West) > 2 && FStandShowWorld::Triangles(North) > 2);
	World.W->TimeSeconds += Config.FireworkSeconds + 1.;
	TestTrue(TEXT("The sky show ends on every cannon"), !FStandShowWorld::Triangles(East) && !FStandShowWorld::Triangles(West) && !FStandShowWorld::Triangles(North)
		&& !North->IsPlaying());
	TestEqual(TEXT("A cue that is already over is not played late"), AHALStandConfettiCannon::PlayKnockout(World.W, Pink, World.Now() - 30.), 0);

	TestTrue(TEXT("Special balls and the meteor strike count as special sources"),
		AHALStandConfettiCannon::IsSpecialBallSource(GetDefault<AHALExplosiveBall>()) && AHALStandConfettiCannon::IsSpecialBallSource(GetDefault<AHALMeteorStrike>()));
	TestFalse(TEXT("An ordinary ball or no source is not special"),
		AHALStandConfettiCannon::IsSpecialBallSource(GetDefault<ABasicBallActor>()) || AHALStandConfettiCannon::IsSpecialBallSource(nullptr));

	auto* Feedback = NewObject<UHALDamageFeedbackComponent>(East);
	TestEqual(TEXT("No knockout credit before any damage"), Feedback->GetLastInstigatorPlayerId(), int32(INDEX_NONE));
	Feedback->NotifyResolvedDamage(FGuid::NewGuid(), 1, 20.f, 3);
	TestEqual(TEXT("Accepted damage records who is credited"), Feedback->GetLastInstigatorPlayerId(), 3);
	return true;
}
#endif
