#include "FlowHMRCameraBakeLibrary.h"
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
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneBoolSection.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Tracks/MovieSceneSpawnTrack.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraBakeLibrary)

DEFINE_LOG_CATEGORY_STATIC(LogFlowHMRCameraBake, Log, All);

namespace FlowHMRBake
{
	/** Drops an object that will not become (or stay) an asset, so nothing saves it and GC can collect it. */
	static void DiscardObject(UObject* Object)
	{
		if (Object)
		{
			Object->ClearFlags(RF_Public | RF_Standalone);
			Object->MarkAsGarbage();
		}
	}

	static void SetupMovieScene(UMovieScene& MovieScene, int32 NumFrames, float Fps)
	{
		// Set the tick resolution before anything is keyed so source frames land exactly on ticks.
		const FFrameRate DisplayRate = FlowHMR::FpsToFrameRate(Fps);
		MovieScene.SetTickResolutionDirectly(FlowHMR::TickResolutionFor(DisplayRate));
		MovieScene.SetDisplayRate(DisplayRate);

		const FFrameNumber End = UFlowHMRCameraBakeLibrary::LocalFrameToTick(MovieScene, NumFrames);
		MovieScene.SetPlaybackRange(TRange<FFrameNumber>(FFrameNumber(0), End));

		const double Duration = DisplayRate.AsSeconds(FFrameTime(NumFrames));
#if WITH_EDITORONLY_DATA
		MovieScene.SetWorkingRange(-0.5, Duration + 0.5);
		MovieScene.SetViewRange(-0.5, Duration + 0.5);
#endif
	}

	/** Adds a legacy spawnable CineCamera binding, the same way the template sequence factory does. */
	static FGuid AddSpawnableCineCamera(UMovieSceneSequence& Sequence, const FString& Name, ACineCameraActor*& OutTemplate)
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

	static UMovieSceneBoolSection* AddSpawnTrack(UMovieScene& MovieScene, const FGuid& Guid, const TRange<FFrameNumber>& Range)
	{
		UMovieSceneSpawnTrack* SpawnTrack = MovieScene.AddTrack<UMovieSceneSpawnTrack>(Guid);
		UMovieSceneBoolSection* SpawnSection = Cast<UMovieSceneBoolSection>(SpawnTrack->CreateNewSection());
		SpawnSection->GetChannel().SetDefault(true);
		SpawnSection->SetRange(Range);
		SpawnTrack->AddSection(*SpawnSection);
		return SpawnSection;
	}

