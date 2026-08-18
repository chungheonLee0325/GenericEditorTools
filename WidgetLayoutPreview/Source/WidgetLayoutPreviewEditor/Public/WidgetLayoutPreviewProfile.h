#pragma once

#include "Components/CanvasPanelSlot.h"
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "WidgetLayoutPreviewProfile.generated.h"

class FDataValidationContext;

USTRUCT(BlueprintType)
struct WIDGETLAYOUTPREVIEWEDITOR_API FWidgetLayoutPreviewEntry
{
	GENERATED_BODY()

	FWidgetLayoutPreviewEntry();

	// 프로필 목록과 선택 상태에서 사용할 이름과 분류다.
	UPROPERTY(EditAnywhere, Category = "Identity")
	FName EntryName = NAME_None;

	UPROPERTY(EditAnywhere, Category = "Identity")
	FName Category = NAME_None;

	// 실제 Widget Blueprint는 soft path로만 참조하고, CDO나 원본 에셋은 수정하지 않는다.
	UPROPERTY(
		EditAnywhere,
		Category = "Widget",
		meta = (AllowedClasses = "/Script/UMGEditor.WidgetBlueprint"))
	FSoftObjectPath WidgetBlueprint;

	// 이 레이아웃은 preview canvas에만 적용된다.
	UPROPERTY(EditAnywhere, Category = "Layout")
	FAnchorData CanvasLayout;

	UPROPERTY(EditAnywhere, Category = "Layout")
	bool bAutoSize = false;

	UPROPERTY(EditAnywhere, Category = "Layout")
	int32 ZOrder = 0;

	UPROPERTY(EditAnywhere, Category = "Preview")
	bool bVisible = true;

	// 전체 위젯이 아니라 재사용 가능한 조각으로 배치할 때 사용한다.
	UPROPERTY(
		EditAnywhere,
		Category = "Preview",
		meta = (ToolTip = "Treat this entry as a reusable fragment rather than a full-screen root widget."))
	bool bFragment = false;
};

UCLASS(BlueprintType, NotBlueprintable)
class WIDGETLAYOUTPREVIEWEDITOR_API UWidgetLayoutPreviewProfile final : public UDataAsset
{
	GENERATED_BODY()

public:
	// 프로필 저장 전과 preview rebuild 전에 공통으로 호출하는 검증 함수다.
	bool ValidateForPreview(TArray<FText>& OutErrors) const;

	// 물리 해상도 기준의 preview viewport 크기다.
	UPROPERTY(EditAnywhere, Category = "Viewport", meta = (ClampMin = "1"))
	FIntPoint PreviewResolution = FIntPoint(1920, 1080);

	UPROPERTY(EditAnywhere, Category = "Viewport")
	bool bUseProjectDpiScale = true;

	UPROPERTY(EditAnywhere, Category = "Viewport")
	FLinearColor BackgroundColor = FLinearColor(0.015f, 0.015f, 0.015f, 1.0f);

	UPROPERTY(EditAnywhere, Category = "Viewport|Safe Zone")
	bool bShowSafeZone = false;

	UPROPERTY(
		EditAnywhere,
		Category = "Viewport|Safe Zone",
		meta = (ToolTip = "Normalized left, top, right, and bottom insets. For example, 0.05 means five percent of the preview size."))
	FMargin SafeZonePaddingPercent = FMargin(0.05f);

	UPROPERTY(EditAnywhere, Category = "Viewport|Safe Zone")
	FLinearColor SafeZoneColor = FLinearColor(0.15f, 0.85f, 0.2f, 0.7f);

	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Preview")
	bool bExecutePreConstruct = false;

	// 항목 순서는 ZOrder와 무관하며, 실제 캔버스 순서는 각 Entry의 ZOrder를 따른다.
	UPROPERTY(EditAnywhere, Category = "Widgets", meta = (TitleProperty = "EntryName"))
	TArray<FWidgetLayoutPreviewEntry> Entries;

	virtual bool IsEditorOnly() const override
	{
		return true;
	}

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
