#include "FlowHMRCameraConversion.h"

void FlowHMR::ConvertExtrinsics(const double R[3][3], const FVector& T, FVector& OutLocation, FQuat& OutRotation)
{
	// Camera centre in the source world: C = -R^T t.
	FVector Centre;
	for (int32 Col = 0; Col < 3; ++Col)
	{
		Centre[Col] = -(R[0][Col] * T.X + R[1][Col] * T.Y + R[2][Col] * T.Z);
	}

	// Rows of R are the OpenCV camera axes (right, down, forward) expressed in the source world.
	// Right follows from forward and up; the handedness flip in MapDirection keeps it consistent.
	const FVector CvDown(R[1][0], R[1][1], R[1][2]);
	const FVector CvForward(R[2][0], R[2][1], R[2][2]);

	const FVector Forward = MapDirection(CvForward);
	const FVector Up = MapDirection(-CvDown);

	OutLocation = MapPosition(Centre);
	OutRotation = FRotationMatrix::MakeFromXZ(Forward, Up).ToQuat();
}

FFrameRate FlowHMR::FpsToFrameRate(double Fps)
{
	if (!ensureMsgf(IsSupportedFps(Fps), TEXT("Unsupported fps %f"), Fps))
	{
		Fps = FMath::IsNaN(Fps) ? 30.0 : FMath::Clamp(Fps, MinFps, MaxFps);
	}
	const double Whole = FMath::RoundToDouble(Fps);
	if (FMath::IsNearlyEqual(Fps, Whole, 1e-3))
	{
		return FFrameRate((int32)Whole, 1);
	}
	// NTSC rates are often written rounded to two decimals (23.98, 29.97, 59.94), so allow 0.01 here.
	const double NtscBase = FMath::RoundToDouble(Fps * 1.001);
	if (FMath::IsNearlyEqual(Fps, NtscBase * 1000.0 / 1001.0, 1e-2))
	{
		return FFrameRate((int32)NtscBase * 1000, 1001);
	}
	return FFrameRate(FMath::RoundToInt32(Fps * 1000.0), 1000);
}

FFrameRate FlowHMR::TickResolutionFor(const FFrameRate& DisplayRate)
{
	// A tick rate of Numerator * K ticks per second puts every frame (Denominator / Numerator s) exactly
	// K * Denominator ticks apart.
	if (!ensure(DisplayRate.Numerator > 0 && DisplayRate.Denominator > 0))
	{
		return FFrameRate(24000, 1);
	}
	const int32 K = FMath::Max(1, FMath::DivideAndRoundUp(24000, DisplayRate.Numerator));
	return FFrameRate(DisplayRate.Numerator * K, 1);
}
