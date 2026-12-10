#include "FlowHMRCameraTakeExporter.h"
#include "FlowHMRCameraBakeLibrary.h"
#include "FlowHMRCameraBakeUtils.h"
#include "FlowHMRCameraNaming.h"
#include "FlowHMRCameraTake.h"
#include "CameraAnimationSequence.h"
#include "LevelSequence.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraTakeExporter)

#define LOCTEXT_NAMESPACE "FlowHMRCameraTakeExporter"

DEFINE_LOG_CATEGORY_STATIC(LogFlowHMRCameraTakeExporter, Log, All);

// ---- 关卡序列 ----

UFlowHMRLevelSequenceExporter::UFlowHMRLevelSequenceExporter()
{
	AssetNameTemplate = FString(FlowHMR::Naming::LevelSequenceAssetPrefix) + TEXT("{Name}");
	ShotSequenceNameTemplate = FString(FlowHMR::Naming::LevelSequenceAssetPrefix) + TEXT("{Name}_Shot{ShotId}{DupSuffix}");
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

	FFlowHMRExportItem Master;
	Master.AssetClass = ULevelSequence::StaticClass();
	if (Layout == EFlowHMRLevelSequenceLayout::ShotSequences)
	{
		// 子序列在前，主序列最后并依赖全部子序列（按镜头顺序）。
		const TArray<FFlowHMRCameraShot>& Shots = Take.GetShots(EFlowHMRCameraData::Processed);
		for (int32 ShotIndex = 0; ShotIndex < Shots.Num(); ++ShotIndex)
		{
			if (Shots[ShotIndex].HasCamera())
			{
				Master.DependsOn.Add(OutItems.Num());
				FFlowHMRExportItem& Item = OutItems.AddDefaulted_GetRef();
				Item.AssetClass = ULevelSequence::StaticClass();
				Item.ShotIndex = ShotIndex;
			}
		}
	}
	OutItems.Add(MoveTemp(Master));
	return true;
}

UObject* UFlowHMRLevelSequenceExporter::CreateAsset(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, UObject* Outer) const
{
	return CreateAssetWithDependencies(Take, Item, {}, Outer);
}

UObject* UFlowHMRLevelSequenceExporter::CreateAssetWithDependencies(UFlowHMRCameraTake& Take, const FFlowHMRExportItem& Item, TConstArrayView<UObject*> Dependencies, UObject* Outer) const
{
	if (Layout == EFlowHMRLevelSequenceLayout::Single)
	{
		return UFlowHMRCameraBakeLibrary::BakeLevelSequence(&Take, Outer, NAME_None, BakeOptions);
	}
	if (Item.ShotIndex != INDEX_NONE)
	{
		return UFlowHMRCameraBakeLibrary::BakeShotLevelSequence(&Take, Item.ShotIndex, Outer, NAME_None, BakeOptions);
	}

	// 主序列：依赖项依次对应有相机数据的镜头（见 GetExportItems），其余镜头留空。
	Take.RefreshProcessedShots();
	const TArray<FFlowHMRCameraShot>& Shots = Take.GetShots(EFlowHMRCameraData::Processed);
	TArray<ULevelSequence*> ShotSequences;
	ShotSequences.Init(nullptr, Shots.Num());
	int32 NextDependency = 0;
	for (int32 ShotIndex = 0; ShotIndex < Shots.Num(); ++ShotIndex)
	{
		if (!Shots[ShotIndex].HasCamera())
		{
			continue;
		}
		ULevelSequence* ShotSequence = Dependencies.IsValidIndex(NextDependency) ? Cast<ULevelSequence>(Dependencies[NextDependency]) : nullptr;
		if (!ShotSequence)
		{
			UE_LOG(LogFlowHMRCameraTakeExporter, Error, TEXT("主序列缺少镜头 %d 的子序列。"), Shots[ShotIndex].ShotId);
			return nullptr;
		}
		ShotSequences[ShotIndex] = ShotSequence;
		++NextDependency;
	}
	if (NextDependency != Dependencies.Num())
	{
		UE_LOG(LogFlowHMRCameraTakeExporter, Error, TEXT("主序列收到 %d 个子序列，但只有 %d 个镜头有相机数据。"), Dependencies.Num(), NextDependency);
		return nullptr;
	}
	return UFlowHMRCameraBakeLibrary::BakeMasterLevelSequence(&Take, ShotSequences, Outer, NAME_None);
}

FString UFlowHMRLevelSequenceExporter::GetAssetNameTemplate(const FFlowHMRExportItem& Item) const
{
	return Layout == EFlowHMRLevelSequenceLayout::ShotSequences && Item.ShotIndex != INDEX_NONE ? ShotSequenceNameTemplate : AssetNameTemplate;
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
