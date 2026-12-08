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

	/**
	 * Weights of a local linear fit at a key: the fitted value there is the sum of Coefficients[i] * value of key First + i.
	 * The keys from First to Last are weighted by a Gaussian of their frame distance to the key. The coefficients sum to 1.
	 */
	void LocalLinearFitCoefficients(TConstArrayView<FFlowHMRCameraKey> Keys, int32 Centre, int32 First, int32 Last, double Sigma, TArray<double>& OutCoefficients)
	{
		const double CentreFrame = Keys[Centre].Frame;
		OutCoefficients.Reset();

		double S0 = 0.0;
		double S1 = 0.0;
		double S2 = 0.0;
		for (int32 Index = First; Index <= Last; ++Index)
		{
			const double Dt = Keys[Index].Frame - CentreFrame;
			const double W = FMath::Exp(-0.5 * FMath::Square(Dt / Sigma));
			OutCoefficients.Add(W);
			S0 += W;
			S1 += W * Dt;
			S2 += W * Dt * Dt;
		}

		// Fitting a + b * dt by weighted least squares gives a = sum(w * (S2 - S1 * dt) * y) / (S0 * S2 - S1^2). With a
		// single key (or no spread in time) there is no slope to fit, so fall back to the weighted mean.
		const double Determinant = S0 * S2 - S1 * S1;
		const bool bFitSlope = Determinant > 1e-9 * S0 * S2;
		for (int32 Index = First; Index <= Last; ++Index)
		{
			double& Coefficient = OutCoefficients[Index - First];
			const double Dt = Keys[Index].Frame - CentreFrame;
			Coefficient = bFitSlope ? Coefficient * (S2 - S1 * Dt) / Determinant : Coefficient / S0;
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

UFlowHMRCameraSmoothEdit::UFlowHMRCameraSmoothEdit()
{
	BlendFrames = 5;
}

void UFlowHMRCameraSmoothEdit::ComputeShot(const FFlowHMRCameraShot& Original, const FFlowHMRCameraShot& Current, TConstArrayView<float> Weights, FFlowHMRCameraShot& Target) const
{
	const TArray<FFlowHMRCameraKey>& Keys = Current.Keys;
	const double Sigma = FMath::Max(static_cast<double>(SmoothingFrames), 0.1);
	const int32 Radius = FMath::CeilToInt32(3.0 * Sigma);
	const bool bLocation = AffectsChannel(EFlowHMRCameraChannels::Location);
	const bool bRotation = AffectsChannel(EFlowHMRCameraChannels::Rotation);
	const bool bLens = AffectsChannel(EFlowHMRCameraChannels::Lens);

	TArray<double> Coefficients;
	for (int32 Centre = 0; Centre < Keys.Num(); ++Centre)
	{
		if (Weights[Centre] <= 0.f)
		{
			continue;
		}

		// Keys of this shot within Radius frames. Keys are sorted by frame; invalid frames simply have no key.
		const int32 CentreFrame = Keys[Centre].Frame;
		int32 First = Centre;
		while (First > 0 && CentreFrame - Keys[First - 1].Frame <= Radius)
		{
			--First;
		}
		int32 Last = Centre;
		while (Last < Keys.Num() - 1 && Keys[Last + 1].Frame - CentreFrame <= Radius)
		{
			++Last;
		}
		FlowHMR::Edits::LocalLinearFitCoefficients(Keys, Centre, First, Last, Sigma, Coefficients);

		// Fit offsets from the centre key, which keeps the sums small and lets rotations be fitted in the tangent space
		// at the centre rotation.
		const FFlowHMRCameraKey& CentreKey = Keys[Centre];
		const FQuat CentreInverse = CentreKey.Rotation.Inverse();
		FVector LocationOffset = FVector::ZeroVector;
		FVector RotationOffset = FVector::ZeroVector;
		double FxOffset = 0.0;
		for (int32 Index = First; Index <= Last; ++Index)
		{
			const double Coefficient = Coefficients[Index - First];
			const FFlowHMRCameraKey& Key = Keys[Index];
			if (bLocation)
			{
				LocationOffset += Coefficient * (Key.Location - CentreKey.Location);
			}
			if (bRotation)
			{
				// q and -q are the same rotation; take the one on the centre's side so the shorter path is fitted.
				FQuat Relative = CentreInverse * Key.Rotation;
				if (Relative.W < 0.0)
				{
					Relative = FQuat(-Relative.X, -Relative.Y, -Relative.Z, -Relative.W);
				}
				const FQuat Log = Relative.Log();
				RotationOffset += Coefficient * FVector(Log.X, Log.Y, Log.Z);
			}
			if (bLens)
			{
				FxOffset += Coefficient * (static_cast<double>(Key.Fx) - CentreKey.Fx);
			}
		}

		FFlowHMRCameraKey& TargetKey = Target.Keys[Centre];
		if (bLocation)
		{
			TargetKey.Location = CentreKey.Location + LocationOffset;
		}
		if (bRotation)
		{
			TargetKey.Rotation = (CentreKey.Rotation * FQuat(RotationOffset.X, RotationOffset.Y, RotationOffset.Z, 0.0).Exp()).GetNormalized();
		}
		if (bLens && CentreKey.Fx > 0.f)
		{
			TargetKey.Fx = static_cast<float>(CentreKey.Fx + FxOffset);
			TargetKey.Fy = CentreKey.Fy * TargetKey.Fx / CentreKey.Fx;
		}
	}
}

void UFlowHMRCameraRestoreEdit::ComputeShot(const FFlowHMRCameraShot& Original, const FFlowHMRCameraShot& Current,
	TConstArrayView<float> Weights, FFlowHMRCameraShot& Target) const
{
	Target.Keys = Original.Keys;
}
