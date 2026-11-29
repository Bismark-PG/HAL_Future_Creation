#include "HALTuningAssetWriter.h"
#if WITH_EDITOR
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/SavePackage.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

FHALTuningAssetWriter::FHALTuningAssetWriter(UObject& Asset)
{
	if (FPackageName::DoesPackageExist(Asset.GetPackage()->GetName(), &Filename))
	{
		Filename = FPaths::ConvertRelativePathToFull(Filename);
		Fingerprint = FMD5Hash::HashFile(*Filename);
	}
}

bool FHALTuningAssetWriter::Save(UObject& Asset, TFunctionRef<void()> Apply, TFunctionRef<void()> Rollback, FString& Message)
{
	UPackage* Package = Asset.GetPackage();
	if (Filename.IsEmpty() || !Fingerprint.IsValid() || Package->IsDirty() || IFileManager::Get().IsReadOnly(*Filename))
	{
		Message = TEXT("请先保存 DA 的其他修改，并确认文件可写。试调值已保留。");
		return false;
	}
	const FSystemWideCriticalSection Writer(TEXT("HALCameraTuner-") + FMD5::HashAnsiString(*Filename.ToLower()));
	if (!Writer.IsValid())
	{
		Message = TEXT("另一个窗口正在写回这个 DA。试调值已保留，请稍后重试。");
		return false;
	}
	{
		TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Filename));
		FPackageFileSummary Summary;
		if (Reader) { *Reader << Summary; }
		if (!Reader || Reader->IsError() || Summary.GetSavedHash() != Package->GetSavedHash() || FMD5Hash::HashFile(*Filename) != Fingerprint)
		{
			Message = TEXT("磁盘上的 DA 版本已变化或无法读取。试调值已保留，请核对磁盘版本后再调参。");
			return false;
		}
	}
	Package->FullyLoad();
#if PLATFORM_WINDOWS
	ResetLoadersForSave(Package, *Filename);
	const HANDLE Handle = ::CreateFileW(*Filename, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (Handle == INVALID_HANDLE_VALUE)
	{
		Message = TEXT("无法替换 DA 文件。请解除文件占用或检查写入权限，再点「写回 DA」。试调值已保留。");
		return false;
	}
	::CloseHandle(Handle);
#endif
	Asset.Modify(false);
	Apply();
	Asset.PostEditChange();
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	// A late lock must report an ordinary save error in uncooked -game windows.
	Args.Error = GLog;
	Args.SaveFlags = SAVE_NoError;
	if (!UPackage::SavePackage(Package, &Asset, *Filename, Args))
	{
		Rollback();
		Asset.PostEditChange();
		Package->SetDirtyFlag(false);
		Message = TEXT("写回失败。请检查文件占用和目录权限后重试。试调值已保留。");
		return false;
	}
	Fingerprint = FMD5Hash::HashFile(*Filename);
	Message = FString::Printf(TEXT("已写回 %s"), *Asset.GetName());
	return true;
}
#endif
