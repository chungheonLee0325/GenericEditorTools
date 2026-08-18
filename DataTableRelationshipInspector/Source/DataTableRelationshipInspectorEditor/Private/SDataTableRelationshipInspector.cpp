#include "SDataTableRelationshipInspector.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "DataTableEditorUtils.h"
#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "Engine/DataTable.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "IDesktopPlatform.h"
#include "EditorFramework/AssetImportData.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/FieldIterator.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SDataTableRelationshipInspector"

namespace
{
	const FName RowNameColumn(TEXT("RowName"));
	const TCHAR* FavoriteConfigSection = TEXT("DataTableRelationshipInspector");
	const TCHAR* FavoriteConfigKey = TEXT("FavoriteTablePaths");
	constexpr int32 MaxNavigationHistory = 100;
	constexpr float CandidateMenuMaxHeight = 480.0f;

	FString FormatReference(const FDataTableRelationshipRowReference& Reference)
	{
		if (Reference.TablePath.IsNull())
		{
			return FString();
		}
		FString Result = Reference.TablePath.GetAssetName();
		if (!Reference.RowName.IsNone())
		{
			Result += TEXT(".") + Reference.RowName.ToString();
		}
		if (!Reference.PropertyPath.IsEmpty())
		{
			Result += TEXT(".") + Reference.PropertyPath;
		}
		if (Reference.ArrayIndex != INDEX_NONE)
		{
			Result += FString::Printf(TEXT("[%d]"), Reference.ArrayIndex);
		}
		return Result;
	}

	FString GetMatchStatus(EDataTableRelationshipMatchStatus Status)
	{
		switch (Status)
		{
		case EDataTableRelationshipMatchStatus::Resolved:
			return TEXT("Resolved");
		case EDataTableRelationshipMatchStatus::OptionalNull:
			return TEXT("Optional null");
		case EDataTableRelationshipMatchStatus::MissingTarget:
			return TEXT("Missing target");
		case EDataTableRelationshipMatchStatus::AmbiguousTarget:
			return TEXT("Ambiguous target");
		default:
			return TEXT("Unknown");
		}
	}

	FLinearColor GetStatusColor(const FString& Status)
	{
		if (Status == TEXT("Resolved"))
		{
			return FLinearColor(0.35f, 0.85f, 0.45f);
		}
		if (Status == TEXT("Optional null") || Status == TEXT("Info"))
		{
			return FLinearColor(0.55f, 0.72f, 0.95f);
		}
		if (Status == TEXT("Warning") || Status == TEXT("Ambiguous target"))
		{
			return FLinearColor(1.0f, 0.75f, 0.25f);
		}
		return FLinearColor(1.0f, 0.35f, 0.30f);
	}

	bool TryParseNumber(const FString& Text, double& OutNumber)
	{
		FString Clean = Text.TrimStartAndEnd();
		if (Clean.StartsWith(TEXT("\"")) && Clean.EndsWith(TEXT("\"")) && Clean.Len() >= 2)
		{
			Clean = Clean.Mid(1, Clean.Len() - 2);
		}
		Clean.ReplaceInline(TEXT(","), TEXT(""));
		return LexTryParseString(OutNumber, *Clean);
	}

	int32 CompareCellText(const FString& Left, const FString& Right)
	{
		double LeftNumber = 0.0;
		double RightNumber = 0.0;
		const bool bLeftNumber = TryParseNumber(Left, LeftNumber);
		const bool bRightNumber = TryParseNumber(Right, RightNumber);
		if (bLeftNumber && bRightNumber)
		{
			return LeftNumber < RightNumber ? -1 : LeftNumber > RightNumber ? 1 : 0;
		}
		if (bLeftNumber != bRightNumber)
		{
			return bLeftNumber ? -1 : 1;
		}
		return Left.Compare(Right, ESearchCase::IgnoreCase);
	}

	void AppendCellText(TMap<FName, FString>& Cells, FName ColumnName, const FString& Text)
	{
		if (Text.IsEmpty())
		{
			return;
		}
		FString& Existing = Cells.FindOrAdd(ColumnName);
		if (!Existing.IsEmpty())
		{
			Existing += LINE_TERMINATOR;
		}
		Existing += Text;
	}

	FString EscapeCsv(const FString& Value)
	{
		FString Escaped = Value;
		Escaped.ReplaceInline(TEXT("\""), TEXT("\"\""));
		if (Escaped.Contains(TEXT(",")) || Escaped.Contains(TEXT("\"")) ||
			Escaped.Contains(TEXT("\n")) || Escaped.Contains(TEXT("\r")))
		{
			Escaped = FString::Printf(TEXT("\"%s\""), *Escaped);
		}
		return Escaped;
	}

	FLinearColor GetCellBackground(FName ColumnName)
	{
		const FString Name = ColumnName.ToString();
		if (Name.EndsWith(TEXT("__REF")))
		{
			return FLinearColor(0.24f, 0.14f, 0.05f, 0.55f);
		}
		if (Name.EndsWith(TEXT("__REV")))
		{
			return FLinearColor(0.24f, 0.10f, 0.20f, 0.60f);
		}
		return FLinearColor::Transparent;
	}

	FSlateColor GetCellForeground(FName ColumnName)
	{
		const FString Name = ColumnName.ToString();
		if (Name.EndsWith(TEXT("__REF")))
		{
			return FSlateColor(FLinearColor(1.0f, 0.82f, 0.45f));
		}
		if (Name.EndsWith(TEXT("__REV")))
		{
			return FSlateColor(FLinearColor(1.0f, 0.70f, 0.88f));
		}
		return FSlateColor::UseForeground();
	}

	DECLARE_DELEGATE_FourParams(
		FOnRelationshipCellInteracted,
		TSharedPtr<FDataTableRelationshipViewerRow>,
		FName,
		bool,
		bool);
	DECLARE_DELEGATE_RetVal_TwoParams(
		TSharedPtr<IToolTip>,
		FOnBuildRelationshipCellToolTip,
		TSharedPtr<FDataTableRelationshipViewerRow>,
		FName);

	class SDataTableRelationshipViewerRow final
		: public SMultiColumnTableRow<TSharedPtr<FDataTableRelationshipViewerRow>>
	{
	public:
		SLATE_BEGIN_ARGS(SDataTableRelationshipViewerRow) {}
			SLATE_ARGUMENT(TSharedPtr<FDataTableRelationshipViewerRow>, Row)
			SLATE_EVENT(FOnRelationshipCellInteracted, OnCellInteracted)
			SLATE_EVENT(FOnBuildRelationshipCellToolTip, OnBuildToolTip)
		SLATE_END_ARGS()

		void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& OwnerTable)
		{
			Row = Args._Row;
			OnCellInteracted = Args._OnCellInteracted;
			OnBuildToolTip = Args._OnBuildToolTip;
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments(), OwnerTable);
		}

	private:
		using FSuperRowType = SMultiColumnTableRow<TSharedPtr<FDataTableRelationshipViewerRow>>;

		virtual FReply OnMouseButtonDoubleClick(
			const FGeometry& Geometry,
			const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() == EKeys::LeftMouseButton &&
				OnCellInteracted.IsBound() && Row.IsValid() && !PressedColumn.IsNone())
			{
				OnCellInteracted.Execute(Row, PressedColumn, false, true);
				return FReply::Handled();
			}
			return FSuperRowType::OnMouseButtonDoubleClick(Geometry, Event);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			const FString Value = Row.IsValid() ? Row->CellValues.FindRef(ColumnName) : FString();
			const TSharedPtr<IToolTip> ToolTip = OnBuildToolTip.IsBound() && Row.IsValid()
				? OnBuildToolTip.Execute(Row, ColumnName)
				: nullptr;

			return SNew(SBorder)
				.Padding(FMargin(3.0f, 1.0f))
				.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
				.BorderBackgroundColor(GetCellBackground(ColumnName))
				.OnMouseButtonDown_Lambda([this, ColumnName](const FGeometry&, const FPointerEvent& Event)
				{
					if (!OnCellInteracted.IsBound() || !Row.IsValid())
					{
						return FReply::Unhandled();
					}
					if (Event.GetEffectingButton() == EKeys::RightMouseButton)
					{
						PressedColumn = ColumnName;
						OnCellInteracted.Execute(Row, ColumnName, true, false);
						return FReply::Handled();
					}
					if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
					{
						PressedColumn = ColumnName;
						OnCellInteracted.Execute(Row, ColumnName, false, false);
					}
					return FReply::Unhandled();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(Value))
					.ColorAndOpacity(GetCellForeground(ColumnName))
					.ToolTip(ToolTip)
				];
		}

		TSharedPtr<FDataTableRelationshipViewerRow> Row;
		FOnRelationshipCellInteracted OnCellInteracted;
		FOnBuildRelationshipCellToolTip OnBuildToolTip;
		FName PressedColumn = NAME_None;
	};

	class SDataTableRelationshipDiagnosticRow final
		: public SMultiColumnTableRow<TSharedPtr<FDataTableRelationshipInspectorItem>>
	{
	public:
		SLATE_BEGIN_ARGS(SDataTableRelationshipDiagnosticRow) {}
			SLATE_ARGUMENT(TSharedPtr<FDataTableRelationshipInspectorItem>, Item)
		SLATE_END_ARGS()

		void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& OwnerTable)
		{
			Item = Args._Item;
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments(), OwnerTable);
		}

	private:
		using FSuperRowType = SMultiColumnTableRow<TSharedPtr<FDataTableRelationshipInspectorItem>>;

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			FString Value;
			if (Item.IsValid())
			{
				if (ColumnName == TEXT("Status")) Value = Item->Status;
				else if (ColumnName == TEXT("Relationship")) Value = Item->RelationshipId.ToString();
				else if (ColumnName == TEXT("Source")) Value = Item->Source;
				else if (ColumnName == TEXT("Key")) Value = Item->Key;
				else if (ColumnName == TEXT("Target")) Value = Item->Target;
				else if (ColumnName == TEXT("Message")) Value = Item->Message;
			}
			return SNew(STextBlock)
				.Text(FText::FromString(Value))
				.ToolTipText(FText::FromString(Value))
				.ColorAndOpacity(ColumnName == TEXT("Status") && Item.IsValid()
					? FSlateColor(GetStatusColor(Item->Status))
					: FSlateColor::UseForeground());
		}

		TSharedPtr<FDataTableRelationshipInspectorItem> Item;
	};
}

SDataTableRelationshipInspector::~SDataTableRelationshipInspector()
{
	ActiveTable.Reset();
	SelectedProfile.Reset();
}

