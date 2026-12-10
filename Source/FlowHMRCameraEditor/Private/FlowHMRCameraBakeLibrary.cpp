#include "FlowHMRCameraBakeLibrary.h"
#include "FlowHMRCameraBakeUtils.h"
#include "FlowHMRCameraTake.h"
#include "FlowHMRCameraConversion.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CameraAnimationSequence.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Factories/Factory.h"
#include "IMovieSceneObjectSpawner.h"
#include "ILevelSequenceModule.h"
#include "LevelSequence.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneObjectBindingID.h"
#include "ObjectTools.h"
#include "Misc/PackageName.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneBoolSection.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Sections/MovieSceneCinematicShotSection.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tracks/MovieSceneCinematicShotTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Tracks/MovieSceneSpawnTrack.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraBakeLibrary)

DEFINE_LOG_CATEGORY_STATIC(LogFlowHMRCameraBake, Log, All);

namespace FlowHMR::Bake
{
	/** Seconds of working and view range added before and after the playback range of a baked sequence. */
	constexpr double ViewRangePaddingSeconds = 0.5;

	/** Lens limits the baked CineCamera templates are widened to (mm). */
	constexpr float BakedMinFocalLength = 1.f;
	constexpr float BakedMaxFocalLength = 2000.f;

	/** Sections created for one shot's camera. */
	using FShotSections = TArray<UMovieSceneSection*, TInlineAllocator<4>>;

	/** Converts take frames to ticks of a baked movie scene whose frame 0 is the take frame FirstTakeFrame. */
	struct FTakeFrameToTick
	{
		const UMovieScene& MovieScene;
		int32 FirstTakeFrame;

		FFrameNumber operator()(int32 TakeFrame) const
		{
			return UFlowHMRCameraBakeLibrary::LocalFrameToTick(MovieScene, TakeFrame - FirstTakeFrame);
		}

		TRange<FFrameNumber> ShotRange(const FFlowHMRCameraShot& Shot) const
		{
			return TRange<FFrameNumber>((*this)(Shot.StartFrame), (*this)(Shot.EndFrame));
		}
	};

	/** Drops an object that will not become (or stay) an asset, so nothing saves it and GC can collect it. */
	void DiscardObject(UObject* Object)
	{
		if (Object)
		{
			Object->ClearFlags(RF_Public | RF_Standalone);
			Object->MarkAsGarbage();
		}
	}

	/** Focal length in mm of a key for the take's image width and filmback. */
	float KeyFocalLength(const UFlowHMRCameraTake& Take, const FFlowHMRCameraKey& Key)
	{
		return FxToFocalLength(Key.Fx, Take.ImageSize.X, Take.SensorWidth);
	}

	void SetupMovieScene(UMovieScene& MovieScene, int32 NumFrames, float Fps)
	{
		// Set the tick resolution before anything is keyed so source frames land exactly on ticks.
		const FFrameRate DisplayRate = FpsToFrameRate(Fps);
		MovieScene.SetTickResolutionDirectly(TickResolutionFor(DisplayRate));
		MovieScene.SetDisplayRate(DisplayRate);

		const FFrameNumber End = UFlowHMRCameraBakeLibrary::LocalFrameToTick(MovieScene, NumFrames);
		MovieScene.SetPlaybackRange(TRange<FFrameNumber>(FFrameNumber(0), End));

		const double Duration = DisplayRate.AsSeconds(FFrameTime(NumFrames));
#if WITH_EDITORONLY_DATA
		MovieScene.SetWorkingRange(-ViewRangePaddingSeconds, Duration + ViewRangePaddingSeconds);
		MovieScene.SetViewRange(-ViewRangePaddingSeconds, Duration + ViewRangePaddingSeconds);
#endif
	}

	/** Adds a legacy spawnable CineCamera binding, the same way the template sequence factory does. */
	FGuid AddSpawnableCineCamera(UMovieSceneSequence& Sequence, const FString& Name, ACineCameraActor*& OutTemplate)
	{
		UMovieScene* MovieScene = Sequence.GetMovieScene();

		TArray<TSharedRef<IMovieSceneObjectSpawner>> Spawners;
		FModuleManager::LoadModuleChecked<ILevelSequenceModule>("LevelSequence").GenerateObjectSpawners(Spawners);

		for (const TSharedRef<IMovieSceneObjectSpawner>& Spawner : Spawners)
		{
			TValueOrError<FNewSpawnable, FText> Result = Spawner->CreateNewSpawnableType(*ACineCameraActor::StaticClass(), *MovieScene, nullptr);
			if (Result.IsValid())
			{
				FNewSpawnable& NewSpawnable = Result.GetValue();
				OutTemplate = Cast<ACineCameraActor>(NewSpawnable.ObjectTemplate);
				return MovieScene->AddSpawnable(Name, *NewSpawnable.ObjectTemplate);
			}
		}

		OutTemplate = nullptr;
		return FGuid();
	}

