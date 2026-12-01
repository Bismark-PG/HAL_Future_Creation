#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALPickupProjectionComponent.h"
#include "../HALPlayerIdentitySettings.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

namespace
{
	/** Hue in degrees of a linear colour, and the shortest way round the wheel between two hues. */
	float Hue(const FLinearColor& Linear) { return Linear.LinearRGBToHSV().R; }
	float HueGap(float A, float B) { const float D = FMath::Abs(A-B); return FMath::Min(D, 360.f-D); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPickupProjectionTest,"HAL.FutureCreation.Presentation.PickupProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPickupProjectionTest::RunTest(const FString& Parameters)
{
	using EKind = EHALPickupProjectionKind;
	TestTrue(TEXT("Heal and energy are recovery"),UHALPickupProjectionComponent::IsRecovery(EKind::Heal) && UHALPickupProjectionComponent::IsRecovery(EKind::Energy));
	TestTrue(TEXT("Guard and boost are boosts"),!UHALPickupProjectionComponent::IsRecovery(EKind::Guard) && !UHALPickupProjectionComponent::IsRecovery(EKind::Boost));
	TestEqual(TEXT("Panel is sized from the icon"),UHALPickupProjectionComponent::PanelSize(100),FVector2D(150,400));
	TestEqual(TEXT("Unusable icon size falls back"),UHALPickupProjectionComponent::PanelSize(NAN),FVector2D(165,440));

	// The whole point of the palette: no pickup may be mistaken for a player's colour, nor the two categories for each other.
	const auto* Settings = GetDefault<UHALPickupProjectionSettings>();
	const float Recovery = Hue(Settings->RecoveryColor), Boost = Hue(Settings->BoostColor);
	TestTrue(TEXT("Categories differ in hue"),HueGap(Recovery,Boost) >= 90);
	for (const FLinearColor& Seat : GetDefault<UHALPlayerIdentitySettings>()->SeatColors)
	{
		TestTrue(TEXT("Recovery hue keeps clear of a seat colour"),HueGap(Recovery,Hue(Seat)) >= 35);
		TestTrue(TEXT("Boost hue keeps clear of a seat colour"),HueGap(Boost,Hue(Seat)) >= 35);
	}
	TestTrue(TEXT("Frame is near white"),Settings->FrameColor.LinearRGBToHSV().G <= .15f);

	TestNotNull(TEXT("Panel material is configured"),Settings->PanelMaterial.LoadSynchronous());
	TestNotNull(TEXT("Ground material is configured"),Settings->GroundMaterial.LoadSynchronous());
	TestNotNull(TEXT("Ground mesh is configured"),Settings->GroundMesh.LoadSynchronous());
	for (const auto* Icon : {&Settings->HealIcon,&Settings->EnergyIcon,&Settings->GuardIcon,&Settings->BoostIcon})
	{ TestNotNull(TEXT("Icon is configured"),Icon->LoadSynchronous()); }

	const auto Options = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL(),false); World->SetBegunPlay(true);
	AActor* Owner = World->SpawnActor<AActor>();
	auto* Root = NewObject<USceneComponent>(Owner); Owner->SetRootComponent(Root); Root->RegisterComponent();
	Owner->SetActorScale3D(FVector(2,2,4));
	auto* Projection = NewObject<UHALPickupProjectionComponent>(Owner);
	Projection->SetupAttachment(Root); Projection->RegisterComponent();
	if (FApp::CanEverRender())
	{
		const auto* Panel = Projection->GetPanel(); const auto* Ground = Projection->GetGround();
		if (TestNotNull(TEXT("Hologram exists"),Panel) && TestNotNull(TEXT("Ground ring exists"),Ground))
		{
			TestTrue(TEXT("Parts never collide"),Panel->GetCollisionEnabled()==ECollisionEnabled::NoCollision && Ground->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
			TestTrue(TEXT("Parts start shown"),Panel->IsVisible() && Ground->IsVisible());
			// World size ignores the owner's scale.
			TestTrue(TEXT("Ring radius is world cm"),FMath::IsNearlyEqual(Ground->Bounds.BoxExtent.X,double(Settings->GroundRadius),1.));
			TestTrue(TEXT("Ring lift is world cm"),FMath::IsNearlyEqual(Ground->GetComponentLocation().Z,double(Settings->GroundLift),.01));
			Projection->SetProjectionShown(false);
			TestTrue(TEXT("Hidden when the pickup is gone"),!Panel->IsVisible() && !Ground->IsVisible());
			Projection->SetKind(EKind::Boost);
			TestTrue(TEXT("Changing kind keeps it hidden"),Projection->GetPanel() && !Projection->GetPanel()->IsVisible() && !Projection->GetGround()->IsVisible());
			Projection->SetProjectionShown(true);
			TestTrue(TEXT("Shown again"),Projection->GetPanel()->IsVisible() && Projection->GetGround()->IsVisible());
		}
	}
	else
	{
		TestTrue(TEXT("Nothing is built where nothing renders"),!Projection->GetPanel() && !Projection->GetGround());
	}
	Projection->UnregisterComponent();
	TestTrue(TEXT("Unregistering removes the parts"),!Projection->GetPanel() && !Projection->GetGround());
	World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}
#endif
