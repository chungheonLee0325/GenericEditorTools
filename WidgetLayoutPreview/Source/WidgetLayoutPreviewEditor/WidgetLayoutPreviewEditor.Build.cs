using UnrealBuildTool;

public class WidgetLayoutPreviewEditor : ModuleRules
{
    public WidgetLayoutPreviewEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "Slate",
            "SlateCore",
            "UMG"
        });

        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "AssetRegistry",
            "InputCore",
            "MovieScene",
            "MovieSceneTracks",
            "PropertyEditor",
            "UMGEditor",
            "UnrealEd",
            "ToolMenus",
            "WorkspaceMenuStructure"
        });
    }
}
