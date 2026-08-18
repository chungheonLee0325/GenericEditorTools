#pragma once

#include "CoreMinimal.h"
#include "DataTableRelationshipEvaluator.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SHeaderRow.h"

struct FAssetData;
class FMenuBuilder;
class SCheckBox;
class SComboButton;
class SEditableTextBox;
class SHeaderRow;
class STableViewBase;
class STextBlock;
class UDataTable;
class UDataTableRelationshipProfile;
template <typename OptionType> class SComboBox;
template <typename ItemType> class SListView;

struct FDataTableRelationshipInspectorItem
{
	FString Status;
	FName RelationshipId = NAME_None;
	FString Source;
	FString Key;
	FString Target;
	FString Message;
	bool bUnresolved = false;
	FDataTableRelationshipRowReference Navigation;
};

struct FDataTableRelationshipViewerCandidate
{
	FName RelationshipId = NAME_None;
	FDataTableRelationshipRowReference Reference;
	FString Label;
};

struct FDataTableRelationshipViewerRow
{
	FName RowName = NAME_None;
	TMap<FName, FString> CellValues;
	TMap<FName, TArray<FDataTableRelationshipViewerCandidate>> CandidatesByColumn;
	bool bUnresolved = false;
};

struct FDataTableRelationshipViewerTableOption
{
	FName Alias = NAME_None;
	FSoftObjectPath TablePath;
	FString DisplayText;
	bool bInProfile = false;
};

class SDataTableRelationshipInspector final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDataTableRelationshipInspector) {}
	SLATE_END_ARGS()

	virtual ~SDataTableRelationshipInspector() override;
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& MouseEvent) override;

	void Construct(const FArguments& InArgs);
	static TArray<TSharedPtr<FDataTableRelationshipInspectorItem>> BuildItems(
		const FDataTableRelationshipEvaluationResult& Result);

