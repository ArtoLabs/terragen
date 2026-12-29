using UnrealBuildTool;

// Everything a shipped game needs: loading, showing and asking about planets. No generation code.
public class TerragenRuntime : ModuleRules
{
	public TerragenRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "GameplayTags", "DeveloperSettings" });
		PrivateDependencyModuleNames.AddRange(new[] { "Chaos", "PhysicsCore", "Projects", "RenderCore", "RHI" });
	}
}
