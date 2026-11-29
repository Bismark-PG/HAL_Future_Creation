#include "HALCameraTuningSession.h"
#if WITH_EDITOR
#include "../TestVehiclePawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace
{
	UHALCameraConfig* Scratch(UHALCameraConfig* Source)
	{
		auto* Result = DuplicateObject<UHALCameraConfig>(Source, GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), Source->GetClass(), TEXT("CameraTrial")));
		Result->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
		Result->SetFlags(RF_Transient);
		return Result;
	}
}

TConstArrayView<FHALCameraField> FHALCameraTuningSession::Fields()
{
#define FIELD(Group, Label, Member, Min, Max, Step) { TEXT(Group), TEXT(Label), Min, Max, Step, \
	[](const UHALCameraConfig& C) -> double { return C.Member; }, \
	[](UHALCameraConfig& C, double Value) { C.Member = static_cast<decltype(C.Member)>(Value); } }
	static const FHALCameraField All[] = {
		{ TEXT("构图"), TEXT("俯仰角 (°)"), -90, -12, 1,
			[](const UHALCameraConfig& C) { return C.BaseCamera.BoomTransform.Rotator().Pitch; },
			[](UHALCameraConfig& C, double V) { auto R = C.BaseCamera.BoomTransform.Rotator(); R.Pitch = V; C.BaseCamera.BoomTransform.SetRotation(R.Quaternion()); } },
		FIELD("构图", "水平视野 (°)", BaseCamera.FieldOfView, 5, 150, 1),
		FIELD("构图", "基础距离 (cm)", BaseCamera.TargetArmLength, 100, 20000, 25),
		FIELD("构图", "最近距离 (cm)", MinimumDistance, 100, 20000, 25),
		FIELD("构图", "最远距离 (cm)", MaximumDistance, 100, 20000, 25),
		FIELD("构图", "目标框宽", TargetFrameSize.X, 0.1, 0.95, 0.01),
		FIELD("构图", "目标框高", TargetFrameSize.Y, 0.1, 0.95, 0.01),
		FIELD("构图", "本车软框宽", SoftFrameSize.X, 0.1, 0.9, 0.01),
		FIELD("构图", "本车软框高", SoftFrameSize.Y, 0.1, 0.9, 0.01),
		FIELD("构图", "本车硬框宽", HardFrameSize.X, 0.1, 0.95, 0.01),
		FIELD("构图", "本车硬框高", HardFrameSize.Y, 0.1, 0.95, 0.01),
		FIELD("构图", "本车边距", OwnScreenPadding, 0, 0.1, 0.005),
		FIELD("目标", "本车权重", OwnWeight, 0.1, 10, 0.1),
		FIELD("目标", "主球权重", MainBall.Weight, 0, 10, 0.1),
		FIELD("目标", "主球全权距离 (cm)", MainBall.FullWeightDistance, 0, 99999, 50),
		FIELD("目标", "主球忽略距离 (cm)", MainBall.ZeroWeightDistance, 1, 100000, 50),
		FIELD("目标", "主球拉远影响", MainBall.ZoomInfluence, 0, 1, 0.05),
		FIELD("目标", "对手权重", OtherPlayers.Weight, 0, 10, 0.1),
		FIELD("目标", "对手全权距离 (cm)", OtherPlayers.FullWeightDistance, 0, 99999, 50),
		FIELD("目标", "对手忽略距离 (cm)", OtherPlayers.ZeroWeightDistance, 1, 100000, 50),
		FIELD("目标", "对手拉远影响", OtherPlayers.ZoomInfluence, 0, 1, 0.05),
		FIELD("目标", "权重响应 (s)", WeightResponseSeconds, 0.01, 2, 0.01),
		FIELD("跟随", "焦点响应 (s)", FocusResponseSeconds, 0, 3, 0.01),
		FIELD("跟随", "拉远响应 (s)", ZoomOutResponseSeconds, 0, 3, 0.01),
		FIELD("跟随", "收近响应 (s)", ZoomInResponseSeconds, 0, 3, 0.01),
		FIELD("跟随", "距离死区 (cm)", DistanceDeadZone, 0, 300, 1),
		FIELD("跟随", "高度响应 (s)", HeightResponseSeconds, 0, 3, 0.01),
		FIELD("跟随", "最大高度滞后 (cm)", MaximumHeightLag, 0, 2000, 10),
		FIELD("跟随", "目标高度上限 (cm)", TargetHeightLimit, 0, 10000, 10),
		FIELD("观察", "摇杆死区", StickDeadZone, 0, 0.9, 0.01),
		FIELD("观察", "摇杆响应指数", StickExponent, 0.1, 4, 0.05),
		FIELD("观察", "横向速度 (屏/s)", StickSpeed.X, 0.01, 2, 0.01),
		FIELD("观察", "纵向速度 (屏/s)", StickSpeed.Y, 0.01, 2, 0.01),
		FIELD("观察", "横向最大偏移", MaximumManualOffset.X, 0, 0.45, 0.01),
		FIELD("观察", "纵向最大偏移", MaximumManualOffset.Y, 0, 0.45, 0.01),
		FIELD("观察", "松手等待 (s)", ReturnDelaySeconds, 0, 5, 0.05),
		FIELD("观察", "回中响应 (s)", ReturnResponseSeconds, 0, 3, 0.01),
	};