	UMovieSceneBoolSection* AddSpawnSection(UMovieScene& MovieScene, const FGuid& Guid, const TRange<FFrameNumber>& Range)
	{
		UMovieSceneSpawnTrack* SpawnTrack = MovieScene.AddTrack<UMovieSceneSpawnTrack>(Guid);
		UMovieSceneBoolSection* SpawnSection = Cast<UMovieSceneBoolSection>(SpawnTrack->CreateNewSection());
		SpawnSection->GetChannel().SetDefault(true);
		SpawnSection->SetRange(Range);
		SpawnTrack->AddSection(*SpawnSection);
		return SpawnSection;
	}

	void ConfigureCameraTemplate(ACineCameraActor& Template, const UFlowHMRCameraTake& Take, float InitialFocalLength,
		bool bDisableFocus)
	{
		UCineCameraComponent* Camera = Template.GetCineCameraComponent();
		Camera->Filmback.SensorWidth = Take.SensorWidth;
		Camera->Filmback.SensorHeight = Take.GetSensorHeight();
		Camera->Filmback.SensorAspectRatio = Take.SensorWidth / Take.GetSensorHeight();
		Camera->LensSettings.MinFocalLength = FMath::Min(Camera->LensSettings.MinFocalLength, BakedMinFocalLength);
		Camera->LensSettings.MaxFocalLength = FMath::Max(Camera->LensSettings.MaxFocalLength, BakedMaxFocalLength);
		if (InitialFocalLength > 0.f)
		{
			Camera->CurrentFocalLength = InitialFocalLength;
		}
		if (bDisableFocus)
		{
			Camera->FocusSettings.FocusMethod = ECameraFocusMethod::Disable;
		}
	}

	/** Binds the template's CineCameraComponent as a child possessable and adds a CurrentFocalLength track. */
	UMovieSceneFloatSection* AddFocalLengthSection(UMovieSceneSequence& Sequence, const FGuid& CameraGuid, ACineCameraActor& Template,
		const TRange<FFrameNumber>& Range)
	{
		UMovieScene* MovieScene = Sequence.GetMovieScene();
		UCineCameraComponent* Component = Template.GetCineCameraComponent();

		const FGuid ComponentGuid = MovieScene->AddPossessable(Component->GetName(), Component->GetClass());
		MovieScene->FindPossessable(ComponentGuid)->SetParent(CameraGuid, MovieScene);
		if (FMovieSceneSpawnable* Spawnable = MovieScene->FindSpawnable(CameraGuid))
		{
			Spawnable->AddChildPossessable(ComponentGuid);
		}
		Sequence.BindPossessableObject(ComponentGuid, *Component, &Template);

		UMovieSceneFloatTrack* Track = MovieScene->AddTrack<UMovieSceneFloatTrack>(ComponentGuid);
		Track->SetPropertyNameAndPath(GET_MEMBER_NAME_CHECKED(UCineCameraComponent, CurrentFocalLength), TEXT("CurrentFocalLength"));
		UMovieSceneFloatSection* Section = Cast<UMovieSceneFloatSection>(Track->CreateNewSection());
		Section->SetRange(Range);
		Track->AddSection(*Section);
		return Section;
	}

