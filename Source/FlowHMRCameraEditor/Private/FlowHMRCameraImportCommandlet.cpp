#include "FlowHMRCameraImportCommandlet.h"
#include "FlowHMRCameraBakeLibrary.h"
#include "FlowHMRCameraBakeUtils.h"
#include "FlowHMRCameraImporter.h"
#include "FlowHMRCameraNaming.h"
#include "FlowHMRCameraTake.h"
#include "Algo/Count.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CameraAnimationSequence.h"
#include "LevelSequence.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraImportCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogFlowHMRCameraCommandlet, Log, All);

namespace FlowHMR::ImportCommandlet
{
	using Naming::TakeAssetPrefix;
	using Naming::LevelSequenceAssetPrefix;
	using Naming::CameraAnimAssetPrefix;

	/** Command line of the FlowHMRCameraImport commandlet (see UFlowHMRCameraImportCommandlet). */
	struct FImportCommandletArgs
	{
		/** Full path of the camera.json. */
		FString JsonPath;
		/** Package path the assets are created in. */
		FString Dest = TEXT("/Game/FlowHMR");
		/**
		 * Base asset name; defaults to the name of the directory holding the camera.json, made usable in an asset name
		 * (see Naming::GetSourceDirectoryName). Unlike the import window, the default never depends on the file name.
		 */
		FString Name;
		int32 FrameStart = 0;
		int32 FrameEnd = -1;
		bool bBakeLevelSequence = true;
		bool bBakeCameraAnims = true;
		bool bCameraAnimFocalLength = false;
		FFlowHMRKeyReductionOptions KeyReduction;
	};

