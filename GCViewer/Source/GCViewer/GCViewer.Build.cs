using UnrealBuildTool;

public class GCViewer : ModuleRules
{
    public GCViewer(ReadOnlyTargetRules Target) : base(Target)
    {
        // GC 경로 검색과 Slate 기반 에디터 탭만 제공하는 Editor 플러그인 모듈이다.
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        // UObject/UMG 분석, 에디터 BP 열기, ToolMenus/Slate UI에 필요한 모듈만 의존한다.
        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "InputCore",
            "ApplicationCore",
            "Slate",
            "SlateCore",
            "ToolMenus",
            "UMG",
            "UnrealEd",
            "WorkspaceMenuStructure"
        });
    }
}
