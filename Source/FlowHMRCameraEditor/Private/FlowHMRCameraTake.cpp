#include "FlowHMRCameraTake.h"
#include "FlowHMRCameraConversion.h"
#include "FlowHMRCameraEdits.h"
#include "FlowHMRCameraImporter.h"
#include "Algo/BinarySearch.h"
#include "EditorFramework/AssetImportData.h"
#include "UObject/AssetRegistryTagsContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraTake)

namespace FlowHMR::TakeProcessing
{
	/** Differences below these count as unchanged (they are rounding, not edits). */
	constexpr double LocationChangeTolerance = 1e-3;
	constexpr double RotationChangeToleranceDegrees = 1e-3;
	constexpr double FxChangeTolerance = 1e-3;

	/** How far a processed shot is from the imported one. Both have the same layout. */
	FFlowHMRCameraShotChanges CompareShots(const FFlowHMRCameraShot& Original, const FFlowHMRCameraShot& Processed)
	{
		FFlowHMRCameraShotChanges Changes;
		Changes.ShotId = Processed.ShotId;
		Changes.StartFrame = Processed.StartFrame;
		Changes.EndFrame = Processed.EndFrame;
		Changes.Kind = Processed.Kind;
		Changes.NumKeys = Processed.Keys.Num();
		if (!ensure(Original.Keys.Num() == Processed.Keys.Num()))
		{
			return Changes;
		}

		for (int32 Index = 0; Index < Processed.Keys.Num(); ++Index)
		{
			const FFlowHMRCameraKey& Before = Original.Keys[Index];
			const FFlowHMRCameraKey& After = Processed.Keys[Index];
			const double LocationChange = FVector::Dist(Before.Location, After.Location);
			const double RotationChange = FMath::RadiansToDegrees(Before.Rotation.AngularDistance(After.Rotation));
			const double FxChange = FMath::Abs(static_cast<double>(After.Fx) - Before.Fx);

			Changes.MaxLocationChange = FMath::Max(Changes.MaxLocationChange, static_cast<float>(LocationChange));
			Changes.MaxRotationChange = FMath::Max(Changes.MaxRotationChange, static_cast<float>(RotationChange));
			Changes.MaxFxChange = FMath::Max(Changes.MaxFxChange, static_cast<float>(FxChange));
			if (LocationChange > LocationChangeTolerance || RotationChange > RotationChangeToleranceDegrees || FxChange > FxChangeTolerance)
			{
				++Changes.ChangedKeys;
			}
		}
		return Changes;
	}
}

void UFlowHMRCameraTake::PostInitProperties()
{
#if WITH_EDITORONLY_DATA
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
	}
#endif
	Super::PostInitProperties();
}

void UFlowHMRCameraTake::PostLoad()
{
	Super::PostLoad();
	// The edits must be loaded before they are applied.
	for (UFlowHMRCameraEdit* Edit : Edits)
	{
		if (Edit)
		{
			Edit->ConditionalPostLoad();
		}
	}
	RefreshProcessedShots();
}

void UFlowHMRCameraTake::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);
	RefreshProcessedShots();
}

#if WITH_EDITOR
void UFlowHMRCameraTake::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	// Edits, an edit's settings (edited inline here) and the classification thresholds all change the processed shots.
	RefreshProcessedShots();
}

void UFlowHMRCameraTake::PostEditUndo()
{
	Super::PostEditUndo();
	RefreshProcessedShots();
}
#endif

const TArray<FFlowHMRCameraShot>& UFlowHMRCameraTake::GetShots(EFlowHMRCameraData Data) const
{
	if (Data == EFlowHMRCameraData::Original)
	{
		return Shots;
	}
	EnsureProcessedShots();
	return ProcessedShots;
}

void UFlowHMRCameraTake::EnsureProcessedShots() const
{
	if (bProcessedShotsValid)
	{
		return;
	}

	ProcessedShots = Shots;
	for (const UFlowHMRCameraEdit* Edit : Edits)
	{
		if (Edit)
		{
			Edit->Apply(Shots, ProcessedShots);
		}
	}
	for (FFlowHMRCameraShot& Shot : ProcessedShots)
	{
		FlowHMR::ClassifyShot(Shot, ImportOptions);
	}
	bProcessedShotsValid = true;
}

void UFlowHMRCameraTake::RefreshProcessedShots()
{
	bProcessedShotsValid = false;
	EnsureProcessedShots();

	ShotChanges.Reset(Shots.Num());
	for (int32 Index = 0; Index < Shots.Num(); ++Index)
	{
		ShotChanges.Add(FlowHMR::TakeProcessing::CompareShots(Shots[Index], ProcessedShots[Index]));
	}
}

TArray<UFlowHMRCameraEdit*> UFlowHMRCameraTake::DuplicateEdits(UObject* NewOuter) const
{
	TArray<UFlowHMRCameraEdit*> Copies;
	for (const UFlowHMRCameraEdit* Edit : Edits)
	{
		if (Edit)
		{
			Copies.Add(DuplicateObject<UFlowHMRCameraEdit>(Edit, NewOuter));
		}
	}
	return Copies;
}

