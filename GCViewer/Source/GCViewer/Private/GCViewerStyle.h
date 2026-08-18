#pragma once

#include "CoreMinimal.h"

class FSlateStyleSet;

class FGCViewerStyle
{
public:
	// 탭 아이콘에 필요한 최소 Slate Style만 모듈 수명에 맞춰 등록/해제한다.
	static void Initialize();
	static void Shutdown();
	static FName GetStyleSetName();

private:
	static TSharedPtr<FSlateStyleSet> StyleInstance;
};