// 프로필 선택, DataTable 목록, read-only grid, 진단 패널을 하나의 탭에 배치한다.
void SDataTableRelationshipInspector::Construct(const FArguments& InArgs)
{
	LoadFavorites();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
		.Padding(6.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("ProfileLabel", "Relationship Profile"))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SObjectPropertyEntryBox)
					.AllowedClass(UDataTableRelationshipProfile::StaticClass())
					.ObjectPath(this, &SDataTableRelationshipInspector::GetProfileObjectPath)
					.OnObjectChanged(this, &SDataTableRelationshipInspector::OnProfileChanged)
					.AllowClear(true)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(5.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("OpenProfile", "Open Profile"))
					.IsEnabled_Lambda([this]() { return SelectedProfile.IsValid(); })
					.OnClicked(this, &SDataTableRelationshipInspector::OpenProfile)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("Scan", "Scan"))
					.ToolTipText(LOCTEXT("ScanTip", "Re-evaluate the selected profile and rebuild table overlays."))
					.IsEnabled_Lambda([this]() { return SelectedProfile.IsValid(); })
					.OnClicked(this, &SDataTableRelationshipInspector::ScanProfile)
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 5.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("TableLabel", "DataTable"))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(0.25f)
				[
					SAssignNew(TableFilterBox, SEditableTextBox)
					.HintText(LOCTEXT("TableSearchHint", "Search table alias or path"))
					.OnTextChanged(this, &SDataTableRelationshipInspector::OnTableFilterTextChanged)
				]

				+ SHorizontalBox::Slot()
				.FillWidth(0.45f)
				.Padding(5.0f, 0.0f)
				[
					SAssignNew(TableCombo, SComboBox<FTableOption>)
					.OptionsSource(&FilteredTableOptions)
					.OnGenerateWidget(this, &SDataTableRelationshipInspector::GenerateTableOption)
					.OnSelectionChanged(this, &SDataTableRelationshipInspector::OnTableSelectionChanged)
					[
						SNew(STextBlock).Text(this, &SDataTableRelationshipInspector::GetSelectedTableText)
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("NoBorder"))
					.ContentPadding(FMargin(0.0f))
					.ToolTipText(LOCTEXT("BackTip", "Go back (Alt+Left, Ctrl+Z, or the mouse Back button)."))
					.IsEnabled(this, &SDataTableRelationshipInspector::CanGoBack)
					.OnClicked(this, &SDataTableRelationshipInspector::GoBack)
					[
						SNew(SBorder)
						.Padding(FMargin(10.0f, 4.0f, 10.0f, 2.0f))
						.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
						.BorderBackgroundColor_Lambda([this]() { return GetNavigationColor(CanGoBack()); })
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("Back", "← Back"))
								.ColorAndOpacity_Lambda([this]() { return GetNavigationTextColor(CanGoBack()); })
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f, 0.0f, 0.0f)
							[
								SNew(SBorder)
								.Padding(FMargin(0.0f, 1.0f))
								.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
								.BorderBackgroundColor_Lambda([this]() { return GetNavigationUnderlineColor(CanGoBack()); })
							]
						]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("NoBorder"))
					.ContentPadding(FMargin(0.0f))
					.ToolTipText(LOCTEXT("ForwardTip", "Go forward (Alt+Right, Ctrl+Y, or the mouse Forward button)."))
					.IsEnabled(this, &SDataTableRelationshipInspector::CanGoForward)
					.OnClicked(this, &SDataTableRelationshipInspector::GoForward)
					[
						SNew(SBorder)
						.Padding(FMargin(10.0f, 4.0f, 10.0f, 2.0f))
						.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
						.BorderBackgroundColor_Lambda([this]() { return GetNavigationColor(CanGoForward()); })
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("Forward", "Forward →"))
								.ColorAndOpacity_Lambda([this]() { return GetNavigationTextColor(CanGoForward()); })
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f, 0.0f, 0.0f)
							[
								SNew(SBorder)
								.Padding(FMargin(0.0f, 1.0f))
								.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
								.BorderBackgroundColor_Lambda([this]() { return GetNavigationUnderlineColor(CanGoForward()); })
							]
						]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("RefreshTable", "Refresh list"))
					.ToolTipText(LOCTEXT("RefreshTableTip", "Refresh the project DataTable list and rebuild the current table view."))
					.OnClicked(this, &SDataTableRelationshipInspector::RefreshCurrentTable)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f)
				[
					SNew(SButton)
					.Text(this, &SDataTableRelationshipInspector::GetFavoriteText)
					.ToolTipText(this, &SDataTableRelationshipInspector::GetFavoriteTooltip)
					.IsEnabled_Lambda([this]() { return SelectedTable.IsValid(); })
					.OnClicked(this, &SDataTableRelationshipInspector::ToggleFavorite)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]() { return bProfileTablesOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged(this, &SDataTableRelationshipInspector::OnProfileTablesOnlyChanged)
					[
						SNew(STextBlock).Text(LOCTEXT("ProfileTablesOnly", "Profile tables only"))
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]() { return bFavoritesOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged(this, &SDataTableRelationshipInspector::OnFavoritesOnlyChanged)
					[
						SNew(STextBlock).Text(LOCTEXT("FavoritesOnly", "Favorites only"))
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 5.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("SearchLabel", "Search"))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(0.48f)
				[
					SAssignNew(SearchBox, SEditableTextBox)
					.HintText(LOCTEXT("SearchHint", "Filter by visible cell text"))
					.OnTextChanged(this, &SDataTableRelationshipInspector::OnSearchChanged)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(5.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("SearchColumnLabel", "Search column"))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(0.18f)
				.Padding(5.0f, 0.0f)
				[
					SAssignNew(SearchColumnCombo, SComboBox<FColumnOption>)
					.OptionsSource(&SearchColumnOptions)
					.OnGenerateWidget(this, &SDataTableRelationshipInspector::GenerateColumnOption)
					.OnSelectionChanged(this, &SDataTableRelationshipInspector::OnSearchColumnChanged)
					[
						SNew(STextBlock).Text(this, &SDataTableRelationshipInspector::GetSelectedSearchColumnText)
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SAssignNew(ColumnVisibilityButton, SComboButton)
					.OnGetMenuContent(this, &SDataTableRelationshipInspector::BuildColumnVisibilityMenu)
					.ButtonContent()
					[
						SNew(STextBlock).Text(LOCTEXT("Columns", "Columns"))
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("NoBorder"))
					.ContentPadding(FMargin(0.0f))
					.ToolTipText(LOCTEXT("ReferenceOverlayTip", "Show or hide forward relationship preview columns."))
					.OnClicked(this, &SDataTableRelationshipInspector::ToggleReferenceOverlay)
					[
						SNew(SBorder)
						.Padding(FMargin(10.0f, 4.0f))
						.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
						.BorderBackgroundColor_Lambda([this]() { return GetToggleColor(bShowReferenceOverlay); })
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ReferenceOverlay", "References"))
							.ColorAndOpacity_Lambda([this]() { return GetToggleTextColor(bShowReferenceOverlay); })
						]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("NoBorder"))
					.ContentPadding(FMargin(0.0f))
					.ToolTipText(LOCTEXT("ReverseOverlayTip", "Show or hide reverse relationship preview columns."))
					.OnClicked(this, &SDataTableRelationshipInspector::ToggleReverseOverlay)
					[
						SNew(SBorder)
						.Padding(FMargin(10.0f, 4.0f))
						.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
						.BorderBackgroundColor_Lambda([this]() { return GetToggleColor(bShowReverseOverlay); })
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ReverseOverlay", "Reverse"))
							.ColorAndOpacity_Lambda([this]() { return GetToggleTextColor(bShowReverseOverlay); })
						]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("NoBorder"))
					.ContentPadding(FMargin(0.0f))
					.ToolTipText(LOCTEXT("AutoOrderTip", "Place relationship overlays beside their source key columns."))
					.OnClicked(this, &SDataTableRelationshipInspector::ToggleAutoColumnOrdering)
					[
						SNew(SBorder)
						.Padding(FMargin(10.0f, 4.0f))
						.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
						.BorderBackgroundColor_Lambda([this]() { return GetToggleColor(bAutoColumnOrdering); })
						[
							SNew(STextBlock)
							.Text(LOCTEXT("AutoOrder", "Auto order"))
							.ColorAndOpacity_Lambda([this]() { return GetToggleTextColor(bAutoColumnOrdering); })
						]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f)
				[
					SNew(SCheckBox)
					.OnCheckStateChanged(this, &SDataTableRelationshipInspector::OnUnresolvedChanged)
					[
						SNew(STextBlock).Text(LOCTEXT("UnresolvedOnly", "Unresolved only"))
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("ExportCsv", "Export CSV"))
					.IsEnabled_Lambda([this]() { return !FilteredRows.IsEmpty(); })
					.OnClicked(this, &SDataTableRelationshipInspector::ExportCsv)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("OpenSource", "Open source"))
					.ToolTipText(LOCTEXT("OpenSourceTip", "Open the DataTable's first import source file in its default application."))
					.IsEnabled_Lambda([this]() { return ActiveTable.IsValid() && ActiveTable->AssetImportData != nullptr; })
					.OnClicked(this, &SDataTableRelationshipInspector::OpenImportSource)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("CopyRuleDraft", "Copy relation draft"))
					.ToolTipText(LOCTEXT("CopyRuleDraftTip", "Copy a profile relationship template for the focused source column."))
					.IsEnabled_Lambda([this]() { return SelectedTable.IsValid() && !FocusedColumn.IsNone(); })
					.OnClicked(this, &SDataTableRelationshipInspector::CopyRelationshipDraft)
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 5.0f)
			[
				SAssignNew(SummaryText, STextBlock)
				.Text(LOCTEXT("NoProfile", "Choose a relationship profile."))
				.AutoWrapText(true)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 5.0f)
			[
				SNew(SBorder)
				.Padding(6.0f)
				.BorderBackgroundColor(FLinearColor(0.55f, 0.15f, 0.15f, 0.9f))
				.Visibility(this, &SDataTableRelationshipInspector::GetWarningVisibility)
				[
					SAssignNew(WarningText, STextBlock)
					.ColorAndOpacity(FLinearColor::White)
					.AutoWrapText(true)
				]
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.DarkGroupBorder")))
				[
					SNew(SScrollBox)
					.Orientation(Orient_Horizontal)
					+ SScrollBox::Slot()
					[
						SNew(SBox)
						.WidthOverride(this, &SDataTableRelationshipInspector::GetTableContentWidth)
						[
							SAssignNew(RowList, SListView<FViewerRow>)
							.ListItemsSource(&FilteredRows)
							.OnGenerateRow(this, &SDataTableRelationshipInspector::GenerateViewerRow)
							.OnSelectionChanged(this, &SDataTableRelationshipInspector::OnViewerRowSelectionChanged)
							.SelectionMode(ESelectionMode::Single)
							.HeaderRow(SAssignNew(HeaderRow, SHeaderRow))
						]
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 4.0f)
			[
				SAssignNew(StatsText, STextBlock)
				.Text(LOCTEXT("NoRows", "No table selected."))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SExpandableArea)
				.InitiallyCollapsed(true)
				.HeaderContent()
				[
					SNew(STextBlock).Text(LOCTEXT("Diagnostics", "Relationship diagnostics"))
				]
				.BodyContent()
				[
					SNew(SBox)
					.HeightOverride(190.0f)
					[
						SAssignNew(DiagnosticList, SListView<TSharedPtr<FDataTableRelationshipInspectorItem>>)
						.ListItemsSource(&FilteredDiagnosticItems)
						.OnGenerateRow(this, &SDataTableRelationshipInspector::GenerateDiagnosticRow)
						.OnMouseButtonDoubleClick(this, &SDataTableRelationshipInspector::OnDiagnosticDoubleClicked)
						.SelectionMode(ESelectionMode::Single)
						.HeaderRow
						(
							SNew(SHeaderRow)
							+ SHeaderRow::Column(TEXT("Status")).DefaultLabel(LOCTEXT("StatusColumn", "Status")).FillWidth(0.10f)
							+ SHeaderRow::Column(TEXT("Relationship")).DefaultLabel(LOCTEXT("RelationshipColumn", "Relationship")).FillWidth(0.13f)
							+ SHeaderRow::Column(TEXT("Source")).DefaultLabel(LOCTEXT("SourceColumn", "Source")).FillWidth(0.20f)
							+ SHeaderRow::Column(TEXT("Key")).DefaultLabel(LOCTEXT("KeyColumn", "Key")).FillWidth(0.14f)
							+ SHeaderRow::Column(TEXT("Target")).DefaultLabel(LOCTEXT("TargetColumn", "Target")).FillWidth(0.20f)
							+ SHeaderRow::Column(TEXT("Message")).DefaultLabel(LOCTEXT("MessageColumn", "Preview / Diagnostic")).FillWidth(0.23f)
						)
					]
				]
			]
		]
	];
	RefreshTableOptions();
}

