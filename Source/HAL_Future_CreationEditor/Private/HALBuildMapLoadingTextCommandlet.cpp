#include "HALBuildMapLoadingTextCommandlet.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/FileHelper.h"
#include "Misc/App.h"
#include "Misc/Parse.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "WidgetBlueprint.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	bool MapArtSave(UObject* Object)
	{
		Object->MarkPackageDirty(); FSavePackageArgs Args;
		Args.TopLevelFlags=RF_Public|RF_Standalone; Args.SaveFlags=SAVE_NoError;
		return UPackage::SavePackage(Object->GetPackage(),Object,
			*FPackageName::LongPackageNameToFilename(Object->GetPackage()->GetName(),FPackageName::GetAssetPackageExtension()),Args);
	}

	UTexture2D* MapArtTexture(const FString& Path,const FString& PNGPath,FIntPoint Size,const TArray<uint8>& Pixels)
	{
		auto& Images=FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		auto PNG=Images.CreateImageWrapper(EImageFormat::PNG);
		if (!PNG->SetRaw(Pixels.GetData(),Pixels.Num(),Size.X,Size.Y,ERGBFormat::Gray,8)
			|| !FFileHelper::SaveArrayToFile(PNG->GetCompressed(),*PNGPath)) { return nullptr; }
		auto* Texture=NewObject<UTexture2D>(CreatePackage(*Path),*FPackageName::GetShortName(Path),RF_Public|RF_Standalone);
		Texture->Source.Init(Size.X,Size.Y,1,1,TSF_G8,Pixels.GetData());
		Texture->SRGB=false; Texture->CompressionSettings=TC_Grayscale; Texture->MipGenSettings=TMGS_NoMipmaps;
		Texture->LODGroup=TEXTUREGROUP_UI; Texture->NeverStream=true;
		Texture->AddressX=TA_Clamp; Texture->AddressY=TA_Clamp; Texture->Filter=TF_Bilinear;
		Texture->AssetImportData=NewObject<UAssetImportData>(Texture); Texture->AssetImportData->Update(PNGPath);
		Texture->PostEditChange(); FAssetRegistryModule::AssetCreated(Texture);
		return Texture;
	}

	template<class T> T* MapArtNode(UMaterial* Material)
	{ auto* Node=NewObject<T>(Material); Material->GetExpressionCollection().AddExpression(Node); return Node; }

	UMaterial* MapArtMaterial(const FString& Path,UTexture2D* Shape,UTexture2D* Progress,FLinearColor TextColor)
	{
		auto* M=NewObject<UMaterial>(CreatePackage(*Path),*FPackageName::GetShortName(Path),RF_Public|RF_Standalone);
		M->MaterialDomain=MD_UI; M->BlendMode=BLEND_Translucent; M->SetShadingModel(MSM_Unlit);
		auto* ShapeNode=MapArtNode<UMaterialExpressionTextureSampleParameter2D>(M);
		ShapeNode->ParameterName=TEXT("ShapeTexture"); ShapeNode->Texture=Shape; ShapeNode->SamplerType=SAMPLERTYPE_LinearGrayscale;
		auto* TimeNode=MapArtNode<UMaterialExpressionTextureSampleParameter2D>(M);
		TimeNode->ParameterName=TEXT("ProgressTexture"); TimeNode->Texture=Progress; TimeNode->SamplerType=SAMPLERTYPE_LinearGrayscale;
		auto* Amount=MapArtNode<UMaterialExpressionScalarParameter>(M); Amount->ParameterName=TEXT("Progress"); Amount->DefaultValue=0;
		auto* Feather=MapArtNode<UMaterialExpressionScalarParameter>(M); Feather->ParameterName=TEXT("EdgeSoftness"); Feather->DefaultValue=.004f;
		auto* Color=MapArtNode<UMaterialExpressionVectorParameter>(M); Color->ParameterName=TEXT("TextColor"); Color->DefaultValue=TextColor;
		auto* Fill=MapArtNode<UMaterialExpressionCustom>(M); Fill->OutputType=CMOT_Float1;
		const auto Input=[&](const TCHAR* Name,UMaterialExpression* Node,int32 Output=0)
		{ auto& I=Fill->Inputs.AddDefaulted_GetRef(); I.InputName=Name; I.Input.Connect(Output,Node); };
		Fill->Inputs.Reset(); Input(TEXT("Shape"),ShapeNode,1); Input(TEXT("StrokeTime"),TimeNode,1);
		Input(TEXT("Progress"),Amount); Input(TEXT("EdgeSoftness"),Feather); Input(TEXT("TextAlpha"),Color,4);
		Fill->Code=TEXT("return Shape * TextAlpha * saturate((Progress-StrokeTime)/max(EdgeSoftness,0.00001)+0.5);");
		M->GetEditorOnlyData()->EmissiveColor.Connect(0,Color); M->GetEditorOnlyData()->Opacity.Connect(0,Fill);
		M->PostEditChange(); FAssetRegistryModule::AssetCreated(M); return M;
	}

	struct FMapInkBox
	{
		int32 Left,Top,Right,Bottom;
		FVector2D At(double X,double Y) const { return FVector2D(FMath::Lerp(double(Left),double(Right),X),FMath::Lerp(double(Top),double(Bottom),Y)); }
	};

	/** MAP has three disconnected glyphs. Keep the original alpha; only the reveal-time field is approximated by paths. */
	bool MapStrokeTimes(FIntPoint Size,const TArray<uint8>& Shape,TArray<uint8>& Times)
	{
		TArray<FMapInkBox> Boxes; bool bInGlyph=false;
		for (int32 X=0;X<Size.X;++X)
		{
			int32 Top=Size.Y,Bottom=-1;
			for (int32 Y=0;Y<Size.Y;++Y) if (Shape[Y*Size.X+X]>32) { Top=FMath::Min(Top,Y); Bottom=Y; }
			if (Bottom>=0)
			{
				if (!bInGlyph) { Boxes.Add({X,Top,X,Bottom}); }
				else { Boxes.Last().Right=X; Boxes.Last().Top=FMath::Min(Boxes.Last().Top,Top); Boxes.Last().Bottom=FMath::Max(Boxes.Last().Bottom,Bottom); }
			}
			bInGlyph=Bottom>=0;
		}
		if (Boxes.Num()!=3) { UE_LOG(LogTemp,Error,TEXT("Expected three separate MAP glyphs, found %d."),Boxes.Num()); return false; }
		TArray<TArray<FVector2D>> Strokes;
		const auto& M=Boxes[0]; const auto& A=Boxes[1]; const auto& P=Boxes[2];
		Strokes.Add({M.At(.12,1),M.At(.12,.04)});
		Strokes.Add({M.At(.12,.04),M.At(.5,.43)});
		Strokes.Add({M.At(.5,.43),M.At(.88,.04)});
		Strokes.Add({M.At(.88,.04),M.At(.88,1)});
		Strokes.Add({A.At(.13,1),A.At(.5,.05)});
		Strokes.Add({A.At(.5,.05),A.At(.87,1)});
		Strokes.Add({A.At(.25,.76),A.At(.75,.76)});
		Strokes.Add({P.At(.12,1),P.At(.12,.07)});
		Strokes.Add({P.At(.12,.07),P.At(.55,.07),P.At(.77,.12),P.At(.88,.23),P.At(.88,.36),P.At(.78,.48),P.At(.55,.53),P.At(.12,.53)});
		Times.Init(255,Shape.Num());
		for (int32 Y=0;Y<Size.Y;++Y) for (int32 X=0;X<Size.X;++X)
		{
			if (!Shape[Y*Size.X+X]) { continue; }
			const FVector2D Pixel(X+.5,Y+.5); double BestDistance=TNumericLimits<double>::Max(),Time=0;
			const int32 Glyph=X<=M.Right?0:X<=A.Right?1:2;
			const int32 First=Glyph==0?0:Glyph==1?4:7, Last=Glyph==0?4:Glyph==1?7:9;
			for (int32 S=First;S<Last;++S)
			{
				const auto& Path=Strokes[S]; double Total=0,Done=0;
				for (int32 I=1;I<Path.Num();++I) { Total+=(Path[I]-Path[I-1]).Length(); }
				for (int32 I=1;I<Path.Num();++I)
				{
					const FVector2D V=Path[I]-Path[I-1]; const double Length=V.Length();
					const double T=FMath::Clamp(FVector2D::DotProduct(Pixel-Path[I-1],V)/FMath::Max(V.SizeSquared(),.0001),0.,1.);
					const double Distance=(Pixel-Path[I-1]-V*T).SizeSquared();
					if (Distance<BestDistance)
					{ BestDistance=Distance; Time=(S+(Done+T*Length)/FMath::Max(Total,.0001))/9.; }
					Done+=Length;
				}
			}
			Times[Y*Size.X+X]=uint8(FMath::RoundToInt(3.+249.*FMath::Clamp(Time,0.,1.)));
		}
		return true;
	}
}

