using UnrealBuildTool;

// Editor-only: the commandlet that generates the premade Blueprints (guide 05). Never packaged.
public class OnlineSubsystemWASMEditor : ModuleRules
{
	public OnlineSubsystemWASMEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "UnrealEd", "AssetRegistry", "UMG", "UMGEditor", "Slate", "SlateCore",
			"OnlineSubsystemWASM", "HTTP", "Json",
		});
	}
}
