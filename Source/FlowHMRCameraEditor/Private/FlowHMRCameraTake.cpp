#include "FlowHMRCameraTake.h"
#include "FlowHMRCameraConversion.h"
#include "Algo/BinarySearch.h"
#include "EditorFramework/AssetImportData.h"
#include "UObject/AssetRegistryTagsContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraTake)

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
	// Shots are sorted and contiguous within the imported range.
	int32 Low = 0;
	int32 High = Shots.Num() - 1;
	while (Low <= High)
	{
		const int32 Mid = (Low + High) / 2;
		const FFlowHMRCameraShot& Shot = Shots[Mid];
		if (Frame < Shot.StartFrame)
		{
			High = Mid - 1;
		}
		else if (Frame >= Shot.EndFrame)
		{
			Low = Mid + 1;
		}
		else
		{
			return Mid;
		}
	}
	return INDEX_NONE;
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

FFlowHMRCameraSample UFlowHMRCameraTake::SampleAtFrame(float Frame) const
{
	FFlowHMRCameraSample Sample;

	const int32 ShotIndex = FindShotIndex(FMath::FloorToInt32(Frame));
	if (ShotIndex == INDEX_NONE)
	{
		return Sample;
	}

	const FFlowHMRCameraShot& Shot = Shots[ShotIndex];
	Sample.ShotIndex = ShotIndex;
	Sample.ShotId = Shot.ShotId;

	const TArray<FFlowHMRCameraKey>& Keys = Shot.Keys;
	if (Keys.IsEmpty())
	{
		return Sample;
	}

	// Each key covers the frame interval [Frame, Frame + 1). Outside the recovered span of this shot the nearest key
	// is held but reported as invalid.
	if (Frame <= Keys[0].Frame || Frame >= Keys.Last().Frame)
	{
		const bool bBeforeFirst = Frame < Keys[0].Frame;
		const FFlowHMRCameraKey& Key = Frame <= Keys[0].Frame ? Keys[0] : Keys.Last();
		Sample.bValid = !bBeforeFirst && Frame < Keys.Last().Frame + 1;
		Sample.Transform = Key.GetTransform();
		FillLens(Sample, Key.Fx, Key.Fy);
		return Sample;
	}

	// First key strictly after Frame.
	const int32 Next = Algo::UpperBoundBy(Keys, Frame, [](const FFlowHMRCameraKey& Key) { return (float)Key.Frame; });
	const FFlowHMRCameraKey& A = Keys[Next - 1];
	const FFlowHMRCameraKey& B = Keys[Next];
	const float Alpha = (Frame - A.Frame) / float(B.Frame - A.Frame);

	Sample.bValid = true;
	Sample.Transform = FTransform(
		FQuat::Slerp(A.Rotation, B.Rotation, Alpha).GetNormalized(),
		FMath::Lerp(A.Location, B.Location, (double)Alpha));
	FillLens(Sample, FMath::Lerp(A.Fx, B.Fx, Alpha), FMath::Lerp(A.Fy, B.Fy, Alpha));
	return Sample;
}
