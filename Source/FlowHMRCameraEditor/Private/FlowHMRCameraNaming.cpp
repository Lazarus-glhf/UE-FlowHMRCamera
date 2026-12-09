#include "FlowHMRCameraNaming.h"
#include "FlowHMRCameraTake.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "FileHelpers.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"

#define LOCTEXT_NAMESPACE "FlowHMRCameraNaming"

namespace FlowHMR::Naming
{
	/** Name of the directory holding Filename, made usable in an asset name. Empty for a file at a drive root. */
	static FString GetSourceDirectoryName(const FString& Filename)
	{
		// GetCleanFilename, not GetBaseFilename: a directory has no extension to strip, so "take.v2" must stay whole.
		return ObjectTools::SanitizeObjectName(FPaths::GetCleanFilename(FPaths::GetPath(Filename)));
	}
}

FString FlowHMR::Naming::GetTakeBaseName(const FString& TakeAssetName)
{
	return TakeAssetName.StartsWith(TakeAssetPrefix, ESearchCase::CaseSensitive) && TakeAssetName.Len() > FCString::Strlen(TakeAssetPrefix)
		? TakeAssetName.RightChop(FCString::Strlen(TakeAssetPrefix))
		: TakeAssetName;
}

FString FlowHMR::Naming::GetDefaultTakeName(const FString& Filename)
{
	const FString FileName = FPaths::GetBaseFilename(Filename);
	const FString BaseName = FileName.Equals(TEXT("camera"), ESearchCase::IgnoreCase)
		? GetSourceDirectoryName(Filename)
		: ObjectTools::SanitizeObjectName(FileName);
	return BaseName.IsEmpty() ? FString() : TakeAssetPrefix + BaseName;
}

FlowHMR::Naming::ETakeNameCheck FlowHMR::Naming::CheckTakeName(const FString& PackagePath, const FString& AssetName, FText& OutMessage)
{
	if (AssetName.IsEmpty())
	{
		OutMessage = LOCTEXT("NameEmpty", "请输入资产名。");
		return ETakeNameCheck::Invalid;
	}

	FText Reason;
	if (!FName::IsValidXName(AssetName, INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS, &Reason))
	{
		OutMessage = Reason;
		return ETakeNameCheck::Invalid;
	}

	const FString PackageName = PackagePath / AssetName;
	if (!FPackageName::IsValidLongPackageName(PackageName, /*bIncludeReadOnlyRoots*/ false, &Reason))
	{
		OutMessage = Reason;
		return ETakeNameCheck::Invalid;
	}
	if (FEditorFileUtils::IsMapPackageAsset(PackageName))
	{
		OutMessage = LOCTEXT("NameIsMap", "该目录里已有同名关卡。");
		return ETakeNameCheck::Invalid;
	}

	TArray<FAssetData> Assets;
	IAssetRegistry::GetChecked().GetAssetsByPackageName(FName(*PackageName), Assets);
	const FName ObjectName(*AssetName);
	for (const FAssetData& Asset : Assets)
	{
		if (Asset.AssetName != ObjectName || Asset.AssetClassPath != UFlowHMRCameraTake::StaticClass()->GetClassPathName())
		{
			OutMessage = FText::Format(LOCTEXT("NameTaken", "{0} 已经是一个 {1} 资产，请换一个名字。"),
				FText::FromString(PackageName), FText::FromName(Asset.AssetClassPath.GetAssetName()));
			return ETakeNameCheck::Invalid;
		}
	}
	if (!Assets.IsEmpty())
	{
		OutMessage = FText::Format(LOCTEXT("NameReplaces", "将覆盖已有的相机 Take {0}（保留它的 Edits）。"),
			FText::FromString(PackageName));
		return ETakeNameCheck::ReplacesTake;
	}

	OutMessage = FText::Format(LOCTEXT("NameFree", "将新建 {0}"), FText::FromString(PackageName));
	return ETakeNameCheck::Free;
}

#undef LOCTEXT_NAMESPACE
