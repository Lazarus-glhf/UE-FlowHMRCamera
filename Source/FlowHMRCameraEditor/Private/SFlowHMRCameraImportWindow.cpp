#include "SFlowHMRCameraImportWindow.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SPrimaryButton.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SFlowHMRCameraImportWindow"

namespace FlowHMR::ImportWindow
{
	/** Describes the whole file (parsed with default options); bOutIsError is set when it cannot be parsed. */
	FText MakeSourceSummary(const FString& Filename, bool& bOutIsError)
	{
		FFlowHMRParsedCamera Parsed;
		FString Error;
		bOutIsError = !ParseCameraJsonFile(Filename, FFlowHMRCameraImportOptions(), Parsed, Error);
		if (bOutIsError)
		{
			return FText::FromString(Error);
		}

		FText Summary = FText::Format(
			LOCTEXT("SourceSummary", "Frames {0} - {1} ({2} frames) at {3} fps, {4}x{5}, {6} shots."),
			FText::AsNumber(Parsed.FrameStart), FText::AsNumber(Parsed.FrameEnd - 1),
			FText::AsNumber(Parsed.FrameEnd - Parsed.FrameStart), FText::AsNumber(Parsed.Fps),
			FText::AsNumber(Parsed.ImageSize.X, &FNumberFormattingOptions::DefaultNoGrouping()),
			FText::AsNumber(Parsed.ImageSize.Y, &FNumberFormattingOptions::DefaultNoGrouping()),
			FText::AsNumber(Parsed.Shots.Num()));
		if (!Parsed.JobId.IsEmpty())
		{
			Summary = FText::Format(LOCTEXT("SourceSummaryJob", "{0}\nJob: {1}"), Summary, FText::FromString(Parsed.JobId));
		}
		if (Parsed.bQualityDegraded)
		{
			Summary = FText::Format(LOCTEXT("SourceSummaryDegraded", "{0}\nQuality degraded: {1}"), Summary,
				FText::FromString(Parsed.QualityReason));
		}
		return Summary;
	}
}

void SFlowHMRCameraImportWindow::Construct(const FArguments& InArgs)
{
	WidgetWindow = InArgs._WidgetWindow;
	Filename = InArgs._Filename;
	PackagePath = InArgs._PackagePath;
	AssetName = InArgs._AssetName;

	ImportOptions = MakeShared<TStructOnScope<FFlowHMRCameraImportOptions>>();
	ImportOptions->InitializeAs<FFlowHMRCameraImportOptions>(InArgs._ImportOptions);

	AssetNameCheck = FlowHMR::Naming::CheckTakeName(PackagePath, AssetName, AssetNameMessage);

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		.Padding(16.f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeSourceSection()
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 12.f, 0.f, 0.f)
			[
				MakeAssetNameSection()
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.Padding(0.f, 12.f, 0.f, 0.f)
			[
				MakeImportOptionsSection()
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				MakeButtonSection()
			]
		]
	];
}

const FFlowHMRCameraImportOptions& SFlowHMRCameraImportWindow::GetImportOptions() const
{
	return *ImportOptions->Get();
}

TSharedPtr<SWidget> SFlowHMRCameraImportWindow::GetWidgetToFocus() const
{
	return AssetNameTextBox;
}

FReply SFlowHMRCameraImportWindow::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FReply Reply = HandleCancelKey(InKeyEvent);
	return Reply.IsEventHandled() ? Reply : SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

FReply SFlowHMRCameraImportWindow::HandleCancelKey(const FKeyEvent& InKeyEvent)
{
	return InKeyEvent.GetKey() == EKeys::Escape ? OnCancel() : FReply::Unhandled();
}

TSharedRef<SWidget> SFlowHMRCameraImportWindow::MakeSourceSection()
{
	bool bSummaryIsError = false;
	const FText Summary = FlowHMR::ImportWindow::MakeSourceSummary(Filename, bSummaryIsError);

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(FText::FromString(Filename))
			.AutoWrapText(true)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(Summary)
			.ColorAndOpacity(bSummaryIsError ? FStyleColors::Error : FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
		];
}

