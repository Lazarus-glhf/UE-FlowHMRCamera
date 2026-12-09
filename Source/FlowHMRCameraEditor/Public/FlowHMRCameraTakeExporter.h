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
};

/**
 * Take 导出器基类，每个子类导出一种资产。项目可以在自己的编辑器模块里继承它，导出自定义资产。
 * 子类只负责列出要导出的资产（GetExportItems）和逐个生成（CreateAsset）；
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
};

/** 导出关卡序列：每个镜头一台 CineCamera 和一段 camera cut。 */
UCLASS(meta = (DisplayName = "关卡序列导出器"))
class FLOWHMRCAMERAEDITOR_API UFlowHMRLevelSequenceExporter : public UFlowHMRCameraTakeExporter
{
	GENERATED_BODY()

public:
	UFlowHMRLevelSequenceExporter();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "关卡序列", meta = (DisplayName = "烘焙选项", ShowOnlyInnerProperties))
	FFlowHMRLevelSequenceBakeOptions BakeOptions;

	virtual FText GetExportTypeName() const override;
	virtual bool GetExportItems(const UFlowHMRCameraTake& Take, TArray<FFlowHMRExportItem>& OutItems, FString& OutError) const override;
	virtual UObject* CreateAsset(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, UObject* Outer) const override;
};

/** 导出相机动画：处理后分类为运动（Moving）或变焦（Zoom）的镜头各一个。 */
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
