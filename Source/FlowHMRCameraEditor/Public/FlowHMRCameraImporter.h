#pragma once

#include "CoreMinimal.h"
#include "FlowHMRCameraTypes.h"

class UFlowHMRCameraTake;

/** Everything read from a camera.json, before it is applied to a take. */
struct FLOWHMRCAMERAEDITOR_API FFlowHMRParsedCamera
{
	float Fps = 0.f;
	FIntPoint ImageSize = FIntPoint::ZeroValue;
	int32 SourceTrackStart = 0;
	FString SourceWorld;
	float GroundHeightMetres = 0.f;
	bool bPhysicalCalibrationGuaranteed = false;

	FString QualityStatus;
	FString QualityReason;
	bool bQualityDegraded = false;
	TArray<int32> FallbackShotIds;

	int32 FrameStart = 0;
	int32 FrameEnd = 0;
	TArray<FFlowHMRCameraShot> Shots;
	FFlowHMRCameraImportOptions Options;

	/** Set when parsed from a file: the full path and the job id from a nearby pairing.json. */
	FString SourceFilename;
	FString JobId;
};

namespace FlowHMR
{
	/**
	 * Parses the text of a FlowHMR camera.json (version 1). Frames outside Options' range are dropped and shots cut by
	 * the range are clipped. Touches nothing but Out.
	 */
	FLOWHMRCAMERAEDITOR_API bool ParseCameraJson(const FString& JsonText, const FFlowHMRCameraImportOptions& Options,
		FFlowHMRParsedCamera& Out, FString& OutError);

	/**
	 * Loads and parses a camera.json from disk. Also reads the job id from a pairing.json next to the file or in its
	 * parent directory.
	 */
	FLOWHMRCAMERAEDITOR_API bool ParseCameraJsonFile(const FString& Filename, const FFlowHMRCameraImportOptions& Options,
		FFlowHMRParsedCamera& Out, FString& OutError);

	/**
	 * Replaces a take's shots and metadata with a parsed camera. When the camera came from a file, also sets the job id
	 * and records the source file for re-import. The take's edits are kept and applied to the new shots.
	 */
	FLOWHMRCAMERAEDITOR_API void ApplyParsedCamera(const FFlowHMRParsedCamera& Parsed, UFlowHMRCameraTake& Take);

	/** ParseCameraJson + ApplyParsedCamera. On failure the take is left unchanged. */
	FLOWHMRCAMERAEDITOR_API bool ImportCameraJson(const FString& JsonText, const FFlowHMRCameraImportOptions& Options,
		UFlowHMRCameraTake& Take, FString& OutError);

	/** ParseCameraJsonFile + ApplyParsedCamera. On failure the take is left unchanged. */
	FLOWHMRCAMERAEDITOR_API bool ImportCameraJsonFile(const FString& Filename, const FFlowHMRCameraImportOptions& Options,
		UFlowHMRCameraTake& Take, FString& OutError);

	/** Sets a shot's Kind from its keys and the classification thresholds in Options. */
	FLOWHMRCAMERAEDITOR_API void ClassifyShot(FFlowHMRCameraShot& Shot, const FFlowHMRCameraImportOptions& Options);

	/** True when the text looks like a FlowHMR camera.json. */
	FLOWHMRCAMERAEDITOR_API bool IsCameraJson(const FString& JsonText);
}
