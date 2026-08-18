#include "SGCViewer.h"

#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Framework/Commands/UICommandList.h"
#include "GCViewerCommands.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"

#define LOCTEXT_NAMESPACE "SGCViewer"

namespace
{
	// 스냅샷 CSV도 모든 셀을 따옴표 처리해 한글과 쉼표가 안전하게 열리도록 한다.
	FString EscapeCsv(FString Value)
	{
		Value.ReplaceInline(TEXT("\""), TEXT("\"\""));
		return FString::Printf(TEXT("\"%s\""), *Value);
	}

	FString GetImmediateOuterLabel(const FString& ObjectPath)
	{
		int32 ObjectSeparator = INDEX_NONE;
		if (!ObjectPath.FindLastChar(TEXT('.'), ObjectSeparator) || ObjectSeparator <= 0)
		{
			return TEXT("—");
		}

		const FString OuterPath = ObjectPath.Left(ObjectSeparator);
		int32 DotSeparator = INDEX_NONE;
		int32 SubobjectSeparator = INDEX_NONE;
		OuterPath.FindLastChar(TEXT('.'), DotSeparator);
		OuterPath.FindLastChar(TEXT(':'), SubobjectSeparator);
		const int32 OuterSeparator = FMath::Max(DotSeparator, SubobjectSeparator);
		return OuterSeparator == INDEX_NONE ? OuterPath : OuterPath.Mid(OuterSeparator + 1);
	}

	FString BuildGCViewerCompactReferenceList(const TArray<FString>& References, int32 MaxDisplayedReferences = 2)
	{
		// 요약 영역에는 대표 필드만 노출하고 나머지는 Advanced 전체 경로에서 확인한다.
		if (References.IsEmpty())
		{
			return FString();
		}

		TArray<FString> DisplayedReferences;
		const int32 DisplayCount = FMath::Min(References.Num(), FMath::Max(1, MaxDisplayedReferences));
		for (int32 ReferenceIndex = 0; ReferenceIndex < DisplayCount; ++ReferenceIndex)
		{
			DisplayedReferences.Add(References[ReferenceIndex]);
		}
		FString Result = FString::Join(DisplayedReferences, TEXT(", "));
		if (References.Num() > DisplayCount)
		{
			Result += FString::Printf(TEXT("  (+%d more in Advanced)"), References.Num() - DisplayCount);
		}
		return Result;
	}

	TSharedRef<SWidget> MakeSummaryBadge(const TAttribute<FText>& Text, const FLinearColor& BackgroundColor, const FText& ToolTip)
	{
		return SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Header"))
			.BorderBackgroundColor(BackgroundColor)
			.Padding(FMargin(7.0f, 2.0f))
			.ToolTipText(ToolTip)
			[
				SNew(STextBlock)
				.Text(Text)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
			];
	}

	class SGCViewerRow final : public SMultiColumnTableRow<TSharedPtr<FGCViewerObjectInfo>>
	{
	public:
		SLATE_BEGIN_ARGS(SGCViewerRow) {}
			SLATE_ARGUMENT(TSharedPtr<FGCViewerObjectInfo>, Item)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
		{
			Item = InArgs._Item;
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments().Padding(FMargin(4.0f, 2.0f)), OwnerTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
		{
			if (Column == "State")
			{
				const TCHAR* Label = Item->State == EGCViewerObjectState::Added ? TEXT("Added")
					: (Item->State == EGCViewerObjectState::Removed ? TEXT("Removed") : TEXT("Existing"));
				const FLinearColor StateColor = Item->State == EGCViewerObjectState::Added
					? FLinearColor(0.4f, 0.85f, 0.5f)
					: (Item->State == EGCViewerObjectState::Removed ? FLinearColor(1.0f, 0.4f, 0.4f) : FLinearColor(0.65f, 0.65f, 0.65f));
				return SNew(STextBlock).Text(FText::FromString(Label)).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9)).ColorAndOpacity(StateColor);
			}
			if (Column == "Name") return SNew(STextBlock).Text(FText::FromString(Item->Name)).ToolTipText(FText::FromString(Item->Path))
				.Font(FCoreStyle::GetDefaultFontStyle("BoldItalic", 9));
			if (Column == "Class") return SNew(STextBlock).Text(FText::FromString(Item->ClassName))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground());
			if (Column == "ReferenceStatus")
			{
				return SNew(STextBlock).Text_Lambda([this]
				{
					return FText::FromString(Item->BatchReferenceStatus.IsSet()
						? FGCViewerReferenceService::GetBatchStatusLabel(Item->BatchReferenceStatus.GetValue())
						: (Item->State == EGCViewerObjectState::Added ? TEXT("Not Analyzed") : TEXT("—")));
				});
			}
			if (Column == "Retainers")
			{
				return SNew(STextBlock)
					.Text_Lambda([this]
					{
						if (Item->BatchRetainerCount == INDEX_NONE) return FText::FromString(TEXT("—"));
						return FText::FromString(Item->bBatchReferenceTruncated
							? FString::Printf(TEXT("≥%d"), Item->BatchRetainerCount)
							: FString::Printf(TEXT("%d"), Item->BatchRetainerCount));
					})
					.ToolTipText_Lambda([this]
					{
						return Item->BatchRetainerCount >= 2
							? LOCTEXT("MultiRetainerTip", "서로 다른 직접 보유 경로가 여러 개입니다. 참조 하나만 해제하면 다른 경로 때문에 계속 살아 있을 수 있습니다.")
							: FText::GetEmpty();
					});
			}
			if (Column == "DirectRetainer")
			{
				return SNew(STextBlock)
					.Text_Lambda([this] { return FText::FromString(Item->BatchDirectRetainerObject.IsEmpty() ? TEXT("—") : Item->BatchDirectRetainerObject); })
					.Font(FCoreStyle::GetDefaultFontStyle("BoldItalic", 9))
					.ToolTipText_Lambda([this] { return FText::FromString(Item->BatchChainSummary); });
			}
			if (Column == "Reference")
			{
				return SNew(STextBlock).Text_Lambda([this] { return FText::FromString(Item->BatchReferenceSignature.IsEmpty() ? TEXT("—") : Item->BatchReferenceSignature); })
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
					.ColorAndOpacity(FLinearColor(0.45f, 0.75f, 1.0f));
			}
			if (Column == "RootObject")
			{
				return SNew(STextBlock)
					.Text_Lambda([this] { return FText::FromString(Item->BatchRootObject.IsEmpty() ? TEXT("—") : Item->BatchRootObject); })
					.ToolTipText_Lambda([this] { return FText::FromString(Item->BatchChainSummary); });
			}
			if (Column == "Size") return SNew(STextBlock).Text(FText::AsMemory(Item->Size));
			return SNew(STextBlock).Text(FText::FromString(Item->Path)).ToolTipText(FText::FromString(Item->Path));
		}

	private:
		TSharedPtr<FGCViewerObjectInfo> Item;
	};

	class SGCViewerGroupRow final : public SMultiColumnTableRow<TSharedPtr<FGCViewerRetainerGroup>>
	{
	public:
		SLATE_BEGIN_ARGS(SGCViewerGroupRow) {}
			SLATE_ARGUMENT(TSharedPtr<FGCViewerRetainerGroup>, Item)
		SLATE_END_ARGS()
		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
		{
			Item = InArgs._Item;
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments().Padding(2.0f), OwnerTable);
		}
		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
		{
			const bool bSlateSelfWrapper = Item->Key.ReferenceSignature == TEXT("Slate Wrapper (Self)");
			if (Column == "Targets") return SNew(STextBlock).Text(FText::AsNumber(Item->UniqueTargetCount)).Justification(ETextJustify::Center)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9));
			if (Column == "Retainer")
			{
				FString RetainerLabel;
				FString IgnoredReference;
				Item->DisplayName.Split(TEXT(" :: "), &RetainerLabel, &IgnoredReference);
				if (RetainerLabel.IsEmpty()) RetainerLabel = Item->DisplayName;
				return SNew(STextBlock).Text(FText::FromString(RetainerLabel)).ToolTipText(bSlateSelfWrapper
					? LOCTEXT("SlateSelfGroupTip", "Slate still owns the target's SObjectWidget wrapper. This is lower-actionability evidence and does not identify a gameplay property to clear.")
					: FText::FromString(Item->Key.RetainerClassPath))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.ColorAndOpacity(bSlateSelfWrapper ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground());
			}
			if (Column == "Reference") return SNew(STextBlock).Text(FText::FromString(Item->Key.ReferenceSignature))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9)).ColorAndOpacity(bSlateSelfWrapper
					? FSlateColor::UseSubduedForeground() : FSlateColor(FLinearColor(0.45f, 0.75f, 1.0f)));
			if (Column == "Instances") return SNew(STextBlock).Text(FText::AsNumber(Item->RetainerInstanceCount)).Justification(ETextJustify::Center);
			if (Column == "Roots") return SNew(STextBlock).Text(FText::AsNumber(Item->RootCount)).Justification(ETextJustify::Center);
			return SNew(STextBlock).Text(FText::AsNumber(Item->ChainCount)).Justification(ETextJustify::Center);
		}
	private:
		TSharedPtr<FGCViewerRetainerGroup> Item;
	};

	class SGCViewerMembershipRow final : public SMultiColumnTableRow<TSharedPtr<FGCViewerRetainerMembership>>
	{
	public:
		SLATE_BEGIN_ARGS(SGCViewerMembershipRow) {}
			SLATE_ARGUMENT(TSharedPtr<FGCViewerRetainerMembership>, Item)
		SLATE_END_ARGS()
		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
		{
			Item = InArgs._Item;
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments().Padding(2.0f), OwnerTable);
		}
		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
		{
			if (Column == "Name") return SNew(STextBlock).Text(FText::FromString(Item->TargetName)).ToolTipText(FText::FromString(Item->TargetPath))
				.Font(FCoreStyle::GetDefaultFontStyle("BoldItalic", 9));
			if (Column == "Class") return SNew(STextBlock).Text(FText::FromString(Item->TargetClassName))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground());
			if (Column == "Outer") return SNew(STextBlock).Text(FText::FromString(GetImmediateOuterLabel(Item->TargetPath)))
				.ToolTipText(FText::FromString(Item->TargetPath)).ColorAndOpacity(FSlateColor::UseSubduedForeground());
			if (Column == "RetainerInstance") return SNew(STextBlock).Text(FText::FromString(Item->RetainerObjectName))
				.ToolTipText(FText::FromString(Item->RetainerObjectPath)).Font(FCoreStyle::GetDefaultFontStyle("BoldItalic", 9));
			if (Column == "Reference") return SNew(STextBlock).Text(FText::FromString(Item->NormalizedReferenceSignature))
				.ToolTipText(FText::FromString(Item->ReferencePropertyName)).Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
				.ColorAndOpacity(FLinearColor(0.45f, 0.75f, 1.0f));
			if (Column == "Root") return SNew(STextBlock).Text(FText::FromString(Item->RootObjectName))
				.ToolTipText(FText::FromString(Item->RootObjectPath)).ColorAndOpacity(FSlateColor::UseSubduedForeground());
			if (Column == "Length") return SNew(STextBlock).Text(FText::AsNumber(Item->ChainLength)).Justification(ETextJustify::Center);
			return SNew(STextBlock).Text(Item->bPrimaryChain ? LOCTEXT("PrimaryYes", "Primary") : FText::FromString(TEXT("—")))
				.Justification(ETextJustify::Center)
				.Font(Item->bPrimaryChain ? FCoreStyle::GetDefaultFontStyle("Bold", 9) : FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(Item->bPrimaryChain ? FSlateColor(FLinearColor(0.4f, 0.85f, 0.5f)) : FSlateColor::UseSubduedForeground());
		}
	private:
		TSharedPtr<FGCViewerRetainerMembership> Item;
	};
}

