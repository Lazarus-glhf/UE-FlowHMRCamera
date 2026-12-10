#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "FlowHMRCameraBakeLibrary.h"
#include "UObject/Object.h"
#include "FlowHMRCameraTakeExporter.generated.h"

class UFlowHMRCameraTake;

/** 导出器要生成的一个资产。 */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRExportItem
{
	GENERATED_BODY()

	/** 资产类型，必须与 CreateAsset 生成的对象类型完全一致。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "导出", meta = (DisplayName = "资产类型"))
	TSubclassOf<UObject> AssetClass;

	/** 对应镜头在 Take 中的序号；整个 Take 只生成一个资产时为 -1。资产名中的镜头占位符依赖它。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "导出", meta = (DisplayName = "镜头序号"))
	int32 ShotIndex = INDEX_NONE;

	/**
	 * 本项引用的其它导出项：同一列表中的序号，必须排在本项之前。框架先生成并放进资产包的依赖项，
	 * 再把它们按此顺序传给 CreateAssetWithDependencies；任一依赖项生成失败时本项不生成。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "导出", meta = (DisplayName = "依赖项"))
	TArray<int32> DependsOn;
};

/**
 * Take 导出器基类，每个子类导出一种资产。项目可以在自己的编辑器模块里继承它，导出自定义资产。
 * 子类只负责列出要导出的资产（GetExportItems）和逐个生成（CreateAsset，引用其它导出项时用 CreateAssetWithDependencies）；
 * 目录、命名、校验、替换确认、保存和通知由 UFlowHMRCameraTakeTools 统一处理。
 */
UCLASS(Abstract, BlueprintType)
class FLOWHMRCAMERAEDITOR_API UFlowHMRCameraTakeExporter : public UObject
{
	GENERATED_BODY()

public:
	/** 输出目录，如 /Game/Cinematics。留空则输出到 Take 所在目录。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "输出", meta = (DisplayName = "输出目录", ContentDir, LongPackageName))
	FDirectoryPath OutputFolder;

	/**
	 * 资产名模板。占位符：
	 * {Name} Take 名去掉 CT_ 前缀；{Take} 完整 Take 名；
	 * {ShotId} 三位镜头 id；{ShotStart} 镜头起始帧；{DupSuffix} 镜头 id 重复出现时为 _F<起始帧>，否则为空。
	 * 镜头占位符只能用于按镜头导出的资产。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "输出", meta = (DisplayName = "资产名"))
	FString AssetNameTemplate;

	/** 导出类型的显示名，如“关卡序列”。 */
	virtual FText GetExportTypeName() const PURE_VIRTUAL(UFlowHMRCameraTakeExporter::GetExportTypeName, return FText::GetEmpty(););

	/**
	 * 列出要导出的资产。调用前框架已刷新 Take 的处理后镜头，镜头序号按 GetShots(Processed) 计。
	 * 无法导出时返回 false 并给出 OutError；没有可导出的资产时返回 true 和空列表。
	 */
	virtual bool GetExportItems(const UFlowHMRCameraTake& Take, TArray<FFlowHMRExportItem>& OutItems, FString& OutError) const PURE_VIRTUAL(UFlowHMRCameraTakeExporter::GetExportItems, return false;);

	/** 生成一个导出项，放在 Outer（临时包）里，不要自己放进资产包。失败返回 nullptr。 */
	virtual UObject* CreateAsset(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, UObject* Outer) const PURE_VIRTUAL(UFlowHMRCameraTakeExporter::CreateAsset, return nullptr;);

	/**
	 * 框架实际调用的生成入口。Dependencies 与 Item.DependsOn 一一对应，是已放进资产包的资产（没有依赖时为空）。
	 * 默认忽略依赖、调用 CreateAsset。
	 */
	virtual UObject* CreateAssetWithDependencies(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, TConstArrayView<UObject*> Dependencies, UObject* Outer) const
	{
		return CreateAsset(Take, Item, Outer);
	}

	/** 导出项使用的资产名模板，默认为 AssetNameTemplate。一次导出生成多种资产时可按导出项区分。 */
	virtual FString GetAssetNameTemplate(const FFlowHMRExportItem& Item) const { return AssetNameTemplate; }
};

/** 关卡序列的组织方式。 */
UENUM(BlueprintType)
enum class EFlowHMRLevelSequenceLayout : uint8
{
	/** 一个关卡序列，每个镜头一台 CineCamera 和一段 camera cut。 */
	Single UMETA(DisplayName = "单个序列"),
	/** 每个有相机数据的镜头一个子序列（一台 CineCamera 加一段 camera cut），主序列用 Shot 轨道按镜头排列子序列。 */
	ShotSequences UMETA(DisplayName = "主序列 + 镜头子序列"),
};

/** 导出关卡序列：单个序列，或主序列加每个镜头一个子序列。 */
UCLASS(meta = (DisplayName = "关卡序列导出器"))
class FLOWHMRCAMERAEDITOR_API UFlowHMRLevelSequenceExporter : public UFlowHMRCameraTakeExporter
{
	GENERATED_BODY()

public:
	UFlowHMRLevelSequenceExporter();

	/**
	 * 拆分为主序列和镜头子序列时，主序列用“资产名”模板，子序列用“子序列资产名”模板。
	 * 没有相机数据的镜头不生成子序列，主序列在该段留空（“缺失镜头沿用上一相机”不生效）。
	 * 重新导出不会删除镜头变化后不再使用的旧子序列。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "关卡序列", meta = (DisplayName = "序列结构"))
	EFlowHMRLevelSequenceLayout Layout = EFlowHMRLevelSequenceLayout::Single;

	/** 镜头子序列的资产名模板，占位符同“资产名”，必须能区分镜头（一般含 {ShotId}{DupSuffix}）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "输出", meta = (DisplayName = "子序列资产名", EditCondition = "Layout == EFlowHMRLevelSequenceLayout::ShotSequences", EditConditionHides))
	FString ShotSequenceNameTemplate;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "关卡序列", meta = (DisplayName = "烘焙选项", ShowOnlyInnerProperties))
	FFlowHMRLevelSequenceBakeOptions BakeOptions;

	virtual FText GetExportTypeName() const override;
	virtual bool GetExportItems(const UFlowHMRCameraTake& Take, TArray<FFlowHMRExportItem>& OutItems, FString& OutError) const override;
	virtual UObject* CreateAsset(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, UObject* Outer) const override;
	virtual UObject* CreateAssetWithDependencies(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, TConstArrayView<UObject*> Dependencies, UObject* Outer) const override;
	virtual FString GetAssetNameTemplate(const FFlowHMRExportItem& Item) const override;
};

/** 导出相机动画：每个有相机数据的镜头一个（包括静止镜头）。 */
UCLASS(meta = (DisplayName = "相机动画导出器"))
class FLOWHMRCAMERAEDITOR_API UFlowHMRCameraAnimationExporter : public UFlowHMRCameraTakeExporter
{
	GENERATED_BODY()

public:
	UFlowHMRCameraAnimationExporter();

	/** 给焦距打关键帧。焦距是绝对值，播放时会覆盖相机原有焦距。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "相机动画", meta = (DisplayName = "烘焙焦距"))
	bool bBakeFocalLength = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "相机动画", meta = (DisplayName = "关键帧精简"))
	FFlowHMRKeyReductionOptions KeyReduction;

	virtual FText GetExportTypeName() const override;
	virtual bool GetExportItems(const UFlowHMRCameraTake& Take, TArray<FFlowHMRExportItem>& OutItems, FString& OutError) const override;
	virtual UObject* CreateAsset(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, UObject* Outer) const override;
};
