#include "DataTableRelationshipInspectorEditorModule.h"

#include "Framework/Docking/TabManager.h"
#include "SDataTableRelationshipInspector.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "DataTableRelationshipInspectorEditorModule"

const FName FDataTableRelationshipInspectorEditorModule::TabName(TEXT("DataTableRelationshipInspector"));

void FDataTableRelationshipInspectorEditorModule::StartupModule()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		TabName,
		FOnSpawnTab::CreateRaw(this, &FDataTableRelationshipInspectorEditorModule::SpawnInspectorTab))
		.SetDisplayName(LOCTEXT("TabTitle", "Data Table Relationships"))
		.SetTooltipText(LOCTEXT("TabTooltip", "Inspect explicit relationships between Data Tables."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetMenuType(ETabSpawnerMenuType::Hidden);

	UToolMenus::RegisterStartupCallback(
		FSimpleMulticastDelegate::FDelegate::CreateRaw(
			this,
			&FDataTableRelationshipInspectorEditorModule::RegisterMenus));
}

void FDataTableRelationshipInspectorEditorModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
}

void FDataTableRelationshipInspectorEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Window"));
	FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("WindowLayout"));
	Section.AddMenuEntry(
		TEXT("OpenDataTableRelationshipInspector"),
		LOCTEXT("OpenInspectorLabel", "Data Table Relationships"),
		LOCTEXT("OpenInspectorTooltip", "Open the Data Table Relationship Inspector."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateRaw(this, &FDataTableRelationshipInspectorEditorModule::OpenInspector)));
}

void FDataTableRelationshipInspectorEditorModule::OpenInspector()
{
	FGlobalTabmanager::Get()->TryInvokeTab(TabName);
}

TSharedRef<SDockTab> FDataTableRelationshipInspectorEditorModule::SpawnInspectorTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SDataTableRelationshipInspector)
		];
}

IMPLEMENT_MODULE(FDataTableRelationshipInspectorEditorModule, DataTableRelationshipInspectorEditor)

#undef LOCTEXT_NAMESPACE