void SGCViewer::Construct(const FArguments& InArgs)
{
	// PIE 종료 시 자동 비교/배치 분석을 중단하기 위해 Editor 수명 Delegate에 약하게 연결한다.
	BeginPIEHandle = FEditorDelegates::BeginPIE.AddSP(this, &SGCViewer::OnPIESessionChanged);
	EndPIEHandle = FEditorDelegates::EndPIE.AddSP(this, &SGCViewer::OnPIESessionChanged);
	CommandList = MakeShared<FUICommandList>();
	CommandList->MapAction(
		FGCViewerCommands::Get().CaptureBaseline,
		FExecuteAction::CreateSP(this, &SGCViewer::ExecuteCaptureBaselineCommand),
		FCanExecuteAction::CreateSP(this, &SGCViewer::CanCaptureBaseline));
	CommandList->MapAction(
		FGCViewerCommands::Get().Compare,
		FExecuteAction::CreateSP(this, &SGCViewer::ExecuteCompareCommand),
		FCanExecuteAction::CreateSP(this, &SGCViewer::CanCompareSnapshot));

	ChildSlot
	[
		SNew(SBorder).BorderImage(FAppStyle::GetBrush("Brushes.Panel")).Padding(10.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Text(LOCTEXT("Title", "GCViewer — UObject Survivor Analysis"))
					.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f, 0.0f, 8.0f)
			[
			SNew(STextBlock).Text(LOCTEXT("Description", "PIE World의 UObject만 수집합니다. 공용 GC 옵션을 적용한 Capture Baseline과 Compare로 Added 객체를 찾고, 분석하면 어떤 객체와 필드가 붙잡고 있는지 바로 표시합니다. Widget Blueprint Designer와 Editor Preview 객체는 제외됩니다."))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground()).AutoWrapText(true)
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[SNew(STextBlock).Text(LOCTEXT("ClassFilter", "Class"))]
				+ SHorizontalBox::Slot().FillWidth(0.3f).Padding(0, 0, 10, 0)
				[
					SAssignNew(ClassFilterTextBox, SEditableTextBox).Text(FText::FromString(TEXT("UserWidget")))
						.IsEnabled_Lambda([this] { return !Model.bHasBaseline && IsBatchIdle(); })
						.OnTextChanged_Lambda([this](const FText&) { BeginComparisonChange(); InvalidateReferenceResult(); })
				]
				+ SHorizontalBox::Slot().FillWidth(0.45f).Padding(0, 0, 10, 0)
				[
					SAssignNew(SearchBox, SSearchBox).HintText(LOCTEXT("SearchHint", "Search name, path, class, or outer"))
						.OnTextChanged_Lambda([this](const FText& Text) { SearchText = Text.ToString(); RefreshFilteredRows(); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SCheckBox).IsChecked_Lambda([this] { return bChangesOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bChangesOnly = State == ECheckBoxState::Checked; RefreshFilteredRows(); })
						[SNew(STextBlock).Text(LOCTEXT("ChangesOnly", "Changes only"))]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 7, 0, 3)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
				[
					SNew(SCheckBox)
						.IsChecked_Lambda([this] { return bCollectGarbageBeforeSnapshot ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.IsEnabled_Lambda([this] { return IsBatchIdle(); })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bCollectGarbageBeforeSnapshot = State == ECheckBoxState::Checked; })
						.ToolTipText(LOCTEXT("SnapshotGCTip", "Run one full GC before a manual Capture Baseline or Compare. Auto GC + Compare always runs GC independently of this option."))
						[SNew(STextBlock).Text(LOCTEXT("SnapshotGC", "Run GC before Manual Capture / Compare"))]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("Capture", "1. Capture Baseline")).ToolTipText(LOCTEXT("CaptureTip", "Capture the PIE baseline (Ctrl+1). The shared GC option is applied first when enabled.")).IsEnabled_Lambda([this] { return CanCaptureBaseline(); }).OnClicked(this, &SGCViewer::CaptureBaseline)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("Compare", "2. Compare")).ToolTipText(LOCTEXT("CompareTip", "Compare the current PIE state with the baseline (Ctrl+2). The shared GC option is applied first when enabled.")).IsEnabled_Lambda([this] { return CanCompareSnapshot(); }).OnClicked(this, &SGCViewer::CompareSnapshot)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("FindChains", "Analyze Selected Paths")).IsEnabled_Lambda([this] { return CanSearchSelectedObject(); }).OnClicked(this, &SGCViewer::FindReferenceChains)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("Refs", "Reference Log")).IsEnabled_Lambda([this] { return CanSearchSelectedObject(); }).OnClicked(this, &SGCViewer::LogReferences)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("Export", "Comparison CSV")).ToolTipText(LOCTEXT("ExportTip", "Export the current comparison rows. This is not a raw snapshot export.")).IsEnabled_Lambda([this] { return Model.AllRows.Num() > 0 && IsBatchIdle(); }).OnClicked(this, &SGCViewer::ExportCsv)]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(LOCTEXT("Clear", "Clear Session")).IsEnabled_Lambda([this] { return IsBatchIdle(); }).OnClicked(this, &SGCViewer::ClearSnapshot)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 3)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
				[
					SNew(SCheckBox)
						.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
						.IsChecked_Lambda([this] { return bAutoGCCompareEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.IsEnabled_Lambda([this] { return bAutoGCCompareEnabled || CanEnableAutoGCCompare(); })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { SetAutoGCCompareEnabled(State == ECheckBoxState::Checked); })
						.ToolTipText(LOCTEXT("AutoGCCompareTip", "Periodically runs GC, captures the current PIE objects, and compares them with the fixed baseline. Reference analysis is never started automatically."))
						[
							SNew(SBox).MinDesiredWidth(190.0f).HeightOverride(22.0f)
							[
								SNew(SOverlay)
								+ SOverlay::Slot()
								[
									SNew(SProgressBar)
									.Percent(this, &SGCViewer::GetAutoGCCompareProgress)
									.FillColorAndOpacity(this, &SGCViewer::GetAutoGCCompareProgressColor)
									.BorderPadding(FVector2D::ZeroVector)
								]
								+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
								[
									SNew(STextBlock).Text(this, &SGCViewer::GetAutoGCCompareToggleText)
									.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
									.ShadowOffset(FVector2D(1.0f, 1.0f))
								]
							]
						]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
				[
					SNew(STextBlock).Text(LOCTEXT("AutoEvery", "Every"))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
				[
					SNew(SNumericEntryBox<float>)
						.Value_Lambda([this] { return TOptional<float>(AutoGCCompareIntervalSeconds); })
						.MinValue(FGCViewerAutoComparePolicy::MinimumIntervalSeconds)
						.MaxValue(FGCViewerAutoComparePolicy::MaximumIntervalSeconds)
						.MinSliderValue(FGCViewerAutoComparePolicy::MinimumIntervalSeconds).MaxSliderValue(60.0f)
						.AllowSpin(true).MinDesiredValueWidth(55.0f)
						.IsEnabled_Lambda([this] { return !bAutoGCCompareExecuting; })
						.OnValueChanged_Lambda([this](float Value)
						{
							AutoGCCompareIntervalSeconds = FGCViewerAutoComparePolicy::ClampInterval(Value);
							if (bAutoGCCompareEnabled) ResetAutoGCCompareCountdown();
						})
						.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type)
						{
							AutoGCCompareIntervalSeconds = FGCViewerAutoComparePolicy::ClampInterval(Value);
							if (bAutoGCCompareEnabled) ResetAutoGCCompareCountdown();
						})
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)
				[
					SNew(STextBlock).Text(LOCTEXT("AutoSeconds", "sec"))
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(this, &SGCViewer::GetAutoGCCompareStatusText)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 6)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("AnalyzeAdded", "Analyze Added")).IsEnabled_Lambda([this] { return IsBatchIdle() && Model.AddedCount > 0; }).OnClicked(this, &SGCViewer::AnalyzeAddedReferences)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("AnalyzeSelected", "Analyze Selected")).IsEnabled_Lambda([this] { return IsBatchIdle() && ListView.IsValid() && ListView->GetNumItemsSelected() > 0; }).OnClicked(this, &SGCViewer::AnalyzeSelectedRows)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("CancelAnalysis", "Cancel Analysis")).IsEnabled_Lambda([this] { return BatchAnalyzer.IsRunning(); }).OnClicked(this, &SGCViewer::CancelAnalysis)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("ClearAnalysis", "Clear Analysis")).IsEnabled_Lambda([this] { return IsBatchIdle() && BatchAnalyzer.GetSession().SessionId.IsValid(); }).OnClicked(this, &SGCViewer::ClearReferenceAnalysis)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("CopyBatch", "Copy Summary")).IsEnabled_Lambda([this] { return BatchAnalyzer.GetSession().SessionId.IsValid(); }).OnClicked(this, &SGCViewer::CopyBatchSummary)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[SNew(SButton).Text(LOCTEXT("CopyGroup", "Copy Group")).IsEnabled_Lambda([this] { return SelectedGroup.IsValid(); }).OnClicked(this, &SGCViewer::CopySelectedGroup)]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(LOCTEXT("ExportReference", "Reference CSV")).IsEnabled_Lambda([this] { return IsBatchIdle() && BatchAnalyzer.GetSession().SessionId.IsValid(); }).OnClicked(this, &SGCViewer::ExportReferenceAnalysisCsv)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
				[
					MakeSummaryBadge(TAttribute<FText>::CreateLambda([this] { return FText::Format(LOCTEXT("BaselineBadge", "Baseline {0}"), Model.BaselineObjects.Num()); }),
						FLinearColor(0.18f, 0.32f, 0.52f, 0.85f), LOCTEXT("BaselineBadgeTip", "Number of PIE objects stored in the fixed baseline."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
				[
					MakeSummaryBadge(TAttribute<FText>::CreateLambda([this] { return FText::Format(LOCTEXT("CurrentBadge", "Current {0}"), Model.AddedCount + Model.ExistingCount); }),
						FLinearColor(0.10f, 0.43f, 0.62f, 0.85f), LOCTEXT("CurrentBadgeTip", "Number of matching PIE objects found by the latest comparison."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
				[
					MakeSummaryBadge(TAttribute<FText>::CreateLambda([this] { return FText::Format(LOCTEXT("AddedBadge", "Added +{0}"), Model.AddedCount); }),
						FLinearColor(0.63f, 0.39f, 0.07f, 0.90f), LOCTEXT("AddedBadgeTip", "Objects absent from the baseline but present now. Added alone does not confirm a leak."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
				[
					MakeSummaryBadge(TAttribute<FText>::CreateLambda([this] { return FText::Format(LOCTEXT("RemovedBadge", "Removed -{0}"), Model.RemovedCount); }),
						FLinearColor(0.48f, 0.18f, 0.20f, 0.82f), LOCTEXT("RemovedBadgeTip", "Baseline objects that are no longer present."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
				[
					MakeSummaryBadge(TAttribute<FText>::CreateLambda([this] { return FText::Format(LOCTEXT("ExistingBadge", "Existing {0}"), Model.ExistingCount); }),
						FLinearColor(0.27f, 0.28f, 0.31f, 0.88f), LOCTEXT("ExistingBadgeTip", "Objects found in both the baseline and the latest comparison."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
				[
					MakeSummaryBadge(TAttribute<FText>::CreateLambda([this] { return FText::Format(LOCTEXT("ShowingBadge", "Showing {0}"), FilteredRows.Num()); }),
						FLinearColor(0.20f, 0.39f, 0.62f, 0.88f), LOCTEXT("ShowingBadgeTip", "Rows currently visible after Changes only and search filters."))
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox)
					.Visibility(this, &SGCViewer::GetComparisonModeBadgeVisibility)
					[
						MakeSummaryBadge(TAttribute<FText>::CreateSP(this, &SGCViewer::GetComparisonModeBadgeText),
							FLinearColor(0.30f, 0.25f, 0.55f, 0.88f), LOCTEXT("ComparisonModeBadgeTip", "Shows whether the latest comparison ran after GC and whether it was automatic."))
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 0, 0, 6)
			[
				SNew(STextBlock).Text(this, &SGCViewer::GetSummaryText)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SSplitter)
				+ SSplitter::Slot().Value(0.53f)
				[
					SNew(SBorder).BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
					[
						SAssignNew(ListView, SListView<FRowPtr>).ListItemsSource(&FilteredRows).SelectionMode(ESelectionMode::Multi)
							.OnGenerateRow(this, &SGCViewer::GenerateRow).OnSelectionChanged(this, &SGCViewer::OnSelectionChanged)
							.OnMouseButtonDoubleClick(this, &SGCViewer::OnRowDoubleClicked)
							.HeaderRow(SNew(SHeaderRow)
								+ SHeaderRow::Column("State").DefaultLabel(LOCTEXT("StateColumn", "State")).FixedWidth(58).SortMode(this, &SGCViewer::GetObjectSortMode, FName("State")).OnSort(this, &SGCViewer::OnObjectSort)
								+ SHeaderRow::Column("Name").DefaultLabel(LOCTEXT("NameColumn", "Object")).FillWidth(0.2f).SortMode(this, &SGCViewer::GetObjectSortMode, FName("Name")).OnSort(this, &SGCViewer::OnObjectSort)
								+ SHeaderRow::Column("Class").DefaultLabel(LOCTEXT("ClassColumn", "Class")).FillWidth(0.15f).SortMode(this, &SGCViewer::GetObjectSortMode, FName("Class")).OnSort(this, &SGCViewer::OnObjectSort)
								+ SHeaderRow::Column("ReferenceStatus").DefaultLabel(LOCTEXT("ReferenceStatusColumn", "Analysis")).FixedWidth(82).SortMode(this, &SGCViewer::GetObjectSortMode, FName("ReferenceStatus")).OnSort(this, &SGCViewer::OnObjectSort)
								+ SHeaderRow::Column("Retainers").DefaultLabel(LOCTEXT("RetainerCountColumn", "Causes")).FixedWidth(50).SortMode(this, &SGCViewer::GetObjectSortMode, FName("Retainers")).OnSort(this, &SGCViewer::OnObjectSort)
								+ SHeaderRow::Column("DirectRetainer").DefaultLabel(LOCTEXT("DirectRetainerColumn", "Direct Retainer")).FillWidth(0.28f).SortMode(this, &SGCViewer::GetObjectSortMode, FName("DirectRetainer")).OnSort(this, &SGCViewer::OnObjectSort)
								+ SHeaderRow::Column("Reference").DefaultLabel(LOCTEXT("ReferenceColumn", "Reference")).FillWidth(0.2f).SortMode(this, &SGCViewer::GetObjectSortMode, FName("Reference")).OnSort(this, &SGCViewer::OnObjectSort)
								+ SHeaderRow::Column("Size").DefaultLabel(LOCTEXT("SizeColumn", "Size")).FixedWidth(66).SortMode(this, &SGCViewer::GetObjectSortMode, FName("Size")).OnSort(this, &SGCViewer::OnObjectSort))
					]
				]
				+ SSplitter::Slot().Value(0.47f)
				[
					SNew(SBorder).BorderImage(FAppStyle::GetBrush("Brushes.Header")).Padding(7)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)[SNew(STextBlock).Text(this, &SGCViewer::GetBatchSummaryText).AutoWrapText(true)]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
						[
							SNew(STextBlock).Text(LOCTEXT("BatchGuide", "Select an object on the left to see its observed survival causes. Select a cause to see every affected object."))
								.ColorAndOpacity(FLinearColor(0.4f, 0.8f, 1.0f)).AutoWrapText(true)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
						[
							SNew(STextBlock).Text(this, &SGCViewer::GetCauseModeHint)
								.ColorAndOpacity(FSlateColor::UseSubduedForeground()).AutoWrapText(true)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 2)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.0f)
							[
								SNew(STextBlock).Text(this, &SGCViewer::GetCauseGroupTitle)
									.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(SCheckBox)
									.IsChecked_Lambda([this] { return bShowAllBatchCauses ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
									.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
									{
										bShowAllBatchCauses = State == ECheckBoxState::Checked;
										const int32 ChainIndex = SelectedMembership.IsValid() ? SelectedMembership->ChainIndex : INDEX_NONE;
										RebuildVisibleGroupRows();
										if (Model.SelectedRow.IsValid()) SelectTargetAcrossViews(Model.SelectedRow->Key, ChainIndex, false, false);
									})
									.ToolTipText(LOCTEXT("AllBatchCausesTip", "Show cause groups from every analyzed object. When off, only causes observed for the selected object are shown."))
									[SNew(STextBlock).Text(LOCTEXT("AllBatchCauses", "Show all batch causes"))]
							]
						]
						+ SVerticalBox::Slot().FillHeight(0.27f)
						[
							SAssignNew(GroupListView, SListView<FGroupPtr>).ListItemsSource(&GroupRows).SelectionMode(ESelectionMode::Single)
								.OnGenerateRow(this, &SGCViewer::GenerateGroupRow).OnSelectionChanged(this, &SGCViewer::OnGroupSelectionChanged)
								.HeaderRow(SNew(SHeaderRow)
									+ SHeaderRow::Column("Targets").DefaultLabel(LOCTEXT("GroupTargets", "Objects")).FixedWidth(55).SortMode(this, &SGCViewer::GetGroupSortMode, FName("Targets")).OnSort(this, &SGCViewer::OnGroupSort)
									+ SHeaderRow::Column("Retainer").DefaultLabel(LOCTEXT("GroupRetainer", "Holder Type")).FillWidth(0.5f).SortMode(this, &SGCViewer::GetGroupSortMode, FName("Retainer")).OnSort(this, &SGCViewer::OnGroupSort)
									+ SHeaderRow::Column("Reference").DefaultLabel(LOCTEXT("GroupReference", "Strong Reference")).FillWidth(0.5f).SortMode(this, &SGCViewer::GetGroupSortMode, FName("Reference")).OnSort(this, &SGCViewer::OnGroupSort)
									+ SHeaderRow::Column("Instances").DefaultLabel(LOCTEXT("GroupInstances", "Holders")).FixedWidth(55).SortMode(this, &SGCViewer::GetGroupSortMode, FName("Instances")).OnSort(this, &SGCViewer::OnGroupSort)
									+ SHeaderRow::Column("Roots").DefaultLabel(LOCTEXT("GroupRoots", "Roots")).FixedWidth(42).SortMode(this, &SGCViewer::GetGroupSortMode, FName("Roots")).OnSort(this, &SGCViewer::OnGroupSort)
									+ SHeaderRow::Column("Chains").DefaultLabel(LOCTEXT("GroupChains", "Chains")).FixedWidth(45).SortMode(this, &SGCViewer::GetGroupSortMode, FName("Chains")).OnSort(this, &SGCViewer::OnGroupSort))
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 2)
						[
							SNew(STextBlock).Text(LOCTEXT("TargetSection", "2. Objects Affected by Selected Cause"))
								.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
						]
						+ SVerticalBox::Slot().FillHeight(0.23f).Padding(0, 0, 0, 5)
						[
							SAssignNew(MembershipListView, SListView<FMembershipPtr>).ListItemsSource(&MembershipRows).SelectionMode(ESelectionMode::Single)
								.OnGenerateRow(this, &SGCViewer::GenerateMembershipRow).OnSelectionChanged(this, &SGCViewer::OnMembershipSelectionChanged)
								.OnMouseButtonDoubleClick(this, &SGCViewer::OnMembershipDoubleClicked)
								.HeaderRow(SNew(SHeaderRow)
									+ SHeaderRow::Column("Name").DefaultLabel(LOCTEXT("MemberName", "Object")).FillWidth(0.24f).SortMode(this, &SGCViewer::GetMembershipSortMode, FName("Name")).OnSort(this, &SGCViewer::OnMembershipSort)
									+ SHeaderRow::Column("Class").DefaultLabel(LOCTEXT("MemberClass", "Class")).FillWidth(0.18f).SortMode(this, &SGCViewer::GetMembershipSortMode, FName("Class")).OnSort(this, &SGCViewer::OnMembershipSort)
									+ SHeaderRow::Column("Outer").DefaultLabel(LOCTEXT("MemberOuter", "Owner / Outer")).FillWidth(0.2f).SortMode(this, &SGCViewer::GetMembershipSortMode, FName("Outer")).OnSort(this, &SGCViewer::OnMembershipSort)
									+ SHeaderRow::Column("RetainerInstance").DefaultLabel(LOCTEXT("MemberRetainer", "Direct Holder")).FillWidth(0.22f).SortMode(this, &SGCViewer::GetMembershipSortMode, FName("RetainerInstance")).OnSort(this, &SGCViewer::OnMembershipSort)
									+ SHeaderRow::Column("Reference").DefaultLabel(LOCTEXT("MemberReference", "Strong Reference")).FillWidth(0.22f).SortMode(this, &SGCViewer::GetMembershipSortMode, FName("Reference")).OnSort(this, &SGCViewer::OnMembershipSort))
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 2)
						[
							SNew(STextBlock).Text(LOCTEXT("CauseSection", "3. Why the Selected Object Is Alive"))
								.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1)
							[
								SNew(SVerticalBox)
								+ SVerticalBox::Slot().AutoHeight()
								[
									SNew(STextBlock).Text(this, &SGCViewer::GetActionableBoundaryText).AutoWrapText(true)
										.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
										.ColorAndOpacity(FLinearColor(0.42f, 0.82f, 1.0f))
								]
								+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
								[
									SNew(STextBlock).Text(this, &SGCViewer::GetDetailText).AutoWrapText(true)
								]
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(4, 0, 0, 0)
							[
								SNew(SButton).Text(LOCTEXT("OpenCauseBlueprint", "Open Project Holder BP"))
									.ToolTipText(LOCTEXT("OpenCauseBlueprintTip", "Open the project Blueprint that owns the highlighted retention boundary."))
									.IsEnabled_Lambda([this] { return CanOpenActionableBoundaryBlueprint(); })
									.OnClicked(this, &SGCViewer::OpenActionableBoundaryBlueprint)
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(4, 0, 0, 0)
							[
								SNew(SButton).Text(LOCTEXT("OpenTargetBlueprint", "Open Target BP"))
									.ToolTipText(LOCTEXT("OpenTargetBlueprintTip", "Open the Blueprint that created the selected target object."))
									.IsEnabled_Lambda([this] { return CanOpenSelectedBlueprint(); })
									.OnClicked(this, &SGCViewer::OpenSelectedBlueprint)
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(4, 0, 0, 0)[SNew(SButton).Text(LOCTEXT("CopySelected", "Copy Chain")).IsEnabled_Lambda([this] { return SelectedReferenceTreeItem.IsValid() && SelectedReferenceTreeItem->ChainIndex != INDEX_NONE; }).OnClicked(this, &SGCViewer::CopySelectedChain)]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(4, 0, 0, 0)[SNew(SButton).Text(LOCTEXT("CopyAll", "Copy All Chains")).IsEnabled_Lambda([this] { return Model.ReferenceResult.bSucceeded && Model.ReferenceResult.DisplayedChainCount > 0; }).OnClicked(this, &SGCViewer::CopyAllChains)]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
						[
							SNew(SCheckBox)
								.IsChecked_Lambda([this] { return bShowAdvancedPaths ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
								.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bShowAdvancedPaths = State == ECheckBoxState::Checked; })
								.ToolTipText(LOCTEXT("AdvancedPathsTip", "Show the complete GC Root to Target evidence. Use Direct Holder and Strong Reference first; open this only when you need the full proof path."))
								[SNew(STextBlock).Text(LOCTEXT("AdvancedPaths", "Show Full Root Paths (Advanced)"))]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
							[SNew(STextBlock).Text(this, &SGCViewer::GetReferenceSummaryText).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
								.Visibility_Lambda([this] { return bShowAdvancedPaths ? EVisibility::Visible : EVisibility::Collapsed; })]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 2)
						[
							SNew(STextBlock).Text(LOCTEXT("PathSection", "4. Full GC Root → Target Evidence"))
								.Visibility_Lambda([this] { return bShowAdvancedPaths ? EVisibility::Visible : EVisibility::Collapsed; })
								.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
						]
						+ SVerticalBox::Slot().FillHeight(0.5f)
						[
							SAssignNew(ReferenceTreeView, STreeView<FTreeItemPtr>).TreeItemsSource(&ReferenceTreeRoots)
								.Visibility_Lambda([this] { return bShowAdvancedPaths ? EVisibility::Visible : EVisibility::Collapsed; })
								.OnGenerateRow(this, &SGCViewer::GenerateReferenceTreeRow).OnGetChildren(this, &SGCViewer::GetReferenceTreeChildren)
								.OnSelectionChanged(this, &SGCViewer::OnReferenceTreeSelectionChanged)
								.OnMouseButtonDoubleClick(this, &SGCViewer::OnReferenceTreeDoubleClicked)
						]
					]
				]
			]
		]
	];
}

SGCViewer::~SGCViewer()
{
	SetAutoGCCompareEnabled(false);
	BatchAnalyzer.RequestCancel();
	FEditorDelegates::BeginPIE.Remove(BeginPIEHandle);
	FEditorDelegates::EndPIE.Remove(EndPIEHandle);
}

FReply SGCViewer::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (CommandList.IsValid() && CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

bool SGCViewer::CanCaptureBaseline() const
{
	return IsBatchIdle() && !bAutoGCCompareExecuting;
}

bool SGCViewer::CanCompareSnapshot() const
{
	return Model.bHasBaseline && IsBatchIdle() && !bAutoGCCompareExecuting;
}

bool SGCViewer::CanEnableAutoGCCompare() const
{
	return Model.bHasBaseline && SnapshotService.HasActivePIEWorld() && IsBatchIdle()
		&& !bReferenceSearchInProgress && !bAutoGCCompareExecuting;
}

void SGCViewer::ExecuteCaptureBaselineCommand()
{
	CaptureBaseline();
}

void SGCViewer::ExecuteCompareCommand()
{
	CompareSnapshot();
}

void SGCViewer::BeginComparisonChange()
{
	// 비교 세대가 바뀌면 이전 배치 원인과 선택 상태를 현재 결과처럼 보여주지 않는다.
	if (!BatchAnalyzer.IsRunning())
	{
		BatchAnalyzer.Clear();
		Model.ResetBatchDisplay();
		GroupRows.Reset();
		MembershipRows.Reset();
		SelectedGroup.Reset();
		SelectedMembership.Reset();
		++Model.ComparisonGeneration;
	}
}

FReply SGCViewer::CaptureBaseline()
{
	if (bAutoGCCompareEnabled)
	{
		SetAutoGCCompareEnabled(false, TEXT("Auto GC + Compare was turned off because the baseline is being replaced."));
	}
	if (!SnapshotService.HasActivePIEWorld())
	{
		StatusMessage = TEXT("PIE가 실행 중이 아닙니다. PIE를 시작한 뒤 기준 캡처를 눌러주세요.");
		return FReply::Handled();
	}
	FString Error;
	UClass* FilterClass = ResolveFilterClass(Error);
	if (!FilterClass) { StatusMessage = Error; return FReply::Handled(); }
	// 수동 캡처와 비교는 동일한 공용 GC 옵션을 사용해 기준 조건을 일관되게 유지한다.
	if (bCollectGarbageBeforeSnapshot)
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	}
	BeginComparisonChange();
	InvalidateReferenceResult();
	SnapshotService.CaptureObjects(FilterClass, Model.BaselineObjects);
	Model.bHasBaseline = true;
	bHasComparisonResult = false;
	bLastComparisonUsedGC = false;
	bLastComparisonWasAutomatic = false;
	LastAutoGCCompareTime = FDateTime();
	LastAutoGCCompareDurationSeconds = 0.0;
	LastAutoGCCompareAddedCount = 0;
	Model.AllRows.Reset();
	Model.SelectedRow.Reset();
	Model.AddedCount = Model.RemovedCount = Model.ExistingCount = 0;
	const TCHAR* CaptureMode = bCollectGarbageBeforeSnapshot ? TEXT("After GC") : TEXT("Without GC");
	StatusMessage = Model.BaselineObjects.IsEmpty()
		? FString::Printf(TEXT("%s: Baseline captured, but no matching PIE objects were found."), CaptureMode)
		: FString::Printf(TEXT("%s: captured %d PIE objects as the Baseline."), CaptureMode, Model.BaselineObjects.Num());
	RefreshFilteredRows();
	return FReply::Handled();
}

FReply SGCViewer::CompareSnapshot()
{
	RunComparison(bCollectGarbageBeforeSnapshot, false);
	return FReply::Handled();
}

bool SGCViewer::RunComparison(bool bRunGarbageCollection, bool bAutomatic)
{
	if (!Model.bHasBaseline)
	{
		StatusMessage = TEXT("Capture a baseline before comparing.");
		return false;
	}
	if (!SnapshotService.HasActivePIEWorld())
	{
		StatusMessage = TEXT("PIE가 실행 중이 아닙니다. 비교와 참조 분석은 PIE 객체만 대상으로 합니다.");
		return false;
	}
	const double StartTimeSeconds = FPlatformTime::Seconds();
	if (bRunGarbageCollection)
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	}
	// 자동 비교는 같은 객체가 계속 존재할 때만 좌측 선택을 복원해 관찰 흐름을 유지한다.
	const bool bHadSelectedObject = bAutomatic && Model.SelectedRow.IsValid();
	const FObjectKey SelectedObjectKey = bHadSelectedObject ? Model.SelectedRow->Key : FObjectKey();
	BeginComparisonChange();
	InvalidateReferenceResult();
	Model.SelectedRow.Reset();
	if (ListView.IsValid()) ListView->ClearSelection();
	TMap<FObjectKey, FGCViewerObjectInfo> CurrentObjects;
	FString Error;
	UClass* FilterClass = ResolveFilterClass(Error);
	if (!FilterClass) { StatusMessage = Error; return false; }
	SnapshotService.CaptureObjects(FilterClass, CurrentObjects);
	SnapshotService.Compare(Model.BaselineObjects, CurrentObjects, Model.AllRows, Model.AddedCount, Model.RemovedCount, Model.ExistingCount);
	bHasComparisonResult = true;
	bLastComparisonUsedGC = bRunGarbageCollection;
	bLastComparisonWasAutomatic = bAutomatic;
	StatusMessage = FString::Printf(TEXT("%s%s: compared %d current PIE objects with the baseline."),
		bAutomatic ? TEXT("Auto ") : TEXT(""), bRunGarbageCollection ? TEXT("After GC") : TEXT("Without GC"), CurrentObjects.Num());
	RefreshFilteredRows();
	if (bHadSelectedObject)
	{
		for (const FRowPtr& Row : Model.AllRows)
		{
			if (Row->Key != SelectedObjectKey) continue;
			Model.SelectedRow = Row;
			if (ListView.IsValid() && FilteredRows.Contains(Row))
			{
				TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
				ListView->SetSelection(Row, ESelectInfo::Direct);
				ListView->RequestScrollIntoView(Row);
			}
			break;
		}
	}

	const double DurationSeconds = FPlatformTime::Seconds() - StartTimeSeconds;
	if (bAutomatic)
	{
		LastAutoGCCompareTime = FDateTime::Now();
		LastAutoGCCompareDurationSeconds = DurationSeconds;
		LastAutoGCCompareAddedCount = Model.AddedCount;
	}
	else if (bAutoGCCompareEnabled)
	{
		ResetAutoGCCompareCountdown();
	}
	return true;
}

void SGCViewer::SetAutoGCCompareEnabled(bool bEnabled, const FString& DisabledReason)
{
	if (bEnabled)
	{
		if (bAutoGCCompareEnabled) return;
		if (!CanEnableAutoGCCompare())
		{
			StatusMessage = TEXT("Auto GC + Compare requires an active PIE session and a captured baseline.");
			return;
		}

		bAutoGCCompareEnabled = true;
		ResetAutoGCCompareCountdown();
		if (!AutoGCCompareTimerHandle.IsValid())
		{
			AutoGCCompareTimerHandle = RegisterActiveTimer(0.25f,
				FWidgetActiveTimerDelegate::CreateSP(this, &SGCViewer::HandleAutoGCCompareActiveTimer));
		}
		StatusMessage = FString::Printf(TEXT("Auto GC + Compare enabled: every %.1f seconds."), AutoGCCompareIntervalSeconds);
		return;
	}

	const bool bWasEnabled = bAutoGCCompareEnabled;
	bAutoGCCompareEnabled = false;
	bAutoGCCompareExecuting = false;
	AutoGCCompareNextRunTimeSeconds = 0.0;
	if (const TSharedPtr<FActiveTimerHandle> TimerHandle = AutoGCCompareTimerHandle.Pin())
	{
		UnRegisterActiveTimer(TimerHandle.ToSharedRef());
	}
	AutoGCCompareTimerHandle.Reset();
	if (!DisabledReason.IsEmpty())
	{
		StatusMessage = DisabledReason;
	}
	else if (bWasEnabled)
	{
		StatusMessage = TEXT("Auto GC + Compare disabled.");
	}
}

void SGCViewer::ResetAutoGCCompareCountdown()
{
	AutoGCCompareIntervalSeconds = FGCViewerAutoComparePolicy::ClampInterval(AutoGCCompareIntervalSeconds);
	AutoGCCompareNextRunTimeSeconds = FPlatformTime::Seconds() + AutoGCCompareIntervalSeconds;
}

EActiveTimerReturnType SGCViewer::HandleAutoGCCompareActiveTimer(double CurrentTime, float DeltaTime)
{
	if (!bAutoGCCompareEnabled)
	{
		AutoGCCompareTimerHandle.Reset();
		return EActiveTimerReturnType::Stop;
	}
	if (!Model.bHasBaseline || !SnapshotService.HasActivePIEWorld())
	{
		bAutoGCCompareEnabled = false;
		AutoGCCompareNextRunTimeSeconds = 0.0;
		AutoGCCompareTimerHandle.Reset();
		StatusMessage = TEXT("Auto GC + Compare stopped because PIE or the baseline is no longer available.");
		return EActiveTimerReturnType::Stop;
	}
	// 무거운 참조 검색과 GC 비교가 겹치지 않도록 다음 Active Timer 기회까지 미룬다.
	if (BatchAnalyzer.IsRunning() || bReferenceSearchInProgress || bAutoGCCompareExecuting)
	{
		return EActiveTimerReturnType::Continue;
	}

	const double NowSeconds = FPlatformTime::Seconds();
	if (NowSeconds < AutoGCCompareNextRunTimeSeconds)
	{
		return EActiveTimerReturnType::Continue;
	}

	{
		TGuardValue<bool> ExecutionGuard(bAutoGCCompareExecuting, true);
		if (!RunComparison(true, true))
		{
			bAutoGCCompareEnabled = false;
			AutoGCCompareNextRunTimeSeconds = 0.0;
			AutoGCCompareTimerHandle.Reset();
			return EActiveTimerReturnType::Stop;
		}
	}
	ResetAutoGCCompareCountdown();
	return EActiveTimerReturnType::Continue;
}

FReply SGCViewer::ClearSnapshot()
{
	if (bAutoGCCompareEnabled) SetAutoGCCompareEnabled(false);
	BatchAnalyzer.Clear();
	Model.Reset();
	LastAutoGCCompareTime = FDateTime();
	LastAutoGCCompareDurationSeconds = 0.0;
	LastAutoGCCompareAddedCount = 0;
	bHasComparisonResult = false;
	bLastComparisonUsedGC = false;
	bLastComparisonWasAutomatic = false;
	FilteredRows.Reset(); GroupRows.Reset(); MembershipRows.Reset(); ReferenceTreeRoots.Reset();
	SelectedGroup.Reset(); SelectedMembership.Reset(); SelectedReferenceTreeItem.Reset();
	StatusMessage = TEXT("스냅샷과 분석 결과를 초기화했습니다.");
	if (ListView.IsValid()) ListView->RequestListRefresh();
	if (GroupListView.IsValid()) GroupListView->RequestListRefresh();
	if (MembershipListView.IsValid()) MembershipListView->RequestListRefresh();
	if (ReferenceTreeView.IsValid()) ReferenceTreeView->RequestTreeRefresh();
	return FReply::Handled();
}

FReply SGCViewer::FindReferenceChains()
{
	if (!CanSearchSelectedObject()) { StatusMessage = TEXT("현재 살아 있는 Added 또는 Existing 객체를 먼저 선택하세요."); return FReply::Handled(); }
	if (bAutoGCCompareEnabled)
	{
		SetAutoGCCompareEnabled(false, TEXT("Auto GC + Compare was turned off to keep the manual reference result stable."));
	}
	bReferenceSearchInProgress = true;
	StatusMessage = TEXT("GC 루트 참조 경로를 검색하고 있습니다...");
	Model.ReferenceResult = ReferenceService.Search(Model.SelectedRow->Object.Get(), 5);
	bReferenceSearchInProgress = false;
	StatusMessage = Model.ReferenceResult.bSucceeded
		? FString::Printf(TEXT("참조 경로 검색 완료: %.3f ms"), Model.ReferenceResult.TotalDurationSeconds * 1000.0)
		: Model.ReferenceResult.ErrorMessage;
	RebuildReferenceTree();
	return FReply::Handled();
}

FReply SGCViewer::LogReferences()
{
	if (UObject* Object = Model.SelectedRow.IsValid() ? Model.SelectedRow->Object.Get() : nullptr)
	{
		const FString Command = FString::Printf(TEXT("OBJ REFS NAME=\"%s\""), *Object->GetPathName());
		GEngine->Exec(GEditor ? GEditor->GetEditorWorldContext().World() : nullptr, *Command);
		StatusMessage = FString::Printf(TEXT("Output Log에 참조 정보를 기록했습니다: %s"), *Object->GetPathName());
	}
	return FReply::Handled();
}

FReply SGCViewer::CopySelectedChain()
{
	if (SelectedReferenceTreeItem.IsValid() && SelectedReferenceTreeItem->ChainIndex != INDEX_NONE)
	{
		FPlatformApplicationMisc::ClipboardCopy(*ReferenceService.BuildChainText(Model.ReferenceResult, SelectedReferenceTreeItem->ChainIndex));
		StatusMessage = TEXT("선택한 참조 경로를 복사했습니다.");
	}
	return FReply::Handled();
}

FReply SGCViewer::CopyAllChains()
{
	FPlatformApplicationMisc::ClipboardCopy(*ReferenceService.BuildChainText(Model.ReferenceResult));
	StatusMessage = TEXT("표시된 전체 참조 경로를 복사했습니다.");
	return FReply::Handled();
}

FReply SGCViewer::ExportCsv()
{
	TArray<FString> Lines{TEXT("State,Name,Class,ObjectPath,OuterPath,MaxSizeBytes")};
	for (const FRowPtr& Row : Model.AllRows)
	{
		Lines.Add(FString::Printf(TEXT("%s,%s,%s,%s,%s,%lld"), *EscapeCsv(GetStateText(Row->State).ToString()),
			*EscapeCsv(Row->Name), *EscapeCsv(Row->ClassName), *EscapeCsv(Row->Path), *EscapeCsv(Row->OuterPath), Row->Size));
	}
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("GCViewer");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Filename = Directory / FString::Printf(TEXT("GCViewer_Comparison_%s.csv"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
	StatusMessage = FFileHelper::SaveStringArrayToFile(Lines, *Filename, FFileHelper::EEncodingOptions::ForceUTF8)
		? FString::Printf(TEXT("CSV 저장 완료: %s"), *Filename) : FString::Printf(TEXT("CSV 저장 실패: %s"), *Filename);
	return FReply::Handled();
}

FReply SGCViewer::AnalyzeAddedReferences()
{
	TArray<FGCViewerBatchReferenceTarget> Targets;
	for (int32 Index = 0; Index < Model.AllRows.Num(); ++Index)
	{
		const FRowPtr& Row = Model.AllRows[Index];
		if (Row->State == EGCViewerObjectState::Added && Row->Object.IsValid())
		{
			Targets.Add({Row->Key, Row->Object, Row->Name, Row->Path, Row->ClassName, Row->State, Index});
		}
	}
	StartBatchAnalysis(MoveTemp(Targets));
	return FReply::Handled();
}

FReply SGCViewer::AnalyzeSelectedRows()
{
	TArray<FGCViewerBatchReferenceTarget> Targets;
	const TArray<FRowPtr> SelectedRows = ListView.IsValid() ? ListView->GetSelectedItems() : TArray<FRowPtr>();
	for (const FRowPtr& Row : SelectedRows)
	{
		const int32 Index = Model.AllRows.IndexOfByKey(Row);
		if (Row.IsValid() && Row->State != EGCViewerObjectState::Removed && Row->Object.IsValid())
		{
			Targets.Add({Row->Key, Row->Object, Row->Name, Row->Path, Row->ClassName, Row->State, Index});
		}
	}
	StartBatchAnalysis(MoveTemp(Targets));
	return FReply::Handled();
}

void SGCViewer::StartBatchAnalysis(TArray<FGCViewerBatchReferenceTarget> Targets)
{
	if (Targets.IsEmpty()) { StatusMessage = TEXT("참조를 분석할 수 있는 Live 객체가 없습니다."); return; }
	if (bAutoGCCompareEnabled)
	{
		SetAutoGCCompareEnabled(false, TEXT("Auto GC + Compare was turned off to keep the batch reference result stable."));
	}
	// 자동 비교가 세대를 바꾸면 배치 결과가 즉시 만료되므로 분석 동안 자동 비교를 중지한다.
	Model.ResetBatchDisplay();
	InvalidateReferenceResult();
	BatchAnalyzer.Start(Targets, Model.ComparisonGeneration, FGCViewerBatchReferenceAnalyzer::DefaultMaxChainsPerTarget);
	for (const FGCViewerBatchReferenceTarget& Target : Targets)
	{
		if (Model.AllRows.IsValidIndex(Target.SourceRowIndex)) Model.AllRows[Target.SourceRowIndex]->BatchReferenceStatus = EGCViewerBatchTargetStatus::Pending;
	}
	StatusMessage = FString::Printf(TEXT("배치 참조 분석을 시작했습니다: 대상 %d개"), Targets.Num());
	RefreshBatchDisplay();
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SGCViewer::HandleBatchActiveTimer));
}

EActiveTimerReturnType SGCViewer::HandleBatchActiveTimer(double CurrentTime, float DeltaTime)
{
	// Analyzer가 Target 하나를 끝낼 때마다 표와 진행률을 갱신한다.
	BatchAnalyzer.ProcessNextTarget(Model.ComparisonGeneration);
	RefreshBatchDisplay();
	if (BatchAnalyzer.IsRunning()) return EActiveTimerReturnType::Continue;
	const FGCViewerBatchReferenceSession& Session = BatchAnalyzer.GetSession();
	StatusMessage = Session.bStale ? TEXT("객체 컨텍스트가 바뀌어 배치 결과가 만료되었습니다.")
		: (Session.bCanceled ? TEXT("배치 분석을 취소했습니다. 완료된 결과는 유지됩니다.") : TEXT("배치 참조 분석을 완료했습니다. 첫 번째 원인 경로를 자동으로 표시했습니다."));
	return EActiveTimerReturnType::Stop;
}

FReply SGCViewer::CancelAnalysis()
{
	BatchAnalyzer.RequestCancel();
	StatusMessage = TEXT("취소를 요청했습니다. 현재 객체 검색이 끝난 직후 적용됩니다.");
	return FReply::Handled();
}

FReply SGCViewer::ClearReferenceAnalysis()
{
	BatchAnalyzer.Clear(); Model.ResetBatchDisplay(); GroupRows.Reset(); MembershipRows.Reset(); SelectedGroup.Reset(); SelectedMembership.Reset();
	InvalidateReferenceResult();
	SortFilteredRows();
	if (ListView.IsValid()) ListView->RequestListRefresh();
	if (GroupListView.IsValid()) GroupListView->RequestListRefresh();
	if (MembershipListView.IsValid()) MembershipListView->RequestListRefresh();
	StatusMessage = TEXT("참조 분석 결과만 지웠습니다. 스냅샷 비교 결과는 유지됩니다.");
	return FReply::Handled();
}

FReply SGCViewer::CopyBatchSummary()
{
	FPlatformApplicationMisc::ClipboardCopy(*BatchAnalyzer.BuildSummaryText());
	StatusMessage = TEXT("배치 분석 요약을 복사했습니다.");
	return FReply::Handled();
}

FReply SGCViewer::CopySelectedGroup()
{
	if (SelectedGroup.IsValid()) FPlatformApplicationMisc::ClipboardCopy(*BatchAnalyzer.BuildSelectedGroupText(*SelectedGroup));
	StatusMessage = TEXT("선택한 보유 원인 그룹을 복사했습니다.");
	return FReply::Handled();
}

FReply SGCViewer::ExportReferenceAnalysisCsv()
{
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("GCViewer");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Filename = Directory / FString::Printf(TEXT("GCViewer_ReferenceAnalysis_%s.csv"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
	StatusMessage = FFileHelper::SaveStringArrayToFile(BatchAnalyzer.BuildCsvLines(), *Filename, FFileHelper::EEncodingOptions::ForceUTF8)
		? FString::Printf(TEXT("참조 분석 CSV 저장 완료: %s"), *Filename)
		: FString::Printf(TEXT("참조 분석 CSV 저장 실패: %s"), *Filename);
	return FReply::Handled();
}

void SGCViewer::RefreshBatchDisplay()
{
	// 분석 모델의 결과를 좌측 비교 행에 투영한다. 스냅샷 객체 집합 자체는 변경하지 않는다.
	const FGCViewerBatchReferenceSession& Session = BatchAnalyzer.GetSession();
	for (const FGCViewerBatchReferenceTarget& Target : Session.Targets)
	{
		if (!Model.AllRows.IsValidIndex(Target.SourceRowIndex)) continue;
		FRowPtr& Row = Model.AllRows[Target.SourceRowIndex];
		if (const FGCViewerPerTargetReferenceResult* Result = Session.TargetResults.Find(Target.Key))
		{
			Row->BatchReferenceStatus = Result->Status;
			Row->BatchRetainerCount = Result->Status == EGCViewerBatchTargetStatus::Pending || Result->Status == EGCViewerBatchTargetStatus::Running ? INDEX_NONE : Result->DistinctRetainerCount;
			Row->BatchPrimaryRetainer = Result->PrimaryRetainer;
			Row->BatchDirectRetainerObject.Reset();
			Row->BatchReferenceSignature.Reset();
			Row->BatchRootObject.Reset();
			Row->BatchChainSummary.Reset();
			Row->bBatchReferenceTruncated = Result->SearchResult.bTruncated;
			if (const FGCViewerRetainerMembership* PrimaryMembership = Result->Memberships.FindByPredicate(
				[](const FGCViewerRetainerMembership& Membership) { return Membership.bPrimaryChain; }))
			{
				Row->BatchDirectRetainerObject = PrimaryMembership->RetainerObjectName;
				Row->BatchReferenceSignature = PrimaryMembership->NormalizedReferenceSignature;
				Row->BatchRootObject = PrimaryMembership->RootObjectName;
			}
			if (Result->SearchResult.Chains.Num() > 0)
			{
				const FGCViewerReferenceChain& PrimaryChain = Result->SearchResult.Chains[0];
				for (int32 NodeIndex = 0; NodeIndex < PrimaryChain.Nodes.Num(); ++NodeIndex)
				{
					const FGCViewerReferenceNode& Node = PrimaryChain.Nodes[NodeIndex];
					if (NodeIndex > 0) Row->BatchChainSummary += TEXT(" → ");
					Row->BatchChainSummary += Node.ObjectName;
					if (!Node.bIsTarget && !Node.ReferencePropertyName.IsEmpty())
					{
						Row->BatchChainSummary += TEXT("::") + Node.ReferencePropertyName;
					}
				}
			}
		}
	}
	SortFilteredRows();
	if (ListView.IsValid()) ListView->RequestListRefresh();
	const int32 PreferredChainIndex = SelectedMembership.IsValid() ? SelectedMembership->ChainIndex : INDEX_NONE;
	RebuildVisibleGroupRows();
	if (Model.SelectedRow.IsValid() && Session.TargetResults.Contains(Model.SelectedRow->Key))
	{
		SelectTargetAcrossViews(Model.SelectedRow->Key, PreferredChainIndex, false, false);
	}
	else if (!Session.bRunning && !Session.bStale && GroupRows.Num() > 0 && GroupRows[0]->Memberships.Num() > 0)
	{
		const FGCViewerRetainerMembership& FirstMembership = GroupRows[0]->Memberships[0];
		SelectTargetAcrossViews(FirstMembership.TargetKey, FirstMembership.ChainIndex, true, true);
	}
}

void SGCViewer::RebuildVisibleGroupRows()
{
	// 기본 화면은 좌측 선택 객체의 원인만 보여주며 사용자가 전체 원인 보기를 켜면 필터를 해제한다.
	const FObjectKey SelectedTargetKey = Model.SelectedRow.IsValid() ? Model.SelectedRow->Key : FObjectKey();
	const bool bFilterToSelectedObject = IsFilteringCausesToSelectedObject();
	GroupRows.Reset();
	for (const FGCViewerRetainerGroup& Group : BatchAnalyzer.GetSession().Groups)
	{
		if (!bFilterToSelectedObject || Group.UniqueTargetKeys.Contains(SelectedTargetKey))
		{
			GroupRows.Add(MakeShared<FGCViewerRetainerGroup>(Group));
		}
	}
	SortGroupRows();
	SelectedGroup.Reset();
	SelectedMembership.Reset();
	MembershipRows.Reset();
	TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
	if (GroupListView.IsValid())
	{
		GroupListView->ClearSelection();
		GroupListView->RequestListRefresh();
	}
	if (MembershipListView.IsValid())
	{
		MembershipListView->ClearSelection();
		MembershipListView->RequestListRefresh();
	}
}

void SGCViewer::PopulateMembershipRows(FGroupPtr Group)
{
	SelectedGroup = Group;
	SelectedMembership.Reset();
	MembershipRows.Reset();
	if (Group.IsValid())
	{
		for (const FGCViewerRetainerMembership& Membership : Group->Memberships)
		{
			MembershipRows.Add(MakeShared<FGCViewerRetainerMembership>(Membership));
		}
	}
	SortMembershipRows();
	if (MembershipListView.IsValid()) MembershipListView->RequestListRefresh();
}

void SGCViewer::SelectTargetAcrossViews(const FObjectKey& TargetKey, int32 PreferredChainIndex,
	bool bSyncObjectList, bool bRebuildGroups)
{
	// 네 개 View의 SelectionChanged가 서로를 다시 호출하므로 재진입 가드 안에서 일괄 동기화한다.
	TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
	FRowPtr TargetRow;
	for (const FRowPtr& Row : Model.AllRows)
	{
		if (Row->Key == TargetKey)
		{
			TargetRow = Row;
			break;
		}
	}
	if (!TargetRow.IsValid()) return;

	Model.SelectedRow = TargetRow;
	// 배치에서 확보한 전체 경로를 재사용해 선택할 때마다 무거운 검색을 반복하지 않는다.
	LoadCachedBatchResult(TargetKey);
	if (bRebuildGroups) RebuildVisibleGroupRows();

	const FGCViewerPerTargetReferenceResult* Result = BatchAnalyzer.GetSession().TargetResults.Find(TargetKey);
	if (!Result || Result->Memberships.IsEmpty())
	{
		SelectedGroup.Reset();
		SelectedMembership.Reset();
		MembershipRows.Reset();
		if (MembershipListView.IsValid()) MembershipListView->RequestListRefresh();
		return;
	}

	const FGCViewerRetainerMembership* PreferredMembership = PreferredChainIndex == INDEX_NONE ? nullptr
		: Result->Memberships.FindByPredicate([PreferredChainIndex](const FGCViewerRetainerMembership& Membership)
		{
			return Membership.ChainIndex == PreferredChainIndex;
		});
	if (!PreferredMembership)
	{
		PreferredMembership = Result->Memberships.FindByPredicate([](const FGCViewerRetainerMembership& Membership)
		{
			return Membership.bPrimaryChain;
		});
	}
	if (!PreferredMembership) PreferredMembership = &Result->Memberships[0];

	FGroupPtr MatchingGroup;
	for (const FGroupPtr& Group : GroupRows)
	{
		if (Group->Key == PreferredMembership->GroupKey)
		{
			MatchingGroup = Group;
			break;
		}
	}
	if (!MatchingGroup.IsValid()) return;

	PopulateMembershipRows(MatchingGroup);
	FMembershipPtr MembershipRowToSelect;
	for (const FMembershipPtr& Membership : MembershipRows)
	{
		if (Membership->TargetKey == TargetKey)
		{
			MembershipRowToSelect = Membership;
			if (Membership->ChainIndex == PreferredMembership->ChainIndex) break;
		}
	}
	SelectedMembership = MembershipRowToSelect.IsValid() && MembershipRowToSelect->ChainIndex == PreferredMembership->ChainIndex
		? MembershipRowToSelect
		: MakeShared<FGCViewerRetainerMembership>(*PreferredMembership);

	if (GroupListView.IsValid())
	{
		GroupListView->SetSelection(MatchingGroup, ESelectInfo::Direct);
		GroupListView->RequestScrollIntoView(MatchingGroup);
	}
	if (MembershipRowToSelect.IsValid() && MembershipListView.IsValid())
	{
		MembershipListView->SetSelection(MembershipRowToSelect, ESelectInfo::Direct);
		MembershipListView->RequestScrollIntoView(MembershipRowToSelect);
	}
	if (bSyncObjectList && ListView.IsValid())
	{
		ListView->SetSelection(TargetRow, ESelectInfo::Direct);
		ListView->RequestScrollIntoView(TargetRow);
	}
	SelectReferenceChain(PreferredMembership->ChainIndex);
}

void SGCViewer::SelectReferenceChain(int32 ChainIndex)
{
	if (ChainIndex == INDEX_NONE || !ReferenceTreeView.IsValid()) return;
	for (const FTreeItemPtr& ChainItem : ReferenceTreeRoots)
	{
		if (ChainItem->ChainIndex != ChainIndex) continue;
		SelectedReferenceTreeItem = ChainItem;
		ReferenceTreeView->SetSelection(ChainItem, ESelectInfo::Direct);
		ReferenceTreeView->RequestScrollIntoView(ChainItem);
		// 선택한 경로만 Root부터 Target까지 즉시 읽을 수 있도록 전체 하위 노드를 펼친다.
		TFunction<void(const FTreeItemPtr&)> Expand = [this, &Expand](const FTreeItemPtr& Item)
		{
			ReferenceTreeView->SetItemExpansion(Item, true);
			for (const FTreeItemPtr& Child : Item->Children) Expand(Child);
		};
		Expand(ChainItem);
		break;
	}
}

void SGCViewer::RefreshFilteredRows()
{
	FilteredRows.Reset();
	for (const FRowPtr& Row : Model.AllRows)
	{
		if (bChangesOnly && Row->State == EGCViewerObjectState::Existing) continue;
		if (!SearchText.IsEmpty() && !Row->Name.Contains(SearchText, ESearchCase::IgnoreCase)
			&& !Row->Path.Contains(SearchText, ESearchCase::IgnoreCase) && !Row->ClassName.Contains(SearchText, ESearchCase::IgnoreCase)
			&& !Row->OuterPath.Contains(SearchText, ESearchCase::IgnoreCase)) continue;
		FilteredRows.Add(Row);
	}
	SortFilteredRows();
	if (ListView.IsValid()) ListView->RequestListRefresh();
}

void SGCViewer::OnObjectSort(EColumnSortPriority::Type, const FName& ColumnId, EColumnSortMode::Type SortMode)
{
	ObjectSortColumn = ColumnId;
	ObjectSortMode = SortMode;
	SortFilteredRows();
	if (ListView.IsValid()) ListView->RequestListRefresh();
}

void SGCViewer::OnGroupSort(EColumnSortPriority::Type, const FName& ColumnId, EColumnSortMode::Type SortMode)
{
	GroupSortColumn = ColumnId;
	GroupSortMode = SortMode;
	SortGroupRows();
	if (GroupListView.IsValid()) GroupListView->RequestListRefresh();
}

void SGCViewer::OnMembershipSort(EColumnSortPriority::Type, const FName& ColumnId, EColumnSortMode::Type SortMode)
{
	MembershipSortColumn = ColumnId;
	MembershipSortMode = SortMode;
	SortMembershipRows();
	if (MembershipListView.IsValid()) MembershipListView->RequestListRefresh();
}

EColumnSortMode::Type SGCViewer::GetObjectSortMode(FName ColumnId) const
{
	return ObjectSortColumn == ColumnId ? ObjectSortMode : EColumnSortMode::None;
}

EColumnSortMode::Type SGCViewer::GetGroupSortMode(FName ColumnId) const
{
	return GroupSortColumn == ColumnId ? GroupSortMode : EColumnSortMode::None;
}

EColumnSortMode::Type SGCViewer::GetMembershipSortMode(FName ColumnId) const
{
	return MembershipSortColumn == ColumnId ? MembershipSortMode : EColumnSortMode::None;
}

void SGCViewer::SortFilteredRows()
{
	if (ObjectSortColumn.IsNone() || ObjectSortMode == EColumnSortMode::None) return;
	const bool bAscending = ObjectSortMode == EColumnSortMode::Ascending;
	FilteredRows.Sort([this, bAscending](const FRowPtr& A, const FRowPtr& B)
	{
		auto CompareString = [](const FString& Left, const FString& Right)
		{
			return Left.Compare(Right, ESearchCase::IgnoreCase);
		};
		auto CompareInt64 = [](int64 Left, int64 Right)
		{
			return Left < Right ? -1 : (Left > Right ? 1 : 0);
		};
		auto GetStateLabel = [](EGCViewerObjectState State)
		{
			return State == EGCViewerObjectState::Added ? FString(TEXT("Added"))
				: (State == EGCViewerObjectState::Removed ? FString(TEXT("Removed")) : FString(TEXT("Existing")));
		};
		auto GetAnalysisLabel = [](const FRowPtr& Row)
		{
			return Row->BatchReferenceStatus.IsSet()
				? FGCViewerReferenceService::GetBatchStatusLabel(Row->BatchReferenceStatus.GetValue())
				: (Row->State == EGCViewerObjectState::Added ? FString(TEXT("Not Analyzed")) : FString(TEXT("—")));
		};

		int32 Result = 0;
		if (ObjectSortColumn == "State") Result = CompareString(GetStateLabel(A->State), GetStateLabel(B->State));
		else if (ObjectSortColumn == "Name") Result = CompareString(A->Name, B->Name);
		else if (ObjectSortColumn == "Class") Result = CompareString(A->ClassName, B->ClassName);
		else if (ObjectSortColumn == "ReferenceStatus") Result = CompareString(GetAnalysisLabel(A), GetAnalysisLabel(B));
		else if (ObjectSortColumn == "Retainers") Result = CompareInt64(A->BatchRetainerCount, B->BatchRetainerCount);
		else if (ObjectSortColumn == "DirectRetainer") Result = CompareString(A->BatchDirectRetainerObject, B->BatchDirectRetainerObject);
		else if (ObjectSortColumn == "Reference") Result = CompareString(A->BatchReferenceSignature, B->BatchReferenceSignature);
		else if (ObjectSortColumn == "Size") Result = CompareInt64(A->Size, B->Size);
		if (Result == 0) Result = CompareString(A->Name, B->Name);
		if (Result == 0) Result = CompareString(A->Path, B->Path);
		return bAscending ? Result < 0 : Result > 0;
	});
}

void SGCViewer::SortGroupRows()
{
	if (GroupSortColumn.IsNone() || GroupSortMode == EColumnSortMode::None) return;
	const bool bAscending = GroupSortMode == EColumnSortMode::Ascending;
	GroupRows.Sort([this, bAscending](const FGroupPtr& A, const FGroupPtr& B)
	{
		auto CompareString = [](const FString& Left, const FString& Right)
		{
			return Left.Compare(Right, ESearchCase::IgnoreCase);
		};
		auto CompareInt = [](int32 Left, int32 Right)
		{
			return Left < Right ? -1 : (Left > Right ? 1 : 0);
		};
		auto GetRetainerLabel = [](const FGroupPtr& Group)
		{
			FString RetainerLabel;
			FString IgnoredReference;
			Group->DisplayName.Split(TEXT(" :: "), &RetainerLabel, &IgnoredReference);
			return RetainerLabel.IsEmpty() ? Group->DisplayName : RetainerLabel;
		};

		int32 Result = 0;
		if (GroupSortColumn == "Targets") Result = CompareInt(A->UniqueTargetCount, B->UniqueTargetCount);
		else if (GroupSortColumn == "Retainer") Result = CompareString(GetRetainerLabel(A), GetRetainerLabel(B));
		else if (GroupSortColumn == "Reference") Result = CompareString(A->Key.ReferenceSignature, B->Key.ReferenceSignature);
		else if (GroupSortColumn == "Instances") Result = CompareInt(A->RetainerInstanceCount, B->RetainerInstanceCount);
		else if (GroupSortColumn == "Roots") Result = CompareInt(A->RootCount, B->RootCount);
		else if (GroupSortColumn == "Chains") Result = CompareInt(A->ChainCount, B->ChainCount);
		if (Result == 0) Result = CompareString(A->DisplayName, B->DisplayName);
		return bAscending ? Result < 0 : Result > 0;
	});
}

void SGCViewer::SortMembershipRows()
{
	if (MembershipSortColumn.IsNone() || MembershipSortMode == EColumnSortMode::None) return;
	const bool bAscending = MembershipSortMode == EColumnSortMode::Ascending;
	MembershipRows.Sort([this, bAscending](const FMembershipPtr& A, const FMembershipPtr& B)
	{
		auto CompareString = [](const FString& Left, const FString& Right)
		{
			return Left.Compare(Right, ESearchCase::IgnoreCase);
		};
		auto CompareInt = [](int32 Left, int32 Right)
		{
			return Left < Right ? -1 : (Left > Right ? 1 : 0);
		};

		int32 Result = 0;
		if (MembershipSortColumn == "Name") Result = CompareString(A->TargetName, B->TargetName);
		else if (MembershipSortColumn == "Class") Result = CompareString(A->TargetClassName, B->TargetClassName);
		else if (MembershipSortColumn == "Outer") Result = CompareString(GetImmediateOuterLabel(A->TargetPath), GetImmediateOuterLabel(B->TargetPath));
		else if (MembershipSortColumn == "RetainerInstance") Result = CompareString(A->RetainerObjectName, B->RetainerObjectName);
		else if (MembershipSortColumn == "Reference") Result = CompareString(A->NormalizedReferenceSignature, B->NormalizedReferenceSignature);
		else if (MembershipSortColumn == "Root") Result = CompareString(A->RootObjectName, B->RootObjectName);
		else if (MembershipSortColumn == "Length") Result = CompareInt(A->ChainLength, B->ChainLength);
		else if (MembershipSortColumn == "Primary") Result = CompareInt(A->bPrimaryChain ? 1 : 0, B->bPrimaryChain ? 1 : 0);
		if (Result == 0) Result = CompareString(A->TargetName, B->TargetName);
		if (Result == 0) Result = CompareString(A->TargetPath, B->TargetPath);
		return bAscending ? Result < 0 : Result > 0;
	});
}

UClass* SGCViewer::ResolveFilterClass(FString& OutError) const
{
	return SnapshotService.ResolveFilterClass(ClassFilterTextBox.IsValid() ? ClassFilterTextBox->GetText().ToString() : TEXT("UserWidget"), OutError);
}

void SGCViewer::InvalidateReferenceResult()
{
	Model.InvalidateReferenceResult(); ReferenceTreeRoots.Reset(); SelectedReferenceTreeItem.Reset();
	if (ReferenceTreeView.IsValid()) ReferenceTreeView->RequestTreeRefresh();
}

void SGCViewer::LoadCachedBatchResult(const FObjectKey& TargetKey)
{
	if (const FGCViewerPerTargetReferenceResult* Result = BatchAnalyzer.GetSession().TargetResults.Find(TargetKey))
	{
		if (Result->Status == EGCViewerBatchTargetStatus::Analyzed || Result->Status == EGCViewerBatchTargetStatus::NoRootPath)
		{
			Model.ReferenceResult = Result->SearchResult;
			StatusMessage = TEXT("저장된 배치 결과에서 GC 루트 경로를 불러왔습니다. 재검색하지 않았습니다.");
			RebuildReferenceTree();
			return;
		}
	}
	InvalidateReferenceResult();
}

void SGCViewer::RebuildReferenceTree()
{
	ReferenceTreeRoots.Reset(); SelectedReferenceTreeItem.Reset();
	for (const FGCViewerReferenceChain& Chain : Model.ReferenceResult.Chains)
	{
		FTreeItemPtr ChainItem = MakeShared<FGCViewerReferenceTreeItem>();
		ChainItem->ChainIndex = Chain.ChainIndex;
		ChainItem->Label = FString::Printf(TEXT("Chain %d  |  Root Type: %s  |  %d nodes"), Chain.ChainIndex + 1, *Chain.RootLabel, Chain.PathLength);
		if (Chain.ActionableBoundary.IsValid())
		{
			const FString Fields = Chain.ActionableBoundary.StrongReferencePropertyPaths.IsEmpty()
				? (Chain.ActionableBoundary.RepresentativeReference.IsEmpty() ? TEXT("unknown reference") : Chain.ActionableBoundary.RepresentativeReference)
				: FString::Join(Chain.ActionableBoundary.StrongReferencePropertyPaths, TEXT(", "));
			ChainItem->Detail = FString::Printf(TEXT("Project boundary: %s (%s) --[%s]--> %s (%s)"),
				*Chain.ActionableBoundary.HolderObjectName, *Chain.ActionableBoundary.HolderClassName, *Fields,
				*Chain.ActionableBoundary.RetainedObjectName, *Chain.ActionableBoundary.RetainedClassName);
		}
		FTreeItemPtr Parent = ChainItem;
		for (int32 NodeIndex = 0; NodeIndex < Chain.Nodes.Num(); ++NodeIndex)
		{
			const FGCViewerReferenceNode& Node = Chain.Nodes[NodeIndex];
			FTreeItemPtr NodeItem = MakeShared<FGCViewerReferenceTreeItem>();
			NodeItem->ChainIndex = Chain.ChainIndex;
			NodeItem->NodeIndex = NodeIndex;
			NodeItem->Object = Node.Object;
			NodeItem->BlueprintAssetPath = Node.BlueprintAssetPath;
			NodeItem->ClassOrigin = Node.ClassOrigin;
			const FString RoleLabel = Node.bIsRoot ? TEXT("[GC Root] ") : (Node.bIsTarget ? TEXT("[Target] ") : TEXT(""));
			const FString OriginLabel = FGCViewerReferenceService::GetClassOriginLabel(Node.ClassOrigin);
			const FString ReferenceLabel = Node.ReferencePropertyName.IsEmpty()
				? FString()
				: FString::Printf(TEXT("  ── references next via %s"), *Node.ReferencePropertyName);
			NodeItem->Label = FString::Printf(TEXT("%s[%s] %s  (%s)%s"), *RoleLabel, *OriginLabel, *Node.ObjectName, *Node.ClassName, *ReferenceLabel);
			const FString ExactFields = Node.StrongReferencePropertyPaths.IsEmpty()
				? TEXT("none recovered") : FString::Join(Node.StrongReferencePropertyPaths, TEXT(", "));
			NodeItem->Detail = FString::Printf(TEXT("Origin: %s\nObject path: %s\nEngine-reported next reference: %s%s%s\nExact reflected strong fields to next object: %s\nBlueprint: %s\nNative parent: %s\nWorld: %s\nPIE: %s | RootSet: %s | Native: %s | Transient: %s"),
				*OriginLabel, *Node.ObjectPath, Node.ReferencePropertyName.IsEmpty() ? TEXT("unknown") : *Node.ReferencePropertyName,
				Node.ReferenceInfo.IsEmpty() ? TEXT("") : TEXT(" ("), Node.ReferenceInfo.IsEmpty() ? TEXT("") : *FString(Node.ReferenceInfo + TEXT(")")),
				*ExactFields, Node.BlueprintAssetPath.IsEmpty() ? TEXT("none") : *Node.BlueprintAssetPath,
				Node.NativeParentClassName.IsEmpty() ? TEXT("none") : *Node.NativeParentClassName,
				Node.WorldName.IsEmpty() ? TEXT("No World") : *Node.WorldName,
				Node.PIEInstanceId == INDEX_NONE ? TEXT("none") : *FString::FromInt(Node.PIEInstanceId), Node.bIsRooted ? TEXT("Yes") : TEXT("No"),
				Node.bIsNative ? TEXT("Yes") : TEXT("No"), Node.bIsTransient ? TEXT("Yes") : TEXT("No"));
			Parent->Children.Add(NodeItem); Parent = NodeItem;
		}
		ReferenceTreeRoots.Add(ChainItem);
	}
	if (ReferenceTreeView.IsValid())
	{
		ReferenceTreeView->RequestTreeRefresh();
		for (const FTreeItemPtr& Root : ReferenceTreeRoots) ReferenceTreeView->SetItemExpansion(Root, false);
	}
}

TSharedRef<ITableRow> SGCViewer::GenerateRow(FRowPtr Item, const TSharedRef<STableViewBase>& OwnerTable) { return SNew(SGCViewerRow, OwnerTable).Item(Item); }
TSharedRef<ITableRow> SGCViewer::GenerateGroupRow(FGroupPtr Item, const TSharedRef<STableViewBase>& OwnerTable) { return SNew(SGCViewerGroupRow, OwnerTable).Item(Item); }
TSharedRef<ITableRow> SGCViewer::GenerateMembershipRow(FMembershipPtr Item, const TSharedRef<STableViewBase>& OwnerTable) { return SNew(SGCViewerMembershipRow, OwnerTable).Item(Item); }

TSharedRef<ITableRow> SGCViewer::GenerateReferenceTreeRow(FTreeItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	const bool bProjectOrigin = FGCViewerReferenceService::IsProjectClassOrigin(Item->ClassOrigin);
	const FSlateFontInfo Font = Item->ClassOrigin == EGCViewerClassOrigin::ProjectBlueprint
		? FCoreStyle::GetDefaultFontStyle("BoldItalic", 9)
		: (bProjectOrigin ? FCoreStyle::GetDefaultFontStyle("Bold", 9) : FCoreStyle::GetDefaultFontStyle("Regular", 9));
	const FSlateColor Color = Item->ClassOrigin == EGCViewerClassOrigin::ProjectBlueprint
		? FSlateColor(FLinearColor(0.42f, 0.82f, 1.0f))
		: (Item->ClassOrigin == EGCViewerClassOrigin::ProjectNative
			? FSlateColor(FLinearColor(0.55f, 0.92f, 0.62f))
			: (Item->ClassOrigin == EGCViewerClassOrigin::Engine ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground()));
	return SNew(STableRow<FTreeItemPtr>, OwnerTable).ToolTipText(FText::FromString(Item->Detail))
	[
		SNew(STextBlock).Text(FText::FromString(Item->Label)).Font(Font).ColorAndOpacity(Color)
	];
}

void SGCViewer::GetReferenceTreeChildren(FTreeItemPtr Item, TArray<FTreeItemPtr>& OutChildren) const { OutChildren = Item->Children; }

void SGCViewer::OnSelectionChanged(FRowPtr Item, ESelectInfo::Type SelectInfo)
{
	if (bSynchronizingSelection || !Item.IsValid()) return;
	SelectTargetAcrossViews(Item->Key, INDEX_NONE, false, true);
}

void SGCViewer::OnRowDoubleClicked(FRowPtr Item)
{
	if (!Item.IsValid()) return;
	SelectTargetAcrossViews(Item->Key, INDEX_NONE, false, true);
	OpenSelectedBlueprint();
}

void SGCViewer::OnGroupSelectionChanged(FGroupPtr Item, ESelectInfo::Type SelectInfo)
{
	if (bSynchronizingSelection || !Item.IsValid()) return;
	PopulateMembershipRows(Item);
	FMembershipPtr MembershipToSelect;
	if (Model.SelectedRow.IsValid())
	{
		for (const FMembershipPtr& Membership : MembershipRows)
		{
			if (Membership->TargetKey == Model.SelectedRow->Key)
			{
				MembershipToSelect = Membership;
				break;
			}
		}
	}
	if (!MembershipToSelect.IsValid() && MembershipRows.Num() > 0) MembershipToSelect = MembershipRows[0];
	if (MembershipToSelect.IsValid())
	{
		SelectTargetAcrossViews(MembershipToSelect->TargetKey, MembershipToSelect->ChainIndex, true, false);
	}
}

void SGCViewer::OnMembershipSelectionChanged(FMembershipPtr Item, ESelectInfo::Type SelectInfo)
{
	if (bSynchronizingSelection || !Item.IsValid()) return;
	SelectTargetAcrossViews(Item->TargetKey, Item->ChainIndex, true, !bShowAllBatchCauses);
}

void SGCViewer::OnMembershipDoubleClicked(FMembershipPtr Item)
{
	OnMembershipSelectionChanged(Item, ESelectInfo::Direct);
	OpenSelectedBlueprint();
}

void SGCViewer::OnReferenceTreeSelectionChanged(FTreeItemPtr Item, ESelectInfo::Type SelectInfo)
{
	SelectedReferenceTreeItem = Item;
	if (bSynchronizingSelection || !Item.IsValid() || Item->ChainIndex == INDEX_NONE || !Model.SelectedRow.IsValid()) return;
	if (Item->NodeIndex != INDEX_NONE) return;
	SelectTargetAcrossViews(Model.SelectedRow->Key, Item->ChainIndex, false, false);
}

void SGCViewer::OnReferenceTreeDoubleClicked(FTreeItemPtr Item)
{
	if (!Item.IsValid() || Item->NodeIndex == INDEX_NONE) return;
	SelectedReferenceTreeItem = Item;
	UBlueprint* Blueprint = ResolveBlueprint(Item->Object, Item->BlueprintAssetPath);
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (Blueprint && AssetEditorSubsystem)
	{
		const bool bOpened = AssetEditorSubsystem->OpenEditorForAsset(Blueprint);
		StatusMessage = bOpened
			? FString::Printf(TEXT("Opened chain node Blueprint: %s"), *Blueprint->GetPathName())
			: FString::Printf(TEXT("Could not open chain node Blueprint: %s"), *Blueprint->GetPathName());
	}
}

void SGCViewer::OnPIESessionChanged(bool bIsSimulating)
{
	BatchAnalyzer.MarkStale();
	ClearSnapshot();
	StatusMessage = TEXT("PIE 세션이 바뀌어 이전 스냅샷과 분석 결과를 초기화했습니다. 새 PIE에서 기준 캡처를 다시 실행하세요.");
}

FText SGCViewer::GetSummaryText() const
{
	return FText::FromString(StatusMessage);
}

FText SGCViewer::GetDetailText() const
{
	if (!Model.SelectedRow.IsValid()) return LOCTEXT("SelectObject", "Select an object on the left. Direct Holder and Strong Reference show the first place to inspect in code or Blueprint.");
	const FGCViewerObjectInfo& Row = *Model.SelectedRow;
	if (!Row.BatchReferenceStatus.IsSet() && Row.State == EGCViewerObjectState::Added)
	{
		return FText::FromString(FString::Printf(TEXT("%s | %s | Live: %s\nNot analyzed yet. Select it and run 'Analyze Selected'."),
			*Row.Name, *Row.ClassName, Row.Object.IsValid() ? TEXT("예") : TEXT("아니오")));
	}
	const bool bUseSelectedMembership = SelectedMembership.IsValid() && SelectedMembership->TargetKey == Row.Key;
	const FString Retainer = bUseSelectedMembership
		? SelectedMembership->RetainerObjectName
		: (Row.BatchDirectRetainerObject.IsEmpty() ? TEXT("알 수 없는 객체") : Row.BatchDirectRetainerObject);
	const FString Reference = bUseSelectedMembership
		? SelectedMembership->NormalizedReferenceSignature
		: (Row.BatchReferenceSignature.IsEmpty() ? TEXT("알 수 없는 참조") : Row.BatchReferenceSignature);
	const FString Root = bUseSelectedMembership
		? SelectedMembership->RootObjectName
		: (Row.BatchRootObject.IsEmpty() ? TEXT("알 수 없음") : Row.BatchRootObject);
	const FString ObservedCauseCount = Row.BatchRetainerCount == INDEX_NONE ? TEXT("unknown")
		: (Row.bBatchReferenceTruncated ? FString::Printf(TEXT("at least %d"), Row.BatchRetainerCount)
			: FString::Printf(TEXT("%d"), Row.BatchRetainerCount));
	const bool bSlateSelfWrapper = Reference == TEXT("Slate Wrapper (Self)");
	const FString CauseExplanation = bSlateSelfWrapper
		? FString::Printf(TEXT("%s is still connected to its own Slate SObjectWidget wrapper. This is evidence that Slate still knows the widget, but it does not identify the gameplay field to clear."), *Row.Name)
		: FString::Printf(TEXT("%s holds %s through [%s]. Inspect that holder and strong-reference field first."), *Retainer, *Row.Name, *Reference);
	const FString MultiRetainerNote = Row.BatchRetainerCount >= 2
		? FString::Printf(TEXT("Observed causes: %s. Clearing one reference may not collect the object while another path remains."), *ObservedCauseCount)
		: FString::Printf(TEXT("Observed causes: %s."), *ObservedCauseCount);
	return FText::FromString(FString::Printf(TEXT("%s\n%s  |  Live: %s\n%s"),
		*CauseExplanation, *FString::Printf(TEXT("GC Root: %s"), *Root), Row.Object.IsValid() ? TEXT("Yes") : TEXT("No"), *MultiRetainerNote));
}

const FGCViewerReferenceChain* SGCViewer::GetSelectedReferenceChain() const
{
	int32 ChainIndex = INDEX_NONE;
	if (SelectedReferenceTreeItem.IsValid())
	{
		ChainIndex = SelectedReferenceTreeItem->ChainIndex;
	}
	else if (SelectedMembership.IsValid())
	{
		ChainIndex = SelectedMembership->ChainIndex;
	}
	if (ChainIndex == INDEX_NONE && !Model.ReferenceResult.Chains.IsEmpty())
	{
		ChainIndex = Model.ReferenceResult.Chains[0].ChainIndex;
	}
	return Model.ReferenceResult.Chains.FindByPredicate([ChainIndex](const FGCViewerReferenceChain& Chain)
	{
		return Chain.ChainIndex == ChainIndex;
	});
}

FText SGCViewer::GetActionableBoundaryText() const
{
	const FGCViewerReferenceChain* Chain = GetSelectedReferenceChain();
	if (!Chain || !Chain->ActionableBoundary.IsValid())
	{
		return LOCTEXT("NoProjectBoundary", "Project boundary: not identified on the selected displayed chain. Use the raw path below as evidence.");
	}

	const FGCViewerActionableBoundary& Boundary = Chain->ActionableBoundary;
	const FString Reference = Boundary.StrongReferencePropertyPaths.IsEmpty()
		? (Boundary.RepresentativeReference.IsEmpty() ? TEXT("unknown reference") : Boundary.RepresentativeReference)
		: BuildGCViewerCompactReferenceList(Boundary.StrongReferencePropertyPaths);
	const FString RecoveryNote = Boundary.StrongReferencePropertyPaths.IsEmpty()
		? TEXT("Engine-reported edge") : TEXT("Reflected strong field");
	return FText::FromString(FString::Printf(TEXT("Project holder: %s (%s, %s)\n%s: %s\nRetained object: %s (%s)"),
		*Boundary.HolderObjectName, *Boundary.HolderClassName,
		*FGCViewerReferenceService::GetClassOriginLabel(Boundary.HolderClassOrigin), *RecoveryNote, *Reference,
		*Boundary.RetainedObjectName, *Boundary.RetainedClassName));
}

FText SGCViewer::GetReferenceSummaryText() const
{
	const FGCViewerReferenceSearchResult& Result = Model.ReferenceResult;
	if (bReferenceSearchInProgress) return LOCTEXT("Searching", "Searching GC Root Chains...");
	if (!Result.bSucceeded) return Result.ErrorMessage.IsEmpty() ? LOCTEXT("ReferenceEmpty", "Analyzed Added Row를 선택하면 GC Root → Target Chains가 표시됩니다.") : FText::FromString(Result.ErrorMessage);
	return FText::FromString(FString::Printf(TEXT("Chains: %d displayed / %d found | %.2f ms | Hover a node for details.\n%s"),
		Result.DisplayedChainCount, Result.TotalChainsFound, Result.TotalDurationSeconds * 1000.0, *Result.LimitationMessage));
}

FText SGCViewer::GetBatchSummaryText() const
{
	const FGCViewerBatchReferenceSession& Session = BatchAnalyzer.GetSession();
	if (!Session.SessionId.IsValid()) return LOCTEXT("BatchEmpty", "No reference analysis yet. Run 'Analyze Added' to find observed Direct Holders and strong-reference fields.");
	if (Session.bRunning)
	{
		return FText::FromString(FString::Printf(TEXT("Analyzing %d / %d | Current: %s | With path: %d | No path: %d | Failed: %d | %.2fs\nCancel applies after the current object search completes."),
			Session.CompletedTargetCount, Session.TotalTargetCount, *Session.CurrentTargetName, Session.PathTargetCount, Session.NoPathTargetCount,
			Session.FailedTargetCount, Session.TotalDurationSeconds));
	}
	const TCHAR* Status = Session.bStale ? TEXT("Stale") : (Session.bCanceled ? TEXT("Canceled") : TEXT("Completed"));
	return FText::FromString(FString::Printf(TEXT("%s | %d analyzed | %d retained with paths | %d with 2+ observed causes | %d cause groups | %.2fs"),
		Status, Session.AnalyzedTargetCount, Session.PathTargetCount, Session.MultiRetainerTargetCount,
		Session.DistinctGroupCount, Session.TotalDurationSeconds));
}

FText SGCViewer::GetAutoGCCompareToggleText() const
{
	if (!bAutoGCCompareEnabled)
	{
		return LOCTEXT("AutoGCCompareOff", "Auto GC + Compare: OFF");
	}
	if (bAutoGCCompareExecuting)
	{
		return LOCTEXT("AutoGCCompareExecuting", "Auto GC + Compare: RUNNING");
	}

	const int32 Percent = FMath::RoundToInt(GetAutoGCCompareProgress().Get(0.0f) * 100.0f);
	return FText::Format(LOCTEXT("AutoGCCompareOnProgress", "Auto GC + Compare: ON  {0}%"), Percent);
}

TOptional<float> SGCViewer::GetAutoGCCompareProgress() const
{
	return FGCViewerAutoComparePolicy::CalculateProgress(FPlatformTime::Seconds(), AutoGCCompareNextRunTimeSeconds,
		AutoGCCompareIntervalSeconds, bAutoGCCompareEnabled, bAutoGCCompareExecuting);
}

FSlateColor SGCViewer::GetAutoGCCompareProgressColor() const
{
	if (bAutoGCCompareExecuting)
	{
		return FLinearColor(0.95f, 0.55f, 0.08f, 0.80f);
	}
	return bAutoGCCompareEnabled
		? FSlateColor(FLinearColor(0.08f, 0.48f, 0.95f, 0.72f))
		: FSlateColor(FLinearColor::Transparent);
}

FText SGCViewer::GetComparisonModeBadgeText() const
{
	const FText CaptureMode = bLastComparisonUsedGC ? LOCTEXT("AfterGCBadge", "After GC") : LOCTEXT("WithoutGCBadge", "Without GC");
	return bLastComparisonWasAutomatic
		? FText::Format(LOCTEXT("AutomaticComparisonModeBadge", "Auto · {0}"), CaptureMode)
		: CaptureMode;
}

EVisibility SGCViewer::GetComparisonModeBadgeVisibility() const
{
	return bHasComparisonResult ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SGCViewer::GetAutoGCCompareStatusText() const
{
	if (!bAutoGCCompareEnabled)
	{
		if (LastAutoGCCompareTime.GetTicks() <= 0)
		{
			return LOCTEXT("AutoGCCompareIdle", "Off. Capture a baseline, then turn this on to watch survivors over time.");
		}
		return FText::FromString(FString::Printf(TEXT("Off | Last: %s | Added %d | %.1f ms"),
			*LastAutoGCCompareTime.ToString(TEXT("%H:%M:%S")), LastAutoGCCompareAddedCount,
			LastAutoGCCompareDurationSeconds * 1000.0));
	}
	if (bAutoGCCompareExecuting)
	{
		return LOCTEXT("AutoGCCompareRunning", "Running GC + Compare...");
	}
	if (BatchAnalyzer.IsRunning() || bReferenceSearchInProgress)
	{
		return LOCTEXT("AutoGCComparePaused", "Waiting for reference analysis to finish.");
	}

	const double RemainingSeconds = FMath::Max(0.0, AutoGCCompareNextRunTimeSeconds - FPlatformTime::Seconds());
	if (LastAutoGCCompareTime.GetTicks() <= 0)
	{
		return FText::FromString(FString::Printf(TEXT("Next GC + Compare in %.1f s"), RemainingSeconds));
	}
	return FText::FromString(FString::Printf(TEXT("Last: %s | Added %d | %.1f ms | Next: %.1f s"),
		*LastAutoGCCompareTime.ToString(TEXT("%H:%M:%S")), LastAutoGCCompareAddedCount,
		LastAutoGCCompareDurationSeconds * 1000.0, RemainingSeconds));
}

FText SGCViewer::GetCauseGroupTitle() const
{
	return IsFilteringCausesToSelectedObject()
		? LOCTEXT("SelectedCauseGroupsTitle", "1. Observed Causes for Selected Object")
		: LOCTEXT("AllCauseGroupsTitle", "1. Shared Causes Across Batch");
}

FText SGCViewer::GetCauseModeHint() const
{
	if (!IsFilteringCausesToSelectedObject())
	{
		return LOCTEXT("AllCauseModeHint", "Batch mode groups every analyzed object by Direct Holder type + Strong Reference. Choose a group to inspect affected objects.");
	}
	return FText::FromString(FString::Printf(TEXT("Object mode: only causes observed for %s are shown. 'Show all batch causes' returns to the batch-wide view."),
		*Model.SelectedRow->Name));
}

bool SGCViewer::IsFilteringCausesToSelectedObject() const
{
	if (bShowAllBatchCauses || !Model.SelectedRow.IsValid()) return false;
	const FGCViewerPerTargetReferenceResult* Result = BatchAnalyzer.GetSession().TargetResults.Find(Model.SelectedRow->Key);
	return Result && !Result->Memberships.IsEmpty();
}

UBlueprint* SGCViewer::ResolveBlueprint(const TWeakObjectPtr<UObject>& Object, const FString& BlueprintAssetPath) const
{
	if (!BlueprintAssetPath.IsEmpty())
	{
		if (UBlueprint* Blueprint = FindObject<UBlueprint>(nullptr, *BlueprintAssetPath))
		{
			return Blueprint;
		}
	}
	for (UClass* Class = Object.IsValid() ? Object->GetClass() : nullptr; Class; Class = Class->GetSuperClass())
	{
		if (UBlueprint* Blueprint = Cast<UBlueprint>(Class->ClassGeneratedBy))
		{
			return Blueprint;
		}
	}
	return nullptr;
}

UBlueprint* SGCViewer::ResolveSelectedBlueprint() const
{
	return ResolveBlueprint(Model.SelectedRow.IsValid() ? Model.SelectedRow->Object : TWeakObjectPtr<UObject>(), FString());
}

UBlueprint* SGCViewer::ResolveActionableBoundaryBlueprint() const
{
	const FGCViewerReferenceChain* Chain = GetSelectedReferenceChain();
	if (!Chain || !Chain->ActionableBoundary.IsValid()) return nullptr;
	const FGCViewerActionableBoundary& Boundary = Chain->ActionableBoundary;
	const TWeakObjectPtr<UObject> HolderObject = Chain->Nodes.IsValidIndex(Boundary.HolderNodeIndex)
		? Chain->Nodes[Boundary.HolderNodeIndex].Object : TWeakObjectPtr<UObject>();
	return ResolveBlueprint(HolderObject, Boundary.HolderBlueprintAssetPath);
}

bool SGCViewer::CanOpenSelectedBlueprint() const
{
	return ResolveSelectedBlueprint() != nullptr;
}

bool SGCViewer::CanOpenActionableBoundaryBlueprint() const
{
	return ResolveActionableBoundaryBlueprint() != nullptr;
}

FReply SGCViewer::OpenSelectedBlueprint()
{
	UBlueprint* Blueprint = ResolveSelectedBlueprint();
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!Blueprint || !AssetEditorSubsystem)
	{
		StatusMessage = TEXT("선택 객체에서 열 수 있는 원본 Blueprint를 찾지 못했습니다.");
		return FReply::Handled();
	}

	const bool bOpened = AssetEditorSubsystem->OpenEditorForAsset(Blueprint);
	StatusMessage = bOpened
		? FString::Printf(TEXT("원본 Blueprint를 열었습니다: %s"), *Blueprint->GetPathName())
		: FString::Printf(TEXT("원본 Blueprint를 열지 못했습니다: %s"), *Blueprint->GetPathName());
	return FReply::Handled();
}

FReply SGCViewer::OpenActionableBoundaryBlueprint()
{
	UBlueprint* Blueprint = ResolveActionableBoundaryBlueprint();
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!Blueprint || !AssetEditorSubsystem)
	{
		StatusMessage = TEXT("No Blueprint is available for the selected project boundary.");
		return FReply::Handled();
	}

	const bool bOpened = AssetEditorSubsystem->OpenEditorForAsset(Blueprint);
	StatusMessage = bOpened
		? FString::Printf(TEXT("Opened cause Blueprint: %s"), *Blueprint->GetPathName())
		: FString::Printf(TEXT("Could not open cause Blueprint: %s"), *Blueprint->GetPathName());
	return FReply::Handled();
}

bool SGCViewer::CanSearchSelectedObject() const
{
	return !bReferenceSearchInProgress && IsBatchIdle() && Model.SelectedRow.IsValid()
		&& Model.SelectedRow->State != EGCViewerObjectState::Removed && Model.SelectedRow->Object.IsValid();
}

FText SGCViewer::GetStateText(EGCViewerObjectState State) const
{
	switch (State) { case EGCViewerObjectState::Added: return LOCTEXT("AddedState", "Added"); case EGCViewerObjectState::Removed: return LOCTEXT("RemovedState", "Removed"); default: return LOCTEXT("ExistingState", "Existing"); }
}

#undef LOCTEXT_NAMESPACE
