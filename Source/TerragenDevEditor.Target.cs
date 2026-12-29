using UnrealBuildTool;

public class TerragenDevEditorTarget : TargetRules
{
	public TerragenDevEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("TerragenDev");
	}
}
