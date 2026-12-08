#include "FlowHMRCameraEdits.h"
#include "FlowHMRCameraTake.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraEdits)

namespace FlowHMR::Edits
{
	/** Moves the channels Edit affects from Current towards Target by Weight (exactly onto Target at weight 1). */
	void BlendKey(const UFlowHMRCameraEdit& Edit, const FFlowHMRCameraKey& Target, float Weight, FFlowHMRCameraKey& Current)
	{
		const bool bFull = Weight >= 1.f;
		if (Edit.AffectsChannel(EFlowHMRCameraChannels::Location))
		{
			Current.Location = bFull ? Target.Location : FMath::Lerp(Current.Location, Target.Location, static_cast<double>(Weight));
		}
		if (Edit.AffectsChannel(EFlowHMRCameraChannels::Rotation))
		{
			Current.Rotation = bFull ? Target.Rotation : FQuat::Slerp(Current.Rotation, Target.Rotation, Weight).GetNormalized();
		}
		if (Edit.AffectsChannel(EFlowHMRCameraChannels::Lens))
		{
			Current.Fx = bFull ? Target.Fx : FMath::Lerp(Current.Fx, Target.Fx, Weight);
			Current.Fy = bFull ? Target.Fy : FMath::Lerp(Current.Fy, Target.Fy, Weight);
		}
	}
}

void UFlowHMRCameraEdit::Apply(const TArray<FFlowHMRCameraShot>& Original, TArray<FFlowHMRCameraShot>& InOutShots) const
{
	if (!bEnabled || Channels == 0 || !ensure(Original.Num() == InOutShots.Num()))
	{
		return;
	}

	TArray<float> Weights;
	for (int32 ShotIndex = 0; ShotIndex < InOutShots.Num(); ++ShotIndex)
	{
		FFlowHMRCameraShot& Shot = InOutShots[ShotIndex];
		const FFlowHMRCameraShot& OriginalShot = Original[ShotIndex];
		if (Shot.Keys.IsEmpty() || !ensure(OriginalShot.Keys.Num() == Shot.Keys.Num())
			|| (!ShotIds.IsEmpty() && !ShotIds.Contains(Shot.ShotId)))
		{
			continue;
		}

		Weights.Reset(Shot.Keys.Num());
		bool bAnyWeight = false;
		for (const FFlowHMRCameraKey& Key : Shot.Keys)
		{
			const float Weight = GetWeight(Shot, Key.Frame);
			Weights.Add(Weight);
			bAnyWeight |= Weight > 0.f;
		}
		if (!bAnyWeight)
		{
			continue;
		}

		FFlowHMRCameraShot Target = Shot;
		ComputeShot(OriginalShot, Shot, Weights, Target);
		for (int32 KeyIndex = 0; KeyIndex < Shot.Keys.Num(); ++KeyIndex)
		{
			if (Weights[KeyIndex] > 0.f)
			{
				FlowHMR::Edits::BlendKey(*this, Target.Keys[KeyIndex], Weights[KeyIndex], Shot.Keys[KeyIndex]);
			}
		}
	}
}

float UFlowHMRCameraEdit::GetWeight(const FFlowHMRCameraShot& Shot, int32 Frame) const
{
	// The part of the range inside the shot.
	const int32 ShotLast = Shot.EndFrame - 1;
	const int32 First = FMath::Max(FirstFrame, Shot.StartFrame);
	const int32 Last = LastFrame < 0 ? ShotLast : FMath::Min(LastFrame, ShotLast);
	if (Frame < First || Frame > Last)
	{
		return 0.f;
	}
	if (BlendFrames <= 0)
	{
		return 1.f;
	}

	// Fade in after a range start inside the shot and out before a range end inside it. The first and last frame of the
	// range get 1 / (BlendFrames + 1), the frames BlendFrames or more inside the range full weight.
	float Weight = 1.f;
	const float Steps = static_cast<float>(BlendFrames + 1);
	if (First > Shot.StartFrame)
	{
		Weight = FMath::Min(Weight, (Frame - First + 1) / Steps);
	}
	if (Last < ShotLast)
	{
		Weight = FMath::Min(Weight, (Last - Frame + 1) / Steps);
	}
	return Weight;
}

#if WITH_EDITOR
void UFlowHMRCameraEdit::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	NotifyOwningTake();
}

void UFlowHMRCameraEdit::PostEditUndo()
{
	Super::PostEditUndo();
	NotifyOwningTake();
}
#endif

void UFlowHMRCameraEdit::NotifyOwningTake()
{
	if (UFlowHMRCameraTake* Take = GetTypedOuter<UFlowHMRCameraTake>())
	{
		Take->RefreshProcessedShots();
	}
}
