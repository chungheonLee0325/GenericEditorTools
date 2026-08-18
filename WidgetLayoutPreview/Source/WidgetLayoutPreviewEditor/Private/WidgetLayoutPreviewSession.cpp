#include "WidgetLayoutPreviewSession.h"

#include "Blueprint/UserWidget.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Border.h"
#include "Components/Overlay.h"
#include "Components/Widget.h"
#include "PreviewScene.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditorUtils.h"

FWidgetLayoutPreviewSession::FWidgetLayoutPreviewSession()
	: PreviewScene(MakeUnique<FPreviewScene>(
		FPreviewScene::ConstructionValues()
			.SetCreateDefaultLighting(false)
			.SetCreatePhysicsScene(false)
			.AllowAudioPlayback(false)
			.SetTransactional(false)))
{
}

FWidgetLayoutPreviewSession::~FWidgetLayoutPreviewSession()
{
	Reset();
	PreviewScene.Reset();
}

EWidgetDesignFlags FWidgetLayoutPreviewSession::BuildDesignFlags(bool bExecutePreConstruct)
{
	EWidgetDesignFlags Flags = EWidgetDesignFlags::Designing | EWidgetDesignFlags::Previewing;
	if (bExecutePreConstruct)
	{
		Flags |= EWidgetDesignFlags::ExecutePreConstruct;
	}
	return Flags;
}

void FWidgetLayoutPreviewSession::ApplyEntryLayout(
	UCanvasPanelSlot& Slot,
	const FWidgetLayoutPreviewEntry& Entry)
{
	Slot.SetLayout(Entry.CanvasLayout);
	Slot.SetAutoSize(Entry.bAutoSize);
	Slot.SetZOrder(Entry.ZOrder);
}

bool FWidgetLayoutPreviewSession::ShouldDisplayEntry(
	const FWidgetLayoutPreviewEntry& Entry,
	FName SelectedEntryName)
{
	return Entry.bVisible || (!SelectedEntryName.IsNone() && Entry.EntryName == SelectedEntryName);
}

bool FWidgetLayoutPreviewSession::Build(
	const UWidgetLayoutPreviewProfile& Profile,
	FName SelectedEntryName)
{
	Reset();
	TArray<FText> ValidationErrors;
	if (!Profile.ValidateForPreview(ValidationErrors)
		|| !PreviewScene
		|| !PreviewScene->GetWorld())
	{
		return false;
	}

	UWorld* PreviewWorld = PreviewScene->GetWorld();
	PreviewCanvas = NewObject<UCanvasPanel>(PreviewWorld, NAME_None, RF_Transient);
	if (!PreviewCanvas)
	{
		return false;
	}

	bool bAnyWidgetSucceeded = false;
	for (const FWidgetLayoutPreviewEntry& Entry : Profile.Entries)
	{
		FWidgetLayoutPreviewRuntimeEntry RuntimeEntry;
		RuntimeEntry.EntryName = Entry.EntryName;
		RuntimeEntry.WidgetBlueprintPath = Entry.WidgetBlueprint;
		if (!ShouldDisplayEntry(Entry, SelectedEntryName))
		{
			RuntimeEntries.Add(MoveTemp(RuntimeEntry));
			continue;
		}

		UWidgetBlueprint* WidgetBlueprint = Cast<UWidgetBlueprint>(Entry.WidgetBlueprint.TryLoad());
		if (!WidgetBlueprint)
		{
			RuntimeEntry.Error = FString::Printf(
				TEXT("'%s' is not a loadable Widget Blueprint."),
				*Entry.WidgetBlueprint.ToString());
			RuntimeEntries.Add(MoveTemp(RuntimeEntry));
			continue;
		}
		if (!WidgetBlueprint->GeneratedClass
			|| !WidgetBlueprint->GeneratedClass->IsChildOf(UUserWidget::StaticClass()))
		{
			RuntimeEntry.Error = TEXT("The Widget Blueprint has no generated UUserWidget class.");
			RuntimeEntries.Add(MoveTemp(RuntimeEntry));
			continue;
		}

		FWidgetBlueprintEditorUtils::FCreateWidgetFromBlueprintParams Params;
		Params.FlagsToApply = BuildDesignFlags(Profile.bExecutePreConstruct);
		UUserWidget* PreviewWidget = FWidgetBlueprintEditorUtils::CreateUserWidgetFromBlueprint(
			PreviewWorld,
			WidgetBlueprint,
			Params);
		if (!PreviewWidget)
		{
			RuntimeEntry.Error = TEXT("Unreal could not create a design-time widget instance.");
			RuntimeEntries.Add(MoveTemp(RuntimeEntry));
			continue;
		}

		RuntimeEntry.Widget = PreviewWidget;
		UWidget* LayoutRoot = PreviewWidget;
		if (!SelectedEntryName.IsNone() && Entry.EntryName == SelectedEntryName)
		{
			UOverlay* SelectionOverlay = NewObject<UOverlay>(PreviewWorld, NAME_None, RF_Transient);
			UBorder* SelectionTint = NewObject<UBorder>(PreviewWorld, NAME_None, RF_Transient);
			if (SelectionOverlay && SelectionTint)
			{
				SelectionOverlay->AddChildToOverlay(PreviewWidget);
				SelectionTint->SetBrushColor(FLinearColor(1.0f, 0.62f, 0.08f, 0.12f));
				SelectionTint->SetVisibility(ESlateVisibility::HitTestInvisible);
				SelectionOverlay->AddChildToOverlay(SelectionTint);
				LayoutRoot = SelectionOverlay;
			}
		}
		if (UCanvasPanelSlot* CanvasSlot = PreviewCanvas->AddChildToCanvas(LayoutRoot))
		{
			ApplyEntryLayout(*CanvasSlot, Entry);
			bAnyWidgetSucceeded = true;
		}
		else
		{
			RuntimeEntry.Error = TEXT("The preview widget could not be added to the Canvas Panel.");
			FWidgetBlueprintEditorUtils::DestroyUserWidget(PreviewWidget);
			RuntimeEntry.Widget = nullptr;
		}
		RuntimeEntries.Add(MoveTemp(RuntimeEntry));
	}

	return bAnyWidgetSucceeded;
}

void FWidgetLayoutPreviewSession::Reset()
{
	if (PreviewCanvas)
	{
		PreviewCanvas->ClearChildren();
	}
	for (FWidgetLayoutPreviewRuntimeEntry& Entry : RuntimeEntries)
	{
		if (Entry.Widget)
		{
			FWidgetBlueprintEditorUtils::DestroyUserWidget(Entry.Widget);
			Entry.Widget = nullptr;
		}
	}
	RuntimeEntries.Reset();
	PreviewCanvas = nullptr;
}

UUserWidget* FWidgetLayoutPreviewSession::GetReferenceWidget() const
{
	for (const FWidgetLayoutPreviewRuntimeEntry& Entry : RuntimeEntries)
	{
		if (Entry.Widget)
		{
			return Entry.Widget;
		}
	}
	return nullptr;
}

UWorld* FWidgetLayoutPreviewSession::GetPreviewWorld() const
{
	return PreviewScene ? PreviewScene->GetWorld() : nullptr;
}

void FWidgetLayoutPreviewSession::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(PreviewCanvas);
	for (FWidgetLayoutPreviewRuntimeEntry& Entry : RuntimeEntries)
	{
		Collector.AddReferencedObject(Entry.Widget);
	}
}
