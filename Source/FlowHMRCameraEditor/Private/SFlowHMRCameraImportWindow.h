#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"
#include "Widgets/SCompoundWidget.h"
#include "FlowHMRCameraImporter.h"
#include "FlowHMRCameraNaming.h"

class SEditableTextBox;
class SWindow;

/**
 * 交互式导入 camera.json 时的选项窗口：Take 资产名和导入范围。
 *
 * UFlowHMRCameraTakeFactory 以模态方式显示它，关闭后用 ShouldImport、GetAssetName、GetImportOptions 和 GetParsedCamera
 * 读取结果。窗口打开时会先完整解析一遍文件，用来显示帧率、总帧数等信息，并把范围限制在文件之内。点导入时再按所选范围解析，
 * 失败的话在窗口里提示，不会关闭窗口。
 *
 * 范围可以按帧或按秒输入。秒只是输入方式：窗口里始终按帧保存，导入选项里也只有帧。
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
		/** Options the window starts from (clamped to the file). */
		SLATE_ARGUMENT(FFlowHMRCameraImportOptions, ImportOptions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** True if the user clicked Import; the getters below then hold the choices. */
	bool ShouldImport() const { return bShouldImport; }

	const FString& GetAssetName() const { return AssetName; }

	/**
	 * The chosen range as import options. A range that runs to the last frame of the file is stored as FrameEnd = -1, so
	 * re-importing a longer file still imports to its end.
	 */
	FFlowHMRCameraImportOptions GetImportOptions() const;

	/** The camera parsed with GetImportOptions(). Only set when ShouldImport() is true. */
	const FFlowHMRParsedCamera& GetParsedCamera() const { return ParsedCamera; }

	/** The widget to focus when the window opens: the asset name box. */
	TSharedPtr<SWidget> GetWidgetToFocus() const;

	//~ SWidget interface
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	/** How the range is entered. */
	enum class ERangeUnit : uint8
	{
		Frames,
		Seconds,
	};

	/** File path and what the file holds: frame rate, frame count, duration, resolution and shots (or why it cannot be read). */
	TSharedRef<SWidget> MakeSourceSection();
	/** Asset name box and the result of checking the name. */
	TSharedRef<SWidget> MakeAssetNameSection();
	/** Unit switch, start and end boxes, and what the range selects. */
	TSharedRef<SWidget> MakeRangeSection();
	/** Error from the last Import click, then the Import and Cancel buttons. */
	TSharedRef<SWidget> MakeButtonSection();

	/** Escape cancels the window; any other key goes on to the handler of whoever has focus. */
	FReply HandleCancelKey(const FKeyEvent& InKeyEvent);

	FReply OnAssetNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);
	void OnAssetNameChanged(const FText& NewText);
	void OnAssetNameCommitted(const FText& NewText, ETextCommit::Type CommitType);
	FText GetAssetNameMessage() const { return AssetNameMessage; }
	FSlateColor GetAssetNameMessageColor() const;

	// ---- Range ----

	/** Frames in the file (0 when it cannot be read). */
	int32 GetNumFrames() const;
	FFrameRate GetFrameRate() const;
	double FrameToSeconds(int32 Frame) const;
	/** The frame nearest to a time (seconds from camera.json frame 0). */
	int32 SecondsToFrame(double Seconds) const;

	bool IsRangeEditable() const { return bSourceValid; }
	ERangeUnit GetRangeUnit() const { return RangeUnit; }
	void OnRangeUnitChanged(ERangeUnit NewUnit) { RangeUnit = NewUnit; }

	/** Start box: the first frame, or its start time. */
	double GetStartValue() const;
	TOptional<double> GetStartMin() const;
	TOptional<double> GetStartMax() const;
	void OnStartChanged(double Value);
	void OnStartCommitted(double Value, ETextCommit::Type CommitType) { OnStartChanged(Value); }

	/** End box: the last frame (inclusive), or the time the range ends (exclusive: the end of the last frame). */
	double GetEndValue() const;
	TOptional<double> GetEndMin() const;
	TOptional<double> GetEndMax() const;
	void OnEndChanged(double Value);
	void OnEndCommitted(double Value, ETextCommit::Type CommitType) { OnEndChanged(Value); }

	double GetValueDelta() const;
	TOptional<int32> GetMinFractionalDigits() const;
	TOptional<int32> GetMaxFractionalDigits() const;
	FText GetStartLabel() const;
	FText GetEndLabel() const;

	FReply OnSelectAll();

	/** What the range selects, in frames and in seconds. */
	FText GetRangeSummary() const;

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

	/** The whole file, parsed with default options when the window opens. Only meaningful when bSourceValid. */
	FFlowHMRParsedCamera Source;
	bool bSourceValid = false;
	/** Why the file cannot be read; empty when bSourceValid. */
	FText SourceError;

	/** Chosen range, inclusive, in camera.json frames. Always within the file and never empty. */
	int32 FirstFrame = 0;
	int32 LastFrame = 0;
	ERangeUnit RangeUnit = ERangeUnit::Frames;

	TSharedPtr<SEditableTextBox> AssetNameTextBox;
	FlowHMR::Naming::ETakeNameCheck AssetNameCheck = FlowHMR::Naming::ETakeNameCheck::Invalid;
	FText AssetNameMessage;

	/** Why the file could not be parsed with the chosen range; empty if Import has not failed. */
	FText ImportError;

	FFlowHMRParsedCamera ParsedCamera;
	bool bShouldImport = false;
};
