#include "SFlowHMRCameraImportWindow.h"
#include "FlowHMRCameraConversion.h"
#include "SPrimaryButton.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SFlowHMRCameraImportWindow"

namespace FlowHMR::ImportWindow
{
	FText FormatSeconds(double Seconds)
	{
		FNumberFormattingOptions Options;
		Options.SetUseGrouping(false);
		Options.SetMinimumFractionalDigits(2);
		Options.SetMaximumFractionalDigits(3);
		return FText::AsNumber(Seconds, &Options);
	}

	FText FormatFps(double Fps)
	{
		FNumberFormattingOptions Options;
		Options.SetUseGrouping(false);
		Options.SetMaximumFractionalDigits(3);
		return FText::AsNumber(Fps, &Options);
	}

	FText FormatInteger(int64 Value)
	{
		return FText::AsNumber(Value, &FNumberFormattingOptions::DefaultNoGrouping());
	}

	TSharedRef<SWidget> MakeSectionTitle(const FText& Title)
	{
		return SNew(STextBlock)
			.Text(Title)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10));
	}
}

void SFlowHMRCameraImportWindow::Construct(const FArguments& InArgs)
{
	WidgetWindow = InArgs._WidgetWindow;
	Filename = InArgs._Filename;
	PackagePath = InArgs._PackagePath;
	AssetName = InArgs._AssetName;

	// Parse the whole file once: the source section and the range limits both come from it.
	FString Error;
	bSourceValid = FlowHMR::ParseCameraJsonFile(Filename, FFlowHMRCameraImportOptions(), Source, Error);
	SourceError = bSourceValid ? FText::GetEmpty() : FText::FromString(Error);

	// Start from the given options, clamped to the file. FrameEnd -1 (or past the end) means the last frame.
	const int32 NumFrames = GetNumFrames();
	if (NumFrames > 0)
	{
		const FFlowHMRCameraImportOptions& Initial = InArgs._ImportOptions;
		FirstFrame = FMath::Clamp(Initial.FrameStart, 0, NumFrames - 1);
		LastFrame = Initial.FrameEnd < 0 ? NumFrames - 1 : FMath::Clamp(Initial.FrameEnd, FirstFrame, NumFrames - 1);
	}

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
			.Padding(0.f, 16.f, 0.f, 0.f)
			[
				MakeAssetNameSection()
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 0.f)
			[
				MakeRangeSection()
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SSpacer)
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

FFlowHMRCameraImportOptions SFlowHMRCameraImportWindow::GetImportOptions() const
{
	FFlowHMRCameraImportOptions Options;
	Options.FrameStart = FirstFrame;
	Options.FrameEnd = LastFrame >= GetNumFrames() - 1 ? -1 : LastFrame;
	return Options;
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
	using namespace FlowHMR::ImportWindow;

	TSharedRef<SVerticalBox> Section = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeSectionTitle(LOCTEXT("SourceTitle", "源文件"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Filename))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
		];

	if (!bSourceValid)
	{
		Section->AddSlot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("SourceInvalid", "无法读取文件：{0}"), SourceError))
			.ColorAndOpacity(FStyleColors::Error)
			.AutoWrapText(true)
		];
		return Section;
	}

	const int32 NumFrames = GetNumFrames();
	TArray<TPair<FText, FText>> Rows;
	Rows.Emplace(LOCTEXT("FpsLabel", "帧率"), FText::Format(LOCTEXT("FpsValue", "{0} fps"), FormatFps(Source.Fps)));
	Rows.Emplace(LOCTEXT("FramesLabel", "总帧数"), FText::Format(LOCTEXT("FramesValue", "{0} 帧（第 0 – {1} 帧）"),
		FormatInteger(NumFrames), FormatInteger(NumFrames - 1)));
	Rows.Emplace(LOCTEXT("DurationLabel", "时长"), FText::Format(LOCTEXT("DurationValue", "{0} 秒"), FormatSeconds(FrameToSeconds(NumFrames))));
	Rows.Emplace(LOCTEXT("ResolutionLabel", "分辨率"), FText::Format(LOCTEXT("ResolutionValue", "{0} × {1}"),
		FormatInteger(Source.ImageSize.X), FormatInteger(Source.ImageSize.Y)));
	Rows.Emplace(LOCTEXT("ShotsLabel", "镜头数"), FormatInteger(Source.Shots.Num()));
	if (!Source.JobId.IsEmpty())
	{
		Rows.Emplace(LOCTEXT("JobLabel", "任务 ID"), FText::FromString(Source.JobId));
	}

	TSharedRef<SGridPanel> Grid = SNew(SGridPanel).FillColumn(1, 1.f);
	for (int32 Row = 0; Row < Rows.Num(); ++Row)
	{
		Grid->AddSlot(0, Row)
		.Padding(0.f, 2.f, 16.f, 2.f)
		[
			SNew(STextBlock)
			.Text(Rows[Row].Key)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		Grid->AddSlot(1, Row)
		.Padding(0.f, 2.f)
		[
			SNew(STextBlock)
			.Text(Rows[Row].Value)
		];
	}

	Section->AddSlot()
	.AutoHeight()
	.Padding(0.f, 6.f, 0.f, 0.f)
	[
		Grid
	];

	if (Source.bQualityDegraded)
	{
		Section->AddSlot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("QualityDegraded", "FlowHMR 标记该结果质量下降：{0}"), FText::FromString(Source.QualityReason)))
			.ColorAndOpacity(FStyleColors::Warning)
			.AutoWrapText(true)
		];
	}
	return Section;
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
				FlowHMR::ImportWindow::MakeSectionTitle(LOCTEXT("AssetNameLabel", "资产名"))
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

