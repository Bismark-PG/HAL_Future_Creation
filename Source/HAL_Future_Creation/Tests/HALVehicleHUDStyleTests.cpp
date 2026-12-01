#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../HALVehicleHUDStyleLibrary.h"
#include "../HALVehicleCatalog.h"
#include "Engine/SkeletalMesh.h"
#include "Components/Image.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHALVehicleHUDColorTest,"HAL.FutureCreation.UI.VehicleOutline.AreaColorAndSelection",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHALVehicleHUDColorTest::RunTest(const FString&)
{
	using namespace HALVehicleHUD;
	TArray<FColorAreaSample> Samples;
	for (int32 I=0; I<100; ++I) { Samples.Add({FColor::Blue,.01}); }
	Samples.Add({FColor(244,30,120),5}); Samples.Add({FColor(245,31,121),3});
	Samples.Add({FColor::Green,0}); Samples.Add({FColor::Green,-100}); Samples.Add({FColor::Green,std::numeric_limits<double>::quiet_NaN()});
	FLinearColor Dominant; TestTrue(TEXT("Valid weighted samples"),DominantColor(Samples,Dominant));
	TestTrue(TEXT("Surface area beats triangle/sample count and nearby shades share a bin"),Dominant.R>.8f && Dominant.B<.3f && Dominant.G<.03f);
	FLinearColor TieA,TieB; const TArray<FColorAreaSample> AB{{FColor::Red,1},{FColor::Blue,1}}, BA{{FColor::Blue,1},{FColor::Red,1}};
	DominantColor(AB,TieA); DominantColor(BA,TieB); TestTrue(TEXT("Tie independent of traversal order"),TieA.Equals(TieB));
	const FLinearColor Input(.02f,.2f,.1f,0), Bright=BrightOutline(Input);
	TestTrue(TEXT("Hue preserved and dark paint lifted for a visible opaque edge"),FMath::IsNearlyEqual(Input.LinearRGBToHSV().R,Bright.LinearRGBToHSV().R) && Bright.GetMax()>=.85f && Bright.A==1);
	auto* Catalog=NewObject<UHALVehicleCatalog>(); auto& A=Catalog->Vehicles.AddDefaulted_GetRef(); A.VehicleId=TEXT("A"); A.bHasHUDDominantColor=true; A.HUDDominantColor=FLinearColor::Red; A.HUDColorSource=NewObject<USkeletalMesh>();
	auto& B=Catalog->Vehicles.AddDefaulted_GetRef(); B.VehicleId=TEXT("B"); B.bHasHUDDominantColor=true; B.HUDDominantColor=FLinearColor::Blue; B.HUDColorSource=NewObject<USkeletalMesh>();
	FLinearColor Color;
	TestTrue(TEXT("First participant uses own selected car"),UHALVehicleHUDStyleLibrary::GetVehicleOutlineColor(Catalog,TEXT("A"),Color)&&Color.R>.8f&&Color.B==0);
	TestTrue(TEXT("Second participant can use another car simultaneously"),UHALVehicleHUDStyleLibrary::GetVehicleOutlineColor(Catalog,TEXT("B"),Color)&&Color.B>.8f&&Color.R==0);
	TestFalse(TEXT("Missing ID resets colour"),UHALVehicleHUDStyleLibrary::GetVehicleOutlineColor(Catalog,TEXT("Missing"),Color)); TestTrue(TEXT("No stale previous vehicle tint"),Color==FLinearColor::White);
	TestFalse(TEXT("Missing catalog is safe"),UHALVehicleHUDStyleLibrary::GetVehicleOutlineColor(nullptr,TEXT("A"),Color));
	TestFalse(TEXT("Plain image does not create a wrong material"),UHALVehicleHUDStyleLibrary::ApplyVehicleOutline(NewObject<UImage>(),Catalog,TEXT("A")));
	return true;
}
#endif
