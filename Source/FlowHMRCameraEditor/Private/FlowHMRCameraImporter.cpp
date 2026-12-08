#include "FlowHMRCameraImporter.h"
#include "FlowHMRCameraTake.h"
#include "FlowHMRCameraConversion.h"
#include "Dom/JsonObject.h"
#include "EditorFramework/AssetImportData.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace FlowHMR::CameraJson
{
	using FJsonArray = TArray<TSharedPtr<FJsonValue>>;

	/** camera.json format version this importer reads. */
	constexpr int32 SupportedCameraJsonVersion = 1;

	/** The arrays of a camera.json. All but ImageSizeHW hold one entry per track-relative frame. */
	struct FCameraJsonArrays
	{
		/** "RT": per frame, a 4x4 world_to_opencv_camera matrix (rotation R and translation t). */
		const FJsonArray* WorldToCamera = nullptr;
		/** "K": per frame, a 3x3 intrinsics matrix in source image pixels. */
		const FJsonArray* Intrinsics = nullptr;
		/** "camera_valid": per frame, whether FlowHMR recovered a camera. */
		const FJsonArray* CameraValid = nullptr;
		/** "shot_ids": per frame, the id of the shot it belongs to. */
		const FJsonArray* ShotIds = nullptr;
		/** "image_size_hw": [height, width] of the source image. */
		const FJsonArray* ImageSizeHW = nullptr;

		int32 NumFrames() const { return WorldToCamera->Num(); }
	};

	bool GetArray(const FJsonObject& Object, const TCHAR* Field, const FJsonArray*& Out, FString& OutError)
	{
		if (!Object.TryGetArrayField(Field, Out))
		{
			OutError = FString::Printf(TEXT("camera.json is missing the '%s' array."), Field);
			return false;
		}
		return true;
	}

	bool ExpectString(const FJsonObject& Object, const TCHAR* Field, const TCHAR* Expected, FString& OutError)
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
	bool ReadMatrix(const TSharedPtr<FJsonValue>& Value, double (&Out)[N][M])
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

	/** Checks the version and the conventions the file declares. */
	bool ValidateFormat(const FJsonObject& Root, FString& OutError)
	{
		int32 Version = 0;
		if (!Root.TryGetNumberField(TEXT("version"), Version) || Version != SupportedCameraJsonVersion)
		{
			OutError = FString::Printf(TEXT("camera.json version %d is not supported (expected 1)."), Version);
			return false;
		}
		return ExpectString(Root, TEXT("extrinsics"), TEXT("world_to_opencv_camera"), OutError)
			&& ExpectString(Root, TEXT("intrinsics"), TEXT("source_image_pixels"), OutError)
			&& ExpectString(Root, TEXT("frame_index"), TEXT("track_relative"), OutError);
	}

	/** Finds the required arrays and checks that the per-frame ones have the same length. */
	bool GetArrays(const FJsonObject& Root, FCameraJsonArrays& OutArrays, FString& OutError)
	{
		if (!GetArray(Root, TEXT("RT"), OutArrays.WorldToCamera, OutError)
			|| !GetArray(Root, TEXT("K"), OutArrays.Intrinsics, OutError)
			|| !GetArray(Root, TEXT("camera_valid"), OutArrays.CameraValid, OutError)
			|| !GetArray(Root, TEXT("shot_ids"), OutArrays.ShotIds, OutError)
			|| !GetArray(Root, TEXT("image_size_hw"), OutArrays.ImageSizeHW, OutError))
		{
			return false;
		}

		const int32 NumFrames = OutArrays.NumFrames();
		if (OutArrays.Intrinsics->Num() != NumFrames || OutArrays.CameraValid->Num() != NumFrames || OutArrays.ShotIds->Num() != NumFrames)
		{
			OutError = TEXT("camera.json per-frame arrays have different lengths.");
			return false;
		}
		return true;
	}

	/** Reads an image dimension: a JSON number (not a numeric string, which TryGetNumber would accept) in [1, MAX_int32]. */
	bool ReadImageDimension(const FJsonValue& Value, int32& OutPixels)
	{
		double Pixels = 0.0;
		if (Value.Type != EJson::Number || !Value.TryGetNumber(Pixels) || !(Pixels >= 1.0 && Pixels <= MAX_int32))
		{
			return false;
		}
		OutPixels = static_cast<int32>(Pixels);
		return true;
	}

	bool ParseImageSize(const FJsonArray& ImageSizeHW, FIntPoint& OutImageSize, FString& OutError)
	{
		int32 Height = 0;
		int32 Width = 0;
		if (ImageSizeHW.Num() != 2 || !ReadImageDimension(*ImageSizeHW[0], Height) || !ReadImageDimension(*ImageSizeHW[1], Width))
		{
			OutError = TEXT("camera.json 'image_size_hw' must be two positive numbers [height, width].");
			return false;
		}
		OutImageSize = FIntPoint(Width, Height);
		return true;
	}

	/**
	 * The inclusive frame range Options selects in a file of NumFrames frames. FrameStart must lie in the file. FrameEnd
	 * -1, or past the end, means "to the end"; other negatives are errors.
	 */
	bool ResolveFrameRange(const FFlowHMRCameraImportOptions& Options, int32 NumFrames, int32& OutFirstFrame, int32& OutLastFrame,
		FString& OutError)
	{
		const int32 FirstFrame = Options.FrameStart;
		const int32 LastFrame = Options.FrameEnd == -1 ? NumFrames - 1 : FMath::Min(Options.FrameEnd, NumFrames - 1);
		if (FirstFrame < 0 || FirstFrame >= NumFrames || Options.FrameEnd < -1 || LastFrame < FirstFrame)
		{
			OutError = FString::Printf(TEXT("Frame range [%d, %d] selects no frames (camera.json has %d)."),
				Options.FrameStart, Options.FrameEnd, NumFrames);
			return false;
		}
		OutFirstFrame = FirstFrame;
		OutLastFrame = LastFrame;
		return true;
	}

	/** Reads fps (required) and the optional source metadata; missing optional fields keep their defaults. */
	bool ParseSourceInfo(const FJsonObject& Root, FFlowHMRParsedCamera& OutParsed, FString& OutError)
	{
		double Fps = 0.0;
		if (!Root.TryGetNumberField(TEXT("fps"), Fps) || !IsSupportedFps(Fps))
		{
			OutError = FString::Printf(TEXT("camera.json has no valid 'fps' (it must be a number from %g to %g)."), MinFps, MaxFps);
			return false;
		}
		OutParsed.Fps = static_cast<float>(Fps);

		Root.TryGetNumberField(TEXT("source_track_start"), OutParsed.SourceTrackStart);
		Root.TryGetStringField(TEXT("world"), OutParsed.SourceWorld);
		Root.TryGetNumberField(TEXT("ground_y_m"), OutParsed.GroundHeightMetres);
		Root.TryGetBoolField(TEXT("physical_calibration_guaranteed"), OutParsed.bPhysicalCalibrationGuaranteed);
		return true;
	}

	/** Reads the optional "quality" object. */
	void ParseQuality(const FJsonObject& Root, FFlowHMRParsedCamera& OutParsed)
	{
		const TSharedPtr<FJsonObject>* Quality = nullptr;
		if (!Root.TryGetObjectField(TEXT("quality"), Quality))
		{
			return;
		}

		(*Quality)->TryGetStringField(TEXT("status"), OutParsed.QualityStatus);
		(*Quality)->TryGetStringField(TEXT("reason"), OutParsed.QualityReason);
		(*Quality)->TryGetBoolField(TEXT("degraded"), OutParsed.bQualityDegraded);

		const FJsonArray* FallbackShots = nullptr;
		if ((*Quality)->TryGetArrayField(TEXT("fallback_shots"), FallbackShots))
		{
			for (const TSharedPtr<FJsonValue>& ShotId : *FallbackShots)
			{
				OutParsed.FallbackShotIds.Add(static_cast<int32>(ShotId->AsNumber()));
			}
		}
	}

	/** Reads a frame's RT and K matrices into a key in Unreal conventions. False if either matrix is malformed. */
	bool ReadCameraKey(const FCameraJsonArrays& Arrays, int32 Frame, FFlowHMRCameraKey& OutKey)
	{
		double WorldToCamera[4][4];
		double Intrinsics[3][3];
		if (!ReadMatrix((*Arrays.WorldToCamera)[Frame], WorldToCamera) || !ReadMatrix((*Arrays.Intrinsics)[Frame], Intrinsics))
		{
			return false;
		}

		const double Rotation[3][3] = {
			{ WorldToCamera[0][0], WorldToCamera[0][1], WorldToCamera[0][2] },
			{ WorldToCamera[1][0], WorldToCamera[1][1], WorldToCamera[1][2] },
			{ WorldToCamera[2][0], WorldToCamera[2][1], WorldToCamera[2][2] },
		};
		const FVector Translation(WorldToCamera[0][3], WorldToCamera[1][3], WorldToCamera[2][3]);

		OutKey.Frame = Frame;
		ConvertExtrinsics(Rotation, Translation, OutKey.Location, OutKey.Rotation);
		OutKey.Fx = static_cast<float>(Intrinsics[0][0]);
		OutKey.Fy = static_cast<float>(Intrinsics[1][1]);
		OutKey.PrincipalPoint = FVector2f(static_cast<float>(Intrinsics[0][2]), static_cast<float>(Intrinsics[1][2]));
		return true;
	}

	/**
	 * Splits frames [FirstFrame, LastFrame] into shots and reads a key for each valid frame. Shot ids are contiguous runs
	 * in frame order: a new shot starts whenever the id changes.
	 */
	bool BuildShots(const FCameraJsonArrays& Arrays, int32 FirstFrame, int32 LastFrame, TArray<FFlowHMRCameraShot>& OutShots, FString& OutError)
	{
		TArray<FFlowHMRCameraShot> Shots;
		for (int32 Frame = FirstFrame; Frame <= LastFrame; ++Frame)
		{
			const int32 ShotId = static_cast<int32>((*Arrays.ShotIds)[Frame]->AsNumber());
			if (Shots.IsEmpty() || Shots.Last().ShotId != ShotId)
			{
				FFlowHMRCameraShot& NewShot = Shots.AddDefaulted_GetRef();
				NewShot.ShotId = ShotId;
				NewShot.StartFrame = Frame;
			}
			FFlowHMRCameraShot& Shot = Shots.Last();
			Shot.EndFrame = Frame + 1;

			if (!(*Arrays.CameraValid)[Frame]->AsBool())
			{
				continue;
			}

			FFlowHMRCameraKey Key;
			if (!ReadCameraKey(Arrays, Frame, Key))
			{
				OutError = FString::Printf(TEXT("camera.json frame %d has a malformed RT or K matrix."), Frame);
				return false;
			}
			Shot.Keys.Add(Key);
		}

		OutShots = MoveTemp(Shots);
		return true;
	}

	/** Job id from a pairing.json next to the camera.json or in its parent directory; empty if there is none. */
	FString FindJobId(const FString& CameraJsonFilename)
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

void FlowHMR::ClassifyShot(FFlowHMRCameraShot& Shot, const FFlowHMRCameraImportOptions& Options)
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

bool FlowHMR::IsCameraJson(const FString& JsonText)
{
	return JsonText.Contains(TEXT("\"world_to_opencv_camera\"")) && JsonText.Contains(TEXT("\"shot_ids\""));
}

bool FlowHMR::ParseCameraJson(const FString& JsonText, const FFlowHMRCameraImportOptions& Options, FFlowHMRParsedCamera& Out,
	FString& OutError)
{
	using namespace FlowHMR::CameraJson;

	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid())
	{
		OutError = TEXT("camera.json is not valid JSON.");
		return false;
	}

	// Parse into a fresh result; the caller's data is only replaced once everything has been read.
	FFlowHMRParsedCamera Parsed;
	FCameraJsonArrays Arrays;
	int32 FirstFrame = 0;
	int32 LastFrame = 0;
	if (!ValidateFormat(*Root, OutError)
		|| !GetArrays(*Root, Arrays, OutError)
		|| !ParseImageSize(*Arrays.ImageSizeHW, Parsed.ImageSize, OutError)
		|| !ResolveFrameRange(Options, Arrays.NumFrames(), FirstFrame, LastFrame, OutError)
		|| !ParseSourceInfo(*Root, Parsed, OutError)
		|| !BuildShots(Arrays, FirstFrame, LastFrame, Parsed.Shots, OutError))
	{
		return false;
	}
	ParseQuality(*Root, Parsed);

	for (FFlowHMRCameraShot& Shot : Parsed.Shots)
	{
		ClassifyShot(Shot, Options);
	}

	Parsed.FrameStart = FirstFrame;
	Parsed.FrameEnd = LastFrame + 1;
	Parsed.Options = Options;
	Out = MoveTemp(Parsed);
	return true;
}