	static void ConfigureCameraTemplate(ACineCameraActor& Template, const UFlowHMRCameraTake& Take, float InitialFocalLength, bool bDisableFocus)
	{
		UCineCameraComponent* Camera = Template.GetCineCameraComponent();
		Camera->Filmback.SensorWidth = Take.SensorWidth;
		Camera->Filmback.SensorHeight = Take.GetSensorHeight();
		Camera->Filmback.SensorAspectRatio = Take.SensorWidth / Take.GetSensorHeight();
		Camera->LensSettings.MinFocalLength = FMath::Min(Camera->LensSettings.MinFocalLength, 1.f);
		Camera->LensSettings.MaxFocalLength = FMath::Max(Camera->LensSettings.MaxFocalLength, 2000.f);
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
	static UMovieSceneFloatSection* AddFocalLengthSection(UMovieSceneSequence& Sequence, const FGuid& CameraGuid, ACineCameraActor& Template, const TRange<FFrameNumber>& Range)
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

	static UMovieScene3DTransformSection* AddTransformSection(UMovieScene& MovieScene, const FGuid& Guid, const TRange<FFrameNumber>& Range)
	{
		UMovieScene3DTransformTrack* Track = MovieScene.AddTrack<UMovieScene3DTransformTrack>(Guid);
		UMovieScene3DTransformSection* Section = Cast<UMovieScene3DTransformSection>(Track->CreateNewSection());
		Section->SetRange(Range);
		Track->AddSection(*Section);
		return Section;
	}

	/** Keys location and rotation. Euler angles are unwound against the previous key so curves stay continuous. */
	struct FTransformKeyer
	{
		TArrayView<FMovieSceneDoubleChannel*> Channels;
		TOptional<FRotator> Previous;

		explicit FTransformKeyer(UMovieScene3DTransformSection& Section)
			: Channels(Section.GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>())
		{
		}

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
			return FMath::Abs(Euler.Pitch - Previous->Pitch) + FMath::Abs(Euler.Yaw - Previous->Yaw) + FMath::Abs(Euler.Roll - Previous->Roll);
		}

		void AddKey(FFrameNumber Tick, const FVector& Location, const FQuat& Rotation)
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

			// Channel order: location X/Y/Z, rotation X (roll) / Y (pitch) / Z (yaw), scale X/Y/Z.
			Channels[0]->AddLinearKey(Tick, Location.X);
			Channels[1]->AddLinearKey(Tick, Location.Y);
			Channels[2]->AddLinearKey(Tick, Location.Z);
			Channels[3]->AddLinearKey(Tick, Euler.Roll);
			Channels[4]->AddLinearKey(Tick, Euler.Pitch);
			Channels[5]->AddLinearKey(Tick, Euler.Yaw);
		}
	};

	/**
	 * Suffix that keeps names derived from a shot id unique: empty when the id is used by one shot only, otherwise
	 * "_F<start frame>" (the importer starts a new shot whenever the id changes, so an id can come back later).
	 */
	static FString DuplicateShotSuffix(const UFlowHMRCameraTake& Take, const FFlowHMRCameraShot& Shot)
	{
		int32 Uses = 0;
		for (const FFlowHMRCameraShot& Other : Take.Shots)
		{
			Uses += Other.ShotId == Shot.ShotId ? 1 : 0;
		}
		return Uses > 1 ? FString::Printf(TEXT("_F%d"), Shot.StartFrame) : FString();
	}

	static UClass* FindCameraAnimationSequenceFactoryClass()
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
	using namespace FlowHMRBake;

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

	auto ToTick = [MovieScene, Take](int32 TakeFrame) { return LocalFrameToTick(*MovieScene, TakeFrame - Take->FrameStart); };

	UMovieSceneCameraCutTrack* CutTrack = Cast<UMovieSceneCameraCutTrack>(MovieScene->AddCameraCutTrack(UMovieSceneCameraCutTrack::StaticClass()));
	CutTrack->SetIsAutoManagingSections(false);

	// The previous shot's camera sections, extended over following NoCamera shots when holding. Past its last key a
	// section holds the last value, so extending them holds the camera's final transform and lens.
	TArray<UMovieSceneSection*, TInlineAllocator<4>> PreviousSections;

	for (const FFlowHMRCameraShot& Shot : Take->Shots)
	{
		const TRange<FFrameNumber> ShotRange(ToTick(Shot.StartFrame), ToTick(Shot.EndFrame));

		if (!Shot.HasCamera())
		{
			if (Options.bHoldPreviousCameraOverMissingShots)
			{
				for (UMovieSceneSection* Section : PreviousSections)
				{
					// SetEndFrame(FFrameNumber) would make an inclusive bound; keep section ends exclusive.
					Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(ShotRange.GetUpperBoundValue()));
				}
			}
			continue;
		}
		PreviousSections.Reset();

		const FFlowHMRCameraKey& FirstKey = Shot.Keys[0];
		const FString CameraName = FString::Printf(TEXT("Shot_%03d%s_Camera"), Shot.ShotId, *DuplicateShotSuffix(*Take, Shot));

		ACineCameraActor* Template = nullptr;
		const FGuid CameraGuid = AddSpawnableCineCamera(*Sequence, CameraName, Template);
		if (!CameraGuid.IsValid() || !Template)
		{
			UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeLevelSequence: could not create a spawnable CineCamera."));
			DiscardObject(Sequence);
			return nullptr;
		}

		ConfigureCameraTemplate(*Template, *Take, FlowHMR::FxToFocalLength(FirstKey.Fx, Take->ImageSize.X, Take->SensorWidth), Options.bDisableFocus);

		PreviousSections.Add(AddSpawnTrack(*MovieScene, CameraGuid, ShotRange));

		UMovieScene3DTransformSection* TransformSection = AddTransformSection(*MovieScene, CameraGuid, ShotRange);
		PreviousSections.Add(TransformSection);
		FTransformKeyer TransformKeys(*TransformSection);
		FMovieSceneFloatChannel* FocalChannel = nullptr;
		if (Options.bBakeFocalLength)
		{
			UMovieSceneFloatSection* FocalSection = AddFocalLengthSection(*Sequence, CameraGuid, *Template, ShotRange);
			PreviousSections.Add(FocalSection);
			FocalChannel = FocalSection->GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0);
		}

		for (const FFlowHMRCameraKey& Key : Shot.Keys)
		{
			const FFrameNumber Tick = ToTick(Key.Frame);
			TransformKeys.AddKey(Tick, Key.Location, Key.Rotation);
			if (FocalChannel)
			{
				FocalChannel->AddLinearKey(Tick, FlowHMR::FxToFocalLength(Key.Fx, Take->ImageSize.X, Take->SensorWidth));
			}
		}

		UMovieSceneCameraCutSection* Cut = NewObject<UMovieSceneCameraCutSection>(CutTrack, NAME_None, RF_Transactional);
		Cut->SetRange(ShotRange);
		Cut->SetCameraBindingID(UE::MovieScene::FRelativeObjectBindingID(CameraGuid));
		CutTrack->AddSection(*Cut);
		PreviousSections.Add(Cut);
	}

	CutTrack->SetIsAutoManagingSections(Options.bHoldPreviousCameraOverMissingShots);
	Sequence->MarkPackageDirty();
	return Sequence;
}

