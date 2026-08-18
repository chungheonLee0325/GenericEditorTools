#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"

class FGCViewerCommands final : public TCommands<FGCViewerCommands>
{
public:
	// 전역 단축키가 아니라 GCViewer 위젯에 포커스가 있을 때 실행할 명령을 등록한다.
	FGCViewerCommands();
	virtual void RegisterCommands() override;

	TSharedPtr<FUICommandInfo> CaptureBaseline;
	TSharedPtr<FUICommandInfo> Compare;
};