	FMovieSceneFloatChannel* GetFocalLengthChannel(UMovieSceneFloatSection& Section)
	{
		return Section.GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0);
	}

	UMovieScene3DTransformSection* AddTransformSection(UMovieScene& MovieScene, const FGuid& Guid, const TRange<FFrameNumber>& Range)
	{
		UMovieScene3DTransformTrack* Track = MovieScene.AddTrack<UMovieScene3DTransformTrack>(Guid);
		UMovieScene3DTransformSection* Section = Cast<UMovieScene3DTransformSection>(Track->CreateNewSection());
		Section->SetRange(Range);
		Track->AddSection(*Section);
		return Section;
	}

	UMovieSceneCameraCutSection* AddCameraCutSection(UMovieSceneCameraCutTrack& CutTrack, const FGuid& CameraGuid,
		const TRange<FFrameNumber>& Range)
	{
		UMovieSceneCameraCutSection* Cut = NewObject<UMovieSceneCameraCutSection>(&CutTrack, NAME_None, RF_Transactional);
		Cut->SetRange(Range);
		Cut->SetCameraBindingID(UE::MovieScene::FRelativeObjectBindingID(CameraGuid));
		CutTrack.AddSection(*Cut);
		return Cut;
	}

	/** Moves the end of each section to End (exclusive). Past its last key a section holds the last value. */
	void ExtendSections(TConstArrayView<UMovieSceneSection*> Sections, FFrameNumber End)
	{
		for (UMovieSceneSection* Section : Sections)
		{
			// SetEndFrame(FFrameNumber) would make an inclusive bound; keep section ends exclusive.
			Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(End));
		}
	}

	/** Turns key rotations into Euler angles, unwound against the previous key so curves stay continuous. */
	struct FEulerUnwinder
	{
		TOptional<FRotator> Previous;

		/** The same angles moved by whole turns to lie within 180 degrees of the previous key. */
		FRotator Unwind(const FRotator& Euler) const
		{
			return FRotator(
				Previous->Pitch + FMath::FindDeltaAngleDegrees(Previous->Pitch, Euler.Pitch),
				Previous->Yaw + FMath::FindDeltaAngleDegrees(Previous->Yaw, Euler.Yaw),
				Previous->Roll + FMath::FindDeltaAngleDegrees(Previous->Roll, Euler.Roll));
		}

		double DistanceToPrevious(const FRotator& Euler) const
		{
			return FMath::Abs(Euler.Pitch - Previous->Pitch)
				+ FMath::Abs(Euler.Yaw - Previous->Yaw)
				+ FMath::Abs(Euler.Roll - Previous->Roll);
		}

		FRotator Next(const FQuat& Rotation)
		{
			FRotator Euler = Rotation.Rotator();
			if (Previous.IsSet())
			{
				// FQuat::Rotator keeps pitch within +-90, so a camera turning through straight up or down comes back as
				// the equivalent (180 - pitch, yaw + 180, roll + 180). Key whichever form continues the previous key.
				const FRotator Direct = Unwind(Euler);
				const FRotator Flipped = Unwind(FRotator(180.0 - Euler.Pitch, Euler.Yaw + 180.0, Euler.Roll + 180.0));
				Euler = DistanceToPrevious(Flipped) < DistanceToPrevious(Direct) ? Flipped : Direct;
			}
			Previous = Euler;
			return Euler;
		}
	};

	/**
	 * Indices of the samples (X[i], Y[i]) to keep so that linear interpolation between the kept samples is within
	 * Tolerance of every sample (Ramer-Douglas-Peucker on the value error). X must increase. The first and last samples
	 * are always kept.
	 */
	TArray<int32> ReduceLinearKeys(TConstArrayView<double> X, TConstArrayView<double> Y, double Tolerance)
	{
		const int32 Num = X.Num();
		TArray<bool> Keep;
		Keep.Init(false, Num);
		if (Num > 0)
		{
			Keep[0] = true;
			Keep[Num - 1] = true;
		}

		TArray<TPair<int32, int32>, TInlineAllocator<64>> Segments;
		if (Num > 2)
		{
			Segments.Emplace(0, Num - 1);
		}
		while (!Segments.IsEmpty())
		{
			const auto [First, Last] = Segments.Pop(EAllowShrinking::No);
			const double Slope = (Y[Last] - Y[First]) / (X[Last] - X[First]);

			int32 WorstIndex = INDEX_NONE;
			double WorstError = Tolerance;
			for (int32 Index = First + 1; Index < Last; ++Index)
			{
				const double Error = FMath::Abs(Y[First] + Slope * (X[Index] - X[First]) - Y[Index]);
				if (Error > WorstError)
				{
					WorstError = Error;
					WorstIndex = Index;
				}
			}
			if (WorstIndex != INDEX_NONE)
			{
				Keep[WorstIndex] = true;
				if (WorstIndex - First > 1)
				{
					Segments.Emplace(First, WorstIndex);
				}
				if (Last - WorstIndex > 1)
				{
					Segments.Emplace(WorstIndex, Last);
				}
			}
		}

		TArray<int32> Kept;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			if (Keep[Index])
			{
				Kept.Add(Index);
			}
		}
		return Kept;
	}

	/** One curve of a shot, sampled at every recovered key. */
	struct FKeyCurve
	{
		TArray<double> Values;

		/** Adds the samples to Channel as linear keys, dropping those Reduction allows (Tolerance in curve units). */
		template <typename ValueType, typename ChannelType>
		void AddKeys(ChannelType& Channel, TConstArrayView<FFrameNumber> Ticks, TConstArrayView<double> Frames,
			const FFlowHMRKeyReductionOptions& Reduction, float Tolerance) const
		{
			auto AddKey = [&](int32 Index) { Channel.AddLinearKey(Ticks[Index], static_cast<ValueType>(Values[Index])); };

			if (!Reduction.bReduceKeys)
			{
				for (int32 Index = 0; Index < Values.Num(); ++Index)
				{
					AddKey(Index);
				}
				return;
			}
			for (const int32 Index : ReduceLinearKeys(Frames, Values, FMath::Max(Tolerance, 0.f)))
			{
				AddKey(Index);
			}
		}
	};

	/**
	 * Keys every recovered key of a shot into TransformSection and, when given, FocalChannel, reduced as Reduction allows.
	 * With RelativeTo set, the transform is keyed relative to it, in its space; otherwise it is keyed as is.
	 */
	void KeyShot(const UFlowHMRCameraTake& Take, const FFlowHMRCameraShot& Shot, const FTakeFrameToTick& ToTick,
		UMovieScene3DTransformSection& TransformSection, FMovieSceneFloatChannel* FocalChannel,
		const FFlowHMRKeyReductionOptions& Reduction, const TOptional<FTransform>& RelativeTo = {})
	{
		/** Double channels of a 3D transform section, in order (scale X/Y/Z follow and are not keyed). */
		enum EChannel : int32
		{
			LocationX,
			LocationY,
			LocationZ,
			RotationRoll,
			RotationPitch,
			RotationYaw,
			NumKeyedChannels,
		};

		// Sample every curve at every key first; reduction then works on the final (unwound) values.
		TArray<FFrameNumber> Ticks;
		TArray<double> Frames;
		FKeyCurve Curves[NumKeyedChannels];
		FKeyCurve FocalCurve;
		FEulerUnwinder Unwinder;
		for (const FFlowHMRCameraKey& Key : Shot.Keys)
		{
			const FTransform Transform = RelativeTo.IsSet() ? Key.GetTransform().GetRelativeTransform(RelativeTo.GetValue()) : Key.GetTransform();
			const FVector Location = Transform.GetLocation();
			const FRotator Euler = Unwinder.Next(Transform.GetRotation());

			Ticks.Add(ToTick(Key.Frame));
			Frames.Add(Key.Frame);
			Curves[LocationX].Values.Add(Location.X);
			Curves[LocationY].Values.Add(Location.Y);
			Curves[LocationZ].Values.Add(Location.Z);
			Curves[RotationRoll].Values.Add(Euler.Roll);
			Curves[RotationPitch].Values.Add(Euler.Pitch);
			Curves[RotationYaw].Values.Add(Euler.Yaw);
			FocalCurve.Values.Add(KeyFocalLength(Take, Key));
		}

		TArrayView<FMovieSceneDoubleChannel*> Channels = TransformSection.GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
		for (int32 Channel = 0; Channel < NumKeyedChannels; ++Channel)
		{
			const float Tolerance = Channel <= LocationZ ? Reduction.LocationTolerance : Reduction.RotationTolerance;
			Curves[Channel].AddKeys<double>(*Channels[Channel], Ticks, Frames, Reduction, Tolerance);
		}
		if (FocalChannel)
		{
			FocalCurve.AddKeys<float>(*FocalChannel, Ticks, Frames, Reduction, Reduction.FocalLengthTolerance);
		}
	}

	/**
	 * Suffix that keeps names derived from a shot id unique: empty when the id is used by one shot only, otherwise
	 * "_F<start frame>" (the importer starts a new shot whenever the id changes, so an id can come back later).
	 */
	FString DuplicateShotSuffix(const UFlowHMRCameraTake& Take, const FFlowHMRCameraShot& Shot)
	{
		int32 Uses = 0;
		for (const FFlowHMRCameraShot& Other : Take.Shots)
		{
			Uses += Other.ShotId == Shot.ShotId ? 1 : 0;
		}
		return Uses > 1 ? FString::Printf(TEXT("_F%d"), Shot.StartFrame) : FString();
	}

	/**
	 * Adds a spawnable CineCamera keyed with a shot's camera, and a camera cut to it over the shot. Adds every section it
	 * creates to OutSections. Returns false if the camera could not be created.
	 */
	bool BakeShotCamera(UMovieSceneSequence& Sequence, UMovieSceneCameraCutTrack& CutTrack, const UFlowHMRCameraTake& Take,
		const FFlowHMRCameraShot& Shot, const FTakeFrameToTick& ToTick, const FFlowHMRLevelSequenceBakeOptions& Options,
		FShotSections& OutSections)
	{
		UMovieScene& MovieScene = *Sequence.GetMovieScene();
		const TRange<FFrameNumber> ShotRange = ToTick.ShotRange(Shot);
		const FString CameraName = FString::Printf(TEXT("Shot_%03d%s_Camera"), Shot.ShotId, *DuplicateShotSuffix(Take, Shot));

		ACineCameraActor* Template = nullptr;
		const FGuid CameraGuid = AddSpawnableCineCamera(Sequence, CameraName, Template);
		if (!CameraGuid.IsValid() || !Template)
		{
			UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeLevelSequence: could not create a spawnable CineCamera."));
			return false;
		}
		ConfigureCameraTemplate(*Template, Take, KeyFocalLength(Take, Shot.Keys[0]), Options.bDisableFocus);

		OutSections.Add(AddSpawnSection(MovieScene, CameraGuid, ShotRange));

		UMovieScene3DTransformSection* TransformSection = AddTransformSection(MovieScene, CameraGuid, ShotRange);
		OutSections.Add(TransformSection);

		FMovieSceneFloatChannel* FocalChannel = nullptr;
		if (Options.bBakeFocalLength)
		{
			UMovieSceneFloatSection* FocalSection = AddFocalLengthSection(Sequence, CameraGuid, *Template, ShotRange);
			OutSections.Add(FocalSection);
			FocalChannel = GetFocalLengthChannel(*FocalSection);
		}

		KeyShot(Take, Shot, ToTick, *TransformSection, FocalChannel, Options.KeyReduction);

		OutSections.Add(AddCameraCutSection(CutTrack, CameraGuid, ShotRange));
		return true;
	}

	UClass* FindCameraAnimationSequenceFactoryClass()
	{
		static const TCHAR* FactoryPath = TEXT("/Script/TemplateSequenceEditor.CameraAnimationSequenceFactoryNew");
		UClass* FactoryClass = FindObject<UClass>(nullptr, FactoryPath);
		if (!FactoryClass)
		{
			FModuleManager::Get().LoadModule("TemplateSequenceEditor");
			FactoryClass = FindObject<UClass>(nullptr, FactoryPath);
		}
		return FactoryClass;
	}
}

