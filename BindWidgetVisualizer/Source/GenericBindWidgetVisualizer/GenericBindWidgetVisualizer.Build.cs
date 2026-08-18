using UnrealBuildTool;

public class GenericBindWidgetVisualizer : ModuleRules
{
    public GenericBindWidgetVisualizer(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine"
        });

        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "Slate",
            "SlateCore",
            "AssetRegistry",
            "InputCore",
            "UMG",
            "UMGEditor",
			"MovieScene",
			"MovieSceneTracks",
			"Kismet",
			"BlueprintGraph",
            "UnrealEd",
            "EditorFramework",
            "SourceCodeAccess",
            "ApplicationCore",
            "EditorStyle",
            "WorkspaceMenuStructure",
            "ToolMenus",
            "ContentBrowser",
            "Json"
        });
    }
}