#undef FIELD
	return All;
}

UHALCameraConfig* FHALCameraTuningSession::ProfileFor(const APlayerController* Controller)
{
	const auto* Vehicle = Controller ? Cast<ATestVehiclePawn>(Controller->GetPawn()) : nullptr;
	const UVehicleDefinition* Definition = Vehicle ? Vehicle->GetVehicleDefinition() : nullptr;
	if (Definition && Definition->LocalConfig) { return Definition->LocalConfig->CameraProfile; }
	// Entry/selection and the editor tab can be opened before a vehicle exists.
	return LoadObject<UHALCameraConfig>(nullptr, TEXT("/Game/Data/Camera/DA_Camera_Default.DA_Camera_Default"));
}

FHALCameraTuningSession::FHALCameraTuningSession(UHALCameraConfig* InSource)
	: Asset(InSource), Baseline(Scratch(InSource)), Draft(Scratch(InSource))
{
	if (FPackageName::DoesPackageExist(InSource->GetPackage()->GetName(), &Filename))
	{
		Fingerprint = FMD5Hash::HashFile(*Filename);
	}
}

bool FHALCameraTuningSession::HasEdits() const
{
	for (const auto& Field : Fields())
	{
		if (Field.Read(*Draft) != Field.Read(*Baseline)) { return true; }
	}
	return false;
}

void FHALCameraTuningSession::Discard()
{
	Baseline.Reset(Scratch(Asset.Get()));
	Draft.Reset(Scratch(Asset.Get()));
}

bool FHALCameraTuningSession::Save(FString& Message)
{
	if (!Draft->Validate(Message)) { return false; }
	if (!HasEdits()) { Message = TEXT("试调值与 DA 一致"); return false; }
	UPackage* Package = Asset->GetPackage();
	if (Filename.IsEmpty() || !Fingerprint.IsValid() || Package->IsDirty() ||
		IFileManager::Get().IsReadOnly(*Filename) || FMD5Hash::HashFile(*Filename) != Fingerprint)
	{
		Message = TEXT("DA 有未保存修改、已在磁盘更改或不可写。请检查资产后重新打开面板。");
		return false;
	}
	// Only transfer fields edited here. Keep asset references, migration data and project overrides.
	auto Merged = TStrongObjectPtr<UHALCameraConfig>(Scratch(Asset.Get()));
	for (const auto& Field : Fields())
	{
		if (Field.Read(*Draft) == Field.Read(*Baseline)) { continue; }
		if (Field.Read(*Asset) != Field.Read(*Baseline))
		{
			Message = FString::Printf(TEXT("DA 中的「%s」已被修改，请重新对比。"), Field.Label);
			return false;
		}
		Field.Write(*Merged, Field.Read(*Draft));
	}
	if (!Merged->Validate(Message)) { return false; }
	Package->FullyLoad();
	const TStrongObjectPtr<UHALCameraConfig> Before(Scratch(Asset.Get()));
	auto Transfer = [&](const UHALCameraConfig& From)
	{
		for (const auto& Field : Fields())
		{
			if (Field.Read(*Draft) != Field.Read(*Baseline)) { Field.Write(*Asset, Field.Read(From)); }
		}
	};
	Asset->Modify(false);
	Transfer(*Merged);
	Asset->PostEditChange();
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	if (!UPackage::SavePackage(Package, Asset.Get(), *Filename, Args))
	{
		Transfer(*Before);
		Asset->PostEditChange();
		Package->SetDirtyFlag(false);
		Message = TEXT("保存失败，已还原内存中的 DA；试调值仍可继续编辑。");
		return false;
	}
	Fingerprint = FMD5Hash::HashFile(*Filename);
	Discard();
	Message = FString::Printf(TEXT("已写回 %s"), *Asset->GetName());
	return true;
}
#endif