FString SDataTableRelationshipInspector::GetProfileObjectPath() const
{
	return SelectedProfile.IsValid() ? FSoftObjectPath(SelectedProfile.Get()).ToString() : FString();
}

// 프로필이 바뀌면 이전 평가/선택/탐색 상태를 버리고 새 관계를 계산한다.
void SDataTableRelationshipInspector::OnProfileChanged(const FAssetData& AssetData)
{
	SetWarning(FString());
	SelectedProfile.Reset(Cast<UDataTableRelationshipProfile>(AssetData.GetAsset()));
	ActiveTable.Reset();
	LastResult = {};
	AllRows.Reset();
	FilteredRows.Reset();
	AllDiagnosticItems.Reset();
	FilteredDiagnosticItems.Reset();
	BackHistory.Reset();
	ForwardHistory.Reset();
	if (SelectedProfile.IsValid())
	{
		LastResult = FDataTableRelationshipEvaluator::Evaluate(*SelectedProfile.Get());
	}
	RebuildDiagnosticItems();
	RefreshTableOptions();
	UpdateSummary();
}

FReply SDataTableRelationshipInspector::OpenProfile()
{
	if (SelectedProfile.IsValid() && GEditor)
	{
		if (UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			Subsystem->OpenEditorForAsset(SelectedProfile.Get());
		}
	}
	return FReply::Handled();
}

FReply SDataTableRelationshipInspector::ScanProfile()
{
	SetWarning(FString());
	if (SelectedProfile.IsValid())
	{
		LastResult = FDataTableRelationshipEvaluator::Evaluate(*SelectedProfile.Get());
		RebuildDiagnosticItems();
		RefreshTableOptions();
		BuildTableView();
		UpdateSummary();
	}
	return FReply::Handled();
}

// 프로필 테이블과 Asset Registry의 프로젝트 DataTable을 합쳐 선택 목록을 만든다.
void SDataTableRelationshipInspector::RefreshTableOptions()
{
	const FSoftObjectPath PreviousPath = SelectedTable.IsValid() ? SelectedTable->TablePath : FSoftObjectPath();
	AllTableOptions.Reset();
	TSet<FSoftObjectPath> ProfileTablePaths;
	if (SelectedProfile.IsValid())
	{
		for (const FDataTableRelationshipTable& Table : SelectedProfile->Tables)
		{
			if (Table.Table.IsNull())
			{
				continue;
			}
			FTableOption Option = MakeShared<FDataTableRelationshipViewerTableOption>();
			Option->Alias = Table.Alias;
			Option->TablePath = Table.Table.ToSoftObjectPath();
			Option->bInProfile = true;
			ProfileTablePaths.Add(Option->TablePath);
			Option->DisplayText = FString::Printf(
				TEXT("[Profile] %s — %s (%s)"),
				*Table.Alias.ToString(),
				*Option->TablePath.GetAssetName(),
				*Option->TablePath.GetLongPackageName());
			AllTableOptions.Add(Option);
		}
	}
	if (!bProfileTablesOnly)
	{
		FAssetRegistryModule& AssetRegistryModule =
			FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
		FARFilter Filter;
		Filter.ClassPaths.Add(UDataTable::StaticClass()->GetClassPathName());
		Filter.PackagePaths.Add(TEXT("/Game"));
		Filter.bRecursiveClasses = true;
		Filter.bRecursivePaths = true;
		TArray<FAssetData> Assets;
		AssetRegistryModule.Get().GetAssets(Filter, Assets);
		for (const FAssetData& Asset : Assets)
		{
			const FSoftObjectPath TablePath = Asset.GetSoftObjectPath();
			if (TablePath.IsNull() || ProfileTablePaths.Contains(TablePath))
			{
				continue;
			}
			FTableOption Option = MakeShared<FDataTableRelationshipViewerTableOption>();
			Option->Alias = Asset.AssetName;
			Option->TablePath = TablePath;
			Option->DisplayText = FString::Printf(
				TEXT("%s (%s)"),
				*Asset.AssetName.ToString(),
				*Asset.PackageName.ToString());
			AllTableOptions.Add(Option);
		}
	}
	AllTableOptions.Sort([](const FTableOption& Left, const FTableOption& Right)
	{
		if (!Left.IsValid() || !Right.IsValid()) return Left.IsValid();
		if (Left->bInProfile != Right->bInProfile) return Left->bInProfile;
		return Left->Alias.LexicalLess(Right->Alias);
	});
	ApplyTableOptionFilter();

	SelectedTable = FindTableOption(PreviousPath);
	if (!SelectedTable.IsValid() && !FilteredTableOptions.IsEmpty())
	{
		SelectedTable = FilteredTableOptions[0];
	}
	if (TableCombo.IsValid())
	{
		TableCombo->SetSelectedItem(SelectedTable);
		TableCombo->RefreshOptions();
	}
	BuildTableView();
}

void SDataTableRelationshipInspector::ApplyTableOptionFilter()
{
	FilteredTableOptions.Reset();
	for (const FTableOption& Option : AllTableOptions)
	{
		if (!Option.IsValid())
		{
			continue;
		}
		if (bFavoritesOnly && !FavoriteTablePaths.Contains(Option->TablePath.ToString()))
		{
			continue;
		}
		if (!TableFilterLower.IsEmpty() && !Option->DisplayText.ToLower().Contains(TableFilterLower))
		{
			continue;
		}
		FilteredTableOptions.Add(Option);
	}
	if (TableCombo.IsValid())
	{
		TableCombo->RefreshOptions();
	}
}

void SDataTableRelationshipInspector::OnTableFilterTextChanged(const FText& Text)
{
	TableFilterLower = Text.ToString().TrimStartAndEnd().ToLower();
	ApplyTableOptionFilter();
}

void SDataTableRelationshipInspector::OnProfileTablesOnlyChanged(ECheckBoxState State)
{
	bProfileTablesOnly = State == ECheckBoxState::Checked;
	RefreshTableOptions();
}

void SDataTableRelationshipInspector::OnTableSelectionChanged(FTableOption Option, ESelectInfo::Type SelectInfo)
{
	if (!Option.IsValid() || Option == SelectedTable)
	{
		return;
	}
	if (!bRestoringHistory && SelectedTable.IsValid())
	{
		PushHistory(BackHistory, CaptureNavigationState());
		ForwardHistory.Reset();
	}
	SelectedTable = Option;
	BuildTableView();
}

TSharedRef<SWidget> SDataTableRelationshipInspector::GenerateTableOption(FTableOption Option) const
{
	return SNew(STextBlock).Text(Option.IsValid() ? FText::FromString(Option->DisplayText) : FText::GetEmpty());
}

FText SDataTableRelationshipInspector::GetSelectedTableText() const
{
	return SelectedTable.IsValid()
		? FText::FromString(SelectedTable->DisplayText)
		: LOCTEXT("SelectTable", "Select a DataTable from the profile");
}

FReply SDataTableRelationshipInspector::RefreshCurrentTable()
{
	SetWarning(FString());
	RefreshTableOptions();
	return FReply::Handled();
}

// 현재 DataTable의 기본 행/열을 만들고 관계 overlay를 적용한다.
void SDataTableRelationshipInspector::BuildTableView()
{
	ActiveTable.Reset();
	AllRows.Reset();
	FilteredRows.Reset();
	BaseColumns.Reset();
	OrderedColumns.Reset();
	ForwardRelationshipByColumn.Reset();
	ReverseRelationshipByColumn.Reset();
	OverlayAnchorByColumn.Reset();
	FocusedRow.Reset();
	FocusedColumn = NAME_None;

	if (!SelectedTable.IsValid())
	{
		RebuildHeader();
		UpdateStats();
		return;
	}

	UDataTable* Table = Cast<UDataTable>(SelectedTable->TablePath.TryLoad());
	if (!Table)
	{
		SetWarning(FString::Printf(TEXT("Failed to load DataTable: %s"), *SelectedTable->TablePath.ToString()));
		RebuildHeader();
		UpdateStats();
		return;
	}
	SetWarning(FString());

	ActiveTable.Reset(Table);
	BuildBaseRows(*Table);
	if (SelectedProfile.IsValid())
	{
		BuildRelationshipOverlays(*SelectedProfile.Get());
	}
	RebuildOrderedColumns();
	RecomputeAutoColumnWidths();
	RebuildColumnOptions();
	RebuildHeader();
	ApplyRowFilter();
	UpdateStats();

	if (PendingFocusRow.IsSet() && RowList.IsValid())
	{
		const FName TargetRowName = PendingFocusRow.GetValue();
		PendingFocusRow.Reset();
		if (FViewerRow* Match = FilteredRows.FindByPredicate([&](const FViewerRow& Row)
		{
			return Row.IsValid() && Row->RowName == TargetRowName;
		}))
		{
			RowList->SetSelection(*Match);
			RowList->RequestScrollIntoView(*Match);
			FocusedRow = *Match;
		}
	}
}