private:
	using FTableOption = TSharedPtr<FDataTableRelationshipViewerTableOption>;
	using FColumnOption = TSharedPtr<FName>;
	using FViewerRow = TSharedPtr<FDataTableRelationshipViewerRow>;

	struct FNavigationState
	{
		FSoftObjectPath TablePath;
		FName RowName = NAME_None;
		FName ColumnName = NAME_None;
		FString SearchText;
		FName SearchColumn = NAME_None;
		bool bUnresolvedOnly = false;
	};

	FString GetProfileObjectPath() const;
	void OnProfileChanged(const FAssetData& AssetData);
	FReply OpenProfile();
	FReply ScanProfile();

	void RefreshTableOptions();
	void ApplyTableOptionFilter();
	void OnTableFilterTextChanged(const FText& Text);
	void OnTableSelectionChanged(FTableOption Option, ESelectInfo::Type SelectInfo);
	TSharedRef<SWidget> GenerateTableOption(FTableOption Option) const;
	FText GetSelectedTableText() const;
	FReply RefreshCurrentTable();

	void BuildTableView();
	void BuildBaseRows(UDataTable& Table);
	void BuildRelationshipOverlays(const UDataTableRelationshipProfile& Profile);
	void RebuildOrderedColumns();
	void RebuildHeader();
	void RebuildColumnOptions();
	void ApplyRowFilter();
	void ApplySort();
	void UpdateSummary();
	void UpdateStats();

	FReply GoBack();
	FReply GoForward();
	bool CanGoBack() const;
	bool CanGoForward() const;
	FNavigationState CaptureNavigationState() const;
	void RestoreNavigationState(const FNavigationState& State);
	void PushHistory(TArray<FNavigationState>& Stack, const FNavigationState& State);
	bool NavigateInViewer(const FDataTableRelationshipRowReference& Reference, bool bRecordHistory);
	FTableOption FindTableOption(const FSoftObjectPath& TablePath) const;

	FReply ToggleFavorite();
	FText GetFavoriteText() const;
	FText GetFavoriteTooltip() const;
	void OnFavoritesOnlyChanged(ECheckBoxState State);
	void OnProfileTablesOnlyChanged(ECheckBoxState State);
	void LoadFavorites();
	void SaveFavorites() const;

	void OnSearchChanged(const FText& SearchText);
	void OnSearchColumnChanged(FColumnOption Option, ESelectInfo::Type SelectInfo);
	TSharedRef<SWidget> GenerateColumnOption(FColumnOption Option) const;
	FText GetSelectedSearchColumnText() const;
	void OnUnresolvedChanged(ECheckBoxState State);
	FReply ToggleReferenceOverlay();
	FReply ToggleReverseOverlay();
	FReply ToggleAutoColumnOrdering();
	FLinearColor GetToggleColor(bool bEnabled) const;
	FSlateColor GetToggleTextColor(bool bEnabled) const;
	FLinearColor GetNavigationColor(bool bEnabled) const;
	FSlateColor GetNavigationTextColor(bool bEnabled) const;
	FLinearColor GetNavigationUnderlineColor(bool bEnabled) const;

	TSharedRef<SWidget> BuildColumnVisibilityMenu();
	void SetAllColumnsVisible(bool bVisible);
	void ToggleColumnVisibility(FName ColumnName);
	bool IsColumnVisible(FName ColumnName) const;
	TArray<FName> GetVisibleColumns() const;
	FOptionalSize GetTableContentWidth() const;

	void OnSort(EColumnSortPriority::Type Priority, const FName& ColumnName, EColumnSortMode::Type Mode);
	EColumnSortMode::Type GetSortMode(FName ColumnName) const;

	TSharedRef<ITableRow> GenerateViewerRow(FViewerRow Row, const TSharedRef<STableViewBase>& OwnerTable);
	void OnViewerRowSelectionChanged(FViewerRow Row, ESelectInfo::Type SelectInfo);
	void OnCellInteracted(FViewerRow Row, FName ColumnName, bool bContextMenu, bool bOpen);
	TSharedPtr<IToolTip> BuildCellToolTip(FViewerRow Row, FName ColumnName) const;
	void OpenCellContextMenu();
	void PopulateCopyContextMenu(FMenuBuilder& Menu) const;
	void PopulateSourceContextMenu(FMenuBuilder& Menu) const;
	void PopulateReferenceContextMenu(FMenuBuilder& Menu);
	void OpenFocusedCandidate();
	void OpenFocusedCandidateInStockEditor();
	void OpenCandidateMenu(const TArray<FDataTableRelationshipViewerCandidate>& Candidates);
	void OpenCandidateInStockEditorMenu(const TArray<FDataTableRelationshipViewerCandidate>& Candidates);
	bool CanOpenFocusedCandidate() const;
	void OpenCurrentRowInStockEditor() const;
	void OpenReferenceInStockEditor(const FDataTableRelationshipRowReference& Reference) const;
	void CopyFocusedCell() const;
	void CopyFocusedRowName() const;
	void ShowFocusedCellDetail() const;
	FReply ExportCsv();
	FReply OpenImportSource();
	FReply CopyRelationshipDraft();
	void RecomputeAutoColumnWidths();
	void OnColumnWidthChanged(float NewWidth, FName ColumnName);

	void RebuildDiagnosticItems();
	void ApplyDiagnosticFilter();
	TSharedRef<ITableRow> GenerateDiagnosticRow(
		TSharedPtr<FDataTableRelationshipInspectorItem> Item,
		const TSharedRef<STableViewBase>& OwnerTable) const;
	void OnDiagnosticDoubleClicked(TSharedPtr<FDataTableRelationshipInspectorItem> Item) const;
	void NavigateToRow(const FDataTableRelationshipRowReference& Reference) const;
	void SetWarning(FString Message);
	EVisibility GetWarningVisibility() const;

	static FName MakeForwardColumn(FName RelationshipId);
	static FName MakeReverseColumn(FName RelationshipId);
	static bool IsForwardColumn(FName ColumnName);
	static bool IsReverseColumn(FName ColumnName);
	static FName ExtractRootColumn(const FString& PropertyPath);
	static FString ExportPropertyValue(const FProperty& Property, const uint8* RowData);
	static FString FormatCandidateLabel(const FDataTableRelationshipRowReference& Reference, const FString& Preview);

	TStrongObjectPtr<UDataTableRelationshipProfile> SelectedProfile;
	TStrongObjectPtr<UDataTable> ActiveTable;
	FDataTableRelationshipEvaluationResult LastResult;

	TArray<FTableOption> AllTableOptions;
	TArray<FTableOption> FilteredTableOptions;
	FTableOption SelectedTable;
	FString TableFilterLower;
	TSet<FString> FavoriteTablePaths;
	bool bFavoritesOnly = false;
	bool bProfileTablesOnly = false;

	TArray<FViewerRow> AllRows;
	TArray<FViewerRow> FilteredRows;
	TArray<FName> BaseColumns;
	TArray<FName> OrderedColumns;
	TSet<FName> HiddenColumns;
	TMap<FName, float> AutoColumnWidths;
	TMap<FName, float> ColumnWidthOverrides;
	TMap<FName, FName> ForwardRelationshipByColumn;
	TMap<FName, FName> ReverseRelationshipByColumn;
	TMap<FName, FName> OverlayAnchorByColumn;
	TArray<FColumnOption> SearchColumnOptions;
	FColumnOption SelectedSearchColumn;
	FString SearchLower;
	bool bUnresolvedOnly = false;
	bool bShowReferenceOverlay = true;
	bool bShowReverseOverlay = true;
	bool bAutoColumnOrdering = true;
	FName SortColumn = NAME_None;
	EColumnSortMode::Type SortMode = EColumnSortMode::None;

	FViewerRow FocusedRow;
	FName FocusedColumn = NAME_None;
	TOptional<FName> PendingFocusRow;
	TArray<FNavigationState> BackHistory;
	TArray<FNavigationState> ForwardHistory;
	bool bRestoringHistory = false;

	TArray<TSharedPtr<FDataTableRelationshipInspectorItem>> AllDiagnosticItems;
	TArray<TSharedPtr<FDataTableRelationshipInspectorItem>> FilteredDiagnosticItems;

	TSharedPtr<SComboBox<FTableOption>> TableCombo;
	TSharedPtr<SEditableTextBox> TableFilterBox;
	TSharedPtr<SEditableTextBox> SearchBox;
	TSharedPtr<SComboBox<FColumnOption>> SearchColumnCombo;
	TSharedPtr<SComboButton> ColumnVisibilityButton;
	TSharedPtr<SHeaderRow> HeaderRow;
	TSharedPtr<SListView<FViewerRow>> RowList;
	TSharedPtr<SListView<TSharedPtr<FDataTableRelationshipInspectorItem>>> DiagnosticList;
	TSharedPtr<STextBlock> SummaryText;
	TSharedPtr<STextBlock> StatsText;
	TSharedPtr<STextBlock> WarningText;
	FString WarningMessage;
};
