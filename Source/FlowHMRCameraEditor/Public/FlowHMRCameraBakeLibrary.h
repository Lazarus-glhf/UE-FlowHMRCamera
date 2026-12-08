#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "FlowHMRCameraBakeLibrary.generated.h"

class UFlowHMRCameraTake;
class ULevelSequence;
class UCameraAnimationSequence;
class UMovieScene;

USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRLevelSequenceBakeOptions
{
	GENERATED_BODY()

	/**
	 * Shots without any recovered camera: true extends the previous shot's camera over them; false leaves a
	 * gap in the camera cut track, so the default (gameplay/editor) camera shows.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bake")
	bool bHoldPreviousCameraOverMissingShots = true;

	/** Key CineCameraComponent.CurrentFocalLength from Fx. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bake")
	bool bBakeFocalLength = true;

	/** Turn off camera focus (depth of field) on the baked cameras; the source has no focus data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bake")
	bool bDisableFocus = true;
};

/** Derives Sequencer assets from a FlowHMR camera take. Bakes use the take's processed data (its edits applied). */
UCLASS()
class FLOWHMRCAMERAEDITOR_API UFlowHMRCameraBakeLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Bakes a Level Sequence with one spawnable CineCamera per shot and a camera cut section per shot.
	 * Frame 0 of the sequence is the take's FrameStart.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera")
	static ULevelSequence* BakeLevelSequence(UFlowHMRCameraTake* Take, UObject* Outer, FName Name, const FFlowHMRLevelSequenceBakeOptions& Options);

	/**
	 * Bakes one shot as a Camera Animation Sequence: the camera motion relative to the shot's first recovered
	 * key, in camera space (play it with CameraLocal play space). Frame 0 is the shot's first frame.
	 * Focal length is absolute in a camera animation, so it is only keyed when bBakeFocalLength is set.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera")
	static UCameraAnimationSequence* BakeCameraAnimationSequence(UFlowHMRCameraTake* Take, int32 ShotIndex, UObject* Outer, FName Name, bool bBakeFocalLength = false);

	/**
	 * BakeLevelSequence into a new (or replaced) asset at PackagePath/AssetName. An existing asset is only replaced once
	 * the bake succeeded. Does not save.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera")
	static ULevelSequence* BakeLevelSequenceAsset(UFlowHMRCameraTake* Take, const FString& PackagePath, const FString& AssetName, const FFlowHMRLevelSequenceBakeOptions& Options);

	/**
	 * Bakes a Camera Animation Sequence asset per shot whose processed data is Moving or Zoom, named <AssetPrefix>_Shot<id> (with
	 * _F<start frame> appended when the shot id is used by more than one shot). Does not save.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera")
	static TArray<UCameraAnimationSequence*> BakeCameraAnimationSequenceAssets(UFlowHMRCameraTake* Take, const FString& PackagePath, const FString& AssetPrefix, bool bBakeFocalLength = false);

	/** Tick in a baked movie scene for a take-local frame (0 = first frame of the baked range). */
	static FFrameNumber LocalFrameToTick(const UMovieScene& MovieScene, int32 LocalFrame);

	/**
	 * Moves a newly created object that is not in an asset package yet (for example, one in the transient package) to
	 * PackagePath/AssetName and registers it. An existing asset of the same class there is replaced: editors open on it
	 * are closed, in-memory references to it are redirected to the new one, and (as when deleting an asset) the undo
	 * history is cleared if it still references the old one. An existing object of another class is left alone; the call then
	 * fails and discards NewAsset. Does not save.
	 */
	static bool MoveToAssetPackage(UObject* NewAsset, const FString& PackagePath, const FString& AssetName);
};