FFrameNumber UFlowHMRCameraBakeLibrary::LocalFrameToTick(const UMovieScene& MovieScene, int32 LocalFrame)
{
	return ConvertFrameTime(FFrameTime(LocalFrame), MovieScene.GetDisplayRate(), MovieScene.GetTickResolution()).RoundToFrame();
}

ULevelSequence* UFlowHMRCameraBakeLibrary::BakeLevelSequence(UFlowHMRCameraTake* Take, UObject* Outer, FName Name, const FFlowHMRLevelSequenceBakeOptions& Options)
{
	using namespace FlowHMR::Bake;

	if (!Take || Take->Shots.IsEmpty())
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeLevelSequence: the take is empty."));
		return nullptr;
	}
	if (!FlowHMR::IsSupportedFps(Take->Fps))
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeLevelSequence: the take has no valid fps (%f)."), Take->Fps);
		return nullptr;
	}

	ULevelSequence* Sequence = NewObject<ULevelSequence>(Outer ? Outer : GetTransientPackage(), Name, RF_Public | RF_Standalone | RF_Transactional);
	Sequence->Initialize();
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	SetupMovieScene(*MovieScene, Take->GetNumFrames(), Take->Fps);
	const FTakeFrameToTick ToTick{ *MovieScene, Take->FrameStart };

	UMovieSceneCameraCutTrack* CutTrack = Cast<UMovieSceneCameraCutTrack>(MovieScene->AddCameraCutTrack(UMovieSceneCameraCutTrack::StaticClass()));
	CutTrack->SetIsAutoManagingSections(false);

	// Sections of the last shot that had a camera. When holding, they are extended over the shots without a camera after it.
	FShotSections PreviousSections;

	Take->RefreshProcessedShots();
	for (const FFlowHMRCameraShot& Shot : Take->GetShots(EFlowHMRCameraData::Processed))
	{
		if (!Shot.HasCamera())
		{
			if (Options.bHoldPreviousCameraOverMissingShots)
			{
				ExtendSections(PreviousSections, ToTick(Shot.EndFrame));
			}
			continue;
		} 

		PreviousSections.Reset();
		if (!BakeShotCamera(*Sequence, *CutTrack, *Take, Shot, ToTick, Options, PreviousSections))
		{
			DiscardObject(Sequence);
			return nullptr;
		}
	}

	CutTrack->SetIsAutoManagingSections(Options.bHoldPreviousCameraOverMissingShots);
	Sequence->MarkPackageDirty();
	return Sequence;
}

