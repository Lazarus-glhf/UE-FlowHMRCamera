#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "FlowHMRCameraTakeExporter.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SubclassOf.h"
#include "FlowHMRCameraTakeTools.generated.h"

class UFlowHMRCameraTake;

UENUM(BlueprintType)
enum class EFlowHMRExportOutputStatus : uint8
{
	/** 目标位置为空，将新建。 */
	New UMETA(DisplayName = "新建"),
	/** 已有同类资产，将被替换（不可撤销）。 */
	Replaces UMETA(DisplayName = "替换"),
	/** 无法写入：名字不合法、与其它导出项重名，或被其它类型的资产、地图占用。 */
	Blocked UMETA(DisplayName = "无法写入"),
};

/** 一个导出项将写入的位置及其状态。 */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRExportOutput
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出", meta = (DisplayName = "导出项"))
	FFlowHMRExportItem Item;

	/** 目录，如 /Game/FlowHMR。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出", meta = (DisplayName = "目录"))
	FString PackagePath;

	/** 按模板展开后的资产名。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出", meta = (DisplayName = "资产名"))
	FString AssetName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出", meta = (DisplayName = "状态"))
	EFlowHMRExportOutputStatus Status = EFlowHMRExportOutputStatus::New;

	/** 无法写入的原因。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出", meta = (DisplayName = "原因"))
	FString BlockedReason;

	FString GetPackageName() const { return PackagePath / AssetName; }
};

/** 一个 Take 的导出结果。 */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRExportResult
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出")
	TObjectPtr<UFlowHMRCameraTake> Take;

	/** 所有导出项都已生成。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出", meta = (DisplayName = "成功"))
	bool bSucceeded = false;

	/** 生成的资产（未保存）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出", meta = (DisplayName = "资产"))
	TArray<TObjectPtr<UObject>> Assets;

	/** 失败原因，详情见 Output Log。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "导出", meta = (DisplayName = "错误"))
	TArray<FString> Errors;
};

/**
 * Take 导出工具，所有导出类型共用（类型由导出器决定，见 UFlowHMRCameraTakeExporter）。
 * 供 Editor Utility Blueprint（如 Take 的 Asset Action Utility）、Python 和 C++ 调用。
 */
UCLASS()
class FLOWHMRCAMERAEDITOR_API UFlowHMRCameraTakeTools : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * 编辑器里批量导出，一般传入 Get Selected Assets 的结果，非 Take 资产会被忽略：
	 * 1. 弹出导出窗口：选择导出类型（所有非抽象的 C++ 导出器子类）、编辑其设置、可选导出后保存；
	 * 2. 检查全部目标，有无法写入的或两个 Take 写同一资产时一个都不导出；
	 * 3. 需要替换已有资产时只确认一次；
	 * 4. 导出、按需保存、弹出通知。
	 * ExporterClass 为窗口里默认选中的类型，可留空。无界面可问时必须指定，且用默认设置、不保存、不替换已有资产。
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera|Tools")
	static TArray<FFlowHMRExportResult> ExportTakesInEditor(const TArray<UObject*>& Assets, TSubclassOf<UFlowHMRCameraTakeExporter> ExporterClass);

	/** 预览导出：每个导出项写到哪里、新建还是替换、能否写入。通过资产注册表查找，未加载的资产也能查到。无法导出时返回 false 并给出 OutError。 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera|Tools")
	static bool PreviewExport(UFlowHMRCameraTake* Take, const UFlowHMRCameraTakeExporter* Exporter, TArray<FFlowHMRExportOutput>& OutOutputs, FString& OutError);

	/** 导出一个 Take。不弹窗、不保存；有导出项无法写入时整个不导出；已有同类资产直接替换。 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera|Tools")
	static FFlowHMRExportResult ExportTake(UFlowHMRCameraTake* Take, const UFlowHMRCameraTakeExporter* Exporter);

	/** 从资产列表中挑出 Take。 */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera|Tools")
	static TArray<UFlowHMRCameraTake*> FilterTakes(const TArray<UObject*>& Assets);

	/** Take 名去掉 CT_ 前缀（没有前缀时为整个名字），即模板中的 {Name}。 */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera|Tools")
	static FString GetExportBaseName(const UFlowHMRCameraTake* Take);

	/** 实际输出目录：OutputFolder 非空时用它，否则用 Take 所在目录。末尾不带 '/'。 */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera|Tools")
	static FString GetExportFolder(const UFlowHMRCameraTake* Take, const FDirectoryPath& OutputFolder);

	/** 保存资产，需要时先从源码管理签出。任一资产未保存（含取消签出）时返回 false。 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera|Tools")
	static bool SaveAssets(const TArray<UObject*>& Assets);
};
