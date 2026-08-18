#pragma once

#include "Modules/ModuleInterface.h"

class FDataTableRelationshipInspectorEditorModule final : public IModuleInterface
{
public:
	static const FName TabName;

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

	void OpenInspector();

private:
	void RegisterMenus();
	TSharedRef<class SDockTab> SpawnInspectorTab(const class FSpawnTabArgs& Args);
};
