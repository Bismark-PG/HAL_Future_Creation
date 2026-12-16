#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "../HALPracticePlayerCardWidget.h"
#include "AssetCompilingManager.h"
#include "Components/Image.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "ShaderCompiler.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPracticeCardGrayToneRenderTest, "HAL.RenderSmoke.PracticeCard.GrayTone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPracticeCardGrayToneRenderTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Requires a rendering RHI."));
		return true;
	}
	UClass* CardClass = LoadClass<UHALPracticePlayerCardWidget>(nullptr,
		TEXT("/Game/UI/GameFlow/Components/WBP_GF_PracticePlayerCard.WBP_GF_PracticePlayerCard_C"));
	if (!TestNotNull(TEXT("Saved player card Blueprint"), CardClass)) { return false; }
	TStrongObjectPtr<UGameInstance> GI(NewObject<UGameInstance>(GEngine));
	GI->InitializeStandalone();
	UWorld* World = GI->GetWorld();
	ON_SCOPE_EXIT { GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	TStrongObjectPtr<UHALPracticePlayerCardWidget> Card(CreateWidget<UHALPracticePlayerCardWidget>(GI.Get(), CardClass));
	if (!TestNotNull(TEXT("Player card instance"), Card.Get())) { return false; }
	auto* Image = Cast<UImage>(Card->GetWidgetFromName(TEXT("IMG_VehicleIcon")));
	if (!TestNotNull(TEXT("Vehicle icon image"), Image)) { return false; }

	const FIntPoint Size(376, 460);
	const FVector2D DrawSize(Size);
	const FString Output = FPaths::ProjectSavedDir() / TEXT("Diagnostics/PracticeCardGrayTone_20261217");
	IFileManager::Get().MakeDirectory(*Output, true);
	const FName ToneParameter(TEXT("IconGrayTone"));
	FWidgetRenderer Renderer(true, true);
	TStrongObjectPtr<UTextureRenderTarget2D> Target(FWidgetRenderer::CreateTargetFor(DrawSize, TF_Bilinear, true));
	TSharedPtr<SWidget> SlateCard;
	const auto Draw = [&](const TCHAR* Name, TArray<FColor>& Pixels)
	{
		if (!SlateCard.IsValid())
		{
			SlateCard = Card->TakeWidget();
		}
		Renderer.DrawWidget(Target.Get(), SlateCard.ToSharedRef(), 1.f, DrawSize, 0.f);
		FlushRenderingCommands();
		FReadSurfaceDataFlags Flags;
		Flags.SetLinearToGamma(false);
		if (!TestTrue(TEXT("Read all player-card pixels"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels, Flags)
			&& Pixels.Num() == Size.X * Size.Y)) { return false; }
		// The offscreen Slate target has one additional sRGB encoding on this readback path.
		for (FColor& Pixel : Pixels)
		{
			Pixel = FLinearColor::FromSRGBColor(Pixel).ToFColor(false);
		}
		if (Name)
		{
			TArray64<uint8> PNG;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, PNG);
			TestTrue(TEXT("Write local preview"), FFileHelper::SaveArrayToFile(PNG, *(Output / Name)));
		}
		return true;
	};
	const auto SetIcon = [&](int32 CarNumber)
	{
		const FString VehicleId = FString::Printf(TEXT("Car_%02d"), CarNumber);
		const FString Path = FString::Printf(TEXT("/Game/UI/UI_Textures/CarIcons/T_%s_Icon.T_%s_Icon"), *VehicleId, *VehicleId);
		auto* Icon = LoadObject<UTexture2D>(nullptr, *Path);
		if (!TestNotNull(VehicleId, Icon)) { return static_cast<UMaterialInstanceDynamic*>(nullptr); }
		const FText VehicleName = FText::FromString(FString::Printf(TEXT("CAR %02d"), CarNumber));
		Card->SetPlayerCardData(1, VehicleName, Icon, UHALPracticePlayerCardWidget::ResolveVehicleAccent(FName(*VehicleId)), true);
		Card->SetVehicleIconAppearance(0.f, 1.f, FVector2D(1., 1.), FVector2D::ZeroVector);
		FAssetCompilingManager::Get().FinishAllCompilation();
		Icon->WaitForStreaming();
		auto* MID = Image->GetDynamicMaterial();
		if (!TestNotNull(TEXT("Vehicle icon material instance"), MID)) { return MID; }
		TestEqual(TEXT("Vehicle texture override is the requested icon"),
			MID->K2_GetTextureParameterValue(TEXT("VehicleTexture")), static_cast<UTexture*>(Icon));
		if (auto* Resource = MID->GetMaterial()->GetMaterialResource(GMaxRHIShaderPlatform)) { Resource->FinishCompilation(); }
		if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
		FlushRenderingCommands();
		return MID;
	};
	const auto Luma = [&](const TArray<FColor>& Pixels, int32 X, int32 Y)
	{
		const FColor Pixel = Pixels[Y * Size.X + X];
		return .2126f * Pixel.R + .7152f * Pixel.G + .0722f * Pixel.B;
	};

	TArray<FColor> Before;
	TArray<FColor> After;
	// Warm up the widget's Slate brush resources before sampling a vehicle.
	if (!SetIcon(3) || !Draw(nullptr, After)) { return false; }
	auto* MID = SetIcon(12);
	if (!MID || !Draw(TEXT("Car12_After.png"), After)) { return false; }
	MID->SetVectorParameterValue(ToneParameter, FLinearColor::Transparent);
	if (!Draw(TEXT("Car12_Before.png"), Before)) { return false; }
	const float Body = Luma(After, 192, 248);
	const float Backdrop = Luma(After, 300, 150);
	const float Trim = Luma(After, 232, 264);
	TestTrue(TEXT("CAR 12's main body separates from its dark diamond"), Body - Backdrop > 55.f);
	TestTrue(TEXT("CAR 12's trim remains brighter than the body"), Trim - Body > 20.f);
	TestEqual(TEXT("A transparent part of the icon keeps the background color"), After[150 * Size.X + 300], Before[150 * Size.X + 300]);
	AddInfo(FString::Printf(TEXT("CAR 12 body %.1f -> %.1f, backdrop %.1f, trim %.1f"), Luma(Before, 192, 248), Body, Backdrop, Trim));

	MID = SetIcon(11);
	if (!TestNotNull(TEXT("CAR 11 material instance"), MID) || !Draw(TEXT("Car11_After.png"), After)) { return false; }
	const FLinearColor Tone = MID->K2_GetVectorParameterValue(ToneParameter);
	MID->SetVectorParameterValue(ToneParameter, FLinearColor::Transparent);
	if (!Draw(TEXT("Car11_Before.png"), Before)) { return false; }
	const float PreviousSeparation = FMath::Abs(Luma(Before, 192, 248) - Luma(Before, 184, 264));
	const float Separation = FMath::Abs(Luma(After, 192, 248) - Luma(After, 184, 264));
	TestTrue(TEXT("CAR 11's two original colors remain distinct in grayscale"), Separation > 45.f && Separation > PreviousSeparation + 30.f);
	AddInfo(FString::Printf(TEXT("CAR 11 grayscale separation %.1f -> %.1f"), PreviousSeparation, Separation));

	Card->SetVehicleIconAppearance(1.f, 1.f, FVector2D(1., 1.), FVector2D::ZeroVector);
	if (!Draw(nullptr, After)) { return false; }
	MID->SetVectorParameterValue(ToneParameter, Tone);
	if (!Draw(nullptr, Before)) { return false; }
	TestTrue(TEXT("The original color at full saturation ignores grayscale grading"), After == Before);
	MID = SetIcon(3);
	if (!TestNotNull(TEXT("CAR 03 material instance"), MID)) { return false; }
	TestTrue(TEXT("Switching to a standard icon restores the neutral grayscale"), MID->K2_GetVectorParameterValue(ToneParameter).Equals(FLinearColor::Transparent));
	return true;
}
#endif
