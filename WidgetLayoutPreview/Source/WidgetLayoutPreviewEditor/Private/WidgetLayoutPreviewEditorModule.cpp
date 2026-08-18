#include "WidgetLayoutPreviewEditorModule.h"

#include "Framework/Docking/TabManager.h"
#include "SWidgetLayoutPreviewTab.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "WidgetLayoutPreviewEditorModule"

const FName FWidgetLayoutPreviewEditorModule::TabName(TEXT("WidgetLayoutPreview"));

void FWidgetLayoutPreviewEditorModule::StartupModule()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		TabName,
		FOnSpawnTab::CreateRaw(this, &FWidgetLayoutPreviewEditorModule::SpawnPreviewTab))
		.SetDisplayName(LOCTEXT("TabTitle", "Widget Layout Preview"))
		.SetTooltipText(LOCTEXT("TabTooltip", "Compose standard Widget Blueprints in an editor-only preview profile."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetMenuType(ETabSpawnerMenuType::Hidden);

	UToolMenus::RegisterStartupCallback(
		FSimpleMulticastDelegate::FDelegate::CreateRaw(
			this,
			&FWidgetLayoutPreviewEditorModule::RegisterMenus));
}

void FWidgetLayoutPreviewEditorModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
}

void FWidgetLayoutPreviewEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Window"));
	FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("WindowLayout"));
	Section.AddMenuEntry(
		TEXT("OpenWidgetLayoutPreview"),
		LOCTEXT("OpenPreviewLabel", "Widget Layout Preview"),
		LOCTEXT("OpenPreviewTooltip", "Open the multi-widget layout preview."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateRaw(this, &FWidgetLayoutPreviewEditorModule::OpenPreview)));
}

void FWidgetLayoutPreviewEditorModule::OpenPreview()
{
	FGlobalTabmanager::Get()->TryInvokeTab(TabName);
}

TSharedRef<SDockTab> FWidgetLayoutPreviewEditorModule::SpawnPreviewTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SWidgetLayoutPreviewTab)
		];
}

IMPLEMENT_MODULE(FWidgetLayoutPreviewEditorModule, WidgetLayoutPreviewEditor)

#undef LOCTEXT_NAMESPACE
