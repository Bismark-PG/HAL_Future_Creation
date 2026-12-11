#if WITH_DEV_AUTOMATION_TESTS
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

	// Pad meshes are laid on their thinnest axis, whichever it is, with the +axis face on top at the asked height.
	const auto Fits = [this](const FBox& Box, double Diameter, double Thickness, double Top, double ExpectedHeight)
	{
		FTransform T; if (!TestTrue(TEXT("Mesh with volume fits"),AHALPickupPad::FitFlat(Box,Diameter,Thickness,Top,T))) { return; }
		const FBox Placed = Box.TransformBy(T); const FVector Size = Placed.GetSize();
		TestTrue(TEXT("Top face sits at the asked height"),FMath::IsNearlyEqual(Placed.Max.Z,Top,.01));
		TestTrue(TEXT("Widest side matches the diameter"),FMath::IsNearlyEqual(FMath::Max(Size.X,Size.Y),Diameter,.01));
		TestTrue(TEXT("Height is the asked thickness or the mesh's own proportion"),FMath::IsNearlyEqual(Size.Z,ExpectedHeight,.01));
		TestTrue(TEXT("Centred on the pad"),FMath::Abs(Placed.GetCenter().X) < .01 && FMath::Abs(Placed.GetCenter().Y) < .01);
	};
	Fits(FBox(FVector(150,-527,-535),FVector(500,527,535)),500,3,3.2,3);      // special-ball casting: X is the thickness
	Fits(FBox(FVector(-500,-500,-100),FVector(500,500,5)),500,8,8.2,8);       // plate modelled flat: Z is the thickness
	Fits(FBox(FVector(-113,-1,-113),FVector(113,3,113)),420,0,40,4.*420/226); // upright ring, proportions kept
	FTransform Casting; AHALPickupPad::FitFlat(FBox(FVector(150,-527,-535),FVector(500,527,535)),500,3,3.2,Casting);
	TestTrue(TEXT("Casting keeps its original facing"),Casting.GetRotation().Equals(FRotator(90,0,0).Quaternion(),1e-4));
	FTransform Unused; TestFalse(TEXT("Flat box is rejected"),AHALPickupPad::FitFlat(FBox(FVector(-1,-1,0),FVector(1,1,0)),500,3,3,Unused));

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
	auto* Pad = World->SpawnActor<AHALPickupPad>();
	if (TestNotNull(TEXT("Pad spawns"),Pad) && TestNotNull(TEXT("Pad has an announcement icon"),Pad->GetPreview()))
	{
		const auto* Idle = Pad->GetPreview();
		TestTrue(TEXT("Idle pad keeps only its floor ring"),Idle->IsIdle() && Idle->IsProjectionShown() && !Idle->IsPreview());
		TestEqual(TEXT("Pad ring uses the project radius"),Idle->GetGroundRadius(),FMath::Clamp(Settings->GroundRadius,10.f,1000.f));
		if (Idle->GetPanel()) { TestTrue(TEXT("No hologram on an idle pad"),!Idle->GetPanel()->IsVisible() && Idle->GetGround()->IsVisible()); }
		TestNull(TEXT("Pad draws no model"),Pad->FindComponentByClass<UStaticMeshComponent>()->GetStaticMesh().Get());
	}
	World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	return true;
}
#endif