UCameraAnimationSequence* UFlowHMRCameraBakeLibrary::BakeCameraAnimationSequence(UFlowHMRCameraTake* Take, int32 ShotIndex, UObject* Outer, FName Name, bool bBakeFocalLength)
{
	using namespace FlowHMRBake;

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
	const FFlowHMRCameraShot& Shot = Take->Shots[ShotIndex];

	UClass* FactoryClass = FindCameraAnimationSequenceFactoryClass();
	if (!FactoryClass)
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeCameraAnimationSequence: TemplateSequenceEditor is not available."));
		return nullptr;
	}

	UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass);
	UCameraAnimationSequence* Sequence = Cast<UCameraAnimationSequence>(Factory->FactoryCreateNew(
		UCameraAnimationSequence::StaticClass(), Outer ? Outer : GetTransientPackage(), Name, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	UMovieScene* MovieScene = Sequence ? Sequence->GetMovieScene() : nullptr;
	if (!MovieScene || MovieScene->GetSpawnableCount() == 0)
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("BakeCameraAnimationSequence: the factory did not create a camera binding."));
		DiscardObject(Sequence);
		return nullptr;
	}

	SetupMovieScene(*MovieScene, Shot.NumFrames(), Take->Fps);
	auto ToTick = [MovieScene, &Shot](int32 TakeFrame) { return LocalFrameToTick(*MovieScene, TakeFrame - Shot.StartFrame); };
	const TRange<FFrameNumber> Range(ToTick(Shot.StartFrame), ToTick(Shot.EndFrame));

	FMovieSceneSpawnable& Spawnable = MovieScene->GetSpawnable(0);
	const FGuid CameraGuid = Spawnable.GetGuid();
	ACineCameraActor* Template = Cast<ACineCameraActor>(Spawnable.GetObjectTemplate());

	const FFlowHMRCameraKey& First = Shot.Keys[0];
	if (Template)
	{
		ConfigureCameraTemplate(*Template, *Take, FlowHMR::FxToFocalLength(First.Fx, Take->ImageSize.X, Take->SensorWidth), true);
	}

	FTransformKeyer TransformKeys(*AddTransformSection(*MovieScene, CameraGuid, Range));
	FMovieSceneFloatChannel* FocalChannel = nullptr;
	if (bBakeFocalLength && Template)
	{
		FocalChannel = AddFocalLengthSection(*Sequence, CameraGuid, *Template, Range)->GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0);
	}

	// Motion relative to the first recovered key, expressed in that key's camera space.
	const FTransform FirstTransform = First.GetTransform();
	for (const FFlowHMRCameraKey& Key : Shot.Keys)
	{
		const FTransform Relative = Key.GetTransform().GetRelativeTransform(FirstTransform);
		TransformKeys.AddKey(ToTick(Key.Frame), Relative.GetLocation(), Relative.GetRotation());
		if (FocalChannel)
		{
			FocalChannel->AddLinearKey(ToTick(Key.Frame), FlowHMR::FxToFocalLength(Key.Fx, Take->ImageSize.X, Take->SensorWidth));
		}
	}

	Sequence->MarkPackageDirty();
	return Sequence;
}

bool UFlowHMRCameraBakeLibrary::MoveToAssetPackage(UObject* NewAsset, const FString& PackagePath, const FString& AssetName)
{
	if (!NewAsset)
	{
		return false;
	}

	UPackage* Package = CreatePackage(*(PackagePath / AssetName));
	Package->FullyLoad();

	UObject* Existing = StaticFindObject(UObject::StaticClass(), Package, *AssetName);
	if (Existing && Existing->GetClass() != NewAsset->GetClass())
	{
		UE_LOG(LogFlowHMRCameraBake, Error, TEXT("%s already exists and is not a %s (it is a %s); leaving it alone."),
			*Existing->GetPathName(), *NewAsset->GetClass()->GetName(), *Existing->GetClass()->GetName());
		FlowHMRBake::DiscardObject(NewAsset);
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
		FlowHMRBake::DiscardObject(Existing);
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

TArray<UCameraAnimationSequence*> UFlowHMRCameraBakeLibrary::BakeCameraAnimationSequenceAssets(UFlowHMRCameraTake* Take, const FString& PackagePath, const FString& AssetPrefix, bool bBakeFocalLength)
{
	TArray<UCameraAnimationSequence*> Result;
	if (!Take)
	{
		return Result;
	}

	for (int32 ShotIndex = 0; ShotIndex < Take->Shots.Num(); ++ShotIndex)
	{
		const FFlowHMRCameraShot& Shot = Take->Shots[ShotIndex];
		if (Shot.Kind != EFlowHMRShotKind::Moving && Shot.Kind != EFlowHMRShotKind::Zoom)
		{
			continue;
		}

		const FString AssetName = FString::Printf(TEXT("%s_Shot%03d%s"), *AssetPrefix, Shot.ShotId, *FlowHMRBake::DuplicateShotSuffix(*Take, Shot));
		UCameraAnimationSequence* Sequence = BakeCameraAnimationSequence(Take, ShotIndex, GetTransientPackage(), NAME_None, bBakeFocalLength);
		if (MoveToAssetPackage(Sequence, PackagePath, AssetName))
		{
			Result.Add(Sequence);
		}
	}
	return Result;
}
