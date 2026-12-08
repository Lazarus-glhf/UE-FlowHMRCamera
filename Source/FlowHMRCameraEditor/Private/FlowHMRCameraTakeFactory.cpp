#include "FlowHMRCameraTakeFactory.h"
#include "FlowHMRCameraEdits.h"
#include "FlowHMRCameraImporter.h"
#include "FlowHMRCameraNaming.h"
#include "FlowHMRCameraTake.h"
#include "SFlowHMRCameraImportWindow.h"
#include "AssetImportTask.h"
#include "EditorFramework/AssetImportData.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Subsystems/ImportSubsystem.h"
#include "UObject/Package.h"
#include "Widgets/SWindow.h"
#include "Editor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraTakeFactory)

#define LOCTEXT_NAMESPACE "FlowHMRCameraTakeFactory"

DEFINE_LOG_CATEGORY_STATIC(LogFlowHMRCameraImport, Log, All);

namespace FlowHMR::TakeFactory
{
	/**
	 * The package the take is created in. If the take keeps the name AssetTools chose (InName), that is InParent:
	 * AssetTools created it and already asked before overwriting an asset there. A name picked in the import window gets
	 * its own package in the same folder; the window has already announced any take that it replaces.
	 */
	UObject* FindOrCreateTakePackage(UObject* InParent, FName InName, const FString& AssetName)
	{
		if (FName(*AssetName) == InName)
		{
			return InParent;
		}
		const FString PackagePath = FPackageName::GetLongPackagePath(InParent->GetOutermost()->GetName());
		UPackage* Package = CreatePackage(*(PackagePath / AssetName));
		Package->FullyLoad();
		Package->SetAssetAccessSpecifier(InParent->GetOutermost()->GetAssetAccessSpecifier());
		return Package;
	}
}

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

UObject* UFlowHMRCameraTakeFactory::FactoryCreateFile(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, const FString& Filename, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled)
{
	using namespace FlowHMR::TakeFactory;

	// Settle the name and options and parse the file before creating anything, so a bad file leaves no half-imported
	// take behind.
	FString AssetName;
	FFlowHMRParsedCamera Parsed;
	if (ShouldShowImportWindow())
	{
		// The window parses the file with the options the user picks.
		AssetName = GetProposedTakeName(Filename, InParent, InName);
		if (!ShowImportWindow(Filename, InParent, AssetName, Parsed))
		{
			// As with the engine's importers, this also skips the remaining files of a multi-file import.
			bOutOperationCanceled = true;
			return nullptr;
		}
	}
	else
	{
		AssetName = InName.ToString();
		FString Error;
		if (!FlowHMR::ParseCameraJsonFile(Filename, ImportOptions, Parsed, Error))
		{
			Warn->Logf(ELogVerbosity::Error, TEXT("FlowHMR camera import failed: %s"), *Error);
			return nullptr;
		}
	}

	UObject* Package = FindOrCreateTakePackage(InParent, InName, AssetName);
	UImportSubsystem* ImportSubsystem = GEditor->GetEditorSubsystem<UImportSubsystem>();
	ImportSubsystem->BroadcastAssetPreImport(this, InClass, Package, FName(*AssetName), TEXT("json"));

	UObject* Existing = StaticFindObject(UObject::StaticClass(), Package, *AssetName);
	if (Existing && !Existing->IsA(InClass))
	{
		// NewObject cannot replace an object of another class. An automated import gets here: AssetTools only offers to
		// delete such an asset when it can ask the user. So does an asset created after the import window closed.
		Warn->Logf(ELogVerbosity::Error, TEXT("FlowHMR camera import failed: %s already exists and is not a %s."),
			*Existing->GetPathName(), *InClass->GetName());
		ImportSubsystem->BroadcastAssetPostImport(this, nullptr);
		return nullptr;
	}

	// NewObject replaces an existing take in place. Keep its edits, as a re-import does: copy them out of it first.
	TArray<UFlowHMRCameraEdit*> KeptEdits;
	if (const UFlowHMRCameraTake* ExistingTake = Cast<UFlowHMRCameraTake>(Existing))
	{
		KeptEdits = ExistingTake->DuplicateEdits(GetTransientPackage());
	}

	UFlowHMRCameraTake* Take = NewObject<UFlowHMRCameraTake>(Package, InClass, FName(*AssetName), Flags | RF_Transactional);
	Take->SetEdits(KeptEdits);
	FlowHMR::ApplyParsedCamera(Parsed, *Take);
	TakesCreatedThisImport.Add(Take->GetPackage()->GetFName());

	UE_LOG(LogFlowHMRCameraImport, Log, TEXT("Imported %s as %s: frames [%d, %d), %d shots."),
		*Filename, *Take->GetPathName(), Take->FrameStart, Take->FrameEnd, Take->Shots.Num());
	ImportSubsystem->BroadcastAssetPostImport(this, Take);
	return Take;
}

