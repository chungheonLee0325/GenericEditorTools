#pragma once

#include "Modules/ModuleManager.h"

class FGCViewerModule final : public IModuleInterface
{
public:
	// 에디터 전용 탭, 명령, 스타일의 등록 수명을 소유한다.
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void RegisterMenus();
};
