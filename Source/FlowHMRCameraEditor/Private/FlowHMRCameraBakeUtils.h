#pragma once

#include "CoreMinimal.h"
#include "FlowHMRCameraTypes.h"

class UFlowHMRCameraTake;

namespace FlowHMR::Bake
{
	/** 镜头 id 在 Take 里出现多次时返回 "_F<起始帧>"，否则为空。 */
	FString DuplicateShotSuffix(const UFlowHMRCameraTake& Take, const FFlowHMRCameraShot& Shot);

	/** 丢弃不会成为资产的对象：去掉 Public/Standalone 并标记为垃圾，不会被保存，GC 可回收。 */
	void DiscardObject(UObject* Object);

	/** True for the shots BakeCameraAnimationSequenceAssets bakes: those classified Moving or Zoom. */
	inline bool ShouldBakeCameraAnimation(const FFlowHMRCameraShot& Shot)
	{
		return Shot.Kind == EFlowHMRShotKind::Moving || Shot.Kind == EFlowHMRShotKind::Zoom;
	}
}
