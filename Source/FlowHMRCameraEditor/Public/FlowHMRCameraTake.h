#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "FlowHMRCameraTypes.h"
#include "FlowHMRCameraTake.generated.h"

class UAssetImportData;
class UFlowHMRCameraEdit;

/**
 * A camera recovered by FlowHMR from a video, split into shots.
 *
 * Editor-only source of truth for FlowHMR camera data. It is never cooked: Level Sequences and Camera Animation
 * Sequences baked from it only reference engine classes. A project that wants its own runtime format reads this
 * asset from editor code (C++, Editor Utility Blueprints or Python) and writes its own runtime asset.
 *
 * Processing is non-destructive: Shots always hold the data as imported, and the Edits list derives the processed
 * data from them, which bakes and sampling use by default (see EFlowHMRCameraData).
 */
UCLASS(BlueprintType)
class FLOWHMRCAMERAEDITOR_API UFlowHMRCameraTake : public UDataAsset
{
	GENERATED_BODY()

public:
	// ---- Source metadata -------------------------------------------------------------------

	/** FlowHMR job id, when a pairing.json sat next to the imported camera.json. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source")
	FString JobId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source")
	float Fps = 30.f;

	/** Source image size in pixels (width, height). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source")
	FIntPoint ImageSize = FIntPoint(1920, 1080);

	/** Add to a track-relative frame to get the frame in the normalised 30 fps source video. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source")
	int32 SourceTrackStart = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source")
	FString SourceWorld;

	/** Ground height in the FlowHMR world, metres (Y up). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source")
	float GroundHeightMetres = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source|Quality")
	FString QualityStatus;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source|Quality")
	bool bQualityDegraded = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source|Quality")
	FString QualityReason;

	/** Shot ids FlowHMR recovered with a fallback method. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source|Quality")
	TArray<int32> FallbackShotIds;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Source|Quality")
	bool bPhysicalCalibrationGuaranteed = false;

	// ---- Imported range and shots ----------------------------------------------------------

	/** First imported track-relative frame (inclusive). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Take")
	int32 FrameStart = 0;

	/** End of the imported range (track-relative, exclusive). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Take")
	int32 FrameEnd = 0;

	/**
	 * Shots in frame order, as imported. Shots cut by the import range are clipped to it. Only import changes them; the
	 * processed data is derived from them by Edits (GetShots).
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Take")
	TArray<FFlowHMRCameraShot> Shots;

	// ---- Processing -------------------------------------------------------------------------

	/**
	 * Non-destructive edits, applied in order to the imported shots; a later edit overrides an earlier one. Add a Restore
	 * Original edit to bring back the imported data for any range and channels, or disable or remove an edit to drop it.
	 * Kept on re-import.
	 */
	UPROPERTY(EditAnywhere, Instanced, Category = "Processing")
	TArray<TObjectPtr<UFlowHMRCameraEdit>> Edits;

	/** Per shot, how far the processed data is from the imported data. Updated whenever the edits change. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "Processing")
	TArray<FFlowHMRCameraShotChanges> ShotChanges;

	// ---- Settings ---------------------------------------------------------------------------

	/** Filmback width used to turn pixel focal lengths into millimetres. Height follows the image aspect. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = 1.0))
	float SensorWidth = 36.f;

	/** Options used by re-import. Change these and re-import to pick a different frame range. */
	UPROPERTY(EditAnywhere, Category = "Import")
	FFlowHMRCameraImportOptions ImportOptions;

#if WITH_EDITORONLY_DATA
	UPROPERTY(VisibleAnywhere, Instanced, Category = "Import")
	TObjectPtr<UAssetImportData> AssetImportData;
#endif

	// ---- Queries ----------------------------------------------------------------------------

	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	int32 GetNumFrames() const { return FrameEnd - FrameStart; }

	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	float GetDuration() const { return Fps > 0.f ? GetNumFrames() / Fps : 0.f; }

	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	float GetSensorHeight() const { return ImageSize.X > 0 ? SensorWidth * ImageSize.Y / ImageSize.X : SensorWidth; }

	/** Index of the shot containing a track-relative frame, or INDEX_NONE. */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	int32 FindShotIndex(int32 Frame) const;

	/** Samples at a (fractional) track-relative frame. Never interpolates across a cut. */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	FFlowHMRCameraSample SampleAtFrame(float Frame, EFlowHMRCameraData Data = EFlowHMRCameraData::Processed) const;

	/** Samples at a time in seconds measured from FrameStart. */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	FFlowHMRCameraSample SampleAtTime(float Seconds, EFlowHMRCameraData Data = EFlowHMRCameraData::Processed) const
	{
		return SampleAtFrame(FrameStart + Seconds * Fps, Data);
	}

	/** Number of shots in the imported range. */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	int32 GetNumShots() const { return Shots.Num(); }

	/** Recovered keys of a shot (empty for an invalid index or a NoCamera shot). */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	TArray<FFlowHMRCameraKey> GetShotKeys(int32 ShotIndex, EFlowHMRCameraData Data = EFlowHMRCameraData::Processed) const
	{
		const TArray<FFlowHMRCameraShot>& DataShots = GetShots(Data);
		return DataShots.IsValidIndex(ShotIndex) ? DataShots[ShotIndex].Keys : TArray<FFlowHMRCameraKey>();
	}

	/**
	 * The imported shots, or the processed ones. Both have the same layout (shots, and keys within each shot), so shot and
	 * key indices are interchangeable; processed shots are classified again from their own data.
	 */
	const TArray<FFlowHMRCameraShot>& GetShots(EFlowHMRCameraData Data) const;

	/**
	 * Recomputes the processed shots and ShotChanges from Shots and Edits. Runs by itself on load, import, undo and when
	 * the take or an edit is changed in the editor; call it after changing Edits from code.
	 */
	UFUNCTION(BlueprintCallable, Category = "FlowHMR|Camera")
	void RefreshProcessedShots();

	/** Copies of this take's edits, created in NewOuter. */
	TArray<UFlowHMRCameraEdit*> DuplicateEdits(UObject* NewOuter) const;

	/** Replaces this take's edits with NewEdits, moving each into this take, and refreshes the processed shots. */
	void SetEdits(const TArray<UFlowHMRCameraEdit*>& NewEdits);

	/** Camera transform of a key (cm, X forward / Y right / Z up). */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	static FTransform GetKeyTransform(const FFlowHMRCameraKey& Key) { return Key.GetTransform(); }

	/** Horizontal field of view (degrees) and focal length (mm, for this take's SensorWidth) of a key. */
	UFUNCTION(BlueprintPure, Category = "FlowHMR|Camera")
	void GetKeyLens(const FFlowHMRCameraKey& Key, float& HorizontalFOV, float& FocalLength) const;

	/** Fills the lens fields of a sample from pixel focal lengths. */
	void FillLens(FFlowHMRCameraSample& Sample, float Fx, float Fy) const;

	//~ UObject interface
	/** Never cooked; references to it from cooked content are reported by the cooker. */
	virtual bool IsEditorOnly() const override { return true; }
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif
#if WITH_EDITORONLY_DATA
	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
#endif

private:
	/** Shots with Edits applied, or empty when they have to be recomputed (see GetShots). */
	mutable TArray<FFlowHMRCameraShot> ProcessedShots;
	mutable bool bProcessedShotsValid = false;

	/** Fills ProcessedShots if they are out of date. */
	void EnsureProcessedShots() const;
};
