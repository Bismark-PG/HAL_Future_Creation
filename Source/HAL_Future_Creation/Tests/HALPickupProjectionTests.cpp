#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "../HALPickupProjectionComponent.h"
#include "../HALPlayerIdentitySettings.h"
#include "../HALPickupPad.h"
#include "../HALVehiclePickup.h"
#include "Components/SphereComponent.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraEmitterInstance.h"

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
	TestEqual(TEXT("Panel is sized from the icon"),UHALPickupProjectionComponent::PanelSize(100),FVector2D(150,150));
	TestEqual(TEXT("Unusable icon size falls back"),UHALPickupProjectionComponent::PanelSize(NAN),FVector2D(525,525));

	// The whole point of the palette: no pickup may be mistaken for a player's colour, nor the two categories for each other.
	const auto* Settings = GetDefault<UHALPickupProjectionSettings>();
	// A near-neutral colour is told apart by having no hue at all; only one pickup may use that.
	const EKind Kinds[] = {EKind::Heal,EKind::Energy,EKind::Guard,EKind::Boost};
	const auto Neutral = [&](EKind K) { return Settings->ColorOf(K).LinearRGBToHSV().G <= .2f; };
	int32 Neutrals = 0;
	for (int32 I = 0; I < 4; ++I)
	{
		if (Neutral(Kinds[I])) { ++Neutrals; continue; }
		const float Own = Hue(Settings->ColorOf(Kinds[I]));
		TestTrue(TEXT("Coloured pickup is clearly saturated"),Settings->ColorOf(Kinds[I]).LinearRGBToHSV().G >= .6f);
		for (const FLinearColor& Seat : GetDefault<UHALPlayerIdentitySettings>()->SeatColors)
		{ TestTrue(TEXT("Pickup hue keeps clear of a seat colour"),HueGap(Own,Hue(Seat)) >= 35); }
		for (int32 J = I+1; J < 4; ++J)
		{ if (!Neutral(Kinds[J])) { TestTrue(TEXT("Pickups differ in hue"),HueGap(Own,Hue(Settings->ColorOf(Kinds[J]))) >= 40); } }
	}
	TestTrue(TEXT("At most one neutral pickup"),Neutrals <= 1);
	TestTrue(TEXT("Frame is near white"),Settings->FrameColor.LinearRGBToHSV().G <= .15f);

	TestNotNull(TEXT("Panel material is configured"),Settings->PanelMaterial.LoadSynchronous());
	TestNotNull(TEXT("Ground material is configured"),Settings->GroundMaterial.LoadSynchronous());
	TestNotNull(TEXT("Healing hologram material is configured"),Settings->HealPanelMaterial.LoadSynchronous());
	TestNotNull(TEXT("Healing collection ring material is configured"),Settings->HealGroundMaterial.LoadSynchronous());
	TestNotNull(TEXT("Ground mesh is configured"),Settings->GroundMesh.LoadSynchronous());
	if (UNiagaraSystem* TrailSystem = Settings->FlightTrail.LoadSynchronous(); TestNotNull(TEXT("Flight trail is configured"),TrailSystem))
	{
		TrailSystem->WaitForCompilationComplete();
		// The trail is a single tapering band that follows the ball: no loose sparkles.
		bool bBand = false, bSparkles = false;
		for (const FNiagaraEmitterHandle& Handle : TrailSystem->GetEmitterHandles())
		{
			const FVersionedNiagaraEmitterData* Emitter = Handle.GetIsEnabled() ? Handle.GetEmitterData() : nullptr;
			if (!Emitter) { continue; }
			TestFalse(TEXT("Trail is left in the world, not dragged along"),Emitter->bLocalSpace);
			for (const UNiagaraRendererProperties* Renderer : Emitter->GetRenderers())
			{
				bBand |= Renderer && Renderer->GetIsEnabled() && Renderer->IsA<UNiagaraRibbonRendererProperties>();
				bSparkles |= Renderer && Renderer->GetIsEnabled() && Renderer->IsA<UNiagaraSpriteRendererProperties>();
			}
		}
		TestTrue(TEXT("Trail has a tapering band"),bBand);
		TestFalse(TEXT("Trail sheds no sparkles"),bSparkles);
	}
	for (const auto* Icon : {&Settings->HealIcon,&Settings->EnergyIcon,&Settings->GuardIcon,&Settings->BoostIcon})
	{ TestNotNull(TEXT("Icon is configured"),Icon->LoadSynchronous()); }

	const auto Options = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(true).ShouldSimulatePhysics(false).SetTransactional(false);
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
			Projection->PlayCollected();
			TestFalse(TEXT("Collection ends pickup availability immediately"),Projection->IsProjectionShown());
			TestTrue(TEXT("Original healing pickup keeps its shared collection look"),Panel->IsVisible() && !Ground->IsVisible());
			Projection->SetProjectionShown(false);
			TestTrue(TEXT("Hidden when the pickup is gone"),!Panel->IsVisible() && !Ground->IsVisible());
			Projection->SetKind(EKind::Boost);
			TestTrue(TEXT("Changing kind keeps it hidden"),Projection->GetPanel() && !Projection->GetPanel()->IsVisible() && !Projection->GetGround()->IsVisible());
			Projection->SetProjectionShown(true);
			TestTrue(TEXT("Shown again"),Projection->GetPanel()->IsVisible() && Projection->GetGround()->IsVisible());
			Projection->PlayCollected();
			TestTrue(TEXT("Other pickups keep their original collection look"),Projection->GetPanel()->IsVisible() && !Projection->GetGround()->IsVisible());
			Projection->SetProjectionShown(true);
			TestTrue(TEXT("Reappearing during collection restores both parts"),Projection->GetPanel()->IsVisible() && Projection->GetGround()->IsVisible());
		}
	}
	else
	{
		TestTrue(TEXT("Nothing is built where nothing renders"),!Projection->GetPanel() && !Projection->GetGround());
	}
	Projection->UnregisterComponent();
	TestTrue(TEXT("Unregistering removes the parts"),!Projection->GetPanel() && !Projection->GetGround());
	// The alternate asset opts in independently; it must not change the original pickup or pad previews.
	auto* Hologram = NewObject<UHALPickupProjectionComponent>(Owner);
	Hologram->bUseHealingHologram = true;
	Hologram->SetupAttachment(Root); Hologram->RegisterComponent();
	if (FApp::CanEverRender() && TestNotNull(TEXT("Alternate hologram exists"),Hologram->GetPanel())
		&& TestNotNull(TEXT("Alternate ground ring exists"),Hologram->GetGround()))
	{
		TestTrue(TEXT("Alternate uses its separate panel material"),Hologram->GetPanel()->GetMaterial(0)->GetMaterial() == Settings->HealPanelMaterial.LoadSynchronous()->GetMaterial());
		Hologram->PlayCollected();
		TestTrue(TEXT("Alternate collection retains the floor pulse"),Hologram->GetPanel()->IsVisible() && Hologram->GetGround()->IsVisible());
	}
	Hologram->UnregisterComponent();
	// Every real pickup carries the projection of its own kind, standing on the bottom of its interaction sphere.
	const TPair<EHALVehiclePickupKind,EKind> Pairs[] = {{EHALVehiclePickupKind::Healing,EKind::Heal},{EHALVehiclePickupKind::Energy,EKind::Energy},
		{EHALVehiclePickupKind::ImpactImmunity,EKind::Guard},{EHALVehiclePickupKind::Boost,EKind::Boost}};
	for (const auto& Pair : Pairs)
	{
		auto* Item = World->SpawnActorDeferred<AHALVehiclePickup>(AHALVehiclePickup::StaticClass(),FTransform(FVector(0,0,500)));
		FHALVehiclePickupConfig Config; Config.Kind = Pair.Key; Config.Radius = 120;
		TestTrue(TEXT("Pickup accepts its configuration"),Item->ConfigurePickup(Config));
		Item->FinishSpawning(FTransform(FVector(0,0,500)));
		const auto* Shown = Item->GetProjection();
		if (!TestNotNull(TEXT("Pickup has a projection"),Shown)) { continue; }
		TestFalse(TEXT("Original pickup classes retain the shared appearance"),Shown->bUseHealingHologram);
		TestEqual(TEXT("Projection follows the pickup kind"),Shown->GetKind(),Pair.Value);
		TestTrue(TEXT("Projection is shown while the pickup waits"),Shown->IsProjectionShown());
		TestTrue(TEXT("Projection stands at the pickup's origin on the floor"),FMath::IsNearlyEqual(Shown->GetComponentLocation().Z,500.,.01));
		TestEqual(TEXT("Ground ring is the pickup's own range"),Shown->GetGroundRadius(),120.f);
		if (Shown->GetGround()) { TestTrue(TEXT("Ring is drawn at that range"),FMath::IsNearlyEqual(Shown->GetGround()->Bounds.BoxExtent.X,120.,1.)); }
		Item->Destroy();
	}
	// A supply drop on its way: the ring stays on the landing spot, wider and blinking, while only the ball travels.
	auto* Drop = NewObject<UHALPickupProjectionComponent>(Owner); Drop->SetupAttachment(Root); Drop->RegisterComponent();
	if (FApp::CanEverRender() && Drop->GetPanel() && Drop->GetGround())
	{
		// Offsets are world cm whatever the owner's scale.
		const FVector Rest = Drop->GetPanel()->GetComponentLocation(); const FVector Ring = Drop->GetGround()->GetRelativeScale3D();
		Drop->SetIncoming(true,FVector(-900,0,1200),1.5f);
		TestTrue(TEXT("Ball travels by the offset"),Drop->GetPanel()->GetComponentLocation().Equals(Rest+FVector(-900,0,1200),.01));
		TestTrue(TEXT("Ring stays on the landing spot, wider"),Drop->GetGround()->GetRelativeLocation().Z < 10.
			&& FMath::IsNearlyEqual(Drop->GetGround()->GetRelativeScale3D().X,Ring.X*1.5,1e-4));
		// The trail rides with the ball in the pickup's colour, and outlives a rebuild of the ball.
		const FNiagaraVariable TrailColor(FNiagaraTypeDefinition::GetColorDef(),TEXT("User.TrailColor"));
		UNiagaraComponent* Trail = Drop->GetFlightTrail();
		if (TestNotNull(TEXT("A drop in flight sheds a trail"),Trail))
		{
			TestTrue(TEXT("Trail is shedding"),(Trail->GetRequestedExecutionState()==ENiagaraExecutionState::Active));
			TestTrue(TEXT("Trail leaves from the ball"),Trail->GetComponentLocation().Equals(Drop->GetPanel()->GetComponentLocation(),.01));
			TestEqual(TEXT("Trail has the pickup's colour"),Trail->GetOverrideParameters().GetParameterValue<FLinearColor>(TrailColor),Settings->HealColor);
			// The band really runs, not just sits in the asset: an emitter can be switched off at start-up without a word.
			Trail->AdvanceSimulation(6,1.f/30.f);
			int32 BandParticles = 0;
			const FNiagaraSystemInstanceControllerConstPtr Controller = Trail->GetSystemInstanceController();
			if (const FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr)
			{
				for (const FNiagaraEmitterInstanceRef& Emitter : Instance->GetEmitters())
				{
					const FVersionedNiagaraEmitterData* Data = Emitter->IsDisabled() ? nullptr : Emitter->GetEmitterHandle().GetEmitterData();
					if (!Data) { continue; }
					for (const UNiagaraRendererProperties* Renderer : Data->GetRenderers())
					{
						if (Renderer && Renderer->IsA<UNiagaraRibbonRendererProperties>()) { BandParticles += Emitter->GetNumParticles(); }
					}
				}
			}
			TestTrue(TEXT("The band runs and has a length"),BandParticles >= 2);
		}
		Drop->SetKind(EKind::Energy);
		TestTrue(TEXT("Rebuilding keeps the drop in the air"),Drop->GetPanel()->GetComponentLocation().Equals(Rest+FVector(-900,0,1200),.01));
		if (Trail)
		{
			TestTrue(TEXT("Rebuilding keeps the same trail going"),Drop->GetFlightTrail()==Trail && (Trail->GetRequestedExecutionState()==ENiagaraExecutionState::Active));
			TestEqual(TEXT("Trail takes the new colour"),Trail->GetOverrideParameters().GetParameterValue<FLinearColor>(TrailColor),Settings->EnergyColor);
		}
		Drop->SetIncoming(true,FVector(-300,0,400),1.2f);
		if (Trail) { TestTrue(TEXT("Trail follows the ball"),Trail->GetComponentLocation().Equals(Drop->GetPanel()->GetComponentLocation(),.01)); }
		Drop->SetIncoming(false);
		TestTrue(TEXT("Landing settles ball and ring"),Drop->GetPanel()->GetComponentLocation().Equals(Rest,.01)
			&& Drop->GetGround()->GetRelativeScale3D().Equals(Ring,1e-4) && !Drop->IsIncoming());
		if (Trail) { TestFalse(TEXT("Landing stops the trail"),(Trail->GetRequestedExecutionState()==ENiagaraExecutionState::Active)); }
		Drop->SetIncoming(true,FVector(-300,0,400),1.2f);
		if (Trail) { TestTrue(TEXT("A stopped trail can start again"),(Trail->GetRequestedExecutionState()==ENiagaraExecutionState::Active)); }
		Drop->SetProjectionShown(false);
		if (Trail) { TestFalse(TEXT("A hidden drop sheds nothing"),(Trail->GetRequestedExecutionState()==ENiagaraExecutionState::Active)); }
	}
	Drop->UnregisterComponent();
	TestNull(TEXT("Unregistering removes the trail"),Drop->GetFlightTrail());
	// A thrown pickup carries its flight with it and keeps nothing on screen but the travelling ball and its landing ring.
	auto* Thrown = World->SpawnActorDeferred<AHALVehiclePickup>(AHALVehiclePickup::StaticClass(),FTransform(FVector(0,0,500)));
	TestFalse(TEXT("A bad throw is refused"),Thrown->BeginDelivery(FVector(NAN,0,0),2,1000));
	TestTrue(TEXT("A throw is accepted before play"),Thrown->BeginDelivery(FVector(-6000,0,900),2,1800));
	Thrown->FinishSpawning(FTransform(FVector(0,0,500)));
	TestTrue(TEXT("Thrown pickup starts in the air"),Thrown->IsInFlight());
	TestFalse(TEXT("No throw after it began play"),Thrown->BeginDelivery(FVector(-6000,0,900),2,1800));
	if (FApp::CanEverRender() && Thrown->GetProjection()->GetPanel())
	{
		TestTrue(TEXT("Landing spot is marked while it flies"),Thrown->GetProjection()->IsIncoming() && Thrown->GetProjection()->GetGround()->IsVisible());
		TestTrue(TEXT("The ball starts out at the throw"),FVector::Dist(Thrown->GetProjection()->GetPanel()->GetComponentLocation(),FVector(-6000,0,900)) < 400.);
		const auto* Trail = Thrown->GetProjection()->GetFlightTrail();
		TestTrue(TEXT("A thrown pickup trails its band from the start"),Trail && (Trail->GetRequestedExecutionState()==ENiagaraExecutionState::Active));
	}
	TestTrue(TEXT("Its look follows it only while it flies"),Thrown->IsActorTickEnabled());
	Thrown->Destroy();
	// Retired pads keep loading but draw nothing in play.
	auto* Pad = World->SpawnActor<AHALPickupPad>();
	if (TestNotNull(TEXT("Retired pad still loads"),Pad) && TestNotNull(TEXT("Pad keeps its editor ring"),Pad->GetPreview()))
	{
		TestFalse(TEXT("Retired pad shows nothing in play"),Pad->GetPreview()->IsProjectionShown());
		if (Pad->GetPreview()->GetGround()) { TestFalse(TEXT("No ring where nothing drops"),Pad->GetPreview()->GetGround()->IsVisible()); }
	}
	World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}
#endif
