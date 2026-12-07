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
