using UnrealBuildTool;

// Biome folders, texture baking, the builder panel and menus.
public class TerragenEditor : ModuleRules
{
	public TerragenEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "TerragenRuntime", "TerragenGenerator" });
		PrivateDependencyModuleNames.AddRange(new[]
		{
			"AssetRegistry", "AssetTools", "ContentBrowser", "DeveloperSettings", "EditorFramework", "EditorSubsystem",
			"GameplayTags", "ImageCore", "InputCore", "LevelEditor", "MaterialBaking", "MaterialEditor", "MeshDescription",
			"Projects", "PropertyEditor", "RenderCore", "RHI", "Slate", "SlateCore", "StaticMeshDescription",
			"ToolMenus", "UnrealEd", "WorkspaceMenuStructure"
		});
	}
}