void SDataTableRelationshipInspector::BuildBaseRows(UDataTable& Table)
{
	BaseColumns.Add(RowNameColumn);
	const UScriptStruct* RowStruct = Table.GetRowStruct();
	if (!RowStruct)
	{
		return;
	}

	TArray<const FProperty*> Properties;
	for (TFieldIterator<const FProperty> It(RowStruct); It; ++It)
	{
		Properties.Add(*It);
		BaseColumns.Add(It->GetFName());
	}

	TArray<FName> RowNames;
	Table.GetRowMap().GenerateKeyArray(RowNames);
	RowNames.Sort([](const FName& Left, const FName& Right)
	{
		return CompareCellText(Left.ToString(), Right.ToString()) < 0;
	});

	for (const FName& RowName : RowNames)
	{
		const uint8* const* RowDataPointer = Table.GetRowMap().Find(RowName);
		if (!RowDataPointer || !*RowDataPointer)
		{
			continue;
		}
		FViewerRow Row = MakeShared<FDataTableRelationshipViewerRow>();
		Row->RowName = RowName;
		Row->CellValues.Add(RowNameColumn, RowName.ToString());
		for (const FProperty* Property : Properties)
		{
			Row->CellValues.Add(Property->GetFName(), ExportPropertyValue(*Property, *RowDataPointer));
		}
		AllRows.Add(Row);
	}
}

// evaluator 결과를 __REF/__REV 가상 열과 행별 진단 정보로 변환한다.
void SDataTableRelationshipInspector::BuildRelationshipOverlays(
	const UDataTableRelationshipProfile& Profile)
{
	if (!SelectedTable.IsValid())
	{
		return;
	}

	TMap<FName, FViewerRow> RowsByName;
	for (const FViewerRow& Row : AllRows)
	{
		if (Row.IsValid())
		{
			RowsByName.Add(Row->RowName, Row);
		}
	}

	auto FindTablePath = [&Profile](FName Alias) -> FSoftObjectPath
	{
		if (const FDataTableRelationshipTable* Table = Profile.Tables.FindByPredicate(
			[Alias](const FDataTableRelationshipTable& Candidate) { return Candidate.Alias == Alias; }))
		{
			return Table->Table.ToSoftObjectPath();
		}
		return {};
	};

	for (const FDataTableRelationshipDefinition& Relationship : Profile.Relationships)
	{
		const FSoftObjectPath SourcePath = FindTablePath(Relationship.SourceTableAlias);
		const FSoftObjectPath TargetPath = FindTablePath(Relationship.TargetTableAlias);
		if (SourcePath == SelectedTable->TablePath)
		{
			const FName Column = MakeForwardColumn(Relationship.Id);
			ForwardRelationshipByColumn.Add(Column, Relationship.Id);
			OverlayAnchorByColumn.Add(Column, Relationship.SourceKey.IsEmpty()
				? RowNameColumn
				: ExtractRootColumn(Relationship.SourceKey[0].Path));
		}
		if (TargetPath == SelectedTable->TablePath && Relationship.bBuildReverseReferences)
		{
			const FName Column = MakeReverseColumn(Relationship.Id);
			ReverseRelationshipByColumn.Add(Column, Relationship.Id);
			OverlayAnchorByColumn.Add(Column, Relationship.TargetKey.IsEmpty()
				? RowNameColumn
				: ExtractRootColumn(Relationship.TargetKey[0].Path));
		}
	}

	for (const FDataTableRelationshipMatch& Match : LastResult.Matches)
	{
		if (Match.Source.TablePath != SelectedTable->TablePath)
		{
			continue;
		}
		FViewerRow* RowPointer = RowsByName.Find(Match.Source.RowName);
		if (!RowPointer || !RowPointer->IsValid())
		{
			continue;
		}
		FViewerRow Row = *RowPointer;
		const FName Column = MakeForwardColumn(Match.RelationshipId);
		FString Display;
		if (Match.Status == EDataTableRelationshipMatchStatus::Resolved)
		{
			for (int32 TargetIndex = 0; TargetIndex < Match.Targets.Num(); ++TargetIndex)
			{
				const FString Preview = Match.PreviewValues.IsValidIndex(TargetIndex)
					? Match.PreviewValues[TargetIndex]
					: Match.PreviewValues.IsEmpty() ? FString() : FString::Join(Match.PreviewValues, TEXT(" | "));
				const FString Label = FormatCandidateLabel(Match.Targets[TargetIndex], Preview);
				Display += Display.IsEmpty() ? Label : LINE_TERMINATOR + Label;
				FDataTableRelationshipViewerCandidate Candidate;
				Candidate.RelationshipId = Match.RelationshipId;
				Candidate.Reference = Match.Targets[TargetIndex];
				Candidate.Label = Label;
				Row->CandidatesByColumn.FindOrAdd(Column).Add(MoveTemp(Candidate));
			}
		}
		else if (Match.Status == EDataTableRelationshipMatchStatus::OptionalNull)
		{
			Display = TEXT("(optional null)");
		}
		else if (Match.Status == EDataTableRelationshipMatchStatus::MissingTarget)
		{
			Display = FString::Printf(TEXT("Missing: %s"), *Match.KeyDisplay);
			Row->bUnresolved = true;
		}
		else
		{
			Display = FString::Printf(TEXT("Ambiguous: %s"), *Match.KeyDisplay);
			Row->bUnresolved = true;
		}
		AppendCellText(Row->CellValues, Column, Display);
	}

	for (const TPair<FDataTableRelationshipRowReference, TArray<FDataTableRelationshipReverseReference>>& Pair
		: LastResult.ReverseReferences)
	{
		if (Pair.Key.TablePath != SelectedTable->TablePath)
		{
			continue;
		}
		FViewerRow* RowPointer = RowsByName.Find(Pair.Key.RowName);
		if (!RowPointer || !RowPointer->IsValid())
		{
			continue;
		}
		FViewerRow Row = *RowPointer;
		for (const FDataTableRelationshipReverseReference& Reverse : Pair.Value)
		{
			const FName Column = MakeReverseColumn(Reverse.RelationshipId);
			const FString Label = FormatCandidateLabel(Reverse.Source, FString());
			AppendCellText(Row->CellValues, Column, Label);
			FDataTableRelationshipViewerCandidate Candidate;
			Candidate.RelationshipId = Reverse.RelationshipId;
			Candidate.Reference = Reverse.Source;
			Candidate.Label = Label;
			Row->CandidatesByColumn.FindOrAdd(Column).Add(MoveTemp(Candidate));
		}
	}

	for (const FDataTableRelationshipDiagnostic& Diagnostic : LastResult.Diagnostics)
	{
		const FDataTableRelationshipRowReference* Reference = nullptr;
		bool bForward = true;
		if (Diagnostic.Source.TablePath == SelectedTable->TablePath)
		{
			Reference = &Diagnostic.Source;
		}
		else if (Diagnostic.Target.TablePath == SelectedTable->TablePath)
		{
			Reference = &Diagnostic.Target;
			bForward = false;
		}
		if (!Reference || Reference->RowName.IsNone())
		{
			continue;
		}
		if (FViewerRow* RowPointer = RowsByName.Find(Reference->RowName))
		{
			if (RowPointer->IsValid())
			{
				(*RowPointer)->bUnresolved |= Diagnostic.Severity != EDataTableRelationshipDiagnosticSeverity::Info;
				if (!Diagnostic.RelationshipId.IsNone())
				{
					AppendCellText(
						(*RowPointer)->CellValues,
						bForward ? MakeForwardColumn(Diagnostic.RelationshipId) : MakeReverseColumn(Diagnostic.RelationshipId),
						Diagnostic.Message);
				}
			}
		}
	}
}

void SDataTableRelationshipInspector::RebuildOrderedColumns()
{
	OrderedColumns.Reset();
	TArray<FName> ForwardColumns;
	ForwardRelationshipByColumn.GenerateKeyArray(ForwardColumns);
	ForwardColumns.Sort(FNameLexicalLess());
	TArray<FName> ReverseColumns;
	ReverseRelationshipByColumn.GenerateKeyArray(ReverseColumns);
	ReverseColumns.Sort(FNameLexicalLess());

	if (!bAutoColumnOrdering)
	{
		OrderedColumns = BaseColumns;
		if (bShowReferenceOverlay) OrderedColumns.Append(ForwardColumns);
		if (bShowReverseOverlay) OrderedColumns.Append(ReverseColumns);
		return;
	}

	TSet<FName> AddedOverlays;
	for (const FName& BaseColumn : BaseColumns)
	{
		OrderedColumns.Add(BaseColumn);
		for (const FName& Overlay : ForwardColumns)
		{
			if (bShowReferenceOverlay && OverlayAnchorByColumn.FindRef(Overlay) == BaseColumn)
			{
				OrderedColumns.Add(Overlay);
				AddedOverlays.Add(Overlay);
			}
		}
		for (const FName& Overlay : ReverseColumns)
		{
			if (bShowReverseOverlay && OverlayAnchorByColumn.FindRef(Overlay) == BaseColumn)
			{
				OrderedColumns.Add(Overlay);
				AddedOverlays.Add(Overlay);
			}
		}
	}
	for (const FName& Overlay : ForwardColumns)
	{
		if (bShowReferenceOverlay && !AddedOverlays.Contains(Overlay)) OrderedColumns.Add(Overlay);
	}
	for (const FName& Overlay : ReverseColumns)
	{
		if (bShowReverseOverlay && !AddedOverlays.Contains(Overlay)) OrderedColumns.Add(Overlay);
	}
}

void SDataTableRelationshipInspector::RebuildHeader()
{
	if (!HeaderRow.IsValid())
	{
		return;
	}
	HeaderRow->ClearColumns();
	for (const FName& Column : GetVisibleColumns())
	{
		FString Label = Column.ToString();
		if (IsForwardColumn(Column))
		{
			Label = FString::Printf(TEXT("%s →"), *ForwardRelationshipByColumn.FindRef(Column).ToString());
		}
		else if (IsReverseColumn(Column))
		{
			Label = FString::Printf(TEXT("← %s"), *ReverseRelationshipByColumn.FindRef(Column).ToString());
		}
		const float DefaultWidth = Column == RowNameColumn ? 110.0f :
			(IsForwardColumn(Column) || IsReverseColumn(Column)) ? 300.0f : 180.0f;
		const float Width = FMath::Clamp(
			ColumnWidthOverrides.FindRef(Column) > 0.0f
				? ColumnWidthOverrides.FindRef(Column)
				: AutoColumnWidths.FindRef(Column) > 0.0f
					? AutoColumnWidths.FindRef(Column)
					: DefaultWidth,
			90.0f,
			1200.0f);
		HeaderRow->AddColumn(
			SHeaderRow::Column(Column)
			.DefaultLabel(FText::FromString(Label))
			.ManualWidth(Width)
			.OnWidthChanged_Lambda([this, Column](float NewWidth)
			{
				OnColumnWidthChanged(NewWidth, Column);
			})
			.SortMode(this, &SDataTableRelationshipInspector::GetSortMode, Column)
			.OnSort(this, &SDataTableRelationshipInspector::OnSort));
	}
	if (RowList.IsValid())
	{
		RowList->RequestListRefresh();
	}
}

