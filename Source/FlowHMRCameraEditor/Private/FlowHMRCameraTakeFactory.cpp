#include "FlowHMRCameraTakeFactory.h"
#include "FlowHMRCameraImporter.h"
#include "FlowHMRCameraTake.h"
#include "EditorFramework/AssetImportData.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Subsystems/ImportSubsystem.h"
#include "Editor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraTakeFactory)

DEFINE_LOG_CATEGORY_STATIC(LogFlowHMRCameraImport, Log, All);

UFlowHMRCameraTakeFactory::UFlowHMRCameraTakeFactory()
{
	SupportedClass = UFlowHMRCameraTake::StaticClass();
	bCreateNew = false;
	bEditorImport = true;
	bText = false;
	Formats.Add(TEXT("json;FlowHMR camera"));
	// AssetTools tries .json factories in priority order and takes the first whose FactoryCanImport passes. The engine's
	// UReimportDataTableFactory (DefaultImportPriority - 1) accepts every .json, so this factory must come first; its
	// FactoryCanImport only accepts FlowHMR camera files, so other JSON still reaches the DataTable factory.
	ImportPriority = DefaultImportPriority + 10;
}

bool UFlowHMRCameraTakeFactory::FactoryCanImport(const FString& Filename)
{
	if (!FPaths::GetExtension(Filename).Equals(TEXT("json"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	FString Text;
	return FFileHelper::LoadFileToString(Text, *Filename) && FlowHMR::IsCameraJson(Text);
}

UObject* UFlowHMRCameraTakeFactory::FactoryCreateFile(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	const FString& Filename, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled)
{
	GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPreImport(this, InClass, InParent, InName, TEXT("json"));

	// Parse before creating the asset, so a bad file leaves no half-imported take behind.
	FFlowHMRParsedCamera Parsed;
	FString Error;
	if (!FlowHMR::ParseCameraJsonFile(Filename, ImportOptions, Parsed, Error))
	{
		Warn->Logf(ELogVerbosity::Error, TEXT("FlowHMR camera import failed: %s"), *Error);
		GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPostImport(this, nullptr);
		return nullptr;
	}

	UFlowHMRCameraTake* Take = NewObject<UFlowHMRCameraTake>(InParent, InClass, InName, Flags | RF_Transactional);
	FlowHMR::ApplyParsedCamera(Parsed, *Take);

	UE_LOG(LogFlowHMRCameraImport, Log, TEXT("Imported %s: frames [%d, %d), %d shots."), *Filename, Take->FrameStart, Take->FrameEnd, Take->Shots.Num());
	GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPostImport(this, Take);
	return Take;
}

bool UFlowHMRCameraTakeFactory::CanReimport(UObject* Obj, TArray<FString>& OutFilenames)
{
	const UFlowHMRCameraTake* Take = Cast<UFlowHMRCameraTake>(Obj);
	if (Take && Take->AssetImportData)
	{
		Take->AssetImportData->ExtractFilenames(OutFilenames);
		return true;
	}
	return false;
}

void UFlowHMRCameraTakeFactory::SetReimportPaths(UObject* Obj, const TArray<FString>& NewReimportPaths)
{
	UFlowHMRCameraTake* Take = Cast<UFlowHMRCameraTake>(Obj);
	if (Take && Take->AssetImportData && ensure(NewReimportPaths.Num() == 1))
	{
		Take->AssetImportData->UpdateFilenameOnly(NewReimportPaths[0]);
	}
}

EReimportResult::Type UFlowHMRCameraTakeFactory::Reimport(UObject* Obj)
{
	UFlowHMRCameraTake* Take = Cast<UFlowHMRCameraTake>(Obj);
	if (!Take || !Take->AssetImportData)
	{
		return EReimportResult::Failed;
	}

	const FString Filename = Take->AssetImportData->GetFirstFilename();
	FString Error;
	if (!FlowHMR::ImportCameraJsonFile(Filename, Take->ImportOptions, *Take, Error))
	{
		UE_LOG(LogFlowHMRCameraImport, Error, TEXT("FlowHMR camera re-import failed: %s"), *Error);
		return EReimportResult::Failed;
	}
	return EReimportResult::Succeeded;
}
