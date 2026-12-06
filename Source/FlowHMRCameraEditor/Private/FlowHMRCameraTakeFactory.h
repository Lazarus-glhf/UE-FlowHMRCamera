#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "EditorReimportHandler.h"
#include "FlowHMRCameraTypes.h"
#include "FlowHMRCameraTakeFactory.generated.h"

/**
 * Imports a FlowHMR camera.json (from an export with include_camera) as a UFlowHMRCameraTake, and re-imports it
 * using the options stored on the asset.
 */
UCLASS()
class UFlowHMRCameraTakeFactory : public UFactory, public FReimportHandler
{
	GENERATED_BODY()

public:
	UFlowHMRCameraTakeFactory();

	/** Options for new imports. Re-import uses the options stored on the asset instead. */
	UPROPERTY(EditAnywhere, Category = "Import")
	FFlowHMRCameraImportOptions ImportOptions;

	//~ UFactory interface
	virtual bool FactoryCanImport(const FString& Filename) override;
	virtual UObject* FactoryCreateFile(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		const FString& Filename, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled) override;

	//~ FReimportHandler interface
	virtual bool CanReimport(UObject* Obj, TArray<FString>& OutFilenames) override;
	virtual void SetReimportPaths(UObject* Obj, const TArray<FString>& NewReimportPaths) override;
	virtual EReimportResult::Type Reimport(UObject* Obj) override;
	virtual int32 GetPriority() const override { return ImportPriority; }
};
