using UnrealBuildTool;

public class WindField : ModuleRules
{
	public WindField(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		ShadowVariableWarningLevel = WarningLevel.Error;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"DeveloperSettings",
			"AudioExtensions",
			"InputCore",
			"SignalProcessing",
			"Niagara"
		});

		// Set to 0 to strip Niagara NPC publishing for Niagara-free targets (mobile / VR).
		PublicDefinitions.Add("WITH_WINDFIELD_NIAGARA=1");

		// The height above the terrain recognises Landscape collision; RHI provides GPU frame time for QA overlay.
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Landscape",
			"RHI"
		});

		// Audio Debug Monitor: engine FFT and MetaSound Watch outputs (graph values and output buffers).
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"MetasoundEngine",
			"MetasoundFrontend",
			"MetasoundGraphCore"
		});

		// Gameplay Debugger category (non-shipping builds); defines WITH_GAMEPLAY_DEBUGGER.
		SetupGameplayDebuggerSupport(Target);
	}
}
