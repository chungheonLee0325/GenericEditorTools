#pragma once

#include "Modules/ModuleInterface.h"

class FWidgetLayoutPreviewEditorModule final : public IModuleInterface
{
public:
	static const FName TabName;

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

	void OpenPreview();

private:
	void RegisterMenus();
	TSharedRef<class SDockTab> SpawnPreviewTab(const class FSpawnTabArgs& Args);
};
