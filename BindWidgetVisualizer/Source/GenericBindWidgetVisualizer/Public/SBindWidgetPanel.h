#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"
#include "Analysis/WidgetAnalyzer.h"

// 분리된 모듈들
#include "Tree/WidgetHierarchyNode.h"

// Forward declarations for modular components
class FWidgetTreeFilter;
class FWidgetExportManager;
class FBindWidgetPanelSettings;
class FWidgetTreeBuilder;

class FWidgetBlueprintEditor;
class UWidgetBlueprint;
class UWidget;
class UWidgetTree;
class UWidgetAnimation;
class UUserWidget;
class SSearchBox;
class SMultiLineEditableTextBox;
class SVerticalBox;
class SEditableTextBox;
class SCheckBox;

/**
 * BindWidget Visualizer Panel
 *
 * Widget Blueprint Editor에서 BindWidget 상태를 시각화하는 패널입니다.
 *
 * 분리된 모듈 구조:
 * - Tree/WidgetHierarchyNode.h: 노드 데이터 구조 및 enum
 * - Tree/WidgetTreeBuilder.h: 트리 빌드 로직
 * - Tree/WidgetTreeFilter.h: 검색/필터링 로직
 * - Export/WidgetExportManager.h: 내보내기 로직
 * - Settings/BindWidgetPanelSettings.h: 설정 관리 (싱글턴)
 * - Analysis/ICppPatternDetector.h: C++ 패턴 분석 인터페이스
 * - Analysis/CompositeCppPatternDetector.h: 복합 패턴 감지기
 * - Analysis/WidgetAnalyzer.h: C++ 분석 오케스트레이터
 */
class SBindWidgetPanel : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SBindWidgetPanel) {}
        SLATE_ARGUMENT(TWeakPtr<FWidgetBlueprintEditor>, WidgetBlueprintEditor)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);
    virtual ~SBindWidgetPanel();
    virtual void Tick(const FGeometry& AllottedGeometry,
        const double InCurrentTime, const float InDeltaTime) override;

