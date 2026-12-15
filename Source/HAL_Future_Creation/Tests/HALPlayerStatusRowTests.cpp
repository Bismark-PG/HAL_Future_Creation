#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "../HALPlayerStatusRowWidget.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Misc/FileHelper.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"

struct FHALPlayerStatusRowTestAccess
{
	static void Age(UHALPlayerStatusRowWidget* W, double Seconds) { W->CoverStartedAt = FPlatformTime::Seconds() - Seconds; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPlayerStatusRowCoverRulesTest, "HAL.FutureCreation.GameFlow.PlayerStatusRow.EliminationCoverRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPlayerStatusRowCoverRulesTest::RunTest(const FString&)
{
	auto* Row = NewObject<UHALPlayerStatusRowWidget>(GetTransientPackage());
	const double T = 100.;
	Row->ApplyRoundLife(1, 2, EHALRoundLife::Alive, T);
	TestFalse(TEXT("Alive players have no cover"), Row->HasEliminationCover());
	Row->ApplyRoundLife(1, 2, EHALRoundLife::Eliminated, T);
	TestTrue(TEXT("A knockout seen live animates"), Row->IsCoverAnimating(T + .1));
	Row->ApplyRoundLife(1, 2, EHALRoundLife::Eliminated, T + .2);
	TestEqual(TEXT("Repeated views do not restart the sweep"), Row->GetCoverAge(T + .2), .2f, .001f);
	TestFalse(TEXT("The cover settles"), Row->IsCoverAnimating(T + Row->GetCoverDuration() + .01));
	TestTrue(TEXT("The settled cover stays"), Row->HasEliminationCover());

	Row->ApplyRoundLife(2, 2, EHALRoundLife::Eliminated, T);
	TestTrue(TEXT("A late view still shows the cover"), Row->HasEliminationCover());
	TestFalse(TEXT("A late view does not replay the sweep"), Row->IsCoverAnimating(T));
	Row->ApplyRoundLife(2, 2, EHALRoundLife::Alive, T);
	TestFalse(TEXT("An alive state clears the cover"), Row->HasEliminationCover());

	Row->ApplyRoundLife(3, 1, EHALRoundLife::Alive, T);
	Row->ApplyRoundLife(3, 1, EHALRoundLife::Forfeited, T);
	TestFalse(TEXT("Leaving the match is not an elimination"), Row->HasEliminationCover());
	Row->ApplyRoundLife(3, 4, EHALRoundLife::Eliminated, T);
	TestFalse(TEXT("A row reassigned to another player does not inherit the earlier alive state"), Row->IsCoverAnimating(T));
	Row->ApplyRoundLife(3, 0, EHALRoundLife::Eliminated, T);
	TestFalse(TEXT("An empty seat never shows the cover"), Row->HasEliminationCover());
	return true;
}

// Real RHI only: draws the production row Blueprint and checks the sweep direction on rendered pixels.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALPlayerStatusRowCoverRenderTest, "HAL.RenderSmoke.PlayerStatusRow.EliminationSweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHALPlayerStatusRowCoverRenderTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender()) { AddInfo(TEXT("Skipped without a renderer.")); return true; }
	UClass* Class = LoadClass<UHALPlayerStatusRowWidget>(nullptr, TEXT("/Game/UI/GameFlow/Components/WBP_GF_PlayerStatusRow.WBP_GF_PlayerStatusRow_C"));
	if (!TestNotNull(TEXT("Row Blueprint derives from the elimination row"), Class)) { return false; }
	TStrongObjectPtr<UGameInstance> GI(NewObject<UGameInstance>(GEngine)); GI->InitializeStandalone();
	UWorld* World = GI->GetWorld();
	ON_SCOPE_EXIT { GI->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	TStrongObjectPtr<UHALPlayerStatusRowWidget> Holder(CreateWidget<UHALPlayerStatusRowWidget>(GI.Get(), Class));
	auto* Row = Holder.Get();
	if (!TestNotNull(TEXT("Row widget"), Row)) { return false; }
	const FVector2D Size(420, 84);
	FWidgetRenderer Renderer(true);
	const FString Output = FPaths::ProjectSavedDir() / TEXT("Diagnostics/EliminationBanner");
	const auto Draw = [&](double Age, const TCHAR* Name, float Scale = 1.f)
	{
		const FVector2D DrawSize = Size * Scale;
		auto* Target = FWidgetRenderer::CreateTargetFor(DrawSize, TF_Bilinear, true);
		FHALPlayerStatusRowTestAccess::Age(Row, Age);
		Renderer.DrawWidget(Target, Row->TakeWidget(), Scale, DrawSize, 0.f);
		FlushRenderingCommands();
		TArray<FColor> Pixels;
		Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels);
		if (Name)
		{
			TArray64<uint8> PNG;
			FImageUtils::PNGCompressImageArray(int32(DrawSize.X), int32(DrawSize.Y), Pixels, PNG);
			FFileHelper::SaveArrayToFile(PNG, *(Output / Name));
		}
		return Pixels;
	};
	const auto Pink = [&](const TArray<FColor>& P, double X, double Y)
	{
		const FColor C = P[int32(Y * Size.Y) * int32(Size.X) + int32(X * Size.X)];
		return C.R > 180 && C.G < 90 && C.B > 70 && C.B < 210;
	};
	Row->ApplyRoundLife(1, 1, EHALRoundLife::Alive, FPlatformTime::Seconds());
	const auto Before = Draw(-1., TEXT("Row_0_Alive.png"));
	TestFalse(TEXT("No cover before the knockout"), Pink(Before, .1, .88));
	Row->ApplyRoundLife(1, 1, EHALRoundLife::Eliminated, FPlatformTime::Seconds());
	const auto Early = Draw(.05, TEXT("Row_1_Sweep.png"));
	TestTrue(TEXT("The sweep starts at the lower left"), Pink(Early, .1, .88));
	TestFalse(TEXT("The upper right is still uncovered"), Pink(Early, .94, .12));
	const auto Final = Draw(10., TEXT("Row_2_Settled.png"));
	TestTrue(TEXT("Settled cover keeps the lower left"), Pink(Final, .1, .88));
	TestTrue(TEXT("Settled cover reaches the upper right"), Pink(Final, .94, .12));

	// Isolate the cover so readback distinguishes the plate (red), stripe (white), and exposed background (black).
	Row->GetRootWidget()->SetVisibility(ESlateVisibility::Hidden);
	Row->DimOpacity = 0.f;
	Row->BlockColor = FLinearColor::Red;
	Row->EdgeColor = FLinearColor::White;
	Row->EliminatedText = FText::GetEmpty();
	const auto IsPartial = [](uint8 Value) { return Value > 0 && Value < 255; };
	for (const float Scale : {1.f, 2.f})
	{
		const int32 Width = int32(Size.X * Scale);
		const int32 Height = int32(Size.Y * Scale);
		const TArray<FColor> Settled = Draw(10., nullptr, Scale);
		const TArray<FColor> Sweeping = Draw(.05, nullptr, Scale);
		if (!TestEqual(TEXT("Settled readback size"), Settled.Num(), Width * Height) ||
			!TestEqual(TEXT("Sweeping readback size"), Sweeping.Num(), Width * Height))
		{
			return false;
		}

		int32 MaxPlateFringe = 0, MaxFrontFringe = 0, MaxStripeFringe = 0;
		for (int32 X = Width / 4; X < Width / 2; ++X)
		{
			int32 Partial = 0;
			for (int32 Y = 0; Y < Height / 6; ++Y)
			{
				Partial += IsPartial(Settled[Y * Width + X].R);
			}
			MaxPlateFringe = FMath::Max(MaxPlateFringe, Partial);
		}
		for (int32 Y = Height * 2 / 5; Y < Height * 3 / 5; ++Y)
		{
			int32 Front = 0, Stripe = 0;
			bool bPastSolidStripe = false;
			for (int32 X = Width / 10; X < Width / 2; ++X)
			{
				const FColor Pixel = Sweeping[Y * Width + X];
				bPastSolidStripe |= Pixel.G == 255;
				Front += bPastSolidStripe && IsPartial(Pixel.R);
				Stripe += !bPastSolidStripe && IsPartial(Pixel.G);
			}
			MaxFrontFringe = FMath::Max(MaxFrontFringe, Front);
			MaxStripeFringe = FMath::Max(MaxStripeFringe, Stripe);
		}
		// A slanted one-pixel fringe can intersect two pixel centers along an axis.
		TestTrue(FString::Printf(TEXT("Plate fringe spans 1–2 pixels at %.0fx (got %d)"), Scale, MaxPlateFringe), MaxPlateFringe >= 1 && MaxPlateFringe <= 2);
		TestTrue(FString::Printf(TEXT("Sweep front fringe spans 1–2 pixels at %.0fx (got %d)"), Scale, MaxFrontFringe), MaxFrontFringe >= 1 && MaxFrontFringe <= 2);
		TestTrue(FString::Printf(TEXT("Bright stripe fringe spans 1–2 pixels at %.0fx (got %d)"), Scale, MaxStripeFringe), MaxStripeFringe >= 1 && MaxStripeFringe <= 2);
	}
	return true;
}
#endif
