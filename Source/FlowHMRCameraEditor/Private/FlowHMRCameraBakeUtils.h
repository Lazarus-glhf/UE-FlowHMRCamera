#pragma once

#include "CoreMinimal.h"
#include "FlowHMRCameraTypes.h"

namespace FlowHMR::Bake
{
	/** True for the shots BakeCameraAnimationSequenceAssets bakes: those classified Moving or Zoom. */
	inline bool ShouldBakeCameraAnimation(const FFlowHMRCameraShot& Shot)
	{
		return Shot.Kind == EFlowHMRShotKind::Moving || Shot.Kind == EFlowHMRShotKind::Zoom;
	}
}