ULevelSequence* UFlowHMRCameraBakeLibrary::BakeShotLevelSequence(UFlowHMRCameraTake* Take, int32 ShotIndex, UObject* Outer, FName Name, const FFlowHMRLevelSequenceBakeOptions& Options)
{
	using namespace FlowHMR::Bake;

	if (Take)
	{
		Take->RefreshProcessedShots();
	}
	if (!Take || !Take->GetShots(EFlowHMRCameraData::Processed).IsValidIndex(ShotIndex)
		|| !Take->GetShots(EFlowHMRCameraData::Processed)[ShotIndex].HasCamera())
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeShotLevelSequence: shot %d has no camera."), ShotIndex);
		return nullptr;
	}
	if (!FlowHMR::IsSupportedFps(Take->Fps))
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeShotLevelSequence: the take has no valid fps (%f)."), Take->Fps);
		return nullptr;
	}
	const FFlowHMRCameraShot& Shot = Take->GetShots(EFlowHMRCameraData::Processed)[ShotIndex];

	ULevelSequence* Sequence = NewObject<ULevelSequence>(Outer ? Outer : GetTransientPackage(), Name, RF_Public | RF_Standalone | RF_Transactional);
	Sequence->Initialize();
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	SetupMovieScene(*MovieScene, Shot.NumFrames(), Take->Fps);
	const FTakeFrameToTick ToTick{ *MovieScene, Shot.StartFrame };

	UMovieSceneCameraCutTrack* CutTrack = Cast<UMovieSceneCameraCutTrack>(MovieScene->AddCameraCutTrack(UMovieSceneCameraCutTrack::StaticClass()));
	CutTrack->SetIsAutoManagingSections(false);

	FShotSections Sections;
	if (!BakeShotCamera(*Sequence, *CutTrack, *Take, Shot, ToTick, Options, Sections))
	{
		DiscardObject(Sequence);
		return nullptr;
	}

	Sequence->MarkPackageDirty();
	return Sequence;
}

