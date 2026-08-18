#include "BindWidgetExtender.h"
#include "SBindWidgetPanel.h"
#include "UMGEditorModule.h"
#include "BlueprintModes/WidgetBlueprintApplicationMode.h"
#include "WidgetBlueprintEditor.h"
#include "WorkflowOrientedApp/WorkflowTabFactory.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"
#include "Framework/Docking/TabManager.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "BindWidgetExtender"

FDelegateHandle FBindWidgetExtender::RegisterTabsDelegateHandle;

const FName& FBindWidgetExtender::GetTabId()
{
    static const FName TabId("BindWidgetVisualizerTab");
    return TabId;
}

// Tab Factory for BindWidget Visualizer
struct FBindWidgetVisualizerTabSummoner : public FWorkflowTabFactory
{
public:
    FBindWidgetVisualizerTabSummoner(TSharedPtr<FWidgetBlueprintEditor> InBlueprintEditor)
        : FWorkflowTabFactory(FBindWidgetExtender::GetTabId(), InBlueprintEditor)
        , BlueprintEditor(InBlueprintEditor)
    {
        TabLabel = LOCTEXT("TabLabel", "BindWidget Visualizer");
        TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.Widget");
        bIsSingleton = true;
        ViewMenuDescription = LOCTEXT("ViewMenuDescription", "BindWidget Visualizer");
        ViewMenuTooltip = LOCTEXT("ViewMenuTooltip", "Show BindWidget connection status");
    }

    virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
    {
        TSharedPtr<FWidgetBlueprintEditor> Editor = BlueprintEditor.Pin();
        return SNew(SBindWidgetPanel)
            .WidgetBlueprintEditor(Editor);
    }

protected:
    TWeakPtr<FWidgetBlueprintEditor> BlueprintEditor;
};

void FBindWidgetExtender::Register()
{
    IUMGEditorModule& UMGEditorModule = FModuleManager::LoadModuleChecked<IUMGEditorModule>("UMGEditor");

    RegisterTabsDelegateHandle = UMGEditorModule.OnRegisterTabsForEditor().AddStatic(&FBindWidgetExtender::OnRegisterTabs);
}

void FBindWidgetExtender::Unregister()
{
    if (FModuleManager::Get().IsModuleLoaded("UMGEditor"))
    {
        IUMGEditorModule& UMGEditorModule = FModuleManager::GetModuleChecked<IUMGEditorModule>("UMGEditor");
        UMGEditorModule.OnRegisterTabsForEditor().Remove(RegisterTabsDelegateHandle);
    }
}

void FBindWidgetExtender::OnRegisterTabs(const FWidgetBlueprintApplicationMode& ApplicationMode, FWorkflowAllowedTabSet& AllowedTabSet)
{
    TSharedPtr<FWidgetBlueprintEditor> Editor = ApplicationMode.GetBlueprintEditor();
    if (Editor.IsValid())
    {
        AllowedTabSet.RegisterFactory(MakeShared<FBindWidgetVisualizerTabSummoner>(Editor));
    }
}

#undef LOCTEXT_NAMESPACE
