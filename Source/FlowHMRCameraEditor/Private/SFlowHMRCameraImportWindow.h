#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "UObject/StructOnScope.h"
#include "FlowHMRCameraImporter.h"
#include "FlowHMRCameraNaming.h"

class SEditableTextBox;
class SWindow;
struct FPropertyChangedEvent;

/**
 * Options window of an interactive camera.json import: the take's asset name and the import options.
 *
 * UFlowHMRCameraTakeFactory shows it modally and then reads the result with ShouldImport, GetAssetName,
 * GetImportOptions and GetParsedCamera. Import parses the file with the chosen options before the window closes, so a
 * bad frame range is reported here instead of failing the import.
 */
class SFlowHMRCameraImportWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFlowHMRCameraImportWindow) {}
		/** The window hosting this widget; Import and Cancel close it. */
		SLATE_ARGUMENT(TSharedPtr<SWindow>, WidgetWindow)
		/** Full path of the camera.json being imported. */
		SLATE_ARGUMENT(FString, Filename)
		/** Content folder the take is created in, e.g. /Game/FlowHMR. */
		SLATE_ARGUMENT(FString, PackagePath)
		/** Proposed asset name. */
		SLATE_ARGUMENT(FString, AssetName)
		/** Options the window starts from. */
		SLATE_ARGUMENT(FFlowHMRCameraImportOptions, ImportOptions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** True if the user clicked Import; the getters below then hold the choices. */
	bool ShouldImport() const { return bShouldImport; }

	const FString& GetAssetName() const { return AssetName; }

	const FFlowHMRCameraImportOptions& GetImportOptions() const;

	/** The camera parsed with GetImportOptions(). Only set when ShouldImport() is true. */
	const FFlowHMRParsedCamera& GetParsedCamera() const { return ParsedCamera; }

	/** The widget to focus when the window opens: the asset name box. */
	TSharedPtr<SWidget> GetWidgetToFocus() const;

	//~ SWidget interface
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	/** File path and a one-line summary of the whole file (or why it cannot be read). */
	TSharedRef<SWidget> MakeSourceSection();
	/** Asset name box and the result of checking the name. */
	TSharedRef<SWidget> MakeAssetNameSection();
	/** Details view editing the import options. */
	TSharedRef<SWidget> MakeImportOptionsSection();
	/** Error from the last Import click, then the Import and Cancel buttons. */
	TSharedRef<SWidget> MakeButtonSection();

	/** Escape cancels the window; any other key goes on to the handler of whoever has focus. */
	FReply HandleCancelKey(const FKeyEvent& InKeyEvent);

	FReply OnAssetNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);
	void OnAssetNameChanged(const FText& NewText);
	void OnAssetNameCommitted(const FText& NewText, ETextCommit::Type CommitType);
	FText GetAssetNameMessage() const { return AssetNameMessage; }
	FSlateColor GetAssetNameMessageColor() const;

	void OnImportOptionsChanged(const FPropertyChangedEvent& PropertyChangedEvent);

	FText GetImportErrorText() const { return ImportError; }
	EVisibility GetImportErrorVisibility() const;

	bool CanImport() const;
	FReply OnImport();
	FReply OnCancel();
	void CloseWindow();

	TWeakPtr<SWindow> WidgetWindow;
	FString Filename;
	FString PackagePath;
	FString AssetName;

	/** Copy of the options edited by the details view; owned here so the view never points at freed memory. */
	TSharedPtr<TStructOnScope<FFlowHMRCameraImportOptions>> ImportOptions;

	TSharedPtr<SEditableTextBox> AssetNameTextBox;
	FlowHMR::Naming::ETakeNameCheck AssetNameCheck = FlowHMR::Naming::ETakeNameCheck::Invalid;
	FText AssetNameMessage;

	/** Why the file could not be parsed with the chosen options; empty if Import has not failed. */
	FText ImportError;

	FFlowHMRParsedCamera ParsedCamera;
	bool bShouldImport = false;
};
