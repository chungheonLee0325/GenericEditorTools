using UnrealBuildTool;

public class DataTableRelationshipInspectorCore : ModuleRules
{
    public DataTableRelationshipInspectorCore(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine"
        });
    }
}