	bool ParseCommandletArgs(const FString& Params, FImportCommandletArgs& OutArgs)
	{
		if (!FParse::Value(*Params, TEXT("Json="), OutArgs.JsonPath, /*bShouldStopOnSeparator*/ false))
		{
			UE_LOG(LogFlowHMRCameraCommandlet, Error, TEXT("Missing -Json=<path to camera.json>."));
			return false;
		}
		if (FPaths::IsRelative(OutArgs.JsonPath))
		{
			OutArgs.JsonPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), OutArgs.JsonPath);
		}

		FParse::Value(*Params, TEXT("Dest="), OutArgs.Dest, /*bShouldStopOnSeparator*/ false);
		if (!FParse::Value(*Params, TEXT("Name="), OutArgs.Name, /*bShouldStopOnSeparator*/ false))
		{
			OutArgs.Name = Naming::GetSourceDirectoryName(OutArgs.JsonPath);
		}

		FParse::Value(*Params, TEXT("FrameStart="), OutArgs.FrameStart);
		FParse::Value(*Params, TEXT("FrameEnd="), OutArgs.FrameEnd);
		OutArgs.bBakeLevelSequence = !FParse::Param(*Params, TEXT("NoLevelSequence"));
		OutArgs.bBakeCameraAnims = !FParse::Param(*Params, TEXT("NoCameraAnims"));
		OutArgs.bCameraAnimFocalLength = FParse::Param(*Params, TEXT("CameraAnimFocal"));
		OutArgs.KeyReduction.bReduceKeys = !FParse::Param(*Params, TEXT("NoKeyReduction"));
		FParse::Value(*Params, TEXT("LocationTolerance="), OutArgs.KeyReduction.LocationTolerance);
		FParse::Value(*Params, TEXT("RotationTolerance="), OutArgs.KeyReduction.RotationTolerance);
		FParse::Value(*Params, TEXT("FocalTolerance="), OutArgs.KeyReduction.FocalLengthTolerance);
		return true;
	}

	bool SaveAsset(UObject* Asset)
	{
		UPackage* Package = Asset->GetPackage();
		const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());

		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		const bool bSaved = UPackage::SavePackage(Package, Asset, *Filename, Args);
		UE_LOG(LogFlowHMRCameraCommandlet, Display, TEXT("%s %s"), bSaved ? TEXT("Saved") : TEXT("FAILED to save"), *Filename);
		return bSaved;
	}

	/** The take asset at PackagePath/AssetName, loaded if it is not in memory yet; null if there is none. */
	UFlowHMRCameraTake* FindExistingTake(const FString& PackagePath, const FString& AssetName)
	{
		const FString ObjectPath = FString::Printf(TEXT("%s/%s.%s"), *PackagePath, *AssetName, *AssetName);
		if (UFlowHMRCameraTake* Take = FindObject<UFlowHMRCameraTake>(nullptr, *ObjectPath))
		{
			return Take;
		}
		return FPackageName::DoesPackageExist(PackagePath / AssetName) ? LoadObject<UFlowHMRCameraTake>(nullptr, *ObjectPath) : nullptr;
	}

	/**
	 * Imports the camera.json into <Dest>/CT_<Name>; null on failure. The file is parsed first, so a bad file leaves an
	 * existing take untouched. Re-running into an existing take keeps the settings edited on it (sensor width,
	 * classification thresholds, edits), as a re-import does. The frame range always comes from the command line.
	 */
	UFlowHMRCameraTake* ImportTake(const FImportCommandletArgs& Args)
	{
		const FString TakeName = TakeAssetPrefix + Args.Name;
		const UFlowHMRCameraTake* ExistingTake = FindExistingTake(Args.Dest, TakeName);

		FFlowHMRCameraImportOptions Options = ExistingTake ? ExistingTake->ImportOptions : FFlowHMRCameraImportOptions();
		Options.FrameStart = Args.FrameStart;
		Options.FrameEnd = Args.FrameEnd;

		FFlowHMRParsedCamera Parsed;
		FString Error;
		if (!ParseCameraJsonFile(Args.JsonPath, Options, Parsed, Error))
		{
			UE_LOG(LogFlowHMRCameraCommandlet, Error, TEXT("Import failed: %s"), *Error);
			return nullptr;
		}

		UFlowHMRCameraTake* Take = NewObject<UFlowHMRCameraTake>(GetTransientPackage(), NAME_None,
			RF_Public | RF_Standalone | RF_Transactional);
		if (ExistingTake)
		{
			Take->SensorWidth = ExistingTake->SensorWidth;
			Take->SetEdits(ExistingTake->DuplicateEdits(Take));
		}
		ApplyParsedCamera(Parsed, *Take);
		return UFlowHMRCameraBakeLibrary::MoveToAssetPackage(Take, Args.Dest, TakeName) ? Take : nullptr;
	}

	void LogImportedTake(const UFlowHMRCameraTake& Take)
	{
		const FString Degraded = Take.bQualityDegraded ? FString::Printf(TEXT(", degraded: %s"), *Take.QualityReason) : FString();
		UE_LOG(LogFlowHMRCameraCommandlet, Display,
			TEXT("Imported job '%s' frames [%d, %d) -> %d shots (source frame offset %d, quality %s%s, %d edits)."),
			*Take.JobId, Take.FrameStart, Take.FrameEnd, Take.Shots.Num(), Take.SourceTrackStart, *Take.QualityStatus, *Degraded,
			Take.Edits.Num());

		// What the bakes use: the processed data, with how far the edits moved it from the imported data.
		for (const FFlowHMRCameraShotChanges& Shot : Take.ShotChanges)
		{
			UE_LOG(LogFlowHMRCameraCommandlet, Display, TEXT("  shot %3d  frames [%4d, %4d)  keys %4d  %-8s  edited keys %4d"),
				Shot.ShotId, Shot.StartFrame, Shot.EndFrame, Shot.NumKeys,
				*StaticEnum<EFlowHMRShotKind>()->GetNameStringByValue(static_cast<int64>(Shot.Kind)), Shot.ChangedKeys);
		}
	}

	/** Bakes and saves <Dest>/LS_<Name>. */
	bool BakeAndSaveLevelSequence(UFlowHMRCameraTake& Take, const FImportCommandletArgs& Args)
	{
		FFlowHMRLevelSequenceBakeOptions Options;
		Options.KeyReduction = Args.KeyReduction;
		ULevelSequence* Sequence = UFlowHMRCameraBakeLibrary::BakeLevelSequenceAsset(&Take, Args.Dest,
			LevelSequenceAssetPrefix + Args.Name, Options);
		return Sequence && SaveAsset(Sequence);
	}

	/** Bakes and saves <Dest>/CAS_<Name>_Shot<id>. Fails if any camera animation is not baked or saved. */
	bool BakeAndSaveCameraAnims(UFlowHMRCameraTake& Take, const FImportCommandletArgs& Args)
	{
		const TArray<UCameraAnimationSequence*> CameraAnims = UFlowHMRCameraBakeLibrary::BakeCameraAnimationSequenceAssets(&Take,
			Args.Dest, CameraAnimAssetPrefix + Args.Name, Args.bCameraAnimFocalLength, Args.KeyReduction);

		bool bAllSaved = true;
		for (UCameraAnimationSequence* CameraAnim : CameraAnims)
		{
			bAllSaved &= SaveAsset(CameraAnim);
		}

		// The library skips (and logs) shots it could not bake; a missing camera animation fails the run.
		const int32 Expected = Algo::CountIf(Take.GetShots(EFlowHMRCameraData::Processed), &Bake::ShouldBakeCameraAnimation);
		if (CameraAnims.Num() != Expected)
		{
			UE_LOG(LogFlowHMRCameraCommandlet, Error, TEXT("Baked %d of %d camera animations."), CameraAnims.Num(), Expected);
			return false;
		}
		return bAllSaved;
	}
}

UFlowHMRCameraImportCommandlet::UFlowHMRCameraImportCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UFlowHMRCameraImportCommandlet::Main(const FString& Params)
{
	using namespace FlowHMR::ImportCommandlet;

	FImportCommandletArgs Args;
	if (!ParseCommandletArgs(Params, Args))
	{
		return 1;
	}

	UFlowHMRCameraTake* Take = ImportTake(Args);
	if (!Take)
	{
		return 1;
	}
	LogImportedTake(*Take);

	// Every step runs even after an earlier one failed; any failure makes the run return 1.
	bool bSucceeded = SaveAsset(Take);
	if (Args.bBakeLevelSequence)
	{
		bSucceeded &= BakeAndSaveLevelSequence(*Take, Args);
	}
	if (Args.bBakeCameraAnims)
	{
		bSucceeded &= BakeAndSaveCameraAnims(*Take, Args);
	}
	return bSucceeded ? 0 : 1;
}