ULevelSequence* UFlowHMRCameraBakeLibrary::BakeMasterLevelSequence(UFlowHMRCameraTake* Take, const TArray<ULevelSequence*>& ShotSequences, UObject* Outer, FName Name)
{
	using namespace FlowHMR::Bake;

	if (!Take || Take->Shots.IsEmpty())
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeMasterLevelSequence: the take is empty."));
		return nullptr;
	}
	if (!FlowHMR::IsSupportedFps(Take->Fps))
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeMasterLevelSequence: the take has no valid fps (%f)."), Take->Fps);
		return nullptr;
	}
	Take->RefreshProcessedShots();
	const TArray<FFlowHMRCameraShot>& Shots = Take->GetShots(EFlowHMRCameraData::Processed);
	if (ShotSequences.Num() != Shots.Num())
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeMasterLevelSequence: got %d shot sequences for %d shots."), ShotSequences.Num(), Shots.Num());
		return nullptr;
	}

	ULevelSequence* Sequence = NewObject<ULevelSequence>(Outer ? Outer : GetTransientPackage(), Name, RF_Public | RF_Standalone | RF_Transactional);
	Sequence->Initialize();
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	SetupMovieScene(*MovieScene, Take->GetNumFrames(), Take->Fps);
	const FTakeFrameToTick ToTick{ *MovieScene, Take->FrameStart };

	UMovieSceneCinematicShotTrack* ShotTrack = MovieScene->AddTrack<UMovieSceneCinematicShotTrack>();
	if (!ShotTrack)
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeMasterLevelSequence: could not add a shot track."));
		DiscardObject(Sequence);
		return nullptr;
	}

	// Shots without a sequence stay empty, so playback shows no shot camera there, as in the source data.
	for (int32 ShotIndex = 0; ShotIndex < Shots.Num(); ++ShotIndex)
	{
		ULevelSequence* ShotSequence = ShotSequences[ShotIndex];
		if (!ShotSequence)
		{
			continue;
		}

		const FFlowHMRCameraShot& Shot = Shots[ShotIndex];
		const TRange<FFrameNumber> Range = ToTick.ShotRange(Shot);
		const int32 Duration = (Range.GetUpperBoundValue() - Range.GetLowerBoundValue()).Value;
		UMovieSceneSubSection* Section = ShotTrack->AddSequence(ShotSequence, Range.GetLowerBoundValue(), Duration);
		if (UMovieSceneCinematicShotSection* ShotSection = Cast<UMovieSceneCinematicShotSection>(Section))
		{
			ShotSection->SetShotDisplayName(FString::Printf(TEXT("Shot_%03d%s"), Shot.ShotId, *DuplicateShotSuffix(*Take, Shot)));
		}
	}

	Sequence->MarkPackageDirty();
	return Sequence;
}