void SDataTableRelationshipInspector::RecomputeAutoColumnWidths()
{
	AutoColumnWidths.Reset();
	for (const FName Column : OrderedColumns)
	{
		int32 MaxCharacters = Column.ToString().Len();
		for (const FViewerRow& Row : AllRows)
		{
			if (!Row.IsValid()) continue;
			TArray<FString> Lines;
			Row->CellValues.FindRef(Column).ParseIntoArrayLines(Lines, false);
			for (const FString& Line : Lines)
			{
				MaxCharacters = FMath::Max(MaxCharacters, Line.Len());
			}
		}
		const float Minimum = Column == RowNameColumn ? 110.0f : 90.0f;
		AutoColumnWidths.Add(Column, FMath::Clamp(24.0f + FMath::Min(MaxCharacters, 120) * 7.0f, Minimum, 840.0f));
	}
}

void SDataTableRelationshipInspector::OnColumnWidthChanged(float NewWidth, FName ColumnName)
{
	ColumnWidthOverrides.Add(ColumnName, FMath::Clamp(NewWidth, 90.0f, 1200.0f));
}

void SDataTableRelationshipInspector::RebuildColumnOptions()
{
	const FName Previous = SelectedSearchColumn.IsValid() ? *SelectedSearchColumn : NAME_None;
	SearchColumnOptions.Reset();
	SearchColumnOptions.Add(MakeShared<FName>(NAME_None));
	for (const FName& Column : OrderedColumns)
	{
		SearchColumnOptions.Add(MakeShared<FName>(Column));
	}
	SelectedSearchColumn = SearchColumnOptions[0];
	for (const FColumnOption& Option : SearchColumnOptions)
	{
		if (Option.IsValid() && *Option == Previous)
		{
			SelectedSearchColumn = Option;
			break;
		}
	}
	if (SearchColumnCombo.IsValid())
	{
		SearchColumnCombo->RefreshOptions();
		SearchColumnCombo->SetSelectedItem(SelectedSearchColumn);
	}
}

void SDataTableRelationshipInspector::ApplyRowFilter()
{
	FilteredRows.Reset();
	const FName SearchColumn = SelectedSearchColumn.IsValid() ? *SelectedSearchColumn : NAME_None;
	const TArray<FName> VisibleColumns = GetVisibleColumns();
	for (const FViewerRow& Row : AllRows)
	{
		if (!Row.IsValid() || (bUnresolvedOnly && !Row->bUnresolved))
		{
			continue;
		}
		if (!SearchLower.IsEmpty())
		{
			bool bMatches = false;
			if (!SearchColumn.IsNone())
			{
				bMatches = Row->CellValues.FindRef(SearchColumn).ToLower().Contains(SearchLower);
			}
			else
			{
				for (const FName& Column : VisibleColumns)
				{
					if (Row->CellValues.FindRef(Column).ToLower().Contains(SearchLower))
					{
						bMatches = true;
						break;
					}
				}
			}
			if (!bMatches)
			{
				continue;
			}
		}
		FilteredRows.Add(Row);
	}
	ApplySort();
	if (RowList.IsValid()) RowList->RequestListRefresh();
	ApplyDiagnosticFilter();
	UpdateStats();
}

void SDataTableRelationshipInspector::ApplySort()
{
	if (SortColumn.IsNone() || SortMode == EColumnSortMode::None)
	{
		return;
	}
	const FName Column = SortColumn;
	const EColumnSortMode::Type Mode = SortMode;
	FilteredRows.StableSort([Column, Mode](const FViewerRow& Left, const FViewerRow& Right)
	{
		if (!Left.IsValid() || !Right.IsValid()) return Left.IsValid();
		const int32 Compare = CompareCellText(Left->CellValues.FindRef(Column), Right->CellValues.FindRef(Column));
		return Mode == EColumnSortMode::Ascending ? Compare < 0 : Compare > 0;
	});
}

void SDataTableRelationshipInspector::UpdateSummary()
{
	if (!SummaryText.IsValid()) return;
	if (!SelectedProfile.IsValid())
	{
		SummaryText->SetText(FText::Format(
			LOCTEXT("BrowseModeSummary", "Browse mode | {0} project DataTables | Choose a relationship profile to enable relationship overlays and validation."),
			FText::AsNumber(AllTableOptions.Num())));
		return;
	}
	int32 Errors = 0;
	int32 Warnings = 0;
	for (const FDataTableRelationshipDiagnostic& Diagnostic : LastResult.Diagnostics)
	{
		Errors += Diagnostic.Severity == EDataTableRelationshipDiagnosticSeverity::Error ? 1 : 0;
		Warnings += Diagnostic.Severity == EDataTableRelationshipDiagnosticSeverity::Warning ? 1 : 0;
	}
	SummaryText->SetText(FText::Format(
		LOCTEXT("Summary", "Resolved {0} | Optional null {1} | Missing {2} | Ambiguous {3} | Errors {4} | Warnings {5}"),
		FText::AsNumber(LastResult.NumResolved), FText::AsNumber(LastResult.NumOptionalNull),
		FText::AsNumber(LastResult.NumMissing), FText::AsNumber(LastResult.NumAmbiguous),
		FText::AsNumber(Errors), FText::AsNumber(Warnings)));
}

void SDataTableRelationshipInspector::UpdateStats()
{
	if (!StatsText.IsValid()) return;
	if (!SelectedTable.IsValid())
	{
		StatsText->SetText(LOCTEXT("NoTableStats", "No table selected."));
		return;
	}
	StatsText->SetText(FText::Format(
		LOCTEXT("Stats", "{0} / {1} rows | {2} visible columns | {3}"),
		FText::AsNumber(FilteredRows.Num()), FText::AsNumber(AllRows.Num()),
		FText::AsNumber(GetVisibleColumns().Num()), FText::FromString(SelectedTable->TablePath.ToString())));
}

// 테이블, 행, 검색 상태를 함께 저장해 브라우저처럼 앞/뒤 이동한다.
FReply SDataTableRelationshipInspector::GoBack()
{
	if (!CanGoBack()) return FReply::Handled();
	PushHistory(ForwardHistory, CaptureNavigationState());
	const FNavigationState State = BackHistory.Pop(EAllowShrinking::No);
	RestoreNavigationState(State);
	return FReply::Handled();
}

FReply SDataTableRelationshipInspector::GoForward()
{
	if (!CanGoForward()) return FReply::Handled();
	PushHistory(BackHistory, CaptureNavigationState());
	const FNavigationState State = ForwardHistory.Pop(EAllowShrinking::No);
	RestoreNavigationState(State);
	return FReply::Handled();
}

bool SDataTableRelationshipInspector::CanGoBack() const { return !BackHistory.IsEmpty(); }
bool SDataTableRelationshipInspector::CanGoForward() const { return !ForwardHistory.IsEmpty(); }

SDataTableRelationshipInspector::FNavigationState SDataTableRelationshipInspector::CaptureNavigationState() const
{
	FNavigationState State;
	if (SelectedTable.IsValid()) State.TablePath = SelectedTable->TablePath;
	if (FocusedRow.IsValid()) State.RowName = FocusedRow->RowName;
	State.ColumnName = FocusedColumn;
	State.SearchText = SearchLower;
	State.SearchColumn = SelectedSearchColumn.IsValid() ? *SelectedSearchColumn : NAME_None;
	State.bUnresolvedOnly = bUnresolvedOnly;
	return State;
}

void SDataTableRelationshipInspector::RestoreNavigationState(const FNavigationState& State)
{
	bRestoringHistory = true;
	SearchLower = State.SearchText;
	bUnresolvedOnly = State.bUnresolvedOnly;
	PendingFocusRow = State.RowName;
	FocusedColumn = State.ColumnName;
	if (SearchBox.IsValid()) SearchBox->SetText(FText::FromString(State.SearchText));
	SelectedTable = FindTableOption(State.TablePath);
	if (TableCombo.IsValid()) TableCombo->SetSelectedItem(SelectedTable);
	BuildTableView();
	for (const FColumnOption& Option : SearchColumnOptions)
	{
		if (Option.IsValid() && *Option == State.SearchColumn)
		{
			SelectedSearchColumn = Option;
			if (SearchColumnCombo.IsValid()) SearchColumnCombo->SetSelectedItem(Option);
			break;
		}
	}
	ApplyRowFilter();
	bRestoringHistory = false;
}

void SDataTableRelationshipInspector::PushHistory(TArray<FNavigationState>& Stack, const FNavigationState& State)
{
	Stack.Add(State);
	if (Stack.Num() > MaxNavigationHistory)
	{
		Stack.RemoveAt(0, Stack.Num() - MaxNavigationHistory);
	}
}

bool SDataTableRelationshipInspector::NavigateInViewer(
	const FDataTableRelationshipRowReference& Reference,
	bool bRecordHistory)
{
	FTableOption Option = FindTableOption(Reference.TablePath);
	if (!Option.IsValid())
	{
		OpenReferenceInStockEditor(Reference);
		return false;
	}
	if (bRecordHistory && SelectedTable.IsValid())
	{
		PushHistory(BackHistory, CaptureNavigationState());
		ForwardHistory.Reset();
	}
	SelectedTable = Option;
	PendingFocusRow = Reference.RowName;
	FocusedColumn = Reference.PropertyPath.IsEmpty() ? RowNameColumn : ExtractRootColumn(Reference.PropertyPath);
	bRestoringHistory = true;
	if (TableCombo.IsValid()) TableCombo->SetSelectedItem(Option);
	BuildTableView();
	bRestoringHistory = false;
	return true;
}

SDataTableRelationshipInspector::FTableOption SDataTableRelationshipInspector::FindTableOption(
	const FSoftObjectPath& TablePath) const
{
	if (TablePath.IsNull()) return nullptr;
	for (const FTableOption& Option : AllTableOptions)
	{
		if (Option.IsValid() && Option->TablePath == TablePath) return Option;
	}
	return nullptr;
}

FReply SDataTableRelationshipInspector::ToggleFavorite()
{
	if (!SelectedTable.IsValid()) return FReply::Handled();
	const FString Path = SelectedTable->TablePath.ToString();
	if (FavoriteTablePaths.Contains(Path)) FavoriteTablePaths.Remove(Path);
	else FavoriteTablePaths.Add(Path);
	SaveFavorites();
	ApplyTableOptionFilter();
	return FReply::Handled();
}

FText SDataTableRelationshipInspector::GetFavoriteText() const
{
	return SelectedTable.IsValid() && FavoriteTablePaths.Contains(SelectedTable->TablePath.ToString())
		? LOCTEXT("FavoriteOn", "★") : LOCTEXT("FavoriteOff", "☆");
}