void UFlowHMRCameraTakeFactory::CleanUp()
{
	Super::CleanUp();
	TakesCreatedThisImport.Empty();
}

bool UFlowHMRCameraTakeFactory::ShouldShowImportWindow() const
{
	return !IsAutomatedImport() && !IsRunningCommandlet() && !FApp::IsUnattended() && FSlateApplication::IsInitialized();
}

FString UFlowHMRCameraTakeFactory::GetProposedTakeName(const FString& Filename, UObject* InParent, FName InName) const
{
	const FString DefaultName = FlowHMR::Naming::GetDefaultTakeName(Filename);
	const bool bNameGivenByTask = AssetImportTask && !AssetImportTask->DestinationName.IsEmpty();
	if (bNameGivenByTask || DefaultName.IsEmpty())
	{
		return InName.ToString();
	}

	// Two files of one import can share a default name (jobA/output/camera.json and jobB/output/camera.json). AssetTools
	// makes such names unique, but only for the name it chose, so do the same here instead of proposing to replace a
	// take this import has just created. A take left by an earlier import keeps its name, so dragging a file in again
	// still updates it.
	const FString PackagePath = FPackageName::GetLongPackagePath(InParent->GetOutermost()->GetName());
	if (!TakesCreatedThisImport.Contains(FName(*(PackagePath / DefaultName))))
	{
		return DefaultName;
	}
	FText Unused;
	for (int32 Suffix = 2; ; ++Suffix)
	{
		const FString Candidate = FString::Printf(TEXT("%s_%d"), *DefaultName, Suffix);
		if (FlowHMR::Naming::CheckTakeName(PackagePath, Candidate, Unused) == FlowHMR::Naming::ETakeNameCheck::Free)
		{
			return Candidate;
		}
	}
}

bool UFlowHMRCameraTakeFactory::ShowImportWindow(const FString& Filename, UObject* InParent, FString& InOutAssetName, FFlowHMRParsedCamera& OutParsed)
{
	TSharedPtr<SWindow> ParentWindow;
	if (FModuleManager::Get().IsModuleLoaded("MainFrame"))
	{
		IMainFrameModule& MainFrame = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame");
		ParentWindow = MainFrame.GetParentWindow();
	}

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("ImportWindowTitle", "FlowHMR Camera Import Options"))
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(FVector2D(560.f, 560.f))
		.SupportsMinimize(false)
		.SupportsMaximize(false);

	TSharedPtr<SFlowHMRCameraImportWindow> ImportWindow;
	Window->SetContent
	(
		SAssignNew(ImportWindow, SFlowHMRCameraImportWindow)
		.WidgetWindow(Window)
		.Filename(Filename)
		.PackagePath(FPackageName::GetLongPackagePath(InParent->GetOutermost()->GetName()))
		.AssetName(InOutAssetName)
		.ImportOptions(ImportOptions)
	);
	Window->SetWidgetToFocusOnActivate(ImportWindow->GetWidgetToFocus());

	FSlateApplication::Get().AddModalWindow(Window, ParentWindow, false);

	if (!ImportWindow->ShouldImport())
	{
		return false;
	}
	InOutAssetName = ImportWindow->GetAssetName();
	OutParsed = ImportWindow->GetParsedCamera();

	// Later files of a multi-file import start from the classification thresholds picked here, but not from the frame
	// range: that belongs to this file alone.
	const int32 FrameStart = ImportOptions.FrameStart;
	const int32 FrameEnd = ImportOptions.FrameEnd;
	ImportOptions = ImportWindow->GetImportOptions();
	ImportOptions.FrameStart = FrameStart;
	ImportOptions.FrameEnd = FrameEnd;
	return true;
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

#undef LOCTEXT_NAMESPACE