private:
    // Widget tree operations (lightweight)
    void RefreshWidgetTree();
    void RefreshWidgetTree(bool bForceBlueprintUsageRefresh);
    void BuildTreeRecursive(UWidget* Widget, TSharedPtr<FWidgetHierarchyNode> ParentNode);
    void BuildTreeRecursive(
        UWidget* Widget,
        TSharedPtr<FWidgetHierarchyNode> ParentNode,
        int32 NestedTemplateDepth,
        const TSet<const UWidgetTree*>& ActiveWidgetTrees,
        const FString& NestedTemplateSourceName,
        FName NestedTemplateOwnerName);
    void BuildNestedWidgetTemplateChildren(
        UWidget* Widget,
        TSharedPtr<FWidgetHierarchyNode> ParentNode,
        int32 NestedTemplateDepth,
        const TSet<const UWidgetTree*>& ActiveWidgetTrees);
    void CollectBindWidgetProperties();

    // CPP analysis operations (heavyweight)
    void AnalyzeCppCode();
    void ApplyCppAnalysisToTree();
    void ApplyNestedTemplateTextControlForwarding();

    // Helper function to remove missing widgets from tree
    void RemoveMissingFromChildren(TSharedPtr<FWidgetHierarchyNode> Node, const TSet<FName>& MissingWidgetNames);

    // Content Browser search
    void SearchSlotInContentBrowser(const FString& SlotSimpleName, const FString& SlotFullClassName);
    void SearchDerivedWidgetBlueprintsInContentBrowser(const FString& ClassName, const FString& FallbackAssetName);

    // Animation editor navigation
    void OpenAnimationInEditor(UWidgetAnimation* Animation) const;

    // UI generation
    TSharedRef<ITableRow> GenerateRow(
        TSharedPtr<FWidgetHierarchyNode> Node,
        const TSharedRef<STableViewBase>& OwnerTable);
    void GetChildrenForNode(
        TSharedPtr<FWidgetHierarchyNode> Node,
        TArray<TSharedPtr<FWidgetHierarchyNode>>& OutChildren);
    void OnSelectionChanged(
        TSharedPtr<FWidgetHierarchyNode> SelectedItem,
        ESelectInfo::Type SelectInfo);
    void OnExpansionChanged(
        TSharedPtr<FWidgetHierarchyNode> Node,
        bool bExpanded);
    TSharedPtr<SWidget> OnTreeContextMenuOpening();

    void ExpandAllNodes(TSharedPtr<FWidgetHierarchyNode> Node);

    UWidgetBlueprint* GetWidgetBlueprint() const;

    // BindWidget navigation
    void NavigateToNextBindWidget();
    void NavigateToPreviousBindWidget();
    TArray<TSharedPtr<FWidgetHierarchyNode>> GetAllBindWidgetNodes() const;

    void OnSearchTextChanged(const FText& InSearchText);
    FText GetSearchText() const;
    void NavigateToNextSearchMatch();
    void NavigateToPreviousSearchMatch();

    bool DoesNodePassStatusFilterSelf(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    bool DoesNodeMatchSearchText(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    bool UpdateNodeFilterStateRecursive(const TSharedPtr<FWidgetHierarchyNode>& Node);
    void RebuildSearchMatchesAndVisibility(bool bAutoSelectFirstMatch);

    FString GetNodePersistentKey(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    TSharedPtr<FWidgetHierarchyNode> FindNodeByKey(const FString& Key) const;
    void ExpandParentsForNode(const TSharedPtr<FWidgetHierarchyNode>& Node);
    void SaveExpandedState(TSet<FString>& OutExpandedKeys) const;
    void RestoreExpandedState(const TSet<FString>& ExpandedKeys);

    void OnEditorSelectionChanged();

    FString BuildBindWidgetExportLine(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    void UpdateExportBufferText();
    void CopyExportBufferToClipboard() const;
    void CopySelectedItemName() const;
    void CopyNodeNameToClipboard(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    void CopyNameCopySelectionToClipboard() const;
    void OpenSelectedAnimation() const;
    void ClearExportSelection();
    void ClearNameCopySelection();
    void SelectBoundWidgets();
    ECheckBoxState GetExportCheckState(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    void SetExportCheckState(ECheckBoxState NewState, const TSharedPtr<FWidgetHierarchyNode>& Node);
    ECheckBoxState GetNameCopyCheckState(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    void SetNameCopyCheckState(ECheckBoxState NewState, const TSharedPtr<FWidgetHierarchyNode>& Node);
    bool CanUseNameCopyNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    FString GetNameCopyWidgetName(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    TSharedPtr<FWidgetHierarchyNode> GetSingleSelectedNode() const;
    bool CanCopySelectedItemName() const;
    bool CanOpenSelectedAnimation() const;
    FText GetParentNameLookupTooltipText(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    TSharedPtr<SWidget> BuildSourceUsageMenuWidget(const TArray<FSourceUsageLocation>& Locations) const;
    FText GetSourceUsageTooltipText(const FSourceUsageLocation& Location) const;

    uint32 ComputeDataSignature(UWidgetBlueprint* WidgetBP) const;
    bool HasWidgetBlueprintDataChanged(UWidgetBlueprint* WidgetBP);
    void MarkUserInteraction();
    bool ShouldDeferAutoRefresh() const;
    void QueueWidgetBlueprintRefresh();
    void HandleWidgetPreviewUpdated();
    void HandleWidgetAnimationsUpdated();
    void HandleBlueprintEditorRefresh();
    TArray<FString> GetBlueprintUsageContextsForNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    bool OpenFirstBlueprintUsageForNode(const TSharedPtr<FWidgetHierarchyNode>& Node);
    bool OpenBlueprintUsageContext(const FString& Context) const;
    TArray<int32> GetUsageLinesForNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    TArray<FSourceUsageLocation> GetUsageLocationsForNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    bool ShouldShowDesignerVisibilityControl(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    bool TryGetEditableDesignerVisibilityReference(const TSharedPtr<FWidgetHierarchyNode>& Node, struct FWidgetReference& OutReference) const;
    bool CanToggleDesignerVisibility(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    bool IsDesignerVisibleForNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    FText GetDesignerVisibilityToggleTooltip(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    FReply ToggleDesignerVisibility(const TSharedPtr<FWidgetHierarchyNode>& Node);
    void OpenSourceAtLine(int32 LineNumber) const;
    void OpenSourceLocation(const FSourceUsageLocation& Location) const;
    UWidget* GetBestRootWidget(UWidgetBlueprint* WidgetBP) const;
    bool SyncNodeSelectionToEditor(const TSharedPtr<FWidgetHierarchyNode>& TargetNode);
    TSharedPtr<FWidgetHierarchyNode> ResolveSourceNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    TSharedPtr<FWidgetHierarchyNode> ResolveEditorSelectableNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const;
    void CollectLocalizationIssueNodes(
        const TSharedPtr<FWidgetHierarchyNode>& Node,
        TArray<TSharedPtr<FWidgetHierarchyNode>>& OutMustFixNodes,
        TArray<TSharedPtr<FWidgetHierarchyNode>>& OutReviewNodes) const;
    TSharedPtr<FWidgetHierarchyNode> MakeLocalizationIssueProxy(
        const TSharedPtr<FWidgetHierarchyNode>& SourceNode,
        const FString& IssueLabel) const;
    void AddLocalizationIssueGroup(
        const FText& GroupName,
        const TArray<TSharedPtr<FWidgetHierarchyNode>>& SourceNodes,
        TSharedPtr<FWidgetHierarchyNode> IssueRoot) const;
    void UpdateLocalizationPanel(const TSharedPtr<FWidgetHierarchyNode>& SelectedItem);
    bool TryGetEditableLocalizationReference(const TSharedPtr<FWidgetHierarchyNode>& Node, struct FWidgetReference& OutReference) const;
    bool CanEditSelectedLocalization() const;
    bool ApplySelectedLocalizationChanges();

    TWeakPtr<FWidgetBlueprintEditor> WeakEditor;
    TSharedPtr<STreeView<TSharedPtr<FWidgetHierarchyNode>>> TreeView;
    TArray<TSharedPtr<FWidgetHierarchyNode>> RootNodes;
    TSet<FString> NameCopySelectedWidgetNames;

    // 분리된 모듈들 (점진적 통합)
    TSharedPtr<FWidgetTreeBuilder> TreeBuilder;
    TSharedPtr<FWidgetAnalyzer> Analyzer;
    TSharedPtr<FWidgetTreeFilter> TreeFilter;
    TSharedPtr<FWidgetExportManager> ExportManager;

    // BindWidget 프로퍼티 맵 (위젯 이름 -> 바인딩 정보)
    TMap<FName, TSharedPtr<FWidgetHierarchyNode>> BindWidgetMap;
    // BindWidgetAnim 프로퍼티 맵 (애니메이션 이름 -> 바인딩 정보)
    TMap<FName, TSharedPtr<FWidgetHierarchyNode>> BindWidgetAnimMap;

    // CPP analysis - Panel 고유 데이터 (Analyzer에서 계산 불가)
    TSet<FString> MissingWidgets;                   // C++ 코드에서 사용하지만 UMG에 없는 위젯
    TMap<FString, TArray<int32>> MissingWidgetLines;  // Missing 위젯 -> 사용 라인 번호들
    mutable TMap<FString, FText> SourceUsageTooltipCache;

    // Analyzer 분석 데이터 접근 헬퍼 (중복 멤버 제거 후 일관된 접근)
    const struct FWidgetAnalysisData& CppData() const;

    // 자동 갱신용 타이머
    float WidgetTreeRefreshTimer = 0.f;

    // UI elements
    TSharedPtr<STextBlock> CppAnalysisStatusText;
    int32 LocalizationMustFixCount = 0;
    int32 LocalizationReviewCount = 0;

    TSharedPtr<SVerticalBox> UsagePanel;
    TSharedPtr<STextBlock> UsagePanelWidgetName;
    TSharedPtr<STextBlock> UsagePanelFilePath;
    TSharedPtr<SVerticalBox> UsagePanelLinesBox;
    TSharedPtr<SMultiLineEditableTextBox> ExportBufferTextBox;
    TSharedPtr<STextBlock> LocalizationPanelTitle;
    TSharedPtr<STextBlock> LocalizationPanelStatus;
    TSharedPtr<STextBlock> LocalizationPanelPreview;
    TSharedPtr<STextBlock> LocalizationPanelUsage;
    TSharedPtr<SCheckBox> LocalizationCodeLocalizedCheckBox;
    TSharedPtr<SEditableTextBox> LocalizationNamespaceTextBox;
    TSharedPtr<SEditableTextBox> LocalizationKeyTextBox;
    TSharedPtr<SEditableTextBox> LocalizationValueTextBox;
    TWeakPtr<FWidgetHierarchyNode> SelectedLocalizationNode;
    bool bUpdatingLocalizationPanel = false;

    // BindWidget navigation state
    int32 CurrentBindWidgetIndex = -1;
    bool bSyncSelectionFromEditor = true;  // Enable/disable editor->panel sync

    TSharedPtr<SSearchBox> SearchBox;
    FText SearchText;
    FString SearchTextLower;
    TArray<TSharedPtr<FWidgetHierarchyNode>> SearchMatches;
    int32 CurrentSearchMatchIndex = INDEX_NONE;
    TSet<FString> ExpandedNodeKeysBeforeSearch;
    bool bSearchWasActive = false;

    uint32 LastDataSignature = 0;
    bool bHasLastDataSignature = false;
    bool bPendingAutoRefresh = false;
    bool bPendingWidgetBlueprintRefresh = false;
    bool bSuppressScrollIntoViewOnNextRefresh = false;
    double LastUserInteractionSeconds = 0.0;
    double AutoRefreshDeferredStartSeconds = 0.0;
    double WidgetBlueprintRefreshRequestSeconds = 0.0;

    FDelegateHandle SelectedWidgetsChangedHandle;
    FDelegateHandle WidgetPreviewUpdatedHandle;
    FDelegateHandle WidgetAnimationsUpdatedHandle;
    FDelegateHandle BlueprintRefreshHandle;
    FString LastSyncedSelectedKey;

    // Settings window (WeakPtr - auto-clears when window is destroyed)
    TWeakPtr<SWindow> SettingsWindow;
    TWeakPtr<SWindow> UsedByWindow;
    void OpenUsedByWindow();
    void OpenSettingsWindow();
    TSharedRef<SWidget> CreateSettingsContent();
    TSharedRef<SWidget> CreateColorRow(const FText& Label, FLinearColor& ColorRef);
    bool ShouldShowNode(TSharedPtr<FWidgetHierarchyNode> Node) const;
};
