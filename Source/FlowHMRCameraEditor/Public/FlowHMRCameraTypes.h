#pragma once

#include "CoreMinimal.h"
#include "FlowHMRCameraTypes.generated.h"

/** How a shot's camera behaves over its frames. Classified at import time. */
UENUM(BlueprintType)
enum class EFlowHMRShotKind : uint8
{
	/** FlowHMR recovered no camera for any frame of this shot. */
	NoCamera,
	/** Position, rotation and focal length are constant. */
	Static,
	/** The camera translates or rotates. */
	Moving,
	/** The focal length changes (may also move). */
	Zoom,
};

/** Which camera data an edit changes. Used as a bitmask. */
UENUM(BlueprintType, meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EFlowHMRCameraChannels : uint8
{
	None = 0 UMETA(Hidden),
	/** Camera position. */
	Location = 1 << 0,
	/** Camera orientation. */
	Rotation = 1 << 1,
	/** Field of view: the pixel focal lengths Fx and Fy. */
	Lens = 1 << 2 UMETA(DisplayName = "FOV"),
};
ENUM_CLASS_FLAGS(EFlowHMRCameraChannels)

/** Which version of a take's camera data to read. */
UENUM(BlueprintType)
enum class EFlowHMRCameraData : uint8
{
	/** The imported data with the take's edits applied. Bakes use this. */
	Processed,
	/** The data as imported from camera.json. */
	Original,
};

/** One recovered camera frame, already converted to Unreal conventions. */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRCameraKey
{
	GENERATED_BODY()

	/** Track-relative frame number (FlowHMR camera.json frame index). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 Frame = 0;

	/** Camera position in centimetres, in the take's world space (FlowHMR world mapped to Unreal axes). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	FVector Location = FVector::ZeroVector;

	/** Camera orientation: X forward, Y right, Z up. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	FQuat Rotation = FQuat::Identity;

	/** Horizontal focal length in source image pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	float Fx = 0.f;

	/** Vertical focal length in source image pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	float Fy = 0.f;

	/** Principal point in source image pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	FVector2f PrincipalPoint = FVector2f::ZeroVector;

	FTransform GetTransform() const { return FTransform(Rotation, Location); }
};

/** A contiguous shot (between two cuts) of the source video. */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRCameraShot
{
	GENERATED_BODY()

	/** FlowHMR shot id. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 ShotId = INDEX_NONE;

	/** First frame of the shot (track-relative, inclusive). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 StartFrame = 0;

	/** End of the shot (track-relative, exclusive). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 EndFrame = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	EFlowHMRShotKind Kind = EFlowHMRShotKind::NoCamera;

	/** Valid camera frames only, sorted by frame. Frames FlowHMR marked invalid have no key. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	TArray<FFlowHMRCameraKey> Keys;

	bool HasCamera() const { return Keys.Num() > 0; }
	int32 NumFrames() const { return EndFrame - StartFrame; }
	bool ContainsFrame(int32 Frame) const { return Frame >= StartFrame && Frame < EndFrame; }
};

/** How much a take's edits changed one shot, compared with the imported data. */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRCameraShotChanges
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 ShotId = INDEX_NONE;

	/** First frame of the shot (track-relative, inclusive). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 StartFrame = 0;

	/** End of the shot (track-relative, exclusive). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 EndFrame = 0;

	/** Classification of the processed data (what the bakes use). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	EFlowHMRShotKind Kind = EFlowHMRShotKind::NoCamera;

	/** Keys whose processed data differs from the imported data. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 ChangedKeys = 0;

	/** Total recovered keys of the shot. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	int32 NumKeys = 0;

	/** Largest change of the camera position over the shot, in centimetres. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	float MaxLocationChange = 0.f;

	/** Largest change of the camera orientation over the shot, in degrees. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	float MaxRotationChange = 0.f;

	/** Largest change of Fx over the shot, in pixels. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "FlowHMR")
	float MaxFxChange = 0.f;
};

/** Result of sampling a take at a point in time. */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRCameraSample
{
	GENERATED_BODY()

	/**
	 * True when the frame lies within the recovered span of its shot (each key covers [Frame, Frame + 1); gaps between
	 * keys are interpolated). False before the shot's first key or more than a frame after its last key (the nearest
	 * key is held), in a NoCamera shot, or outside the take.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "FlowHMR")
	bool bValid = false;

	/** Index into UFlowHMRCameraTake::Shots, or INDEX_NONE outside the take. */
	UPROPERTY(BlueprintReadOnly, Category = "FlowHMR")
	int32 ShotIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "FlowHMR")
	int32 ShotId = INDEX_NONE;

	/** Camera transform in take space (cm, X forward / Y right / Z up). */
	UPROPERTY(BlueprintReadOnly, Category = "FlowHMR")
	FTransform Transform;

	/** Horizontal field of view in degrees, from Fx and the source image width. */
	UPROPERTY(BlueprintReadOnly, Category = "FlowHMR")
	float HorizontalFOV = 90.f;

	/** Focal length in millimetres for the take's filmback width. */
	UPROPERTY(BlueprintReadOnly, Category = "FlowHMR")
	float FocalLength = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "FlowHMR")
	float Fx = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "FlowHMR")
	float Fy = 0.f;
};

/** Options used when importing (and re-importing) a FlowHMR camera.json. */
USTRUCT(BlueprintType)
struct FLOWHMRCAMERAEDITOR_API FFlowHMRCameraImportOptions
{
	GENERATED_BODY()

	/** First track-relative frame to import (inclusive). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Import", meta = (ClampMin = 0))
	int32 FrameStart = 0;

	/** Last track-relative frame to import (inclusive). -1 imports to the end. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Import", meta = (ClampMin = -1))
	int32 FrameEnd = -1;

	/** A shot whose camera centre travels further than this (cm) is classified Moving. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Import|Classification")
	float MovingTranslationThreshold = 5.f;

	/** A shot whose camera turns further than this (degrees) is classified Moving. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Import|Classification")
	float MovingRotationThreshold = 0.5f;

	/** A shot whose Fx varies more than this (pixels) is classified Zoom. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Import|Classification")
	float ZoomFocalThreshold = 0.5f;
};
