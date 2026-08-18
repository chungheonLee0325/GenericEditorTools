#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "WidgetLayoutPreviewAnimation.h"
#include "WidgetLayoutPreviewProfile.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"

struct FAssetData;
struct FPropertyChangedEvent;
class FWidgetLayoutPreviewSession;
class IDetailsView;
class ITableRow;
class SBox;
class SEditableTextBox;
class STableViewBase;
class STextBlock;
class UUserWidget;
template <typename ItemType> class SListView;

class SWidgetLayoutPreviewTab final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWidgetLayoutPreviewTab) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SWidgetLayoutPreviewTab() override;
	static FVector2D ComputeLogicalPreviewSize(FIntPoint PhysicalResolution, float DpiScale);
	static FMargin ComputeSafeZonePadding(FVector2D LogicalPreviewSize, const FMargin& NormalizedPadding);
	virtual void Tick(
		const FGeometry& AllottedGeometry,
		const double InCurrentTime,
		const float InDeltaTime) override;

private:
	void InitializeProfile();
	void SetSelectedProfile(UWidgetLayoutPreviewProfile* Profile, bool bPersistSelection);
	bool CanPersistSelectedProfile() const;
	FString GetProfileObjectPath() const;
	void OnProfileChanged(const FAssetData& AssetData);
	void OnProfilePropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent);
	FReply RefreshPreview();
	FReply OpenProfile();
	FReply OpenSelectedWidget();
	void RebuildPreview();
	float GetPreviewDpiScale() const;
	void RefreshPreviewPresentation();
	void OnBlueprintCompiled();
	TSharedRef<SWidget> BuildPreviewContent(float DpiScale) const;
	TSharedRef<SWidget> BuildSelectedEntryEditor();
	void RebuildProfileEntryList();
	TSharedRef<ITableRow> GenerateProfileEntryRow(
		TSharedPtr<int32> EntryIndex,
		const TSharedRef<STableViewBase>& OwnerTable);
	void OnProfileEntrySelected(TSharedPtr<int32> EntryIndex, ESelectInfo::Type SelectInfo);
	void OnEntrySearchChanged(const FText& Text);
	void OnFavoritesOnlyChanged(ECheckBoxState State);
	void OnShowFragmentsChanged(ECheckBoxState State);
	TSharedRef<SWidget> GenerateCategoryOption(TSharedPtr<FName> Option) const;
	void OnCategorySelected(TSharedPtr<FName> Option, ESelectInfo::Type SelectInfo);
	FText GetSelectedCategoryText() const;
	TSharedRef<SWidget> GenerateResolutionOption(TSharedPtr<FIntPoint> Option) const;
	void OnResolutionSelected(TSharedPtr<FIntPoint> Option, ESelectInfo::Type SelectInfo);
	FText GetSelectedResolutionText() const;
	void CommitResolutionAxis(int32 Value, ETextCommit::Type CommitType, bool bWidth);
	void OnFitPreviewChanged(ECheckBoxState State);
	void OnSafeZoneChanged(ECheckBoxState State);
	void OnZoomChanged(float Value);
	FText GetZoomText() const;
	FReply ClearVisibleEntries();
	FReply SaveProfile();
	FReply ResetSelectedEntryLayout();
	void ResetEntryLayout(int32 EntryIndex);
	bool IsEntryModified(int32 EntryIndex) const;
	void CaptureBaseline();
	void ToggleEntryVisible(int32 EntryIndex);
	void ToggleEntryFavorite(int32 EntryIndex);
	bool IsEntryFavorite(int32 EntryIndex) const;
	FWidgetLayoutPreviewEntry* GetSelectedProfileEntry();
	const FWidgetLayoutPreviewEntry* GetSelectedProfileEntry() const;
	void ModifySelectedEntry(TFunctionRef<void(FWidgetLayoutPreviewEntry&)> Mutator);
	void LoadFavorites();
	void SaveFavorites() const;
	void RebuildEntryOptions();
	void RebuildAnimationOptions();

	TSharedRef<SWidget> GenerateEntryOption(TSharedPtr<FName> Option) const;
	void OnEntrySelected(TSharedPtr<FName> Option, ESelectInfo::Type SelectInfo);
	FText GetSelectedEntryText() const;

	TSharedRef<SWidget> GenerateAnimationOption(
		TSharedPtr<FWidgetLayoutPreviewAnimationInfo> Option) const;
	void OnAnimationSelected(
		TSharedPtr<FWidgetLayoutPreviewAnimationInfo> Option,
		ESelectInfo::Type SelectInfo);
	FText GetSelectedAnimationText() const;

	FReply PlayPlayback();
	FReply PausePlayback();
	FReply StopPlayback();
	void OnLoopChanged(ECheckBoxState State);
	void OnScrubChanged(float NormalizedValue);
	float GetScrubValue() const;

	UUserWidget* GetSelectedPreviewWidget() const;

	TStrongObjectPtr<UWidgetLayoutPreviewProfile> SelectedProfile;
	TSharedPtr<FWidgetLayoutPreviewSession> Session;
	TSharedPtr<FWidgetLayoutPreviewAnimationPlayer> AnimationPlayer;
	TSharedPtr<IDetailsView> DetailsView;
	TSharedPtr<SBox> PreviewHost;
	TSharedPtr<STextBlock> StatusText;
	TSharedPtr<SEditableTextBox> EntrySearchBox;
	TArray<TSharedPtr<int32>> AllProfileEntryIndices;
	TArray<TSharedPtr<int32>> FilteredProfileEntryIndices;
	TSharedPtr<SListView<TSharedPtr<int32>>> ProfileEntryList;
	FName SelectedProfileEntryName = NAME_None;
	FString EntrySearchLower;
	TSet<FString> FavoriteEntries;
	TMap<FName, FWidgetLayoutPreviewEntry> BaselineEntries;
	bool bFavoritesOnly = false;
	bool bShowFragments = true;
	TArray<TSharedPtr<FName>> CategoryOptions;
	TSharedPtr<FName> SelectedCategory;
	TSharedPtr<SComboBox<TSharedPtr<FName>>> CategoryCombo;
	TArray<TSharedPtr<FIntPoint>> ResolutionOptions;
	TSharedPtr<FIntPoint> SelectedResolution;
	TSharedPtr<SComboBox<TSharedPtr<FIntPoint>>> ResolutionCombo;

	TArray<TSharedPtr<FName>> EntryOptions;
	TSharedPtr<FName> SelectedEntry;
	TSharedPtr<SComboBox<TSharedPtr<FName>>> EntryCombo;

	TArray<TSharedPtr<FWidgetLayoutPreviewAnimationInfo>> AnimationOptions;
	TSharedPtr<FWidgetLayoutPreviewAnimationInfo> SelectedAnimation;
	TSharedPtr<SComboBox<TSharedPtr<FWidgetLayoutPreviewAnimationInfo>>> AnimationCombo;

	float PlaybackTime = 0.0f;
	float PlaybackSpeed = 1.0f;
	bool bPlaying = false;
	bool bLoop = false;
	bool bFitPreview = true;
	float PreviewZoom = 1.0f;
	bool bRebuildRequested = false;
	FDelegateHandle BlueprintCompiledHandle;
};
