#pragma once

#include "Commandlets/Commandlet.h"
#include "FlowHMRCameraImportCommandlet.generated.h"

/**
 * Imports a FlowHMR camera.json and bakes the derived assets, then saves them.
 *
 * UnrealEditor-Cmd.exe <Project>.uproject -run=FlowHMRCameraImport -Json=<path/camera.json> [-Dest=/Game/FlowHMR]
 *     [-Name=<base name>] [-FrameStart=0] [-FrameEnd=-1] [-NoLevelSequence] [-NoCameraAnims] [-CameraAnimFocal]
 *
 * Creates <Dest>/CT_<Name> (take), <Dest>/LS_<Name> (level sequence) and <Dest>/CAS_<Name>_Shot<id> (camera animations;
 * _F<start frame> is appended when a shot id is used by more than one shot). Existing assets are replaced only after
 * the new one was baked; an existing take keeps its SensorWidth, classification thresholds and edits, and the bakes use
 * its processed data. Returns 1 if the import fails or any asset is not baked or saved.
 */
UCLASS()
class UFlowHMRCameraImportCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UFlowHMRCameraImportCommandlet();

	virtual int32 Main(const FString& Params) override;
};
