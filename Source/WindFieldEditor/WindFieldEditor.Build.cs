using UnrealBuildTool;

public class WindFieldEditor : ModuleRules
{
	public WindFieldEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		ShadowVariableWarningLevel = WarningLevel.Error;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"WindField"   // public headers use EWindReactorAxis
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"DataValidation",
			"PhysicsCore",
			"DeveloperSettings",
			"AudioExtensions",
			"AssetRegistry",
			// Wind Designer tab
			"Slate",
			"SlateCore",
			"InputCore",
			"PropertyEditor",
			"UnrealEd",
			"ToolMenus",
			"WorkspaceMenuStructure"
		});
	}
}