FText SDataTableRelationshipInspector::GetFavoriteTooltip() const
{
	if (!SelectedTable.IsValid())
	{
		return LOCTEXT("FavoriteUnavailableTip", "Select a DataTable first.");
	}
	return FavoriteTablePaths.Contains(SelectedTable->TablePath.ToString())
		? LOCTEXT("RemoveFavoriteTip", "Remove the current DataTable from favorites.")
		: LOCTEXT("AddFavoriteTip", "Add the current DataTable to favorites.");
}

void SDataTableRelationshipInspector::OnFavoritesOnlyChanged(ECheckBoxState State)
{
	bFavoritesOnly = State == ECheckBoxState::Checked;
	ApplyTableOptionFilter();
}

void SDataTableRelationshipInspector::LoadFavorites()
{
	TArray<FString> Paths;
	if (GConfig) GConfig->GetArray(FavoriteConfigSection, FavoriteConfigKey, Paths, GEditorPerProjectIni);
	FavoriteTablePaths.Append(Paths);
}

void SDataTableRelationshipInspector::SaveFavorites() const
{
	if (!GConfig) return;
	TArray<FString> Paths = FavoriteTablePaths.Array();
	Paths.Sort();
	GConfig->SetArray(FavoriteConfigSection, FavoriteConfigKey, Paths, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);
}

void SDataTableRelationshipInspector::OnSearchChanged(const FText& SearchText)
{
	SearchLower = SearchText.ToString().TrimStartAndEnd().ToLower();
	ApplyRowFilter();
}

void SDataTableRelationshipInspector::OnSearchColumnChanged(FColumnOption Option, ESelectInfo::Type SelectInfo)
{
	SelectedSearchColumn = Option;
	ApplyRowFilter();
}

TSharedRef<SWidget> SDataTableRelationshipInspector::GenerateColumnOption(FColumnOption Option) const
{
	return SNew(STextBlock).Text(!Option.IsValid() || Option->IsNone()
		? LOCTEXT("AllColumns", "All columns") : FText::FromName(*Option));
}

FText SDataTableRelationshipInspector::GetSelectedSearchColumnText() const
{
	return !SelectedSearchColumn.IsValid() || SelectedSearchColumn->IsNone()
		? LOCTEXT("AllColumnsCurrent", "All columns") : FText::FromName(*SelectedSearchColumn);
}

void SDataTableRelationshipInspector::OnUnresolvedChanged(ECheckBoxState State)
{
	bUnresolvedOnly = State == ECheckBoxState::Checked;
	ApplyRowFilter();
}

FReply SDataTableRelationshipInspector::ToggleReferenceOverlay()
{
	bShowReferenceOverlay = !bShowReferenceOverlay;
	RebuildOrderedColumns(); RebuildColumnOptions(); RebuildHeader(); ApplyRowFilter();
	return FReply::Handled();
}

FReply SDataTableRelationshipInspector::ToggleReverseOverlay()
{
	bShowReverseOverlay = !bShowReverseOverlay;
	RebuildOrderedColumns(); RebuildColumnOptions(); RebuildHeader(); ApplyRowFilter();
	return FReply::Handled();
}

FReply SDataTableRelationshipInspector::ToggleAutoColumnOrdering()
{
	bAutoColumnOrdering = !bAutoColumnOrdering;
	RebuildOrderedColumns(); RebuildColumnOptions(); RebuildHeader(); ApplyRowFilter();
	return FReply::Handled();
}

FLinearColor SDataTableRelationshipInspector::GetToggleColor(bool bEnabled) const
{
	return bEnabled ? FLinearColor(0.12f, 0.42f, 0.20f, 1.0f) : FLinearColor(0.20f, 0.20f, 0.20f, 1.0f);
}

FSlateColor SDataTableRelationshipInspector::GetToggleTextColor(bool bEnabled) const
{
	return bEnabled
		? FSlateColor(FLinearColor(0.82f, 1.0f, 0.86f, 1.0f))
		: FSlateColor(FLinearColor(0.66f, 0.66f, 0.66f, 1.0f));
}

FLinearColor SDataTableRelationshipInspector::GetNavigationColor(bool bEnabled) const
{
	return bEnabled ? FLinearColor(0.10f, 0.23f, 0.42f, 1.0f) : FLinearColor(0.16f, 0.16f, 0.16f, 1.0f);
}

FSlateColor SDataTableRelationshipInspector::GetNavigationTextColor(bool bEnabled) const
{
	return bEnabled
		? FSlateColor(FLinearColor(0.78f, 0.90f, 1.0f, 1.0f))
		: FSlateColor(FLinearColor(0.42f, 0.42f, 0.42f, 1.0f));
}

FLinearColor SDataTableRelationshipInspector::GetNavigationUnderlineColor(bool bEnabled) const
{
	return bEnabled ? FLinearColor(0.25f, 0.62f, 1.0f, 1.0f) : FLinearColor::Transparent;
}

TSharedRef<SWidget> SDataTableRelationshipInspector::BuildColumnVisibilityMenu()
{
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(
		LOCTEXT("ShowAllColumns", "Show all columns"), FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::SetAllColumnsVisible, true)));
	Menu.AddMenuEntry(
		LOCTEXT("HideAllColumns", "Hide all columns"), FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::SetAllColumnsVisible, false)));
	Menu.AddSeparator();
	for (const FName& Column : OrderedColumns)
	{
		Menu.AddMenuEntry(
			FText::FromName(Column), FText::GetEmpty(), FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::ToggleColumnVisibility, Column),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SDataTableRelationshipInspector::IsColumnVisible, Column)),
			NAME_None, EUserInterfaceActionType::ToggleButton);
	}
	return Menu.MakeWidget();
}

void SDataTableRelationshipInspector::SetAllColumnsVisible(bool bVisible)
{
	HiddenColumns.Reset();
	if (!bVisible) HiddenColumns.Append(OrderedColumns);
	RebuildHeader(); ApplyRowFilter();
}

void SDataTableRelationshipInspector::ToggleColumnVisibility(FName ColumnName)
{
	if (HiddenColumns.Contains(ColumnName)) HiddenColumns.Remove(ColumnName);
	else HiddenColumns.Add(ColumnName);
	RebuildHeader(); ApplyRowFilter();
}

bool SDataTableRelationshipInspector::IsColumnVisible(FName ColumnName) const
{
	return !HiddenColumns.Contains(ColumnName);
}

TArray<FName> SDataTableRelationshipInspector::GetVisibleColumns() const
{
	TArray<FName> Result;
	for (const FName& Column : OrderedColumns)
	{
		if (!HiddenColumns.Contains(Column)) Result.Add(Column);
	}
	return Result;
}

FOptionalSize SDataTableRelationshipInspector::GetTableContentWidth() const
{
	float Width = 0.0f;
	for (const FName& Column : GetVisibleColumns())
	{
		const float DefaultWidth = Column == RowNameColumn ? 110.0f :
			(IsForwardColumn(Column) || IsReverseColumn(Column)) ? 300.0f : 180.0f;
		Width += ColumnWidthOverrides.FindRef(Column) > 0.0f
			? ColumnWidthOverrides.FindRef(Column)
			: AutoColumnWidths.FindRef(Column) > 0.0f
				? AutoColumnWidths.FindRef(Column)
				: DefaultWidth;
	}
	return FOptionalSize(FMath::Max(Width, 300.0f));
}

void SDataTableRelationshipInspector::OnSort(
	EColumnSortPriority::Type Priority,
	const FName& ColumnName,
	EColumnSortMode::Type Mode)
{
	SortColumn = ColumnName;
	SortMode = Mode;
	ApplyRowFilter();
}

EColumnSortMode::Type SDataTableRelationshipInspector::GetSortMode(FName ColumnName) const
{
	return SortColumn == ColumnName ? SortMode : EColumnSortMode::None;
}

TSharedRef<ITableRow> SDataTableRelationshipInspector::GenerateViewerRow(
	FViewerRow Row,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SDataTableRelationshipViewerRow, OwnerTable)
		.Row(Row)
		.OnCellInteracted(this, &SDataTableRelationshipInspector::OnCellInteracted)
		.OnBuildToolTip(this, &SDataTableRelationshipInspector::BuildCellToolTip);
}

void SDataTableRelationshipInspector::OnViewerRowSelectionChanged(FViewerRow Row, ESelectInfo::Type SelectInfo)
{
	FocusedRow = Row;
}

void SDataTableRelationshipInspector::OnCellInteracted(
	FViewerRow Row,
	FName ColumnName,
	bool bContextMenu,
	bool bOpen)
{
	FocusedRow = Row;
	FocusedColumn = ColumnName;
	if (RowList.IsValid() && Row.IsValid()) RowList->SetSelection(Row);
	if (bContextMenu) OpenCellContextMenu();
	else if (bOpen) OpenFocusedCandidate();
}

TSharedPtr<IToolTip> SDataTableRelationshipInspector::BuildCellToolTip(FViewerRow Row, FName ColumnName) const
{
	if (!Row.IsValid()) return nullptr;
	FString Text = Row->CellValues.FindRef(ColumnName);
	if (const TArray<FDataTableRelationshipViewerCandidate>* Candidates = Row->CandidatesByColumn.Find(ColumnName))
	{
		Text += FString::Printf(TEXT("\n\n%d navigation target(s). Double-click to open."), Candidates->Num());
	}
	return SNew(SToolTip)[SNew(STextBlock).Text(FText::FromString(Text)).AutoWrapText(true)];
}

void SDataTableRelationshipInspector::OpenCellContextMenu()
{
	if (!FocusedRow.IsValid()) return;
	FMenuBuilder Menu(true, nullptr);
	Menu.AddSubMenu(
		LOCTEXT("CopyGroup", "Copy"),
		LOCTEXT("CopyGroupTip", "Inspect or copy the focused cell and row identifier."),
		FNewMenuDelegate::CreateSP(this, &SDataTableRelationshipInspector::PopulateCopyContextMenu));
	Menu.AddSubMenu(
		LOCTEXT("SourceGroup", "Current data"),
		LOCTEXT("SourceGroupTip", "Actions for the DataTable row currently being viewed."),
		FNewMenuDelegate::CreateSP(this, &SDataTableRelationshipInspector::PopulateSourceContextMenu));
	if (CanOpenFocusedCandidate())
	{
		Menu.AddSubMenu(
			LOCTEXT("ReferenceGroup", "Relationship navigation"),
			LOCTEXT("ReferenceGroupTip", "Navigate to forward or reverse relationship targets."),
			FNewMenuDelegate::CreateSP(this, &SDataTableRelationshipInspector::PopulateReferenceContextMenu));
	}
	FWidgetPath WidgetPath;
	FSlateApplication::Get().GeneratePathToWidgetUnchecked(AsShared(), WidgetPath);
	FSlateApplication::Get().PushMenu(
		AsShared(), WidgetPath, Menu.MakeWidget(), FSlateApplication::Get().GetCursorPos(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
}

void SDataTableRelationshipInspector::PopulateCopyContextMenu(FMenuBuilder& Menu) const
{
	Menu.AddMenuEntry(
		LOCTEXT("ViewCell", "View full cell"), LOCTEXT("ViewCellTip", "Open the complete cell value in a separate window."),
		FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::ShowFocusedCellDetail)));
	Menu.AddMenuEntry(
		LOCTEXT("CopyCell", "Copy cell"), FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::CopyFocusedCell)));
	Menu.AddMenuEntry(
		LOCTEXT("CopyRow", "Copy RowName"), FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::CopyFocusedRowName)));
}

