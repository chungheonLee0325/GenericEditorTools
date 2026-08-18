#include "GCViewerCommands.h"

#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "FGCViewerCommands"

FGCViewerCommands::FGCViewerCommands()
	: TCommands<FGCViewerCommands>(
		TEXT("GCViewer"),
		LOCTEXT("ContextDescription", "GC Viewer"),
		NAME_None,
		FAppStyle::GetAppStyleSetName())
{
}

void FGCViewerCommands::RegisterCommands()
{
	// 캡처와 비교의 순서를 기억하기 쉽도록 Ctrl+1, Ctrl+2를 각각 연결한다.
	UI_COMMAND(CaptureBaseline, "Capture Baseline", "Capture the PIE baseline. The shared GC option is applied first when enabled.",
		EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::One));
	UI_COMMAND(Compare, "Compare", "Capture the current PIE state and compare it with the baseline. The shared GC option is applied first when enabled.",
		EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::Two));
}

#undef LOCTEXT_NAMESPACE
