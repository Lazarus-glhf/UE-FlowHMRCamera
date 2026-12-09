#include "FlowHMRCameraTakeExporter.h"
#include "FlowHMRCameraBakeLibrary.h"
#include "FlowHMRCameraBakeUtils.h"
#include "FlowHMRCameraNaming.h"
#include "FlowHMRCameraTake.h"
#include "CameraAnimationSequence.h"
#include "LevelSequence.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraTakeExporter)

#define LOCTEXT_NAMESPACE "FlowHMRCameraTakeExporter"

// ---- 关卡序列 ----

UFlowHMRLevelSequenceExporter::UFlowHMRLevelSequenceExporter()
{
	AssetNameTemplate = FString(FlowHMR::Naming::LevelSequenceAssetPrefix) + TEXT("{Name}");
}

FText UFlowHMRLevelSequenceExporter::GetExportTypeName() const
{
	return LOCTEXT("LevelSequence", "关卡序列");
}

bool UFlowHMRLevelSequenceExporter::GetExportItems(const UFlowHMRCameraTake& Take, TArray<FFlowHMRExportItem>& OutItems, FString& OutError) const
{
	if (Take.Shots.IsEmpty())
	{
		OutError = TEXT("Take 没有镜头。");
		return false;
	}

	FFlowHMRExportItem& Item = OutItems.AddDefaulted_GetRef();
	Item.AssetClass = ULevelSequence::StaticClass();
	return true;
}

UObject* UFlowHMRLevelSequenceExporter::CreateAsset(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, UObject* Outer) const
{
	return UFlowHMRCameraBakeLibrary::BakeLevelSequence(&Take, Outer, NAME_None, BakeOptions);
}

// ---- 相机动画 ----

UFlowHMRCameraAnimationExporter::UFlowHMRCameraAnimationExporter()
{
	AssetNameTemplate = FString(FlowHMR::Naming::CameraAnimAssetPrefix) + TEXT("{Name}_Shot{ShotId}{DupSuffix}");
}

FText UFlowHMRCameraAnimationExporter::GetExportTypeName() const
{
	return LOCTEXT("CameraAnimation", "相机动画");
}

bool UFlowHMRCameraAnimationExporter::GetExportItems(const UFlowHMRCameraTake& Take, TArray<FFlowHMRExportItem>& OutItems, FString& OutError) const
{
	// 处理后有相机数据的镜头都导出；没有恢复出相机的镜头没有可烘焙的数据。
	const TArray<FFlowHMRCameraShot>& Shots = Take.GetShots(EFlowHMRCameraData::Processed);
	for (int32 ShotIndex = 0; ShotIndex < Shots.Num(); ++ShotIndex)
	{
		if (FlowHMR::Bake::ShouldBakeCameraAnimation(Shots[ShotIndex]))
		{
			FFlowHMRExportItem& Item = OutItems.AddDefaulted_GetRef();
			Item.AssetClass = UCameraAnimationSequence::StaticClass();
			Item.ShotIndex = ShotIndex;
		}
	}
	return true;
}

UObject* UFlowHMRCameraAnimationExporter::CreateAsset(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, UObject* Outer) const
{
	return UFlowHMRCameraBakeLibrary::BakeCameraAnimationSequence(&Take, Item.ShotIndex, Outer, NAME_None, bBakeFocalLength, KeyReduction);
}

#undef LOCTEXT_NAMESPACE
