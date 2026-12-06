#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"

/**
 * Conversion from FlowHMR camera.json conventions to Unreal.
 *
 * FlowHMR world ("paired_motion_y_up_metres"): right-handed, +Y up, metres. This is the same world the
 * paired motion export uses, and its FBX declares UpAxis=Y, FrontAxis=+Z, CoordAxis=+X.
 * Unreal's FBX import converts that axis system with (x, y, z) -> (x, z, y), which also flips handedness,
 * so camera data mapped the same way lines up with the imported body motion.
 *
 * FlowHMR extrinsics ("world_to_opencv_camera"): c = R * p + t, with the OpenCV camera looking down +Z,
 * +X right and +Y down.
 */
namespace FlowHMR
{
	/** Metres to centimetres. */
	constexpr double MetresToUnreal = 100.0;

	/** Maps a FlowHMR world direction to Unreal axes (no scaling). */
	FORCEINLINE FVector MapDirection(const FVector& Source)
	{
		return FVector(Source.X, Source.Z, Source.Y);
	}

	/** Maps a FlowHMR world position in metres to an Unreal position in centimetres. */
	FORCEINLINE FVector MapPosition(const FVector& SourceMetres)
	{
		return MapDirection(SourceMetres) * MetresToUnreal;
	}

	/**
	 * Converts a world-to-OpenCV-camera rotation R (row-major, Rows[i][j]) and translation t (metres)
	 * into an Unreal camera transform (X forward, Y right, Z up), in centimetres.
	 */
	FLOWHMRCAMERAEDITOR_API void ConvertExtrinsics(const double R[3][3], const FVector& T, FVector& OutLocation, FQuat& OutRotation);

	/** Horizontal field of view in degrees for a focal length of Fx pixels on an image ImageWidth pixels wide. */
	FORCEINLINE float FxToHorizontalFOV(float Fx, float ImageWidth)
	{
		return Fx > 0.f ? FMath::RadiansToDegrees(2.f * FMath::Atan(0.5f * ImageWidth / Fx)) : 90.f;
	}

	/** Range of source frame rates the importer accepts and the bakers handle. */
	constexpr double MinFps = 1.0;
	constexpr double MaxFps = 1000.0;

	/** True for a frame rate within [MinFps, MaxFps] (false for NaN). */
	FORCEINLINE bool IsSupportedFps(double Fps)
	{
		return Fps >= MinFps && Fps <= MaxFps;
	}

	/**
	 * Sequencer frame rate for a source fps. Whole rates map to N/1 and NTSC rates (such as 29.97) to N*1000/1001;
	 * anything else is kept to 1/1000 fps. Fps should be supported (IsSupportedFps); other values are clamped.
	 */
	FLOWHMRCAMERAEDITOR_API FFrameRate FpsToFrameRate(double Fps);

	/** A tick resolution of at least 24000 ticks per second on which every frame at DisplayRate starts on a whole tick. */
	FLOWHMRCAMERAEDITOR_API FFrameRate TickResolutionFor(const FFrameRate& DisplayRate);

	/** Focal length in mm for a filmback SensorWidthMM wide covering ImageWidth pixels. */
	FORCEINLINE float FxToFocalLength(float Fx, float ImageWidth, float SensorWidthMM)
	{
		return ImageWidth > 0.f ? Fx * SensorWidthMM / ImageWidth : 0.f;
	}
}
