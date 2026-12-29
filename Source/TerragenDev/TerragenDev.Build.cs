using UnrealBuildTool;

public class TerragenDev : ModuleRules
{
	public TerragenDev(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore", "TerragenRuntime" });
		PrivateDependencyModuleNames.AddRange(new[] { "AnimationCore", "ImageCore", "RenderCore", "RHI" });

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "AssetRegistry", "LevelEditor", "MaterialEditor", "MeshDescription", "Slate", "SlateCore", "StaticMeshDescription", "ToolMenus", "UnrealEd", "TerragenGenerator", "TerragenEditor" });
		}
	}
}
