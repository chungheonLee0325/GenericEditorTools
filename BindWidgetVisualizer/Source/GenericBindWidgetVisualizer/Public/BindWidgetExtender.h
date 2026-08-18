#pragma once

#include "CoreMinimal.h"

class FWidgetBlueprintApplicationMode;
class FWorkflowAllowedTabSet;
class FWidgetBlueprintEditor;
class SDockTab;

class FBindWidgetExtender
{
public:
    static void Register();
    static void Unregister();

    static const FName& GetTabId();

private:
    static void OnRegisterTabs(const FWidgetBlueprintApplicationMode& ApplicationMode, FWorkflowAllowedTabSet& AllowedTabSet);

    static FDelegateHandle RegisterTabsDelegateHandle;
};