TSharedRef<SWidget> SFlowHMRCameraImportWindow::MakeRangeSection()
{
	auto MakeLabel = [](const TAttribute<FText>& Text)
	{
		return SNew(STextBlock).Text(Text);
	};

	auto MakeValueBox = [this](double (SFlowHMRCameraImportWindow::*GetValue)() const,
		TOptional<double> (SFlowHMRCameraImportWindow::*GetMin)() const, TOptional<double> (SFlowHMRCameraImportWindow::*GetMax)() const,
		void (SFlowHMRCameraImportWindow::*OnChanged)(double), void (SFlowHMRCameraImportWindow::*OnCommitted)(double, ETextCommit::Type))
	{
		return SNew(SSpinBox<double>)
			.Value(this, GetValue)
			.MinValue(this, GetMin)
			.MaxValue(this, GetMax)
			.MinSliderValue(this, GetMin)
			.MaxSliderValue(this, GetMax)
			.Delta(this, &SFlowHMRCameraImportWindow::GetValueDelta)
			.MinFractionalDigits(this, &SFlowHMRCameraImportWindow::GetMinFractionalDigits)
			.MaxFractionalDigits(this, &SFlowHMRCameraImportWindow::GetMaxFractionalDigits)
			.OnValueChanged(this, OnChanged)
			.OnValueCommitted(this, OnCommitted);
	};

	TSharedRef<SGridPanel> Grid = SNew(SGridPanel).FillColumn(1, 1.f);

	Grid->AddSlot(0, 0)
	.VAlign(VAlign_Center)
	.Padding(0.f, 3.f, 16.f, 3.f)
	[
		MakeLabel(LOCTEXT("UnitLabel", "单位"))
	];
	Grid->AddSlot(1, 0)
	.HAlign(HAlign_Left)
	.Padding(0.f, 3.f)
	[
		SNew(SSegmentedControl<ERangeUnit>)
		.Value(this, &SFlowHMRCameraImportWindow::GetRangeUnit)
		.OnValueChanged(this, &SFlowHMRCameraImportWindow::OnRangeUnitChanged)
		+ SSegmentedControl<ERangeUnit>::Slot(ERangeUnit::Frames)
		.Text(LOCTEXT("UnitFrames", "按帧"))
		.ToolTip(LOCTEXT("UnitFramesTip", "按 camera.json 帧号输入，起始帧和结束帧都包含在内。"))
		+ SSegmentedControl<ERangeUnit>::Slot(ERangeUnit::Seconds)
		.Text(LOCTEXT("UnitSeconds", "按时间"))
		.ToolTip(LOCTEXT("UnitSecondsTip", "按秒输入，从 camera.json 第 0 帧开始计时。输入的时间会取整到最近的帧。"))
	];

	Grid->AddSlot(0, 1)
	.VAlign(VAlign_Center)
	.Padding(0.f, 3.f, 16.f, 3.f)
	[
		MakeLabel(MakeAttributeSP(this, &SFlowHMRCameraImportWindow::GetStartLabel))
	];
	Grid->AddSlot(1, 1)
	.Padding(0.f, 3.f)
	[
		MakeValueBox(&SFlowHMRCameraImportWindow::GetStartValue, &SFlowHMRCameraImportWindow::GetStartMin,
			&SFlowHMRCameraImportWindow::GetStartMax, &SFlowHMRCameraImportWindow::OnStartChanged,
			&SFlowHMRCameraImportWindow::OnStartCommitted)
	];

	Grid->AddSlot(0, 2)
	.VAlign(VAlign_Center)
	.Padding(0.f, 3.f, 16.f, 3.f)
	[
		MakeLabel(MakeAttributeSP(this, &SFlowHMRCameraImportWindow::GetEndLabel))
	];
	Grid->AddSlot(1, 2)
	.Padding(0.f, 3.f)
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		[
			MakeValueBox(&SFlowHMRCameraImportWindow::GetEndValue, &SFlowHMRCameraImportWindow::GetEndMin,
				&SFlowHMRCameraImportWindow::GetEndMax, &SFlowHMRCameraImportWindow::OnEndChanged,
				&SFlowHMRCameraImportWindow::OnEndCommitted)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(8.f, 0.f, 0.f, 0.f)
		[
			SNew(SButton)
			.Text(LOCTEXT("SelectAll", "全部"))
			.ToolTipText(LOCTEXT("SelectAllTip", "导入整个文件。"))
			.OnClicked(this, &SFlowHMRCameraImportWindow::OnSelectAll)
		]
	];

	TSharedRef<SVerticalBox> Section = SNew(SVerticalBox)
		.IsEnabled(this, &SFlowHMRCameraImportWindow::IsRangeEditable)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			FlowHMR::ImportWindow::MakeSectionTitle(LOCTEXT("RangeTitle", "导入范围"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 6.f, 0.f, 0.f)
		[
			Grid
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(this, &SFlowHMRCameraImportWindow::GetRangeSummary)
			.AutoWrapText(true)
		];

	if (bSourceValid && Source.SourceTrackStart != 0)
	{
		Section->AddSlot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("TrackStartNote", "帧号和时间都从 camera.json 第 0 帧算起，它对应 30 fps 源视频的第 {0} 帧。"),
				FlowHMR::ImportWindow::FormatInteger(Source.SourceTrackStart)))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
		];
	}
	return Section;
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
				.Text(LOCTEXT("Import", "导入"))
				.IsEnabled(this, &SFlowHMRCameraImportWindow::CanImport)
				.OnClicked(this, &SFlowHMRCameraImportWindow::OnImport)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("Cancel", "取消"))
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