UHALBuildMapLoadingTextCommandlet::UHALBuildMapLoadingTextCommandlet()
{ IsClient=false; IsServer=false; IsEditor=true; LogToConsole=true; }

bool UHALBuildMapLoadingTextCommandlet::BuildAssets(const FString& WidgetAsset,const FString& DestinationFolder,const FString& SourceDirectory)
{
	return Main(FString::Printf(TEXT("-Widget=\"%s\" -Destination=\"%s\" -SourceDir=\"%s\""),*WidgetAsset,*DestinationFolder,*SourceDirectory))==0;
}

int32 UHALBuildMapLoadingTextCommandlet::Main(const FString& Params)
{
	FString WidgetPath,Destination,SourceDir;
	if (!FParse::Value(*Params,TEXT("Widget="),WidgetPath) || !FParse::Value(*Params,TEXT("Destination="),Destination)
		|| !FParse::Value(*Params,TEXT("SourceDir="),SourceDir))
	{ UE_LOG(LogTemp,Error,TEXT("Supply -Widget=<saved WBP> -Destination=<new /Game folder> -SourceDir=<source PNG folder> -AllowCommandletRendering.")); return 1; }
	const FString ShapePath=Destination/TEXT("T_UI_MAP_Shape"),TimePath=Destination/TEXT("T_UI_MAP_Progress"),MaterialPath=Destination/TEXT("M_UI_MAP_Reveal");
	for (const auto& Path:{ShapePath,TimePath,MaterialPath})
	{
		if (!Path.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(Path) || FPackageName::DoesPackageExist(Path))
		{ UE_LOG(LogTemp,Error,TEXT("Only new asset destinations are allowed: %s"),*Path); return 1; }
	}
	auto* Blueprint=LoadObject<UWidgetBlueprint>(nullptr,*WidgetPath);
	auto* Reference=Blueprint && Blueprint->WidgetTree?Blueprint->WidgetTree->FindWidget<UTextBlock>(TEXT("TXT_MAPReference")):nullptr;
	const auto* Slot=Reference?Cast<UCanvasPanelSlot>(Reference->Slot):nullptr;
	if (!Reference || !Slot || Reference->GetText().ToString()!=TEXT("MAP") || Reference->GetVisibility()!=ESlateVisibility::Collapsed)
	{ UE_LOG(LogTemp,Error,TEXT("Saved MAP reference is invalid. No WBP was changed.")); return 1; }
	if (!FSlateApplication::IsInitialized() || !FApp::CanEverRender())
	{ UE_LOG(LogTemp,Error,TEXT("Slate rendering is unavailable. Run BuildAssets in an initialized Editor session.")); return 1; }
	const FVector2D LogicalSize=Slot->GetSize(); constexpr float BakeScale=4.f;
	if (LogicalSize.X<=0 || LogicalSize.Y<=0 || LogicalSize.X*BakeScale>4096 || LogicalSize.Y*BakeScale>4096) { return 1; }
	const FIntPoint Size(FMath::CeilToInt(LogicalSize.X*BakeScale),FMath::CeilToInt(LogicalSize.Y*BakeScale));
	auto Text=SNew(STextBlock).Text(Reference->GetText()).Font(Reference->GetFont()).ColorAndOpacity(FLinearColor::White);
	FWidgetRenderer Renderer(false,true);
	TStrongObjectPtr<UTextureRenderTarget2D> Target(FWidgetRenderer::CreateTargetFor(FVector2D(Size),TF_Bilinear,false));
	Renderer.DrawWidget(Target.Get(),Text,BakeScale,FVector2D(Size),0.f);
	FlushRenderingCommands(); TArray<FColor> Pixels; FReadSurfaceDataFlags Flags; Flags.SetLinearToGamma(false);
	if (!Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags) || Pixels.Num()!=Size.X*Size.Y) { return 1; }
	TArray<uint8> Shape,Times; Shape.Reserve(Pixels.Num());
	for (const FColor& Pixel:Pixels) { Shape.Add(Pixel.A); }
	if (!MapStrokeTimes(Size,Shape,Times)) { return 1; }
	SourceDir=FPaths::ConvertRelativePathToFull(SourceDir); IFileManager::Get().MakeDirectory(*SourceDir,true);
	auto* ShapeAsset=MapArtTexture(ShapePath,SourceDir/TEXT("T_UI_MAP_Shape.png"),Size,Shape);
	auto* TimeAsset=MapArtTexture(TimePath,SourceDir/TEXT("T_UI_MAP_Progress.png"),Size,Times);
	if (!ShapeAsset || !TimeAsset) { return 1; }
	auto* Material=MapArtMaterial(MaterialPath,ShapeAsset,TimeAsset,Reference->GetColorAndOpacity().GetSpecifiedColor());
	FAssetCompilingManager::Get().FinishAllCompilation();
	if (!MapArtSave(ShapeAsset) || !MapArtSave(TimeAsset) || !MapArtSave(Material)) { return 1; }
	UE_LOG(LogTemp,Display,TEXT("MAP art created: %s (%d x %d); original WBP and font assets were not saved."),*MaterialPath,Size.X,Size.Y);
	return 0;
}
