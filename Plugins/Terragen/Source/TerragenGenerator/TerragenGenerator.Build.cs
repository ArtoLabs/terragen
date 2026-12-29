using UnrealBuildTool;

// Generation stages: plain data in, plain data out. Editor only, no user interface.
public class TerragenGenerator : ModuleRules
{
	public TerragenGenerator(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "TerragenRuntime" });
	}
}