void SDataTableRelationshipInspector::PopulateSourceContextMenu(FMenuBuilder& Menu) const
{
	Menu.AddMenuEntry(
		LOCTEXT("OpenSourceRow", "Open source DataTable row"),
		LOCTEXT("OpenSourceRowTip", "Open the current row in Unreal's standard DataTable editor."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::OpenCurrentRowInStockEditor)));
}

void SDataTableRelationshipInspector::PopulateReferenceContextMenu(FMenuBuilder& Menu)
{
	Menu.AddMenuEntry(
		LOCTEXT("OpenReference", "Open in relationship viewer"),
		LOCTEXT("OpenReferenceTip", "Open the selected relationship target in this viewer (double-click or Enter)."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::OpenFocusedCandidate)));
	Menu.AddMenuEntry(
		LOCTEXT("OpenReferenceExternal", "Open in DataTable editor"),
		LOCTEXT("OpenReferenceExternalTip", "Open the selected relationship target in Unreal's standard DataTable editor."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SDataTableRelationshipInspector::OpenFocusedCandidateInStockEditor)));
}

bool SDataTableRelationshipInspector::CanOpenFocusedCandidate() const
{
	if (!FocusedRow.IsValid())
	{
		return false;
	}
	const TArray<FDataTableRelationshipViewerCandidate>* Candidates =
		FocusedRow->CandidatesByColumn.Find(FocusedColumn);
	return Candidates && !Candidates->IsEmpty();
}

void SDataTableRelationshipInspector::OpenFocusedCandidate()
{
	if (!FocusedRow.IsValid())
	{
		return;
	}
	const TArray<FDataTableRelationshipViewerCandidate>* Candidates = FocusedRow->CandidatesByColumn.Find(FocusedColumn);
	if (!Candidates || Candidates->IsEmpty())
	{
		OpenCurrentRowInStockEditor();
		return;
	}
	if (Candidates->Num() == 1)
	{
		NavigateInViewer((*Candidates)[0].Reference, true);
		return;
	}
	OpenCandidateMenu(*Candidates);
}

void SDataTableRelationshipInspector::OpenFocusedCandidateInStockEditor()
{
	if (!FocusedRow.IsValid())
	{
		return;
	}
	const TArray<FDataTableRelationshipViewerCandidate>* Candidates =
		FocusedRow->CandidatesByColumn.Find(FocusedColumn);
	if (!Candidates || Candidates->IsEmpty())
	{
		return;
	}
	if (Candidates->Num() == 1)
	{
		OpenReferenceInStockEditor((*Candidates)[0].Reference);
		return;
	}
	OpenCandidateInStockEditorMenu(*Candidates);
}

void SDataTableRelationshipInspector::OpenCandidateMenu(
	const TArray<FDataTableRelationshipViewerCandidate>& Candidates)
{
	FMenuBuilder Menu(true, nullptr);
	for (const FDataTableRelationshipViewerCandidate& Candidate : Candidates)
	{
		Menu.AddMenuEntry(
			FText::FromString(Candidate.Label),
			FText::FromString(Candidate.Reference.TablePath.ToString()),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([WeakThis = TWeakPtr<SDataTableRelationshipInspector>(SharedThis(this)), Candidate]()
			{
				if (const TSharedPtr<SDataTableRelationshipInspector> Pinned = WeakThis.Pin())
				{
					Pinned->NavigateInViewer(Candidate.Reference, true);
				}
			})));
	}
	const TSharedRef<SWidget> ScrolledMenu = SNew(SBox)
		.MaxDesiredHeight(CandidateMenuMaxHeight)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()[Menu.MakeWidget()]
		];
	FSlateApplication::Get().PushMenu(
		AsShared(), FWidgetPath(), ScrolledMenu, FSlateApplication::Get().GetCursorPos(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
}

void SDataTableRelationshipInspector::OpenCandidateInStockEditorMenu(
	const TArray<FDataTableRelationshipViewerCandidate>& Candidates)
{
	FMenuBuilder Menu(true, nullptr);
	for (const FDataTableRelationshipViewerCandidate& Candidate : Candidates)
	{
		Menu.AddMenuEntry(
			FText::FromString(Candidate.Label),
			FText::FromString(Candidate.Reference.TablePath.ToString()),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda(
				[WeakThis = TWeakPtr<SDataTableRelationshipInspector>(SharedThis(this)), Candidate]()
				{
					if (const TSharedPtr<SDataTableRelationshipInspector> Pinned = WeakThis.Pin())
					{
						Pinned->OpenReferenceInStockEditor(Candidate.Reference);
					}
				})));
	}
	const TSharedRef<SWidget> ScrolledMenu = SNew(SBox)
		.MaxDesiredHeight(CandidateMenuMaxHeight)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()[Menu.MakeWidget()]
		];
	FWidgetPath WidgetPath;
	FSlateApplication::Get().GeneratePathToWidgetUnchecked(AsShared(), WidgetPath);
	FSlateApplication::Get().PushMenu(
		AsShared(), WidgetPath, ScrolledMenu, FSlateApplication::Get().GetCursorPos(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
}

void SDataTableRelationshipInspector::OpenCurrentRowInStockEditor() const
{
	if (!SelectedTable.IsValid() || !FocusedRow.IsValid()) return;
	FDataTableRelationshipRowReference Reference;
	Reference.TablePath = SelectedTable->TablePath;
	Reference.RowName = FocusedRow->RowName;
	OpenReferenceInStockEditor(Reference);
}

void SDataTableRelationshipInspector::OpenReferenceInStockEditor(
	const FDataTableRelationshipRowReference& Reference) const
{
	NavigateToRow(Reference);
}

void SDataTableRelationshipInspector::CopyFocusedCell() const
{
	if (FocusedRow.IsValid())
	{
		FPlatformApplicationMisc::ClipboardCopy(*FocusedRow->CellValues.FindRef(FocusedColumn));
	}
}

void SDataTableRelationshipInspector::CopyFocusedRowName() const
{
	if (FocusedRow.IsValid()) FPlatformApplicationMisc::ClipboardCopy(*FocusedRow->RowName.ToString());
}

void SDataTableRelationshipInspector::ShowFocusedCellDetail() const
{
	if (!FocusedRow.IsValid()) return;
	const FString Value = FocusedRow->CellValues.FindRef(FocusedColumn);
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(FText::Format(LOCTEXT("CellTitle", "Cell Detail — {0}.{1}"), FText::FromName(FocusedRow->RowName), FText::FromName(FocusedColumn)))
		.ClientSize(FVector2D(760.0f, 460.0f))
		.SupportsMaximize(true)
		.SupportsMinimize(false)
		[
			SNew(SBorder)
			.Padding(8.0f)
			[
				SNew(SMultiLineEditableTextBox)
				.Text(FText::FromString(Value))
				.IsReadOnly(true)
			]
		];
	FSlateApplication::Get().AddWindow(Window);
}

// 현재 필터와 열 순서를 유지한 read-only 표를 CSV로 내보낸다.
FReply SDataTableRelationshipInspector::ExportCsv()
{
	if (!SelectedTable.IsValid() || FilteredRows.IsEmpty()) return FReply::Handled();
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		SetWarning(TEXT("The desktop file dialog service is unavailable."));
		return FReply::Handled();
	}
	TArray<FString> FileNames;
	const FString DefaultName = SelectedTable->Alias.ToString() + TEXT(".csv");
	const bool bChosen = DesktopPlatform->SaveFileDialog(
		FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
		LOCTEXT("ExportDialog", "Export Data Table View CSV").ToString(),
		FPaths::ProjectSavedDir(), DefaultName, TEXT("CSV files (*.csv)|*.csv"),
		EFileDialogFlags::None, FileNames);
	if (!bChosen || FileNames.IsEmpty()) return FReply::Handled();

	const TArray<FName> Columns = GetVisibleColumns();
	FString Csv;
	TArray<FString> Headers;
	for (const FName& Column : Columns) Headers.Add(EscapeCsv(Column.ToString()));
	Csv += FString::Join(Headers, TEXT(",")) + LINE_TERMINATOR;
	for (const FViewerRow& Row : FilteredRows)
	{
		if (!Row.IsValid()) continue;
		TArray<FString> Values;
		for (const FName& Column : Columns) Values.Add(EscapeCsv(Row->CellValues.FindRef(Column)));
		Csv += FString::Join(Values, TEXT(",")) + LINE_TERMINATOR;
	}
	if (!FFileHelper::SaveStringToFile(Csv, *FileNames[0], FFileHelper::EEncodingOptions::ForceUTF8))
	{
		SetWarning(FString::Printf(TEXT("Failed to write CSV: %s"), *FileNames[0]));
	}
	else
	{
		SetWarning(FString());
	}
	return FReply::Handled();
}

FReply SDataTableRelationshipInspector::OpenImportSource()
{
	if (!ActiveTable.IsValid() || !ActiveTable->AssetImportData)
	{
		SetWarning(TEXT("The current DataTable has no import source metadata."));
		return FReply::Handled();
	}
	FString SourcePath = ActiveTable->AssetImportData->GetFirstFilename();
	if (SourcePath.IsEmpty())
	{
		SetWarning(TEXT("The current DataTable does not specify an import source file."));
		return FReply::Handled();
	}
	if (FPaths::IsRelative(SourcePath))
	{
		SourcePath = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), SourcePath);
	}
	FPaths::NormalizeFilename(SourcePath);
	if (IFileManager::Get().FileExists(*SourcePath))
	{
		if (!FPlatformProcess::LaunchFileInDefaultExternalApplication(*SourcePath))
		{
			SetWarning(FString::Printf(TEXT("Failed to open import source: %s"), *SourcePath));
		}
		else
		{
			SetWarning(FString());
		}
	}
	else
	{
		SetWarning(FString::Printf(TEXT("Import source not found: %s"), *SourcePath));
	}
	return FReply::Handled();
}

