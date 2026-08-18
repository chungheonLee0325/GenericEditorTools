#include "GCViewerModule.h"

#include "GCViewerCommands.h"
#include "GCViewerStyle.h"
#include "SGCViewer.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "FGCViewerModule"

namespace
{
	// 탭 등록, 메뉴 호출, 탭 재사용이 모두 같은 식별자를 사용한다.
	const FName GCViewerTabName(TEXT("GCViewer"));
}

void FGCViewerModule::StartupModule()
{
	// UI 리소스와 명령을 먼저 준비한 뒤 Nomad 탭과 Window 메뉴를 등록한다.
	FGCViewerStyle::Initialize();
	FGCViewerCommands::Register();

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		GCViewerTabName,
		FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			return SNew(SDockTab)
				.TabRole(ETabRole::NomadTab)
				[
					SNew(SGCViewer)
				];
		}))
		.SetDisplayName(LOCTEXT("TabTitle", "GC Viewer"))
		.SetTooltipText(LOCTEXT("TabTooltip", "Capture and compare live UObject snapshots."))
		.SetIcon(FSlateIcon(FGCViewerStyle::GetStyleSetName(), "GCViewer.TabIcon"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsMiscCategory());

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FGCViewerModule::RegisterMenus));
}

void FGCViewerModule::ShutdownModule()
{
	// 플러그인 언로드 뒤 ToolMenus/TabManager에 Raw callback이 남지 않도록 역순으로 정리한다.
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(GCViewerTabName);
	FGCViewerCommands::Unregister();
	FGCViewerStyle::Shutdown();
}

void FGCViewerModule::RegisterMenus()
{
	// Level Editor의 Window 메뉴에서 하나의 GCViewer 탭을 열거나 기존 탭을 활성화한다.
	FToolMenuOwnerScoped OwnerScoped(this);
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window");
	FToolMenuSection& Section = Menu->FindOrAddSection("WindowLayout");
	Section.AddMenuEntry(
		"OpenGCViewer",
		LOCTEXT("MenuLabel", "GC Viewer"),
		LOCTEXT("MenuTooltip", "Open the UObject snapshot comparison tool."),
		FSlateIcon(FGCViewerStyle::GetStyleSetName(), "GCViewer.TabIcon"),
		FUIAction(FExecuteAction::CreateLambda([]
		{
			FGlobalTabmanager::Get()->TryInvokeTab(GCViewerTabName);
		})));
}

IMPLEMENT_MODULE(FGCViewerModule, GCViewer)

#undef LOCTEXT_NAMESPACE