UCameraAnimationSequence* UFlowHMRCameraBakeLibrary::BakeCameraAnimationSequence(UFlowHMRCameraTake* Take, int32 ShotIndex, UObject* Outer, FName Name, bool bBakeFocalLength, const FFlowHMRKeyReductionOptions& KeyReduction)
{
	using namespace FlowHMR::Bake;

	if (Take)
	{
		Take->RefreshProcessedShots();
	}
	if (!Take || !Take->Shots.IsValidIndex(ShotIndex) || !Take->Shots[ShotIndex].HasCamera())
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeCameraAnimationSequence: shot %d has no camera."), ShotIndex);
		return nullptr;
	}
	if (!FlowHMR::IsSupportedFps(Take->Fps))
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeCameraAnimationSequence: the take has no valid fps (%f)."), Take->Fps);
		return nullptr;
	}
	const FFlowHMRCameraShot& Shot = Take->GetShots(EFlowHMRCameraData::Processed)[ShotIndex];

	UClass* FactoryClass = FindCameraAnimationSequenceFactoryClass();
	if (!FactoryClass)
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeCameraAnimationSequence: TemplateSequenceEditor is not available."));
		return nullptr;
	}

	UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass);
	UCameraAnimationSequence* Sequence = Cast<UCameraAnimationSequence>(Factory->FactoryCreateNew(UCameraAnimationSequence::StaticClass(),
		Outer ? Outer : GetTransientPackage(), Name, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	UMovieScene* MovieScene = Sequence ? Sequence->GetMovieScene() : nullptr;
	if (!MovieScene || MovieScene->GetSpawnableCount() == 0)
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeCameraAnimationSequence: the factory did not create a camera binding."));
		DiscardObject(Sequence);
		return nullptr;
	}

	SetupMovieScene(*MovieScene, Shot.NumFrames(), Take->Fps);
	const FTakeFrameToTick ToTick{ *MovieScene, Shot.StartFrame };
	const TRange<FFrameNumber> Range = ToTick.ShotRange(Shot);

	FMovieSceneSpawnable& Spawnable = MovieScene->GetSpawnable(0);
	const FGuid CameraGuid = Spawnable.GetGuid();
	ACineCameraActor* Template = Cast<ACineCameraActor>(Spawnable.GetObjectTemplate());

	const FFlowHMRCameraKey& FirstKey = Shot.Keys[0];
	if (Template)
	{
		ConfigureCameraTemplate(*Template, *Take, KeyFocalLength(*Take, FirstKey), /*bDisableFocus*/ true);
	}

	UMovieScene3DTransformSection* TransformSection = AddTransformSection(*MovieScene, CameraGuid, Range);
	FMovieSceneFloatChannel* FocalChannel = nullptr;
	if (bBakeFocalLength && Template)
	{
		FocalChannel = GetFocalLengthChannel(*AddFocalLengthSection(*Sequence, CameraGuid, *Template, Range));
	}

	// Motion relative to the first recovered key, expressed in that key's camera space.
	KeyShot(*Take, Shot, ToTick, *TransformSection, FocalChannel, KeyReduction, FirstKey.GetTransform());

	Sequence->MarkPackageDirty();
	return Sequence;
}

