using UnrealBuildTool;

public class NightHeist : ModuleRules
{
	public NightHeist(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "ProceduralMeshComponent", "PhysicsCore", "Chaos" });

		// The game's rules are the web game's own script. It is run by JavaScriptCore, the
		// JavaScript engine that is built into every Mac, and its HUD is painted with the
		// Mac's 2D drawing (CoreGraphics / CoreText). So this project is for Mac.
		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicFrameworks.AddRange(new string[] { "JavaScriptCore", "CoreGraphics", "CoreText", "CoreFoundation" });
		}
	}
}
