#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "FlowHMRCameraTypes.h"
#include "FlowHMRCameraTakeFactory.generated.h"

struct FFlowHMRParsedCamera;

/**
 * Imports a FlowHMR camera.json (from an export with include_camera) as a UFlowHMRCameraTake, and re-imports it
 * using the options stored on the asset.
 *
 * An interactive import (dragging into the Content Browser, the Import button, a non-automated import task) first
 * shows SFlowHMRCameraImportWindow for the asset name and the import options. Automated imports, commandlets and
 * unattended runs skip it and use the name AssetTools chose and ImportOptions as set.
 */
UCLASS()
class UFlowHMRCameraTakeFactory : public UFactory, public FReimportHandler
{
	GENERATED_BODY()

public:
	UFlowHMRCameraTakeFactory();

	/**
	 * Options for new imports. The import window starts from them and stores the classification thresholds the user
	 * picks back, so later files of the same import start from those; the frame range is never stored back, as it
	 * belongs to one file. Re-import uses the options stored on the asset instead.
	 */
	UPROPERTY(EditAnywhere, Category = "Import")
	FFlowHMRCameraImportOptions ImportOptions;

	//~ UFactory interface
	virtual bool FactoryCanImport(const FString& Filename) override;
	virtual UObject* FactoryCreateFile(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		const FString& Filename, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled) override;
	virtual void CleanUp() override;

	//~ FReimportHandler interface
	virtual bool CanReimport(UObject* Obj, TArray<FString>& OutFilenames) override;
	virtual void SetReimportPaths(UObject* Obj, const TArray<FString>& NewReimportPaths) override;
	virtual EReimportResult::Type Reimport(UObject* Obj) override;
	virtual int32 GetPriority() const override { return ImportPriority; }

private:
	/** True when a new import should ask for the asset name and options. */
	bool ShouldShowImportWindow() const;

	/**
	 * Name the import window starts with: the import task's DestinationName if it set one, otherwise
	 * FlowHMR::Naming::GetDefaultTakeName, with a numeric suffix if a take of that name was created earlier in this
	 * import. Falls back to InName.
	 */
	FString GetProposedTakeName(const FString& Filename, UObject* InParent, FName InName) const;

	/**
	 * Shows SFlowHMRCameraImportWindow modally. Returns false if the user cancelled; otherwise InOutAssetName and
	 * ImportOptions hold the user's choices and OutParsed the file parsed with them.
	 */
	bool ShowImportWindow(const FString& Filename, UObject* InParent, FString& InOutAssetName, FFlowHMRParsedCamera& OutParsed);

	/** Packages of the takes created since the import began (AssetTools uses one factory for all files of an import). */
	TSet<FName> TakesCreatedThisImport;
};