void UFlowHMRCameraTake::SetEdits(const TArray<UFlowHMRCameraEdit*>& NewEdits)
{
	Edits.Reset();
	for (UFlowHMRCameraEdit* Edit : NewEdits)
	{
		if (!Edit)
		{
			continue;
		}
		if (Edit->GetOuter() != this)
		{
			Edit->Rename(nullptr, this, REN_DontCreateRedirectors | REN_NonTransactional);
		}
		Edit->SetFlags(RF_Transactional);
		Edits.Add(Edit);
	}
	RefreshProcessedShots();
}

#if WITH_EDITORONLY_DATA
void UFlowHMRCameraTake::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	if (AssetImportData)
	{
		Context.AddTag(FAssetRegistryTag(SourceFileTagName(), AssetImportData->GetSourceData().ToJson(), FAssetRegistryTag::TT_Hidden));
	}
	Super::GetAssetRegistryTags(Context);
}
#endif

int32 UFlowHMRCameraTake::FindShotIndex(int32 Frame) const
{
	// Shots are sorted and do not overlap, so the only candidate is the last shot starting at or before Frame.
	const int32 Candidate = Algo::UpperBoundBy(Shots, Frame, [](const FFlowHMRCameraShot& Shot) { return Shot.StartFrame; }) - 1;
	return Shots.IsValidIndex(Candidate) && Shots[Candidate].ContainsFrame(Frame) ? Candidate : INDEX_NONE;
}

void UFlowHMRCameraTake::GetKeyLens(const FFlowHMRCameraKey& Key, float& HorizontalFOV, float& FocalLength) const
{
	HorizontalFOV = FlowHMR::FxToHorizontalFOV(Key.Fx, ImageSize.X);
	FocalLength = FlowHMR::FxToFocalLength(Key.Fx, ImageSize.X, SensorWidth);
}

void UFlowHMRCameraTake::FillLens(FFlowHMRCameraSample& Sample, float Fx, float Fy) const
{
	Sample.Fx = Fx;
	Sample.Fy = Fy;
	Sample.HorizontalFOV = FlowHMR::FxToHorizontalFOV(Fx, ImageSize.X);
	Sample.FocalLength = FlowHMR::FxToFocalLength(Fx, ImageSize.X, SensorWidth);
}

FFlowHMRCameraSample UFlowHMRCameraTake::SampleAtFrame(float Frame, EFlowHMRCameraData Data) const
{
	FFlowHMRCameraSample Sample;
	const TArray<FFlowHMRCameraShot>& DataShots = GetShots(Data);

	const int32 ShotIndex = FindShotIndex(FMath::FloorToInt32(Frame));
	if (ShotIndex == INDEX_NONE)
	{
		return Sample;
	}

	const FFlowHMRCameraShot& Shot = DataShots[ShotIndex];
	Sample.ShotIndex = ShotIndex;
	Sample.ShotId = Shot.ShotId;

	const TArray<FFlowHMRCameraKey>& Keys = Shot.Keys;
	if (Keys.IsEmpty())
	{
		return Sample;
	}

	// Outside [first key, last key] there is nothing to interpolate, so the nearest key is held. Each key covers the
	// frame interval [Frame, Frame + 1): the held key is valid exactly on the first key and up to one frame after the
	// last key, and invalid before the first key or further after the last one.
	auto HoldKey = [this, &Sample](const FFlowHMRCameraKey& Key, bool bValid)
	{
		Sample.bValid = bValid;
		Sample.Transform = Key.GetTransform();
		FillLens(Sample, Key.Fx, Key.Fy);
		return Sample;
	};

	const FFlowHMRCameraKey& FirstKey = Keys[0];
	const FFlowHMRCameraKey& LastKey = Keys.Last();
	if (Frame <= FirstKey.Frame)
	{
		return HoldKey(FirstKey, /*bValid*/ Frame >= FirstKey.Frame);
	}
	if (Frame >= LastKey.Frame)
	{
		return HoldKey(LastKey, /*bValid*/ Frame < LastKey.Frame + 1);
	}

	// Between two keys: interpolate from the last key at or before Frame to the first key after it.
	const int32 NextIndex = Algo::UpperBoundBy(Keys, Frame, [](const FFlowHMRCameraKey& Key) { return static_cast<float>(Key.Frame); });
	const FFlowHMRCameraKey& PrevKey = Keys[NextIndex - 1];
	const FFlowHMRCameraKey& NextKey = Keys[NextIndex];
	const float Alpha = (Frame - PrevKey.Frame) / static_cast<float>(NextKey.Frame - PrevKey.Frame);

	Sample.bValid = true;
	Sample.Transform = FTransform(
		FQuat::Slerp(PrevKey.Rotation, NextKey.Rotation, Alpha).GetNormalized(),
		FMath::Lerp(PrevKey.Location, NextKey.Location, static_cast<double>(Alpha)));
	FillLens(Sample, FMath::Lerp(PrevKey.Fx, NextKey.Fx, Alpha), FMath::Lerp(PrevKey.Fy, NextKey.Fy, Alpha));
	return Sample;
}
