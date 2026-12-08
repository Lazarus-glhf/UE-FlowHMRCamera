#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "FlowHMRCameraTypes.h"
#include "FlowHMRCameraEdits.generated.h"

/**
 * One step of a take's non-destructive processing (UFlowHMRCameraTake::Edits).
 *
 * The take's imported shots are never changed. Its processed shots start as a copy of them, and each enabled edit, in
 * list order, changes the processed data of the keys and channels it covers; a later edit overrides an earlier one.
 *
 * Edits only change values. They never add, remove or move keys or shots, so processed and imported shots always have
 * the same layout: the same shots, and the same key at the same index of each shot.
 */
UCLASS(Abstract, EditInlineNew, DefaultToInstanced, CollapseCategories)
class FLOWHMRCAMERAEDITOR_API UFlowHMRCameraEdit : public UObject
{
	GENERATED_BODY()

public:
	/** A disabled edit is kept in the list but changes nothing. */
	UPROPERTY(EditAnywhere, Category = "Edit")
	bool bEnabled = true;

	/** Camera data this edit changes. */
	UPROPERTY(EditAnywhere, Category = "Edit", meta = (Bitmask, BitmaskEnum = "/Script/FlowHMRCameraEditor.EFlowHMRCameraChannels"))
	int32 Channels = static_cast<int32>(EFlowHMRCameraChannels::Location | EFlowHMRCameraChannels::Rotation | EFlowHMRCameraChannels::Lens);

	/** First frame this edit changes (track-relative, inclusive, as in camera.json and the take's shot list). */
	UPROPERTY(EditAnywhere, Category = "Edit|Range", meta = (ClampMin = 0))
	int32 FirstFrame = 0;

	/** Last frame this edit changes (track-relative, inclusive). -1 means to the end of the take. */
	UPROPERTY(EditAnywhere, Category = "Edit|Range", meta = (ClampMin = -1))
	int32 LastFrame = -1;

	/** Only change these shots (FlowHMR shot ids, see the take's Shots). Empty changes every shot in the frame range. */
	UPROPERTY(EditAnywhere, Category = "Edit|Range")
	TArray<int32> ShotIds;

	/**
	 * Where the frame range starts or ends inside a shot, fade the edit in and out over this many frames inside the
	 * range, so the edited frames join the frames around them without a jump. Range ends at a cut are not faded.
	 */
	UPROPERTY(EditAnywhere, Category = "Edit|Range", meta = (ClampMin = 0, UIMax = 30))
	int32 BlendFrames = 0;

	/**
	 * Applies this edit. Original holds the take's imported shots; InOutShots holds the result of the edits before this
	 * one (same layout) and receives the result of this one.
	 */
	void Apply(const TArray<FFlowHMRCameraShot>& Original, TArray<FFlowHMRCameraShot>& InOutShots) const;

	/** True when this edit changes Channel. */
	bool AffectsChannel(EFlowHMRCameraChannels Channel) const { return (Channels & static_cast<int32>(Channel)) != 0; }

	/**
	 * How strongly this edit applies to a frame of a shot: 1 inside its range, 0 outside, and in between where it fades
	 * in or out (BlendFrames).
	 */
	float GetWeight(const FFlowHMRCameraShot& Shot, int32 Frame) const;

	//~ UObject interface
	virtual bool IsEditorOnly() const override { return true; }
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif

protected:
	/**
	 * Computes the edited data of a shot. Target starts as a copy of Current and has the same layout. Only keys whose
	 * weight is above zero and only the channels this edit affects are used; Apply blends them into the result by weight.
	 */
	virtual void ComputeShot(const FFlowHMRCameraShot& Original, const FFlowHMRCameraShot& Current, TConstArrayView<float> Weights,
		FFlowHMRCameraShot& Target) const PURE_VIRTUAL(UFlowHMRCameraEdit::ComputeShot, );

private:
	/** Tells the owning take that its processed data is out of date. */
	void NotifyOwningTake();
};

/**
 * Filters jitter. Each key becomes a weighted local linear fit of the keys around it in the same shot (never across a
 * cut), so steady motion is kept and the start and end of a shot are not pulled inwards. Rotations are filtered as
 * rotations (not as Euler angles), and the field of view by its focal length Fx, with Fy scaled to keep their ratio.
 */
UCLASS(meta = (DisplayName = "Smooth (Filter Jitter)"))
class FLOWHMRCAMERAEDITOR_API UFlowHMRCameraSmoothEdit : public UFlowHMRCameraEdit
{
	GENERATED_BODY()

public:
	UFlowHMRCameraSmoothEdit();

	/**
	 * Strength of the filter: the standard deviation, in frames, of its Gaussian weights. Keys up to three times this many
	 * frames away contribute. Larger values remove more jitter but also more of the real motion.
	 */
	UPROPERTY(EditAnywhere, Category = "Smooth", meta = (ClampMin = 0.1, UIMin = 0.5, UIMax = 30))
	float SmoothingFrames = 3.f;

protected:
	virtual void ComputeShot(const FFlowHMRCameraShot& Original, const FFlowHMRCameraShot& Current, TConstArrayView<float> Weights,
		FFlowHMRCameraShot& Target) const override;
};

/** Restores the imported data, undoing what the edits before it in the list did to its range and channels. */
UCLASS(meta = (DisplayName = "Restore Original"))
class FLOWHMRCAMERAEDITOR_API UFlowHMRCameraRestoreEdit : public UFlowHMRCameraEdit
{
	GENERATED_BODY()

protected:
	virtual void ComputeShot(const FFlowHMRCameraShot& Original, const FFlowHMRCameraShot& Current, TConstArrayView<float> Weights,
		FFlowHMRCameraShot& Target) const override;
};
