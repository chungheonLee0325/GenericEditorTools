#pragma once

#include "CoreMinimal.h"
#include "GCViewerBatchReferenceAnalyzer.h"
#include "GCViewerModel.h"
#include "GCViewerReferenceService.h"
#include "GCViewerSnapshotService.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SHeaderRow.h"

class SEditableTextBox;
class SSearchBox;
class FUICommandList;
class FActiveTimerHandle;
class UBlueprint;
template<typename ItemType> class SListView;
template<typename ItemType> class STreeView;

struct FGCViewerReferenceTreeItem
{
	// 원본 UObject는 BP 열기와 선택 동기화에만 사용하며 약참조로 보관한다.
	FString Label;
	FString Detail;
	FString BlueprintAssetPath;
	TWeakObjectPtr<UObject> Object;
	int32 ChainIndex = INDEX_NONE;
	int32 NodeIndex = INDEX_NONE;
	EGCViewerClassOrigin ClassOrigin = EGCViewerClassOrigin::Unknown;
	TArray<TSharedPtr<FGCViewerReferenceTreeItem>> Children;
};

class SGCViewer final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SGCViewer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SGCViewer() override;
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	using FRowPtr = TSharedPtr<FGCViewerObjectInfo>;
	using FTreeItemPtr = TSharedPtr<FGCViewerReferenceTreeItem>;
	using FGroupPtr = TSharedPtr<FGCViewerRetainerGroup>;
	using FMembershipPtr = TSharedPtr<FGCViewerRetainerMembership>;

	FReply CaptureBaseline();
	FReply CompareSnapshot();
	FReply ClearSnapshot();
	FReply FindReferenceChains();
	FReply LogReferences();
	FReply CopySelectedChain();
	FReply CopyAllChains();
	FReply ExportCsv();
	FReply AnalyzeAddedReferences();
	FReply AnalyzeSelectedRows();
	FReply CancelAnalysis();
	FReply ClearReferenceAnalysis();
	FReply CopyBatchSummary();
	FReply CopySelectedGroup();
	FReply ExportReferenceAnalysisCsv();
	FReply OpenSelectedBlueprint();
	FReply OpenActionableBoundaryBlueprint();
	bool RunComparison(bool bRunGarbageCollection, bool bAutomatic);
	void SetAutoGCCompareEnabled(bool bEnabled, const FString& DisabledReason = FString());
	void ResetAutoGCCompareCountdown();
	EActiveTimerReturnType HandleAutoGCCompareActiveTimer(double CurrentTime, float DeltaTime);
	void StartBatchAnalysis(TArray<FGCViewerBatchReferenceTarget> Targets);
	EActiveTimerReturnType HandleBatchActiveTimer(double CurrentTime, float DeltaTime);
	void RefreshBatchDisplay();
	void RebuildVisibleGroupRows();
	void PopulateMembershipRows(FGroupPtr Group);
	// 좌측 객체, 원인 그룹, 대상 목록, 경로 트리의 선택을 하나의 Target 기준으로 맞춘다.
	void SelectTargetAcrossViews(const FObjectKey& TargetKey, int32 PreferredChainIndex, bool bSyncObjectList, bool bRebuildGroups);
	void SelectReferenceChain(int32 ChainIndex);
	void RefreshFilteredRows();
	void BeginComparisonChange();
	// 배치 분석에 캐시된 경로를 사용해 동일 Target을 다시 검색하지 않는다.
	void LoadCachedBatchResult(const FObjectKey& TargetKey);
	UClass* ResolveFilterClass(FString& OutError) const;
	void InvalidateReferenceResult();
	void RebuildReferenceTree();
	TSharedRef<ITableRow> GenerateRow(FRowPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> GenerateGroupRow(FGroupPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> GenerateMembershipRow(FMembershipPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> GenerateReferenceTreeRow(FTreeItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	void GetReferenceTreeChildren(FTreeItemPtr Item, TArray<FTreeItemPtr>& OutChildren) const;
	void OnSelectionChanged(FRowPtr Item, ESelectInfo::Type SelectInfo);
	void OnRowDoubleClicked(FRowPtr Item);
	void OnGroupSelectionChanged(FGroupPtr Item, ESelectInfo::Type SelectInfo);
	void OnMembershipSelectionChanged(FMembershipPtr Item, ESelectInfo::Type SelectInfo);
	void OnMembershipDoubleClicked(FMembershipPtr Item);
	void OnReferenceTreeSelectionChanged(FTreeItemPtr Item, ESelectInfo::Type SelectInfo);
	void OnReferenceTreeDoubleClicked(FTreeItemPtr Item);
	void OnObjectSort(EColumnSortPriority::Type SortPriority, const FName& ColumnId, EColumnSortMode::Type SortMode);
	void OnGroupSort(EColumnSortPriority::Type SortPriority, const FName& ColumnId, EColumnSortMode::Type SortMode);
	void OnMembershipSort(EColumnSortPriority::Type SortPriority, const FName& ColumnId, EColumnSortMode::Type SortMode);
	EColumnSortMode::Type GetObjectSortMode(FName ColumnId) const;
	EColumnSortMode::Type GetGroupSortMode(FName ColumnId) const;
	EColumnSortMode::Type GetMembershipSortMode(FName ColumnId) const;
	void SortFilteredRows();
	void SortGroupRows();
	void SortMembershipRows();
	void OnPIESessionChanged(bool bIsSimulating);
	FText GetSummaryText() const;
	FText GetDetailText() const;
	FText GetActionableBoundaryText() const;
	FText GetReferenceSummaryText() const;
	FText GetBatchSummaryText() const;
	FText GetCauseGroupTitle() const;
	FText GetCauseModeHint() const;
	FText GetAutoGCCompareToggleText() const;
	FText GetAutoGCCompareStatusText() const;
	TOptional<float> GetAutoGCCompareProgress() const;
	FSlateColor GetAutoGCCompareProgressColor() const;
	FText GetComparisonModeBadgeText() const;
	EVisibility GetComparisonModeBadgeVisibility() const;
	FText GetStateText(EGCViewerObjectState State) const;
	bool CanSearchSelectedObject() const;
	bool CanCaptureBaseline() const;
	bool CanCompareSnapshot() const;
	void ExecuteCaptureBaselineCommand();
	void ExecuteCompareCommand();
	bool CanOpenSelectedBlueprint() const;
	bool CanOpenActionableBoundaryBlueprint() const;
	UBlueprint* ResolveSelectedBlueprint() const;
	UBlueprint* ResolveActionableBoundaryBlueprint() const;
	UBlueprint* ResolveBlueprint(const TWeakObjectPtr<UObject>& Object, const FString& BlueprintAssetPath) const;
	const FGCViewerReferenceChain* GetSelectedReferenceChain() const;
	bool IsFilteringCausesToSelectedObject() const;
	bool CanEnableAutoGCCompare() const;
	bool IsBatchIdle() const { return !BatchAnalyzer.IsRunning(); }

	FGCViewerSnapshotService SnapshotService;
	FGCViewerReferenceService ReferenceService;
	FGCViewerBatchReferenceAnalyzer BatchAnalyzer;
	FGCViewerSessionModel Model;
	TArray<FRowPtr> FilteredRows;
	TArray<FGroupPtr> GroupRows;
	TArray<FMembershipPtr> MembershipRows;
	TArray<FTreeItemPtr> ReferenceTreeRoots;
	TSharedPtr<SListView<FRowPtr>> ListView;
	TSharedPtr<SListView<FGroupPtr>> GroupListView;
	TSharedPtr<SListView<FMembershipPtr>> MembershipListView;
	TSharedPtr<STreeView<FTreeItemPtr>> ReferenceTreeView;
	TSharedPtr<SEditableTextBox> ClassFilterTextBox;
	TSharedPtr<SSearchBox> SearchBox;
	TSharedPtr<FUICommandList> CommandList;
	TWeakPtr<FActiveTimerHandle> AutoGCCompareTimerHandle;
	FTreeItemPtr SelectedReferenceTreeItem;
	FGroupPtr SelectedGroup;
	FMembershipPtr SelectedMembership;
	FString SearchText;
	FString StatusMessage;
	FName ObjectSortColumn;
	FName GroupSortColumn;
	FName MembershipSortColumn;
	EColumnSortMode::Type ObjectSortMode = EColumnSortMode::None;
	EColumnSortMode::Type GroupSortMode = EColumnSortMode::None;
	EColumnSortMode::Type MembershipSortMode = EColumnSortMode::None;
	bool bCollectGarbageBeforeSnapshot = true;
	bool bChangesOnly = true;
	bool bReferenceSearchInProgress = false;
	bool bAutoGCCompareEnabled = false;
	bool bAutoGCCompareExecuting = false;
	bool bHasComparisonResult = false;
	bool bLastComparisonUsedGC = false;
	bool bLastComparisonWasAutomatic = false;
	bool bShowAllBatchCauses = false;
	bool bShowAdvancedPaths = false;
	// 선택 동기화가 다시 SelectionChanged를 호출하는 순환을 막는 재진입 가드다.
	bool bSynchronizingSelection = false;
	float AutoGCCompareIntervalSeconds = FGCViewerAutoComparePolicy::DefaultIntervalSeconds;
	double AutoGCCompareNextRunTimeSeconds = 0.0;
	double LastAutoGCCompareDurationSeconds = 0.0;
	FDateTime LastAutoGCCompareTime;
	int32 LastAutoGCCompareAddedCount = 0;
	FDelegateHandle BeginPIEHandle;
	FDelegateHandle EndPIEHandle;
};
