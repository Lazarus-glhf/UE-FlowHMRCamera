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

	bool ParseCameraJson(const FString& JsonText, const FFlowHMRCameraImportOptions& Options, FFlowHMRParsedCamera& Out, FString& OutError)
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
		if (Ks->Num() != NumFrames || Valid->Num() != NumFrames || ShotIds->Num() != NumFrames)
		{
			OutError = TEXT("camera.json per-frame arrays have different lengths.");
			return false;
		}

		double ImageHeight = 0.0;
		double ImageWidth = 0.0;
		// Check the JSON type: TryGetNumber would also accept numeric strings.
		if (ImageSizeHW->Num() != 2 || (*ImageSizeHW)[0]->Type != EJson::Number || (*ImageSizeHW)[1]->Type != EJson::Number
			|| !(*ImageSizeHW)[0]->TryGetNumber(ImageHeight) || !(*ImageSizeHW)[1]->TryGetNumber(ImageWidth)
			|| !(ImageHeight >= 1.0 && ImageHeight <= MAX_int32) || !(ImageWidth >= 1.0 && ImageWidth <= MAX_int32))
		{
			OutError = TEXT("camera.json 'image_size_hw' must be two positive numbers [height, width].");
			return false;
		}

		// FrameStart must lie in the file. FrameEnd -1, or past the end, means "to the end"; other negatives are errors.
		const int32 FirstFrame = Options.FrameStart;
		const int32 LastFrame = Options.FrameEnd == -1 ? NumFrames - 1 : FMath::Min(Options.FrameEnd, NumFrames - 1);
		if (FirstFrame < 0 || FirstFrame >= NumFrames || Options.FrameEnd < -1 || LastFrame < FirstFrame)
		{
			OutError = FString::Printf(TEXT("Frame range [%d, %d] selects no frames (camera.json has %d)."), Options.FrameStart, Options.FrameEnd, NumFrames);
			return false;
		}

		// Parse into a fresh result; the caller's data is only replaced once everything has been read.
		FFlowHMRParsedCamera Parsed;
		double Fps = 0.0;
		if (!Root->TryGetNumberField(TEXT("fps"), Fps) || !IsSupportedFps(Fps))
		{
			OutError = FString::Printf(TEXT("camera.json has no valid 'fps' (it must be a number from %g to %g)."), MinFps, MaxFps);
			return false;
		}
		Parsed.Fps = (float)Fps;
		Parsed.ImageSize = FIntPoint((int32)ImageWidth, (int32)ImageHeight);
		Root->TryGetNumberField(TEXT("source_track_start"), Parsed.SourceTrackStart);
		Root->TryGetStringField(TEXT("world"), Parsed.SourceWorld);
		Root->TryGetNumberField(TEXT("ground_y_m"), Parsed.GroundHeightMetres);
		Root->TryGetBoolField(TEXT("physical_calibration_guaranteed"), Parsed.bPhysicalCalibrationGuaranteed);

		const TSharedPtr<FJsonObject>* Quality = nullptr;
		if (Root->TryGetObjectField(TEXT("quality"), Quality))
		{
			(*Quality)->TryGetStringField(TEXT("status"), Parsed.QualityStatus);
			(*Quality)->TryGetStringField(TEXT("reason"), Parsed.QualityReason);
			(*Quality)->TryGetBoolField(TEXT("degraded"), Parsed.bQualityDegraded);
			const FJsonArray* Fallback = nullptr;
			if ((*Quality)->TryGetArrayField(TEXT("fallback_shots"), Fallback))
			{
				for (const TSharedPtr<FJsonValue>& Id : *Fallback)
				{
					Parsed.FallbackShotIds.Add((int32)Id->AsNumber());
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

		Parsed.Shots = MoveTemp(Shots);
		Parsed.FrameStart = FirstFrame;
		Parsed.FrameEnd = LastFrame + 1;
		Parsed.Options = Options;
		Out = MoveTemp(Parsed);
		return true;
	}

	bool ParseCameraJsonFile(const FString& Filename, const FFlowHMRCameraImportOptions& Options, FFlowHMRParsedCamera& Out, FString& OutError)
	{
		FString JsonText;
		if (!FFileHelper::LoadFileToString(JsonText, *Filename))
		{
			OutError = FString::Printf(TEXT("Could not read '%s'."), *Filename);
			return false;
		}

		FFlowHMRParsedCamera Parsed;
		if (!ParseCameraJson(JsonText, Options, Parsed, OutError))
		{
			return false;
		}
		Parsed.SourceFilename = FPaths::ConvertRelativePathToFull(Filename);
		Parsed.JobId = Private::FindJobId(Filename);
		Out = MoveTemp(Parsed);
		return true;
	}

	void ApplyParsedCamera(const FFlowHMRParsedCamera& Parsed, UFlowHMRCameraTake& Take)
	{
		Take.Modify();
		Take.Fps = Parsed.Fps;
		Take.ImageSize = Parsed.ImageSize;
		Take.SourceTrackStart = Parsed.SourceTrackStart;
		Take.SourceWorld = Parsed.SourceWorld;
		Take.GroundHeightMetres = Parsed.GroundHeightMetres;
		Take.bPhysicalCalibrationGuaranteed = Parsed.bPhysicalCalibrationGuaranteed;
		Take.QualityStatus = Parsed.QualityStatus;
		Take.QualityReason = Parsed.QualityReason;
		Take.bQualityDegraded = Parsed.bQualityDegraded;
		Take.FallbackShotIds = Parsed.FallbackShotIds;
		Take.Shots = Parsed.Shots;
		Take.FrameStart = Parsed.FrameStart;
		Take.FrameEnd = Parsed.FrameEnd;
		Take.ImportOptions = Parsed.Options;

		if (!Parsed.SourceFilename.IsEmpty())
		{
			Take.JobId = Parsed.JobId;
			if (Take.AssetImportData)
			{
				Take.AssetImportData->Update(Parsed.SourceFilename);
			}
		}
		Take.MarkPackageDirty();
	}

	bool ImportCameraJson(const FString& JsonText, const FFlowHMRCameraImportOptions& Options, UFlowHMRCameraTake& Take, FString& OutError)
	{
		FFlowHMRParsedCamera Parsed;
		if (!ParseCameraJson(JsonText, Options, Parsed, OutError))
		{
			return false;
		}
		ApplyParsedCamera(Parsed, Take);
		return true;
	}

	bool ImportCameraJsonFile(const FString& Filename, const FFlowHMRCameraImportOptions& Options, UFlowHMRCameraTake& Take, FString& OutError)
	{
		FFlowHMRParsedCamera Parsed;
		if (!ParseCameraJsonFile(Filename, Options, Parsed, OutError))
		{
			return false;
		}
		ApplyParsedCamera(Parsed, Take);
		return true;
	}
}