TSharedRef<SWidget> SFlowHMRCameraImportWindow::MakeAssetNameSection()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AssetNameLabel", "Asset Name"))
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SAssignNew(AssetNameTextBox, SEditableTextBox)
				.Text(FText::FromString(AssetName))
				.SelectAllTextWhenFocused(true)
				.OnKeyDownHandler(this, &SFlowHMRCameraImportWindow::OnAssetNameKeyDown)
				.OnTextChanged(this, &SFlowHMRCameraImportWindow::OnAssetNameChanged)
				.OnTextCommitted(this, &SFlowHMRCameraImportWindow::OnAssetNameCommitted)
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(this, &SFlowHMRCameraImportWindow::GetAssetNameMessage)
			.ColorAndOpacity(this, &SFlowHMRCameraImportWindow::GetAssetNameMessageColor)
			.AutoWrapText(true)
		];
}

TSharedRef<SWidget> SFlowHMRCameraImportWindow::MakeImportOptionsSection()
{
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedRef<IStructureDetailsView> DetailsView =
		PropertyEditorModule.CreateStructureDetailView(DetailsViewArgs, FStructureDetailsViewArgs(), ImportOptions);
	DetailsView->GetOnFinishedChangingPropertiesDelegate().AddSP(this, &SFlowHMRCameraImportWindow::OnImportOptionsChanged);

	return DetailsView->GetWidget().ToSharedRef();
}

TSharedRef<SWidget> SFlowHMRCameraImportWindow::MakeButtonSection()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(this, &SFlowHMRCameraImportWindow::GetImportErrorText)
			.Visibility(this, &SFlowHMRCameraImportWindow::GetImportErrorVisibility)
			.ColorAndOpacity(FStyleColors::Error)
			.AutoWrapText(true)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Right)
		.Padding(0.f, 12.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SPrimaryButton)
				.Text(LOCTEXT("Import", "Import"))
				.IsEnabled(this, &SFlowHMRCameraImportWindow::CanImport)
				.OnClicked(this, &SFlowHMRCameraImportWindow::OnImport)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("Cancel", "Cancel"))
				.OnClicked(this, &SFlowHMRCameraImportWindow::OnCancel)
			]
		];
}

FReply SFlowHMRCameraImportWindow::OnAssetNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// Runs before the text box's own handling, which would spend the first Escape on clearing the selection.
	return HandleCancelKey(InKeyEvent);
}

void SFlowHMRCameraImportWindow::OnAssetNameChanged(const FText& NewText)
{
	AssetName = NewText.ToString().TrimStartAndEnd();
	AssetNameCheck = FlowHMR::Naming::CheckTakeName(PackagePath, AssetName, AssetNameMessage);
}

void SFlowHMRCameraImportWindow::OnAssetNameCommitted(const FText& NewText, ETextCommit::Type CommitType)
{
	OnAssetNameChanged(NewText);
	if (CommitType == ETextCommit::OnEnter && CanImport())
	{
		OnImport();
	}
}

FSlateColor SFlowHMRCameraImportWindow::GetAssetNameMessageColor() const
{
	switch (AssetNameCheck)
	{
	case FlowHMR::Naming::ETakeNameCheck::Invalid:
		return FStyleColors::Error;
	case FlowHMR::Naming::ETakeNameCheck::ReplacesTake:
		return FStyleColors::Warning;
	default:
		return FSlateColor::UseSubduedForeground();
	}
}

void SFlowHMRCameraImportWindow::OnImportOptionsChanged(const FPropertyChangedEvent& PropertyChangedEvent)
{
	ImportError = FText::GetEmpty();
}

EVisibility SFlowHMRCameraImportWindow::GetImportErrorVisibility() const
{
	return ImportError.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
}

bool SFlowHMRCameraImportWindow::CanImport() const
{
	return AssetNameCheck != FlowHMR::Naming::ETakeNameCheck::Invalid;
}

FReply SFlowHMRCameraImportWindow::OnImport()
{
	FString Error;
	if (!FlowHMR::ParseCameraJsonFile(Filename, GetImportOptions(), ParsedCamera, Error))
	{
		ImportError = FText::FromString(Error);
		return FReply::Handled();
	}

	bShouldImport = true;
	CloseWindow();
	return FReply::Handled();
}

FReply SFlowHMRCameraImportWindow::OnCancel()
{
	bShouldImport = false;
	CloseWindow();
	return FReply::Handled();
}

void SFlowHMRCameraImportWindow::CloseWindow()
{
	if (const TSharedPtr<SWindow> Window = WidgetWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
}

#undef LOCTEXT_NAMESPACE
