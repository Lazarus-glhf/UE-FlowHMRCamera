using UnrealBuildTool;

public class FlowHMRCameraEditor : ModuleRules
{
	public FlowHMRCameraEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"LevelSequence",
			"TemplateSequence",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"AssetTools",
			"AssetRegistry",
			"Json",
			"CinematicCamera",
			"MovieScene",
			"MovieSceneTracks",
			"MovieSceneTools",
			"SequencerScripting",
			"SequencerScriptingEditor",
			"Slate",
			"SlateCore",
			"InputCore",
			"PropertyEditor",
			"MainFrame",
			"ToolWidgets",
		});
	}
}