// ---- Range ----------------------------------------------------------------------------------

int32 SFlowHMRCameraImportWindow::GetNumFrames() const
{
	// Parsed with default options, so the range is the whole file: [0, NumFrames).
	return bSourceValid ? Source.FrameEnd - Source.FrameStart : 0;
}

FFrameRate SFlowHMRCameraImportWindow::GetFrameRate() const
{
	return FlowHMR::FpsToFrameRate(bSourceValid ? Source.Fps : 30.0);
}

double SFlowHMRCameraImportWindow::FrameToSeconds(int32 Frame) const
{
	return GetFrameRate().AsSeconds(FFrameTime(Frame));
}

int32 SFlowHMRCameraImportWindow::SecondsToFrame(double Seconds) const
{
	return GetFrameRate().AsFrameTime(Seconds).RoundToFrame().Value;
}

double SFlowHMRCameraImportWindow::GetStartValue() const
{
	return RangeUnit == ERangeUnit::Frames ? FirstFrame : FrameToSeconds(FirstFrame);
}

TOptional<double> SFlowHMRCameraImportWindow::GetStartMin() const
{
	return 0.0;
}

TOptional<double> SFlowHMRCameraImportWindow::GetStartMax() const
{
	const int32 Last = FMath::Max(GetNumFrames() - 1, 0);
	return RangeUnit == ERangeUnit::Frames ? Last : FrameToSeconds(Last);
}