bool UFlowHMRCameraBakeLibrary::MoveToAssetPackage(UObject* NewAsset, const FString& PackagePath, const FString& AssetName)
{
	if (!NewAsset)
	{
		return false;
	}

	// 某些非法包名（如含 "//"）会让 CreatePackage 直接崩溃，先校验。
	const FString PackageName = PackagePath / AssetName;
	FText Reason;
	if (!FName::IsValidXName(AssetName, INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS, &Reason)
		|| !FPackageName::IsValidLongPackageName(PackageName, /*bIncludeReadOnlyRoots*/ false, &Reason))
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("Cannot create %s: %s"), *PackageName, *Reason.ToString());
		FlowHMR::Bake::DiscardObject(NewAsset);
		return false;
	}

	UPackage* Package = CreatePackage(*PackageName);
	Package->FullyLoad();

	UObject* Existing = StaticFindObject(UObject::StaticClass(), Package, *AssetName);
	if (Existing && Existing->GetClass() != NewAsset->GetClass())
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("%s already exists and is not a %s (it is a %s); leaving it alone."), *Existing->GetPathName(), *NewAsset->GetClass()->GetName(), *Existing->GetClass()->GetName());
		FlowHMR::Bake::DiscardObject(NewAsset);
		return false;
	}

	constexpr ERenameFlags RenameFlags = REN_DontCreateRedirectors | REN_NonTransactional;
	if (Existing)
	{
		// Asset editors hold the asset in ways reference replacement cannot reach, so close them first, as deleting an
		// asset does.
		if (GEditor)
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllEditorsForAsset(Existing);
		}
		// Free the name; the old asset is discarded once references have moved to the new one.
		Existing->Rename(nullptr, GetTransientPackage(), RenameFlags);
	}
	NewAsset->Rename(*AssetName, Package, RenameFlags);
	NewAsset->SetFlags(RF_Public | RF_Standalone);

	if (Existing)
	{
		TArray<UObject*> Replaced = { Existing };
		ObjectTools::ForceReplaceReferences(NewAsset, Replaced);

		// Undo must not bring back the discarded asset: like deleting an asset, clear the transaction buffer when it
		// still references the old one.
		bool bIsReferenced = false;
		bool bIsReferencedByUndo = false;
		ObjectTools::GatherObjectReferencersForDeletion(Existing, bIsReferenced, bIsReferencedByUndo);
		if (bIsReferencedByUndo && GEditor)
		{
			GEditor->ResetTransaction(NSLOCTEXT("FlowHMRCamera", "ReplaceBakedAsset", "Replace baked FlowHMR asset"));
		}
		FlowHMR::Bake::DiscardObject(Existing);
	}
	FAssetRegistryModule::AssetCreated(NewAsset);
	Package->MarkPackageDirty();
	return true;
}

ULevelSequence* UFlowHMRCameraBakeLibrary::BakeLevelSequenceAsset(UFlowHMRCameraTake* Take, const FString& PackagePath, const FString& AssetName, const FFlowHMRLevelSequenceBakeOptions& Options)
{
	// Bake off to the side so a failed bake leaves any existing asset untouched.
	ULevelSequence* Sequence = BakeLevelSequence(Take, GetTransientPackage(), NAME_None, Options);
	return MoveToAssetPackage(Sequence, PackagePath, AssetName) ? Sequence : nullptr;
}

TArray<UCameraAnimationSequence*> UFlowHMRCameraBakeLibrary::BakeCameraAnimationSequenceAssets(UFlowHMRCameraTake* Take, const FString& PackagePath,
	const FString& AssetPrefix, bool bBakeFocalLength, const FFlowHMRKeyReductionOptions& KeyReduction)
{
	TArray<UCameraAnimationSequence*> Result;
	if (!Take)
	{
		return Result;
	}

	// A copy: each bake refreshes the take's processed shots.
	Take->RefreshProcessedShots();
	const TArray<FFlowHMRCameraShot> Shots = Take->GetShots(EFlowHMRCameraData::Processed);
	for (int32 ShotIndex = 0; ShotIndex < Shots.Num(); ++ShotIndex)
	{
		const FFlowHMRCameraShot& Shot = Shots[ShotIndex];
		if (!FlowHMR::Bake::ShouldBakeCameraAnimation(Shot))
		{
			continue;
		}

		const FString AssetName = FString::Printf(TEXT("%s_Shot%03d%s"), *AssetPrefix, Shot.ShotId, *FlowHMR::Bake::DuplicateShotSuffix(*Take, Shot));
		UCameraAnimationSequence* Sequence = BakeCameraAnimationSequence(Take, ShotIndex, GetTransientPackage(), NAME_None,
			bBakeFocalLength, KeyReduction);
		if (MoveToAssetPackage(Sequence, PackagePath, AssetName))
		{
			Result.Add(Sequence);
		}
	}
	return Result;
}
