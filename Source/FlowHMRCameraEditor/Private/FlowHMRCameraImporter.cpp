#include "FlowHMRCameraImporter.h"
#include "FlowHMRCameraTake.h"
#include "FlowHMRCameraConversion.h"
#include "Dom/JsonObject.h"
#include "EditorFramework/AssetImportData.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace FlowHMR
{
	namespace Private
	{
		using FJsonArray = TArray<TSharedPtr<FJsonValue>>;

		static bool GetArray(const FJsonObject& Object, const TCHAR* Field, const FJsonArray*& Out, FString& OutError)
		{
			if (!Object.TryGetArrayField(Field, Out))
			{
				OutError = FString::Printf(TEXT("camera.json is missing the '%s' array."), Field);
				return false;
			}
			return true;
		}

		static bool ExpectString(const FJsonObject& Object, const TCHAR* Field, const TCHAR* Expected, FString& OutError)
		{
			FString Value;
			if (!Object.TryGetStringField(Field, Value) || Value != Expected)
			{
				OutError = FString::Printf(TEXT("camera.json '%s' is '%s'; this importer supports '%s'."), Field, *Value, Expected);
				return false;
			}
			return true;
		}

		/** Reads a row-major N x M matrix stored as nested arrays. */
		template <int32 N, int32 M>
		static bool ReadMatrix(const TSharedPtr<FJsonValue>& Value, double (&Out)[N][M])
		{
			const FJsonArray* Rows = nullptr;
			if (!Value.IsValid() || !Value->TryGetArray(Rows) || Rows->Num() < N)
			{
				return false;
			}
			for (int32 Row = 0; Row < N; ++Row)
			{
				const FJsonArray* Cols = nullptr;
				if (!(*Rows)[Row]->TryGetArray(Cols) || Cols->Num() < M)
				{
					return false;
				}
				for (int32 Col = 0; Col < M; ++Col)
				{
					if (!(*Cols)[Col]->TryGetNumber(Out[Row][Col]))
					{
						return false;
					}
				}
			}
			return true;
		}

		static void ClassifyShot(FFlowHMRCameraShot& Shot, const FFlowHMRCameraImportOptions& Options)
		{
			if (Shot.Keys.IsEmpty())
			{
				Shot.Kind = EFlowHMRShotKind::NoCamera;
				return;
			}

			const FFlowHMRCameraKey& First = Shot.Keys[0];
			double MaxTravel = 0.0;
			double MaxTurnDegrees = 0.0;
			float MinFx = First.Fx;
			float MaxFx = First.Fx;
			for (const FFlowHMRCameraKey& Key : Shot.Keys)
			{
				MaxTravel = FMath::Max(MaxTravel, FVector::Dist(First.Location, Key.Location));
				MaxTurnDegrees = FMath::Max(MaxTurnDegrees, FMath::RadiansToDegrees(First.Rotation.AngularDistance(Key.Rotation)));
				MinFx = FMath::Min(MinFx, Key.Fx);
				MaxFx = FMath::Max(MaxFx, Key.Fx);
			}

			if (MaxFx - MinFx > Options.ZoomFocalThreshold)
			{
				Shot.Kind = EFlowHMRShotKind::Zoom;
			}
			else if (MaxTravel > Options.MovingTranslationThreshold || MaxTurnDegrees > Options.MovingRotationThreshold)
			{
				Shot.Kind = EFlowHMRShotKind::Moving;
			}
			else
			{
				Shot.Kind = EFlowHMRShotKind::Static;
			}
		}

		static FString FindJobId(const FString& CameraJsonFilename)
		{
			const FString Directory = FPaths::GetPath(CameraJsonFilename);
			for (const FString& Candidate : { Directory / TEXT("pairing.json"), FPaths::GetPath(Directory) / TEXT("pairing.json") })
			{
				FString Text;
				TSharedPtr<FJsonObject> Pairing;
				if (FFileHelper::LoadFileToString(Text, *Candidate)
					&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Pairing) && Pairing.IsValid())
				{
					FString JobId;
					if (Pairing->TryGetStringField(TEXT("job_id"), JobId))
					{
						return JobId;
					}
				}
			}
			return FString();
		}
	}

	bool IsCameraJson(const FString& JsonText)
	{
		return JsonText.Contains(TEXT("\"world_to_opencv_camera\"")) && JsonText.Contains(TEXT("\"shot_ids\""));
	}

	bool ImportCameraJson(const FString& JsonText, const FFlowHMRCameraImportOptions& Options, UFlowHMRCameraTake& Take, FString& OutError)
	{
		using namespace Private;

		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid())
		{
			OutError = TEXT("camera.json is not valid JSON.");
			return false;
		}

		int32 Version = 0;
		if (!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1)
		{
			OutError = FString::Printf(TEXT("camera.json version %d is not supported (expected 1)."), Version);
			return false;
		}
		if (!ExpectString(*Root, TEXT("extrinsics"), TEXT("world_to_opencv_camera"), OutError)
			|| !ExpectString(*Root, TEXT("intrinsics"), TEXT("source_image_pixels"), OutError)
			|| !ExpectString(*Root, TEXT("frame_index"), TEXT("track_relative"), OutError))
		{
			return false;
		}

		const FJsonArray* RTs = nullptr;
		const FJsonArray* Ks = nullptr;
		const FJsonArray* Valid = nullptr;
		const FJsonArray* ShotIds = nullptr;
		const FJsonArray* ImageSizeHW = nullptr;
		if (!GetArray(*Root, TEXT("RT"), RTs, OutError) || !GetArray(*Root, TEXT("K"), Ks, OutError)
			|| !GetArray(*Root, TEXT("camera_valid"), Valid, OutError) || !GetArray(*Root, TEXT("shot_ids"), ShotIds, OutError)
			|| !GetArray(*Root, TEXT("image_size_hw"), ImageSizeHW, OutError))
		{
			return false;
		}

		const int32 NumFrames = RTs->Num();
		if (Ks->Num() != NumFrames || Valid->Num() != NumFrames || ShotIds->Num() != NumFrames || ImageSizeHW->Num() != 2)
		{
			OutError = TEXT("camera.json per-frame arrays have different lengths.");
			return false;
		}

		const int32 FirstFrame = FMath::Clamp(Options.FrameStart, 0, NumFrames - 1);
		const int32 LastFrame = Options.FrameEnd < 0 ? NumFrames - 1 : FMath::Min(Options.FrameEnd, NumFrames - 1);
		if (NumFrames == 0 || LastFrame < FirstFrame)
		{
			OutError = FString::Printf(TEXT("Frame range [%d, %d] selects no frames (camera.json has %d)."), Options.FrameStart, Options.FrameEnd, NumFrames);
			return false;
		}

		// Metadata.
		Take.Modify();
		Take.Fps = (float)Root->GetNumberField(TEXT("fps"));
		Take.ImageSize = FIntPoint((int32)(*ImageSizeHW)[1]->AsNumber(), (int32)(*ImageSizeHW)[0]->AsNumber());
		Take.SourceTrackStart = Root->GetIntegerField(TEXT("source_track_start"));
		Take.SourceWorld = Root->GetStringField(TEXT("world"));
		Root->TryGetNumberField(TEXT("ground_y_m"), Take.GroundHeightMetres);
		Root->TryGetBoolField(TEXT("physical_calibration_guaranteed"), Take.bPhysicalCalibrationGuaranteed);

		Take.QualityStatus.Reset();
		Take.QualityReason.Reset();
		Take.bQualityDegraded = false;
		Take.FallbackShotIds.Reset();
		const TSharedPtr<FJsonObject>* Quality = nullptr;
		if (Root->TryGetObjectField(TEXT("quality"), Quality))
		{
			(*Quality)->TryGetStringField(TEXT("status"), Take.QualityStatus);
			(*Quality)->TryGetStringField(TEXT("reason"), Take.QualityReason);
			(*Quality)->TryGetBoolField(TEXT("degraded"), Take.bQualityDegraded);
			const FJsonArray* Fallback = nullptr;
			if ((*Quality)->TryGetArrayField(TEXT("fallback_shots"), Fallback))
			{
				for (const TSharedPtr<FJsonValue>& Id : *Fallback)
				{
					Take.FallbackShotIds.Add((int32)Id->AsNumber());
				}
			}
		}

		// Frames -> shots. Shot ids are contiguous runs in frame order.
		TArray<FFlowHMRCameraShot> Shots;
		for (int32 Frame = FirstFrame; Frame <= LastFrame; ++Frame)
		{
			const int32 ShotId = (int32)(*ShotIds)[Frame]->AsNumber();
			if (Shots.IsEmpty() || Shots.Last().ShotId != ShotId)
			{
				FFlowHMRCameraShot& NewShot = Shots.AddDefaulted_GetRef();
				NewShot.ShotId = ShotId;
				NewShot.StartFrame = Frame;
			}
			FFlowHMRCameraShot& Shot = Shots.Last();
			Shot.EndFrame = Frame + 1;

			if (!(*Valid)[Frame]->AsBool())
			{
				continue;
			}

			double RT[4][4];
			double K[3][3];
			if (!ReadMatrix((*RTs)[Frame], RT) || !ReadMatrix((*Ks)[Frame], K))
			{
				OutError = FString::Printf(TEXT("camera.json frame %d has a malformed RT or K matrix."), Frame);
				return false;
			}

			const double R[3][3] = {
				{ RT[0][0], RT[0][1], RT[0][2] },
				{ RT[1][0], RT[1][1], RT[1][2] },
				{ RT[2][0], RT[2][1], RT[2][2] },
			};
			FFlowHMRCameraKey& Key = Shot.Keys.AddDefaulted_GetRef();
			Key.Frame = Frame;
			ConvertExtrinsics(R, FVector(RT[0][3], RT[1][3], RT[2][3]), Key.Location, Key.Rotation);
			Key.Fx = (float)K[0][0];
			Key.Fy = (float)K[1][1];
			Key.PrincipalPoint = FVector2f((float)K[0][2], (float)K[1][2]);
		}

		for (FFlowHMRCameraShot& Shot : Shots)
		{
			ClassifyShot(Shot, Options);
		}

		Take.Shots = MoveTemp(Shots);
		Take.FrameStart = FirstFrame;
		Take.FrameEnd = LastFrame + 1;
		Take.ImportOptions = Options;
		Take.MarkPackageDirty();
		return true;
	}

	bool ImportCameraJsonFile(const FString& Filename, const FFlowHMRCameraImportOptions& Options, UFlowHMRCameraTake& Take, FString& OutError)
	{
		FString JsonText;
		if (!FFileHelper::LoadFileToString(JsonText, *Filename))
		{
			OutError = FString::Printf(TEXT("Could not read '%s'."), *Filename);
			return false;
		}

		if (!ImportCameraJson(JsonText, Options, Take, OutError))
		{
			return false;
		}

		Take.JobId = Private::FindJobId(Filename);
		if (Take.AssetImportData)
		{
			Take.AssetImportData->Update(FPaths::ConvertRelativePathToFull(Filename));
		}
		return true;
	}
}
