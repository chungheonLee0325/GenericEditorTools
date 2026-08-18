using UnrealBuildTool;

public class DataTableRelationshipInspectorEditor : ModuleRules
{
    public DataTableRelationshipInspectorEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "ApplicationCore",
            "CoreUObject",
            "Engine",
            "DataTableRelationshipInspectorCore",
            "Slate",
            "SlateCore",
            "InputCore",
            "ToolMenus",
            "PropertyEditor",
            "UnrealEd",
            "DesktopPlatform",
            "WorkspaceMenuStructure",
            "AssetRegistry"
        });
    }
}
