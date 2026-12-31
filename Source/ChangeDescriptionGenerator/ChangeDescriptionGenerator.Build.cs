using UnrealBuildTool;

public class ChangeDescriptionGenerator : ModuleRules
{
	public ChangeDescriptionGenerator(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"DeveloperSettings",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore",
			"AssetRegistry",
			"DeveloperToolSettings", // UProjectPackagingSettings (maps to cook)
			"EngineSettings",        // UGameMapsSettings (default maps)
			"HTTP",                  // Jira
			"InputCore",
			"LevelEditor",           // keyboard shortcuts in the level editor
			"Json",
			"Slate",
			"SlateCore",
			"SourceControl",
			"SQLiteCore",            // reading browser history databases
			"ToolMenus",
			"UnrealEd",
		});
	}
}
