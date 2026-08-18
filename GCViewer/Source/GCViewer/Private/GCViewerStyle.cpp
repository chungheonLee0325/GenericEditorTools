#include "GCViewerStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateStyle.h"

TSharedPtr<FSlateStyleSet> FGCViewerStyle::StyleInstance;

void FGCViewerStyle::Initialize()
{
	// Live Coding이나 모듈 재진입 시 스타일을 중복 등록하지 않는다.
	if (StyleInstance.IsValid())
	{
		return;
	}

	StyleInstance = MakeShared<FSlateStyleSet>(GetStyleSetName());
	StyleInstance->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
	StyleInstance->Set("GCViewer.TabIcon", new FSlateVectorImageBrush(
		StyleInstance->RootToContentDir(TEXT("Starship/Common/bug"), TEXT(".svg")), FVector2D(16.0f, 16.0f)));
	FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
}

void FGCViewerStyle::Shutdown()
{
	// Editor 종료 시 Slate Registry에 플러그인 스타일 포인터가 남지 않게 먼저 해제한다.
	if (StyleInstance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
		StyleInstance.Reset();
	}
}

FName FGCViewerStyle::GetStyleSetName()
{
	static const FName StyleSetName(TEXT("GCViewerStyle"));
	return StyleSetName;
}
