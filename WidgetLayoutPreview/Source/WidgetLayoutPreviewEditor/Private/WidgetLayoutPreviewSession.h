#pragma once

#include "CoreMinimal.h"
#include "Components/Widget.h"
#include "UObject/GCObject.h"
#include "WidgetLayoutPreviewProfile.h"

class UCanvasPanel;
class UCanvasPanelSlot;
class UUserWidget;
class UWorld;
class FPreviewScene;

struct FWidgetLayoutPreviewRuntimeEntry
{
	// 프로필 항목 하나를 preview world에서 생성한 transient 상태다.
	FName EntryName = NAME_None;
	FSoftObjectPath WidgetBlueprintPath;
	TObjectPtr<UUserWidget> Widget = nullptr;
	FString Error;
};

class FWidgetLayoutPreviewSession final : public FGCObject
{
public:
	FWidgetLayoutPreviewSession();
	virtual ~FWidgetLayoutPreviewSession() override;

	// 선택 항목은 항상 표시하고, 나머지는 체크된 항목만 transient 위젯으로 만든다.
	bool Build(
		const UWidgetLayoutPreviewProfile& Profile,
		FName SelectedEntryName = NAME_None);
	void Reset();

	UCanvasPanel* GetCanvas() const
	{
		return PreviewCanvas;
	}

	UUserWidget* GetReferenceWidget() const;
	UWorld* GetPreviewWorld() const;
	const TArray<FWidgetLayoutPreviewRuntimeEntry>& GetEntries() const
	{
		return RuntimeEntries;
	}

	// 원본 Widget Blueprint가 아닌 디자인용 preview 플래그를 구성한다.
	static EWidgetDesignFlags BuildDesignFlags(bool bExecutePreConstruct);
	static void ApplyEntryLayout(UCanvasPanelSlot& Slot, const FWidgetLayoutPreviewEntry& Entry);
	static bool ShouldDisplayEntry(const FWidgetLayoutPreviewEntry& Entry, FName SelectedEntryName);

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override
	{
		return TEXT("FWidgetLayoutPreviewSession");
	}

private:
	TUniquePtr<FPreviewScene> PreviewScene;
	TObjectPtr<UCanvasPanel> PreviewCanvas = nullptr;
	TArray<FWidgetLayoutPreviewRuntimeEntry> RuntimeEntries;
};
