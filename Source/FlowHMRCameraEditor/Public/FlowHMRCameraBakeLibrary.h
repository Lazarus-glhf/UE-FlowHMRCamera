#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "FlowHMRCameraBakeLibrary.generated.h"

class UFlowHMRCameraTake;
class ULevelSequence;
class UCameraAnimationSequence;
class UMovieScene;

/**
 * 关键帧精简：删掉能由前后关键帧线性插值还原（误差在容差内）的关键帧。
 * 每个镜头的首尾关键帧总会保留。
 */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRKeyReductionOptions
{
	GENERATED_BODY()

	/** 是否精简关键帧。关闭后每帧一个关键帧。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "关键帧精简", meta = (DisplayName = "精简关键帧"))
	bool bReduceKeys = true;

	/** 位置每个通道（X/Y/Z）的最大误差，单位厘米。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "关键帧精简", meta = (DisplayName = "位置容差（厘米）", ClampMin = 0.0, EditCondition = "bReduceKeys"))
	float LocationTolerance = 0.1f;

	/** 旋转每个通道（Roll/Pitch/Yaw）的最大误差，单位度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "关键帧精简", meta = (DisplayName = "旋转容差（度）", ClampMin = 0.0, EditCondition = "bReduceKeys"))
	float RotationTolerance = 0.05f;

	/** 焦距的最大误差，单位毫米。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "关键帧精简", meta = (DisplayName = "焦距容差（毫米）", ClampMin = 0.0, EditCondition = "bReduceKeys"))
	float FocalLengthTolerance = 0.01f;
};

/** 关卡序列的烘焙选项。 */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRLevelSequenceBakeOptions
{
	GENERATED_BODY()

	/** 没有相机数据的镜头：开启时沿用上一个镜头的相机；关闭时 camera cut 留空，显示默认相机。只用于单个序列。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "烘焙", meta = (DisplayName = "缺失镜头沿用上一相机"))
	bool bHoldPreviousCameraOverMissingShots = true;

	/** 根据 Fx 给 CineCamera 的焦距打关键帧。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "烘焙", meta = (DisplayName = "烘焙焦距"))
	bool bBakeFocalLength = true;

	/** 关闭相机对焦（景深）。源数据没有对焦信息。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "烘焙", meta = (DisplayName = "关闭对焦"))
	bool bDisableFocus = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "烘焙", meta = (DisplayName = "关键帧精简"))
	FFlowHMRKeyReductionOptions KeyReduction;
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
	 * Bakes one shot (index into the processed shots) as a Level Sequence with a single spawnable CineCamera and one camera
	 * cut section spanning the whole sequence. Frame 0 is the shot's first frame. bHoldPreviousCameraOverMissingShots is
	 * not used. Returns null if the shot has no camera.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera")
	static ULevelSequence* BakeShotLevelSequence(UFlowHMRCameraTake* Take, int32 ShotIndex, UObject* Outer, FName Name, const FFlowHMRLevelSequenceBakeOptions& Options);

	/**
	 * Bakes a master Level Sequence over the whole take (frame 0 is the take's FrameStart) with a Shot track that places
	 * ShotSequences[i] over processed shot i. ShotSequences has one entry per processed shot; a null entry leaves that shot
	 * empty. Each shot sequence should be a BakeShotLevelSequence of its shot.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera")
	static ULevelSequence* BakeMasterLevelSequence(UFlowHMRCameraTake* Take, const TArray<ULevelSequence*>& ShotSequences, UObject* Outer, FName Name);

	/**
	 * Bakes one shot as a Camera Animation Sequence: the camera motion relative to the shot's first recovered
	 * key, in camera space (play it with CameraLocal play space). Frame 0 is the shot's first frame.
	 * Focal length is absolute in a camera animation, so it is only keyed when bBakeFocalLength is set.
	 * Key reduction applies to the relative motion.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera", meta = (AutoCreateRefTerm = "KeyReduction"))
	static UCameraAnimationSequence* BakeCameraAnimationSequence(UFlowHMRCameraTake* Take, int32 ShotIndex, UObject* Outer, FName Name, bool bBakeFocalLength, const FFlowHMRKeyReductionOptions& KeyReduction);

	/**
	 * BakeLevelSequence into a new (or replaced) asset at PackagePath/AssetName. An existing asset is only replaced once
	 * the bake succeeded. Does not save.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera")
	static ULevelSequence* BakeLevelSequenceAsset(UFlowHMRCameraTake* Take, const FString& PackagePath, const FString& AssetName, const FFlowHMRLevelSequenceBakeOptions& Options);

	/**
	 * Bakes a Camera Animation Sequence asset per shot with a recovered camera (static shots included), named <AssetPrefix>_Shot<id> (with
	 * _F<start frame> appended when the shot id is used by more than one shot). Does not save.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera", meta = (AutoCreateRefTerm = "KeyReduction"))
	static TArray<UCameraAnimationSequence*> BakeCameraAnimationSequenceAssets(UFlowHMRCameraTake* Take, const FString& PackagePath, const FString& AssetPrefix, bool bBakeFocalLength, const FFlowHMRKeyReductionOptions& KeyReduction);

	/** Tick in a baked movie scene for a take-local frame (0 = first frame of the baked range). */
	static FFrameNumber LocalFrameToTick(const UMovieScene& MovieScene, int32 LocalFrame);

	/**
	 * Moves a newly created object that is not in an asset package yet (for example, one in the transient package) to
	 * PackagePath/AssetName and registers it. An existing asset of the same class there is replaced: editors open on it
	 * are closed, in-memory references to it are redirected to the new one, and (as when deleting an asset) the undo
	 * history is cleared if it still references the old one. An existing object of another class is left alone; the call then
	 * fails and discards NewAsset. Does not save.
	 * 包名不合法或不可写时同样失败并丢弃 NewAsset。
	 */
	static bool MoveToAssetPackage(UObject* NewAsset, const FString& PackagePath, const FString& AssetName);
};