FReply SDataTableRelationshipInspector::CopyRelationshipDraft()
{
	if (!SelectedTable.IsValid() || FocusedColumn.IsNone())
	{
		return FReply::Handled();
	}
	FName SourceColumn = FocusedColumn;
	if (IsForwardColumn(SourceColumn) || IsReverseColumn(SourceColumn))
	{
		SourceColumn = OverlayAnchorByColumn.FindRef(SourceColumn);
	}
	if (SourceColumn.IsNone()) SourceColumn = RowNameColumn;
	const FString SourcePath = SourceColumn == RowNameColumn
		? TEXT("$RowName")
		: SourceColumn.ToString();
	const FString Draft = FString::Printf(
		TEXT("Relationship\n")
		TEXT("{\n")
		TEXT("    Id = \"%s_%s_To_Target\"\n")
		TEXT("    SourceTableAlias = \"%s\"\n")
		TEXT("    SourceKey = [{ Path = \"%s\", Expansion = Scalar }]\n")
		TEXT("    TargetTableAlias = \"TargetAlias\"\n")
		TEXT("    TargetKey = [{ Path = \"$RowName\", Expansion = Scalar }]\n")
		TEXT("    Cardinality = ManyToOne\n")
		TEXT("    Required = false\n")
		TEXT("    BuildReverseReferences = true\n")
		TEXT("}"),
		*SelectedTable->Alias.ToString(),
		*SourceColumn.ToString(),
		*SelectedTable->Alias.ToString(),
		*SourcePath);
	FPlatformApplicationMisc::ClipboardCopy(*Draft);
	return FReply::Handled();
}

FReply SDataTableRelationshipInspector::OnPreviewKeyDown(
	const FGeometry& Geometry,
	const FKeyEvent& KeyEvent)
{
	if (KeyEvent.IsAltDown() && KeyEvent.GetKey() == EKeys::Left)
	{
		return GoBack();
	}
	if (KeyEvent.IsAltDown() && KeyEvent.GetKey() == EKeys::Right)
	{
		return GoForward();
	}
	if (KeyEvent.IsControlDown() && KeyEvent.GetKey() == EKeys::C && FocusedRow.IsValid())
	{
		CopyFocusedCell();
		return FReply::Handled();
	}

	const bool bTextInputFocused =
		(TableFilterBox.IsValid() && TableFilterBox->HasKeyboardFocus())
		|| (SearchBox.IsValid() && SearchBox->HasKeyboardFocus());
	if (!bTextInputFocused)
	{
		const FKey Key = KeyEvent.GetKey();
		if ((Key == EKeys::Enter || Key == EKeys::Virtual_Accept) && FocusedRow.IsValid())
		{
			OpenFocusedCandidate();
			return FReply::Handled();
		}
		if (KeyEvent.IsControlDown() && !KeyEvent.IsShiftDown() && Key == EKeys::Z)
		{
			return GoBack();
		}
		if (KeyEvent.IsControlDown() && !KeyEvent.IsShiftDown() && Key == EKeys::Y)
		{
			return GoForward();
		}
	}
	return SCompoundWidget::OnPreviewKeyDown(Geometry, KeyEvent);
}

FReply SDataTableRelationshipInspector::OnMouseButtonDown(
	const FGeometry& Geometry,
	const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::ThumbMouseButton && CanGoBack())
	{
		return GoBack();
	}
	if (MouseEvent.GetEffectingButton() == EKeys::ThumbMouseButton2 && CanGoForward())
	{
		return GoForward();
	}
	return SCompoundWidget::OnMouseButtonDown(Geometry, MouseEvent);
}

// 진단 DTO를 UI 행으로 바꾸고 unresolved/search 필터를 다시 적용한다.
void SDataTableRelationshipInspector::RebuildDiagnosticItems()
{
	AllDiagnosticItems = BuildItems(LastResult);
	ApplyDiagnosticFilter();
}

void SDataTableRelationshipInspector::ApplyDiagnosticFilter()
{
	FilteredDiagnosticItems.Reset();
	for (const TSharedPtr<FDataTableRelationshipInspectorItem>& Item : AllDiagnosticItems)
	{
		if (!Item.IsValid() || (bUnresolvedOnly && !Item->bUnresolved)) continue;
		if (!SearchLower.IsEmpty())
		{
			const FString Searchable = FString::Printf(TEXT("%s %s %s %s %s %s"),
				*Item->Status, *Item->RelationshipId.ToString(), *Item->Source, *Item->Key,
				*Item->Target, *Item->Message).ToLower();
			if (!Searchable.Contains(SearchLower)) continue;
		}
		FilteredDiagnosticItems.Add(Item);
	}
	if (DiagnosticList.IsValid()) DiagnosticList->RequestListRefresh();
}

TArray<TSharedPtr<FDataTableRelationshipInspectorItem>> SDataTableRelationshipInspector::BuildItems(
	const FDataTableRelationshipEvaluationResult& Result)
{
	TArray<TSharedPtr<FDataTableRelationshipInspectorItem>> Items;
	for (const FDataTableRelationshipMatch& Match : Result.Matches)
	{
		auto AddMatchItem = [&](const FDataTableRelationshipRowReference* Target)
		{
			TSharedPtr<FDataTableRelationshipInspectorItem> Item = MakeShared<FDataTableRelationshipInspectorItem>();
			Item->Status = GetMatchStatus(Match.Status);
			Item->RelationshipId = Match.RelationshipId;
			Item->Source = FormatReference(Match.Source);
			Item->Key = Match.KeyDisplay;
			Item->bUnresolved = Match.Status == EDataTableRelationshipMatchStatus::MissingTarget ||
				Match.Status == EDataTableRelationshipMatchStatus::AmbiguousTarget;
			Item->Navigation = Match.Source;
			Item->Message = FString::Join(Match.PreviewValues, TEXT(" | "));
			if (Target)
			{
				Item->Target = FormatReference(*Target);
				Item->Navigation = *Target;
			}
			Items.Add(MoveTemp(Item));
		};
		if (Match.Targets.IsEmpty()) AddMatchItem(nullptr);
		else for (const FDataTableRelationshipRowReference& Target : Match.Targets) AddMatchItem(&Target);
	}
	for (const FDataTableRelationshipDiagnostic& Diagnostic : Result.Diagnostics)
	{
		if (Diagnostic.Code == EDataTableRelationshipDiagnosticCode::MissingTarget &&
			Result.Matches.ContainsByPredicate([&](const FDataTableRelationshipMatch& Match)
			{
				return Match.Status == EDataTableRelationshipMatchStatus::MissingTarget &&
					Match.RelationshipId == Diagnostic.RelationshipId && Match.Source == Diagnostic.Source;
			}))
		{
			continue;
		}
		TSharedPtr<FDataTableRelationshipInspectorItem> Item = MakeShared<FDataTableRelationshipInspectorItem>();
		Item->Status = Diagnostic.Severity == EDataTableRelationshipDiagnosticSeverity::Error ? TEXT("Error") :
			Diagnostic.Severity == EDataTableRelationshipDiagnosticSeverity::Warning ? TEXT("Warning") : TEXT("Info");
		Item->RelationshipId = Diagnostic.RelationshipId;
		Item->Source = FormatReference(Diagnostic.Source);
		Item->Key = Diagnostic.KeyDisplay;
		Item->Target = FormatReference(Diagnostic.Target);
		Item->Message = Diagnostic.Message;
		Item->bUnresolved = Diagnostic.Severity != EDataTableRelationshipDiagnosticSeverity::Info;
		Item->Navigation = !Diagnostic.Source.TablePath.IsNull() ? Diagnostic.Source : Diagnostic.Target;
		Items.Add(MoveTemp(Item));
	}
	return Items;
}

TSharedRef<ITableRow> SDataTableRelationshipInspector::GenerateDiagnosticRow(
	TSharedPtr<FDataTableRelationshipInspectorItem> Item,
	const TSharedRef<STableViewBase>& OwnerTable) const
{
	return SNew(SDataTableRelationshipDiagnosticRow, OwnerTable).Item(MoveTemp(Item));
}

void SDataTableRelationshipInspector::OnDiagnosticDoubleClicked(
	TSharedPtr<FDataTableRelationshipInspectorItem> Item) const
{
	if (Item.IsValid()) NavigateToRow(Item->Navigation);
}

void SDataTableRelationshipInspector::NavigateToRow(
	const FDataTableRelationshipRowReference& Reference) const
{
	if (Reference.TablePath.IsNull() || Reference.RowName.IsNone() || !GEditor) return;
	UDataTable* Table = Cast<UDataTable>(Reference.TablePath.TryLoad());
	if (!Table) return;
	if (UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
	{
		Subsystem->OpenEditorForAsset(Table);
		FDataTableEditorUtils::SelectRow(Table, Reference.RowName);
	}
}

void SDataTableRelationshipInspector::SetWarning(FString Message)
{
	WarningMessage = MoveTemp(Message);
	if (WarningText.IsValid())
	{
		WarningText->SetText(FText::FromString(WarningMessage));
	}
}

EVisibility SDataTableRelationshipInspector::GetWarningVisibility() const
{
	return WarningMessage.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
}

FName SDataTableRelationshipInspector::MakeForwardColumn(FName RelationshipId)
{
	return FName(*FString::Printf(TEXT("%s__REF"), *RelationshipId.ToString()));
}

FName SDataTableRelationshipInspector::MakeReverseColumn(FName RelationshipId)
{
	return FName(*FString::Printf(TEXT("%s__REV"), *RelationshipId.ToString()));
}

bool SDataTableRelationshipInspector::IsForwardColumn(FName ColumnName)
{
	return ColumnName.ToString().EndsWith(TEXT("__REF"));
}

bool SDataTableRelationshipInspector::IsReverseColumn(FName ColumnName)
{
	return ColumnName.ToString().EndsWith(TEXT("__REV"));
}

FName SDataTableRelationshipInspector::ExtractRootColumn(const FString& PropertyPath)
{
	if (PropertyPath == TEXT("$RowName")) return RowNameColumn;
	int32 End = PropertyPath.Len();
	int32 Dot = INDEX_NONE;
	if (PropertyPath.FindChar(TEXT('.'), Dot)) End = FMath::Min(End, Dot);
	int32 Bracket = INDEX_NONE;
	if (PropertyPath.FindChar(TEXT('['), Bracket)) End = FMath::Min(End, Bracket);
	return End > 0 ? FName(*PropertyPath.Left(End)) : RowNameColumn;
}

FString SDataTableRelationshipInspector::ExportPropertyValue(
	const FProperty& Property,
	const uint8* RowData)
{
	FString Value;
	const void* ValuePointer = Property.ContainerPtrToValuePtr<void>(RowData);
	Property.ExportTextItem_Direct(Value, ValuePointer, nullptr, nullptr, PPF_None);
	return Value;
}

FString SDataTableRelationshipInspector::FormatCandidateLabel(
	const FDataTableRelationshipRowReference& Reference,
	const FString& Preview)
{
	FString Label = FString::Printf(TEXT("%s.%s"), *Reference.TablePath.GetAssetName(), *Reference.RowName.ToString());
	if (!Preview.IsEmpty()) Label += TEXT(" | ") + Preview;
	return Label;
}

#undef LOCTEXT_NAMESPACE
