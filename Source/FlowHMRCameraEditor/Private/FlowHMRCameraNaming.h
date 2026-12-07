#pragma once

#include "CoreMinimal.h"

/** Asset names shared by the import commandlet and the interactive import: <Prefix><Name>. */
namespace FlowHMR::Naming
{
	inline const TCHAR* const TakeAssetPrefix = TEXT("CT_");
	inline const TCHAR* const LevelSequenceAssetPrefix = TEXT("LS_");
	inline const TCHAR* const CameraAnimAssetPrefix = TEXT("CAS_");

	/**
	 * Name of the directory holding Filename, made usable in an asset name (characters that are not allowed, including
	 * dots, become '_', so "take.v2" gives "take_v2"). Empty for a file at a drive root.
	 */
	FString GetSourceDirectoryName(const FString& Filename);

	/**
	 * Take name the import window proposes: CT_<GetSourceDirectoryName> for a camera.json (every FlowHMR export is called
	 * camera.json, so the file name says nothing), or CT_<file name> for a file with another name. Empty if neither gives
	 * a usable name.
	 *
	 * The import commandlet always uses the directory name instead, as documented for its -Name argument, so a scripted
	 * run's asset names do not depend on what the export file is called.
	 */
	FString GetDefaultTakeName(const FString& Filename);

	/** Result of CheckTakeName. */
	enum class ETakeNameCheck : uint8
	{
		/** Nothing is at the destination yet. */
		Free,
		/** A camera take of this name exists and will be overwritten. */
		ReplacesTake,
		/** The name cannot be used. */
		Invalid,
	};

	/**
	 * Whether a take can be created as PackagePath/AssetName. OutMessage explains the result: the path that will be
	 * created, the take that will be replaced, or why the name cannot be used. Existing assets are looked up in the asset
	 * registry, so an asset that is not loaded is found too.
	 */
	ETakeNameCheck CheckTakeName(const FString& PackagePath, const FString& AssetName, FText& OutMessage);
}
