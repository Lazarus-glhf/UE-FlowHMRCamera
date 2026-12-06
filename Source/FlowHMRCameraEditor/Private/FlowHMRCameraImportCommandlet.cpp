#include "FlowHMRCameraImportCommandlet.h"
#include "FlowHMRCameraBakeLibrary.h"
#include "FlowHMRCameraImporter.h"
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

namespace
{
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
	FString JsonPath;
	if (!FParse::Value(*Params, TEXT("Json="), JsonPath, /*bShouldStopOnSeparator*/ false))
	{
		UE_LOG(LogFlowHMRCameraCommandlet, Error, TEXT("Missing -Json=<path to camera.json>."));
		return 1;
	}
	if (FPaths::IsRelative(JsonPath))
	{
		JsonPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), JsonPath);
	}

	FString Dest = TEXT("/Game/FlowHMR");
	FParse::Value(*Params, TEXT("Dest="), Dest, false);

	FString Name;
	if (!FParse::Value(*Params, TEXT("Name="), Name, false))
	{
		Name = FPaths::GetBaseFilename(FPaths::GetPath(JsonPath));
	}

	// Re-running into an existing take keeps the settings edited on it (sensor width, classification thresholds), as a
	// re-import does. The frame range always comes from the command line.
	const FString TakeName = TEXT("CT_") + Name;
	const FString TakeObjectPath = FString::Printf(TEXT("%s/%s.%s"), *Dest, *TakeName, *TakeName);
	UFlowHMRCameraTake* ExistingTake = FindObject<UFlowHMRCameraTake>(nullptr, *TakeObjectPath);
	if (!ExistingTake && FPackageName::DoesPackageExist(Dest / TakeName))
	{
		ExistingTake = LoadObject<UFlowHMRCameraTake>(nullptr, *TakeObjectPath);
	}

	FFlowHMRCameraImportOptions Options = ExistingTake ? ExistingTake->ImportOptions : FFlowHMRCameraImportOptions();
	Options.FrameStart = 0;
	Options.FrameEnd = -1;
	FParse::Value(*Params, TEXT("FrameStart="), Options.FrameStart);
	FParse::Value(*Params, TEXT("FrameEnd="), Options.FrameEnd);

	// Take. Parse first so a bad file leaves any existing take untouched.
	FFlowHMRParsedCamera Parsed;
	FString Error;
	if (!FlowHMR::ParseCameraJsonFile(JsonPath, Options, Parsed, Error))
	{
		UE_LOG(LogFlowHMRCameraCommandlet, Error, TEXT("Import failed: %s"), *Error);
		return 1;
	}

	UFlowHMRCameraTake* Take = NewObject<UFlowHMRCameraTake>(GetTransientPackage(), NAME_None, RF_Public | RF_Standalone | RF_Transactional);
	if (ExistingTake)
	{
		Take->SensorWidth = ExistingTake->SensorWidth;
	}
	FlowHMR::ApplyParsedCamera(Parsed, *Take);
	if (!UFlowHMRCameraBakeLibrary::MoveToAssetPackage(Take, Dest, TakeName))
	{
		return 1;
	}

	UE_LOG(LogFlowHMRCameraCommandlet, Display, TEXT("Imported job '%s' frames [%d, %d) -> %d shots (source frame offset %d, quality %s%s)."),
		*Take->JobId, Take->FrameStart, Take->FrameEnd, Take->Shots.Num(), Take->SourceTrackStart, *Take->QualityStatus,
		Take->bQualityDegraded ? *FString::Printf(TEXT(", degraded: %s"), *Take->QualityReason) : TEXT(""));
	for (const FFlowHMRCameraShot& Shot : Take->Shots)
	{
		UE_LOG(LogFlowHMRCameraCommandlet, Display, TEXT("  shot %3d  frames [%4d, %4d)  keys %4d  %s"), Shot.ShotId, Shot.StartFrame, Shot.EndFrame,
			Shot.Keys.Num(), *StaticEnum<EFlowHMRShotKind>()->GetNameStringByValue((int64)Shot.Kind));
	}

	bool bAllSaved = SaveAsset(Take);

	if (!FParse::Param(*Params, TEXT("NoLevelSequence")))
	{
		if (ULevelSequence* Sequence = UFlowHMRCameraBakeLibrary::BakeLevelSequenceAsset(Take, Dest, TEXT("LS_") + Name, FFlowHMRLevelSequenceBakeOptions()))
		{
			bAllSaved &= SaveAsset(Sequence);
		}
		else
		{
			bAllSaved = false;
		}
	}

	if (!FParse::Param(*Params, TEXT("NoCameraAnims")))
	{
		const bool bFocal = FParse::Param(*Params, TEXT("CameraAnimFocal"));
		const TArray<UCameraAnimationSequence*> CameraAnims = UFlowHMRCameraBakeLibrary::BakeCameraAnimationSequenceAssets(Take, Dest, TEXT("CAS_") + Name, bFocal);
		for (UCameraAnimationSequence* CameraAnim : CameraAnims)
		{
			bAllSaved &= SaveAsset(CameraAnim);
		}

		// The library skips (and logs) shots it could not bake; a missing camera animation fails the run.
		const int32 Expected = Algo::CountIf(Take->Shots, [](const FFlowHMRCameraShot& Shot)
		{
			return Shot.Kind == EFlowHMRShotKind::Moving || Shot.Kind == EFlowHMRShotKind::Zoom;
		});
		if (CameraAnims.Num() != Expected)
		{
			UE_LOG(LogFlowHMRCameraCommandlet, Error, TEXT("Baked %d of %d camera animations."), CameraAnims.Num(), Expected);
			bAllSaved = false;
		}
	}

	return bAllSaved ? 0 : 1;
}
