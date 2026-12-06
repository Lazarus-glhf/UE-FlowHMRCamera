#pragma once

#include "CoreMinimal.h"
#include "FlowHMRCameraTypes.h"

class UFlowHMRCameraTake;

namespace FlowHMR
{
	/**
	 * Fills a take from the text of a FlowHMR camera.json (version 1). Replaces all shots and metadata.
	 * Frames outside Options' range are dropped and shots cut by the range are clipped.
	 */
	FLOWHMRCAMERAEDITOR_API bool ImportCameraJson(const FString& JsonText, const FFlowHMRCameraImportOptions& Options,
		UFlowHMRCameraTake& Take, FString& OutError);

	/**
	 * Loads a camera.json from disk and imports it. Also reads the job id from a pairing.json next to the file
	 * or in its parent directory, and records the source file for re-import.
	 */
	FLOWHMRCAMERAEDITOR_API bool ImportCameraJsonFile(const FString& Filename, const FFlowHMRCameraImportOptions& Options,
		UFlowHMRCameraTake& Take, FString& OutError);

	/** True when the text looks like a FlowHMR camera.json. */
	FLOWHMRCAMERAEDITOR_API bool IsCameraJson(const FString& JsonText);
}