void SFlowHMRCameraImportWindow::OnStartChanged(double Value)
{
	const int32 NumFrames = GetNumFrames();
	if (NumFrames <= 0)
	{
		return;
	}
	const int32 Frame = RangeUnit == ERangeUnit::Frames ? FMath::RoundToInt32(Value) : SecondsToFrame(Value);
	FirstFrame = FMath::Clamp(Frame, 0, NumFrames - 1);
	// Moving the start past the end drags the end along, so the range is never empty.
	LastFrame = FMath::Max(LastFrame, FirstFrame);
	ImportError = FText::GetEmpty();
}

double SFlowHMRCameraImportWindow::GetEndValue() const
{
	return RangeUnit == ERangeUnit::Frames ? LastFrame : FrameToSeconds(LastFrame + 1);
}

TOptional<double> SFlowHMRCameraImportWindow::GetEndMin() const
{
	return RangeUnit == ERangeUnit::Frames ? 0.0 : FrameToSeconds(1);
}

TOptional<double> SFlowHMRCameraImportWindow::GetEndMax() const
{
	const int32 NumFrames = FMath::Max(GetNumFrames(), 1);
	return RangeUnit == ERangeUnit::Frames ? NumFrames - 1 : FrameToSeconds(NumFrames);
}

void SFlowHMRCameraImportWindow::OnEndChanged(double Value)
{
	const int32 NumFrames = GetNumFrames();
	if (NumFrames <= 0)
	{
		return;
	}
	// In seconds the end is exclusive: the range ends where its last frame ends, so 0 – 10 s at 30 fps is 300 frames.
	const int32 Frame = RangeUnit == ERangeUnit::Frames ? FMath::RoundToInt32(Value) : SecondsToFrame(Value) - 1;
	LastFrame = FMath::Clamp(Frame, 0, NumFrames - 1);
	// Moving the end before the start drags the start along, so the range is never empty.
	FirstFrame = FMath::Min(FirstFrame, LastFrame);
	ImportError = FText::GetEmpty();
}

double SFlowHMRCameraImportWindow::GetValueDelta() const
{
	return RangeUnit == ERangeUnit::Frames ? 1.0 : FrameToSeconds(1);
}

TOptional<int32> SFlowHMRCameraImportWindow::GetMinFractionalDigits() const
{
	return RangeUnit == ERangeUnit::Frames ? 0 : 2;
}

TOptional<int32> SFlowHMRCameraImportWindow::GetMaxFractionalDigits() const
{
	return RangeUnit == ERangeUnit::Frames ? 0 : 3;
}

FText SFlowHMRCameraImportWindow::GetStartLabel() const
{
	return RangeUnit == ERangeUnit::Frames ? LOCTEXT("StartFrameLabel", "起始帧") : LOCTEXT("StartTimeLabel", "开始时间（秒）");
}

FText SFlowHMRCameraImportWindow::GetEndLabel() const
{
	return RangeUnit == ERangeUnit::Frames ? LOCTEXT("EndFrameLabel", "结束帧（含）") : LOCTEXT("EndTimeLabel", "结束时间（秒）");
}

FReply SFlowHMRCameraImportWindow::OnSelectAll()
{
	FirstFrame = 0;
	LastFrame = FMath::Max(GetNumFrames() - 1, 0);
	ImportError = FText::GetEmpty();
	return FReply::Handled();
}

FText SFlowHMRCameraImportWindow::GetRangeSummary() const
{
	using namespace FlowHMR::ImportWindow;

	if (!bSourceValid)
	{
		return LOCTEXT("RangeUnavailable", "文件无法读取，不能选择范围。");
	}
	const int32 Count = LastFrame - FirstFrame + 1;
	return FText::Format(LOCTEXT("RangeSummary", "将导入第 {0} – {1} 帧，共 {2} 帧；{3} – {4} 秒，时长 {5} 秒。"),
		FormatInteger(FirstFrame), FormatInteger(LastFrame), FormatInteger(Count),
		FormatSeconds(FrameToSeconds(FirstFrame)), FormatSeconds(FrameToSeconds(LastFrame + 1)), FormatSeconds(FrameToSeconds(Count)));
}

// ---- Import ---------------------------------------------------------------------------------

EVisibility SFlowHMRCameraImportWindow::GetImportErrorVisibility() const
{
	return ImportError.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
}

bool SFlowHMRCameraImportWindow::CanImport() const
{
	return bSourceValid && AssetNameCheck != FlowHMR::Naming::ETakeNameCheck::Invalid;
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
