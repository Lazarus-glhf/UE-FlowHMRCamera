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