bool FlowHMR::ParseCameraJsonFile(const FString& Filename, const FFlowHMRCameraImportOptions& Options, FFlowHMRParsedCamera& Out,
	FString& OutError)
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
	Parsed.JobId = CameraJson::FindJobId(Filename);
	Out = MoveTemp(Parsed);
	return true;
}

void FlowHMR::ApplyParsedCamera(const FFlowHMRParsedCamera& Parsed, UFlowHMRCameraTake& Take)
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
	Take.RefreshProcessedShots();
	Take.MarkPackageDirty();
}

bool FlowHMR::ImportCameraJson(const FString& JsonText, const FFlowHMRCameraImportOptions& Options, UFlowHMRCameraTake& Take,
	FString& OutError)
{
	FFlowHMRParsedCamera Parsed;
	if (!ParseCameraJson(JsonText, Options, Parsed, OutError))
	{
		return false;
	}
	ApplyParsedCamera(Parsed, Take);
	return true;
}

bool FlowHMR::ImportCameraJsonFile(const FString& Filename, const FFlowHMRCameraImportOptions& Options, UFlowHMRCameraTake& Take,
	FString& OutError)
{
	FFlowHMRParsedCamera Parsed;
	if (!ParseCameraJsonFile(Filename, Options, Parsed, OutError))
	{
		return false;
	}
	ApplyParsedCamera(Parsed, Take);
	return true;
}
