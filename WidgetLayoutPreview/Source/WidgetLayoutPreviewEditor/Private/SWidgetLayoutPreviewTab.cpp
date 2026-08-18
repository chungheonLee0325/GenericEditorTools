#include "SWidgetLayoutPreviewTab.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/UserWidget.h"
#include "Components/CanvasPanel.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Engine/UserInterfaceSettings.h"
#include "IDetailsView.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorModule.h"
#include "Styling/CoreStyle.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "WidgetBlueprint.h"
#include "WidgetLayoutPreviewProfile.h"
#include "WidgetLayoutPreviewSession.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SWidgetLayoutPreviewTab"

namespace
{
	const TCHAR* FavoriteConfigSection = TEXT("WidgetLayoutPreview");
	const TCHAR* FavoriteConfigKey = TEXT("FavoriteEntries");
	const TCHAR* LastProfileConfigKey = TEXT("LastProfile");

	bool IsProjectContentAsset(const FAssetData& AssetData)
	{
		const FString PackageName = AssetData.PackageName.ToString();
		return PackageName.StartsWith(TEXT("/Game/"))
			&& !PackageName.StartsWith(TEXT("/Game/Developers/"))
			&& !PackageName.StartsWith(TEXT("/Game/__ExternalActors__/"))
			&& !PackageName.StartsWith(TEXT("/Game/__ExternalObjects__/"));
	}

	TArray<FAssetData> FindProjectAssetsByClass(const FTopLevelAssetPath& ClassPath)
	{
		FARFilter Filter;
		Filter.ClassPaths.Add(ClassPath);
		Filter.PackagePaths.Add(TEXT("/Game"));
		Filter.bRecursiveClasses = true;
		Filter.bRecursivePaths = true;

		TArray<FAssetData> Assets;
		IAssetRegistry& AssetRegistry =
			FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		AssetRegistry.GetAssets(Filter, Assets);
		Assets.RemoveAll([](const FAssetData& AssetData)
		{
			return !IsProjectContentAsset(AssetData) || AssetData.IsRedirector();
		});
		Assets.Sort([](const FAssetData& Left, const FAssetData& Right)
		{
			return Left.PackageName.ToString() < Right.PackageName.ToString();
		});
		return Assets;
	}

	// 저장된 프로필이 없을 때 /Game의 Widget Blueprint를 임시 프로필로 보여준다.
	UWidgetLayoutPreviewProfile* CreateDiscoveredTransientProfile()
	{
		UWidgetLayoutPreviewProfile* Profile = NewObject<UWidgetLayoutPreviewProfile>(
			GetTransientPackage(),
			MakeUniqueObjectName(
				GetTransientPackage(),
				UWidgetLayoutPreviewProfile::StaticClass(),
				TEXT("AutoDiscoveredWidgetLayoutPreviewProfile")),
			RF_Transient);
		if (!Profile)
		{
			return nullptr;
		}

		TSet<FName> UsedEntryNames;
		for (const FAssetData& AssetData : FindProjectAssetsByClass(UWidgetBlueprint::StaticClass()->GetClassPathName()))
		{
			FWidgetLayoutPreviewEntry Entry;
			Entry.EntryName = AssetData.AssetName;
			if (UsedEntryNames.Contains(Entry.EntryName))
			{
				const FString BaseName = AssetData.AssetName.ToString();
				int32 Suffix = 2;
				do
				{
					Entry.EntryName = FName(*FString::Printf(TEXT("%s_%d"), *BaseName, Suffix++));
				}
				while (UsedEntryNames.Contains(Entry.EntryName));
			}
			UsedEntryNames.Add(Entry.EntryName);

			const FString PackagePath = AssetData.PackagePath.ToString();
			const FString CategoryName = FPackageName::GetShortName(PackagePath);
			Entry.Category = CategoryName.IsEmpty() ? NAME_None : FName(*CategoryName);
			Entry.WidgetBlueprint = AssetData.GetSoftObjectPath();
			Entry.bVisible = Profile->Entries.IsEmpty();
			Profile->Entries.Add(MoveTemp(Entry));
		}
		return Profile;
	}
}

void SWidgetLayoutPreviewTab::Construct(const FArguments& InArgs)
{
	LoadFavorites();
	ResolutionOptions = {
		MakeShared<FIntPoint>(1280, 720),
		MakeShared<FIntPoint>(1600, 900),
		MakeShared<FIntPoint>(1920, 1080),
		MakeShared<FIntPoint>(2560, 1440),
		MakeShared<FIntPoint>(3840, 2160),
		MakeShared<FIntPoint>(1080, 1920),
		MakeShared<FIntPoint>(1440, 2560)};
	Session = MakeShared<FWidgetLayoutPreviewSession>();
	AnimationPlayer = MakeShared<FWidgetLayoutPreviewAnimationPlayer>();
	if (GEditor)
	{
		BlueprintCompiledHandle = GEditor->OnBlueprintCompiled().AddSP(
			this,
			&SWidgetLayoutPreviewTab::OnBlueprintCompiled);
	}

	FPropertyEditorModule& PropertyEditorModule =
		FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	FDetailsViewArgs DetailsArgs;
	DetailsArgs.bAllowSearch = true;
	DetailsArgs.bHideSelectionTip = true;
	DetailsArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsArgs);
	DetailsView->OnFinishedChangingProperties().AddSP(
		this,
		&SWidgetLayoutPreviewTab::OnProfilePropertyChanged);

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(6.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(UWidgetLayoutPreviewProfile::StaticClass())
				.ObjectPath(this, &SWidgetLayoutPreviewTab::GetProfileObjectPath)
				.OnObjectChanged(this, &SWidgetLayoutPreviewTab::OnProfileChanged)
				.AllowClear(true)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				SAssignNew(ResolutionCombo, SComboBox<TSharedPtr<FIntPoint>>)
				.OptionsSource(&ResolutionOptions)
				.OnGenerateWidget(this, &SWidgetLayoutPreviewTab::GenerateResolutionOption)
				.OnSelectionChanged(this, &SWidgetLayoutPreviewTab::OnResolutionSelected)
				[
					SNew(STextBlock).Text(this, &SWidgetLayoutPreviewTab::GetSelectedResolutionText)
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBox).WidthOverride(78.0f)
				[
					SNew(SNumericEntryBox<int32>)
					.MinValue(1)
					.Value_Lambda([this]() -> TOptional<int32>
					{
						return SelectedProfile.IsValid() ? TOptional<int32>(SelectedProfile->PreviewResolution.X) : TOptional<int32>();
					})
					.OnValueCommitted_Lambda([this](int32 Value, ETextCommit::Type CommitType)
					{
						CommitResolutionAxis(Value, CommitType, true);
					})
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(3.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBox).WidthOverride(78.0f)
				[
					SNew(SNumericEntryBox<int32>)
					.MinValue(1)
					.Value_Lambda([this]() -> TOptional<int32>
					{
						return SelectedProfile.IsValid() ? TOptional<int32>(SelectedProfile->PreviewResolution.Y) : TOptional<int32>();
					})
					.OnValueCommitted_Lambda([this](int32 Value, ETextCommit::Type CommitType)
					{
						CommitResolutionAxis(Value, CommitType, false);
					})
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(5.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Refresh", "Refresh"))
				.IsEnabled_Lambda([this]() { return SelectedProfile.IsValid(); })
				.OnClicked(this, &SWidgetLayoutPreviewTab::RefreshPreview)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(5.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("OpenProfile", "Open Profile"))
				.IsEnabled_Lambda([this]() { return CanPersistSelectedProfile(); })
				.OnClicked(this, &SWidgetLayoutPreviewTab::OpenProfile)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(5.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("OpenWidget", "Open Selected Widget"))
				.IsEnabled_Lambda([this]() { return SelectedEntry.IsValid(); })
				.OnClicked(this, &SWidgetLayoutPreviewTab::OpenSelectedWidget)
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SSplitter)
			+ SSplitter::Slot()
			.Value(0.38f)
			[
				SNew(SBorder)
				.Padding(8.0f)
				[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 6.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("PreviewTitle", "Widget Layout Preview"))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 12))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 6.0f)
				[
					SAssignNew(EntrySearchBox, SSearchBox)
					.HintText(LOCTEXT("EntrySearchHint", "Search widget entry name or path"))
					.OnTextChanged(this, &SWidgetLayoutPreviewTab::OnEntrySearchChanged)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 6.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						SAssignNew(CategoryCombo, SComboBox<TSharedPtr<FName>>)
						.OptionsSource(&CategoryOptions)
						.OnGenerateWidget(this, &SWidgetLayoutPreviewTab::GenerateCategoryOption)
						.OnSelectionChanged(this, &SWidgetLayoutPreviewTab::OnCategorySelected)
						[
							SNew(STextBlock).Text(this, &SWidgetLayoutPreviewTab::GetSelectedCategoryText)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(6.0f, 0.0f)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([this]() { return bFavoritesOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged(this, &SWidgetLayoutPreviewTab::OnFavoritesOnlyChanged)
						[SNew(STextBlock).Text(LOCTEXT("FavoritesOnly", "Favorites only"))]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(6.0f, 0.0f)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([this]() { return bShowFragments ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged(this, &SWidgetLayoutPreviewTab::OnShowFragmentsChanged)
						[SNew(STextBlock).Text(LOCTEXT("ShowFragments", "Fragments"))]
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 6.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNew(STextBlock).Text(LOCTEXT("WidgetEntries", "Widget entries"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.0f, 0.0f, 4.0f, 0.0f)
					[
						SNew(SButton)
						.Text(LOCTEXT("ClearVisible", "Clear checks"))
						.IsEnabled_Lambda([this]() { return SelectedProfile.IsValid(); })
						.OnClicked(this, &SWidgetLayoutPreviewTab::ClearVisibleEntries)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("ReloadEntries", "Refresh"))
						.ToolTipText(LOCTEXT("ReloadEntriesTip", "Rebuild the current preview from the latest profile and Widget Blueprint state."))
						.IsEnabled_Lambda([this]() { return SelectedProfile.IsValid(); })
						.OnClicked(this, &SWidgetLayoutPreviewTab::RefreshPreview)
					]
				]

				+ SVerticalBox::Slot()
				.FillHeight(0.43f)
				.Padding(0.0f)
				[
					SAssignNew(ProfileEntryList, SListView<TSharedPtr<int32>>)
					.ListItemsSource(&FilteredProfileEntryIndices)
					.OnGenerateRow(this, &SWidgetLayoutPreviewTab::GenerateProfileEntryRow)
					.OnSelectionChanged(this, &SWidgetLayoutPreviewTab::OnProfileEntrySelected)
					.SelectionMode(ESelectionMode::Single)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 6.0f, 0.0f, 0.0f)
				[
					BuildSelectedEntryEditor()
				]

				+ SVerticalBox::Slot()
				.FillHeight(0.57f)
				.Padding(0.0f, 6.0f, 0.0f, 0.0f)
				[
					SNew(SExpandableArea)
					.InitiallyCollapsed(true)
					.HeaderContent()
					[
						SNew(STextBlock).Text(LOCTEXT("ProfileDetails", "Full profile details"))
					]
					.BodyContent()
					[
						DetailsView.ToSharedRef()
					]
				]
				]
			]
			+ SSplitter::Slot()
			.Value(0.62f)
			[
				SNew(SBorder)
				.Padding(8.0f)
				[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(6.0f, 2.0f)
				[
					SAssignNew(StatusText, STextBlock)
					.Text(LOCTEXT("ChooseProfile", "Choose a Widget Layout Preview Profile."))
					.AutoWrapText(true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(6.0f, 0.0f, 6.0f, 2.0f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([this]() { return bFitPreview ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged(this, &SWidgetLayoutPreviewTab::OnFitPreviewChanged)
						[SNew(STextBlock).Text(LOCTEXT("FitPreview", "Fit"))]
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(12.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SCheckBox)
						.IsEnabled_Lambda([this]() { return SelectedProfile.IsValid(); })
						.IsChecked_Lambda([this]()
						{
							return SelectedProfile.IsValid() && SelectedProfile->bShowSafeZone
								? ECheckBoxState::Checked
								: ECheckBoxState::Unchecked;
						})
						.OnCheckStateChanged(this, &SWidgetLayoutPreviewTab::OnSafeZoneChanged)
						[SNew(STextBlock).Text(LOCTEXT("ShowSafeZone", "Safe zone"))]
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(16.0f, 0.0f, 5.0f, 0.0f)
					[
						SNew(STextBlock).Text(LOCTEXT("Zoom", "Zoom"))
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.MaxWidth(180.0f)
					.VAlign(VAlign_Center)
					[
						SNew(SSlider)
						.MinValue(0.1f)
						.MaxValue(2.0f)
						.Value_Lambda([this]() { return PreviewZoom; })
						.IsEnabled_Lambda([this]() { return !bFitPreview; })
						.OnValueChanged(this, &SWidgetLayoutPreviewTab::OnZoomChanged)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SBox)
						.WidthOverride(46.0f)
						[SNew(STextBlock).Text(this, &SWidgetLayoutPreviewTab::GetZoomText)]
					]
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				.Padding(6.0f)
				[
					SAssignNew(PreviewHost, SBox)
					[
						SNew(SBorder)
						.Padding(12.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("PreviewPlaceholder", "The composed preview will appear here."))
						]
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(6.0f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.FillWidth(0.35f)
					[
						SAssignNew(EntryCombo, SComboBox<TSharedPtr<FName>>)
						.OptionsSource(&EntryOptions)
						.OnGenerateWidget(this, &SWidgetLayoutPreviewTab::GenerateEntryOption)
						.OnSelectionChanged(this, &SWidgetLayoutPreviewTab::OnEntrySelected)
						[
							SNew(STextBlock)
							.Text(this, &SWidgetLayoutPreviewTab::GetSelectedEntryText)
						]
					]

					+ SHorizontalBox::Slot()
					.FillWidth(0.35f)
					.Padding(5.0f, 0.0f)
					[
						SAssignNew(AnimationCombo, SComboBox<TSharedPtr<FWidgetLayoutPreviewAnimationInfo>>)
						.OptionsSource(&AnimationOptions)
						.OnGenerateWidget(this, &SWidgetLayoutPreviewTab::GenerateAnimationOption)
						.OnSelectionChanged(this, &SWidgetLayoutPreviewTab::OnAnimationSelected)
						[
							SNew(STextBlock)
							.Text(this, &SWidgetLayoutPreviewTab::GetSelectedAnimationText)
						]
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("Play", "Play"))
						.IsEnabled_Lambda([this]()
						{
							return SelectedAnimation.IsValid()
								&& SelectedAnimation->Duration > SMALL_NUMBER
								&& AnimationPlayer.IsValid()
								&& AnimationPlayer->IsReady();
						})
						.OnClicked(this, &SWidgetLayoutPreviewTab::PlayPlayback)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SButton)
						.Text(LOCTEXT("Pause", "Pause"))
						.IsEnabled_Lambda([this]()
						{
							return bPlaying && AnimationPlayer.IsValid() && AnimationPlayer->IsReady();
						})
						.OnClicked(this, &SWidgetLayoutPreviewTab::PausePlayback)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.0f, 0.0f)
					[
						SNew(SButton)
						.Text(LOCTEXT("Stop", "Stop"))
						.IsEnabled_Lambda([this]()
						{
							return AnimationPlayer.IsValid() && AnimationPlayer->IsReady();
						})
						.OnClicked(this, &SWidgetLayoutPreviewTab::StopPlayback)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f, 2.0f, 0.0f)
					[
						SNew(STextBlock).Text(LOCTEXT("PlaybackSpeed", "Speed"))
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SBox)
						.WidthOverride(82.0f)
						[
							SNew(SNumericEntryBox<float>)
							.MinValue(0.1f)
							.MaxValue(4.0f)
							.MinSliderValue(0.1f)
							.MaxSliderValue(4.0f)
							.Value_Lambda([this]() { return TOptional<float>(PlaybackSpeed); })
							.OnValueChanged_Lambda([this](float Value)
							{
								PlaybackSpeed = FMath::Clamp(Value, 0.1f, 4.0f);
							})
						]
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([this]() { return bLoop ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged(this, &SWidgetLayoutPreviewTab::OnLoopChanged)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("Loop", "Loop"))
						]
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(6.0f, 0.0f, 6.0f, 6.0f)
				[
					SNew(SSlider)
					.Value(this, &SWidgetLayoutPreviewTab::GetScrubValue)
					.IsEnabled_Lambda([this]()
					{
						return AnimationPlayer.IsValid() && AnimationPlayer->IsReady();
					})
					.OnValueChanged(this, &SWidgetLayoutPreviewTab::OnScrubChanged)
				]
				]
			]
		]
	];

	InitializeProfile();
}

SWidgetLayoutPreviewTab::~SWidgetLayoutPreviewTab()
{
	bPlaying = false;
	if (GEditor && BlueprintCompiledHandle.IsValid())
	{
		GEditor->OnBlueprintCompiled().Remove(BlueprintCompiledHandle);
		BlueprintCompiledHandle.Reset();
	}
	if (AnimationPlayer.IsValid())
	{
		AnimationPlayer->Reset();
	}
	if (PreviewHost.IsValid())
	{
		PreviewHost->SetContent(SNullWidget::NullWidget);
	}
	if (DetailsView.IsValid())
	{
		DetailsView->SetObject(nullptr);
	}
	if (Session.IsValid())
	{
		Session->Reset();
	}
}

FString SWidgetLayoutPreviewTab::GetProfileObjectPath() const
{
	return SelectedProfile.IsValid()
		? FSoftObjectPath(SelectedProfile.Get()).ToString()
		: FString();
}

// 마지막 선택, 프로젝트 기본 이름, 결정적 경로 순서로 프로필을 선택한다.
void SWidgetLayoutPreviewTab::InitializeProfile()
{
	UWidgetLayoutPreviewProfile* InitialProfile = nullptr;
	FString SavedProfilePath;
	if (GConfig && GConfig->GetString(
		FavoriteConfigSection,
		LastProfileConfigKey,
		SavedProfilePath,
		GEditorPerProjectIni))
	{
		InitialProfile = LoadObject<UWidgetLayoutPreviewProfile>(nullptr, *SavedProfilePath);
	}

	if (!InitialProfile)
	{
		const TArray<FAssetData> ProfileAssets = FindProjectAssetsByClass(
			UWidgetLayoutPreviewProfile::StaticClass()->GetClassPathName());
		if (!ProfileAssets.IsEmpty())
		{
			const FString PreferredName = FString::Printf(
				TEXT("DA_%sWidgetLayoutPreview"),
				FApp::GetProjectName());
			const FAssetData* PreferredProfile = ProfileAssets.FindByPredicate(
				[&PreferredName](const FAssetData& AssetData)
				{
					return AssetData.AssetName.ToString() == PreferredName;
				});
			InitialProfile = Cast<UWidgetLayoutPreviewProfile>(
				(PreferredProfile ? PreferredProfile : &ProfileAssets[0])->GetAsset());
		}
	}

	const bool bPersistentProfile = InitialProfile != nullptr;
	if (!InitialProfile)
	{
		InitialProfile = CreateDiscoveredTransientProfile();
	}
	SetSelectedProfile(InitialProfile, bPersistentProfile);
}

void SWidgetLayoutPreviewTab::SetSelectedProfile(
	UWidgetLayoutPreviewProfile* Profile,
	bool bPersistSelection)
{
	SelectedProfile.Reset(Profile);
	SelectedProfileEntryName = NAME_None;
	SelectedCategory.Reset();
	SelectedResolution.Reset();
	CaptureBaseline();
	if (SelectedProfile.IsValid())
	{
		for (const TSharedPtr<FIntPoint>& Resolution : ResolutionOptions)
		{
			if (Resolution.IsValid() && *Resolution == SelectedProfile->PreviewResolution)
			{
				SelectedResolution = Resolution;
				break;
			}
		}
	}
	if (DetailsView.IsValid())
	{
		DetailsView->SetObject(SelectedProfile.Get());
	}

	if (GConfig && bPersistSelection && CanPersistSelectedProfile())
	{
		GConfig->SetString(
			FavoriteConfigSection,
			LastProfileConfigKey,
			*FSoftObjectPath(SelectedProfile.Get()).ToString(),
			GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}
	else if (GConfig && !Profile)
	{
		GConfig->RemoveKey(FavoriteConfigSection, LastProfileConfigKey, GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	RebuildProfileEntryList();
	RebuildPreview();
}

bool SWidgetLayoutPreviewTab::CanPersistSelectedProfile() const
{
	return SelectedProfile.IsValid()
		&& !SelectedProfile->HasAnyFlags(RF_Transient)
		&& SelectedProfile->GetOutermost() != GetTransientPackage();
}

void SWidgetLayoutPreviewTab::OnProfileChanged(const FAssetData& AssetData)
{
	SetSelectedProfile(
		Cast<UWidgetLayoutPreviewProfile>(AssetData.GetAsset()),
		true);
}

void SWidgetLayoutPreviewTab::OnProfilePropertyChanged(
	const FPropertyChangedEvent& PropertyChangedEvent)
{
	RebuildProfileEntryList();
	RebuildPreview();
}

TSharedRef<SWidget> SWidgetLayoutPreviewTab::GenerateResolutionOption(
	TSharedPtr<FIntPoint> Option) const
{
	return SNew(STextBlock).Text(Option.IsValid()
		? FText::FromString(FString::Printf(TEXT("%d x %d"), Option->X, Option->Y))
		: LOCTEXT("CustomResolution", "Custom"));
}

void SWidgetLayoutPreviewTab::OnResolutionSelected(
	TSharedPtr<FIntPoint> Option,
	ESelectInfo::Type SelectInfo)
{
	if (!Option.IsValid() || !SelectedProfile.IsValid() || SelectInfo == ESelectInfo::Direct)
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("ChangePreviewResolution", "Change Widget Layout Preview Resolution"));
	SelectedProfile->Modify();
	SelectedProfile->PreviewResolution = *Option;
	SelectedProfile->MarkPackageDirty();
	SelectedResolution = Option;
	RebuildPreview();
}

FText SWidgetLayoutPreviewTab::GetSelectedResolutionText() const
{
	return SelectedProfile.IsValid()
		? FText::FromString(FString::Printf(
			TEXT("%d x %d"),
			SelectedProfile->PreviewResolution.X,
			SelectedProfile->PreviewResolution.Y))
		: LOCTEXT("NoResolution", "Resolution");
}

void SWidgetLayoutPreviewTab::CommitResolutionAxis(
	int32 Value,
	ETextCommit::Type CommitType,
	bool bWidth)
{
	if (!SelectedProfile.IsValid())
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("ChangeCustomPreviewResolution", "Change Custom Widget Layout Preview Resolution"));
	SelectedProfile->Modify();
	if (bWidth)
	{
		SelectedProfile->PreviewResolution.X = FMath::Max(1, Value);
	}
	else
	{
		SelectedProfile->PreviewResolution.Y = FMath::Max(1, Value);
	}
	SelectedProfile->MarkPackageDirty();
	SelectedResolution.Reset();
	if (ResolutionCombo.IsValid()) ResolutionCombo->ClearSelection();
	RebuildPreview();
}

void SWidgetLayoutPreviewTab::OnFitPreviewChanged(ECheckBoxState State)
{
	bFitPreview = State == ECheckBoxState::Checked;
	RefreshPreviewPresentation();
}

void SWidgetLayoutPreviewTab::OnSafeZoneChanged(ECheckBoxState State)
{
	if (!SelectedProfile.IsValid())
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("ToggleSafeZone", "Toggle Widget Layout Preview Safe Zone"));
	SelectedProfile->Modify();
	SelectedProfile->bShowSafeZone = State == ECheckBoxState::Checked;
	SelectedProfile->MarkPackageDirty();
	RefreshPreviewPresentation();
}

void SWidgetLayoutPreviewTab::OnZoomChanged(float Value)
{
	PreviewZoom = FMath::Clamp(Value, 0.1f, 2.0f);
	RefreshPreviewPresentation();
}

FText SWidgetLayoutPreviewTab::GetZoomText() const
{
	return FText::FromString(FString::Printf(TEXT("%d%%"), FMath::RoundToInt(PreviewZoom * 100.0f)));
}

FReply SWidgetLayoutPreviewTab::RefreshPreview()
{
	RebuildPreview();
	return FReply::Handled();
}

FReply SWidgetLayoutPreviewTab::OpenProfile()
{
	if (SelectedProfile.IsValid() && GEditor)
	{
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetEditorSubsystem->OpenEditorForAsset(SelectedProfile.Get());
		}
	}
	return FReply::Handled();
}

FReply SWidgetLayoutPreviewTab::OpenSelectedWidget()
{
	if (!SelectedEntry.IsValid() || !Session.IsValid() || !GEditor)
	{
		return FReply::Handled();
	}

	for (const FWidgetLayoutPreviewRuntimeEntry& Entry : Session->GetEntries())
	{
		if (Entry.EntryName == *SelectedEntry && !Entry.WidgetBlueprintPath.IsNull())
		{
			if (UObject* WidgetBlueprint = Entry.WidgetBlueprintPath.TryLoad())
			{
				if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
				{
					AssetEditorSubsystem->OpenEditorForAsset(WidgetBlueprint);
				}
			}
			break;
		}
	}
	return FReply::Handled();
}

// 프로필을 기준으로 transient preview world와 canvas를 다시 만든다.
void SWidgetLayoutPreviewTab::RebuildPreview()
{
	bPlaying = false;
	if (AnimationPlayer.IsValid())
	{
		AnimationPlayer->Reset();
	}
	PlaybackTime = 0.0f;
	SelectedAnimation.Reset();
	AnimationOptions.Reset();
	EntryOptions.Reset();

	if (PreviewHost.IsValid())
	{
		PreviewHost->SetContent(SNullWidget::NullWidget);
	}
	if (Session.IsValid())
	{
		Session->Reset();
	}

	if (!SelectedProfile.IsValid() || !Session.IsValid())
	{
		if (StatusText.IsValid())
		{
			StatusText->SetText(LOCTEXT("ChooseProfileStatus", "Choose a Widget Layout Preview Profile."));
		}
		if (PreviewHost.IsValid())
		{
			PreviewHost->SetContent(SNew(STextBlock).Text(LOCTEXT("NoPreview", "No profile selected.")));
		}
		return;
	}

	TArray<FText> ValidationErrors;
	if (!SelectedProfile->ValidateForPreview(ValidationErrors))
	{
		TArray<FString> ErrorStrings;
		for (const FText& Error : ValidationErrors)
		{
			ErrorStrings.Add(Error.ToString());
		}
		const FString ErrorMessage = TEXT("Profile is invalid; preview was not built.\n")
			+ FString::Join(ErrorStrings, TEXT("\n"));
		if (StatusText.IsValid())
		{
			StatusText->SetText(FText::FromString(ErrorMessage));
		}
		if (PreviewHost.IsValid())
		{
			PreviewHost->SetContent(SNew(STextBlock).Text(FText::FromString(ErrorMessage)).AutoWrapText(true));
		}
		return;
	}

	Session->Build(*SelectedProfile.Get(), SelectedProfileEntryName);
	const float DpiScale = GetPreviewDpiScale();
	RefreshPreviewPresentation();

	int32 SuccessCount = 0;
	TArray<FString> Errors;
	for (const FWidgetLayoutPreviewRuntimeEntry& Entry : Session->GetEntries())
	{
		SuccessCount += Entry.Widget ? 1 : 0;
		if (!Entry.Error.IsEmpty())
		{
			Errors.Add(FString::Printf(TEXT("%s: %s"), *Entry.EntryName.ToString(), *Entry.Error));
		}
	}
	if (StatusText.IsValid())
	{
		const FString ErrorSuffix = Errors.IsEmpty()
			? FString()
			: TEXT("\n") + FString::Join(Errors, TEXT("\n"));
		StatusText->SetText(FText::FromString(FString::Printf(
			TEXT("%d/%d widgets created | %dx%d | DPI %.3f%s%s"),
			SuccessCount,
			SelectedProfile->Entries.Num(),
			SelectedProfile->PreviewResolution.X,
			SelectedProfile->PreviewResolution.Y,
			DpiScale,
			CanPersistSelectedProfile() ? TEXT("") : TEXT(" | Auto-discovered (not saved)"),
			*ErrorSuffix)));
	}

	RebuildEntryOptions();
}

float SWidgetLayoutPreviewTab::GetPreviewDpiScale() const
{
	if (!SelectedProfile.IsValid() || !SelectedProfile->bUseProjectDpiScale)
	{
		return 1.0f;
	}

	const float DpiScale = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(
		SelectedProfile->PreviewResolution);
	return FMath::IsFinite(DpiScale) && DpiScale > SMALL_NUMBER ? DpiScale : 1.0f;
}

void SWidgetLayoutPreviewTab::RefreshPreviewPresentation()
{
	if (PreviewHost.IsValid()
		&& SelectedProfile.IsValid()
		&& Session.IsValid()
		&& Session->GetCanvas())
	{
		PreviewHost->SetContent(BuildPreviewContent(GetPreviewDpiScale()));
	}
}

// DPI와 safe-zone을 포함한 Slate 외곽을 만들고 preview canvas를 장착한다.
TSharedRef<SWidget> SWidgetLayoutPreviewTab::BuildPreviewContent(float DpiScale) const
{
	if (!SelectedProfile.IsValid() || !Session.IsValid() || !Session->GetCanvas())
	{
		return SNew(STextBlock).Text(LOCTEXT("PreviewUnavailable", "Preview unavailable."));
	}

	const float SafeDpiScale = FMath::Max(KINDA_SMALL_NUMBER, DpiScale);
	const FVector2D LogicalPreviewSize = ComputeLogicalPreviewSize(
		SelectedProfile->PreviewResolution,
		SafeDpiScale);
	TSharedRef<SOverlay> PreviewSurface = SNew(SOverlay);
	PreviewSurface->AddSlot()
	[
		SNew(SBorder)
		.Visibility(EVisibility::HitTestInvisible)
		.Padding(0.0f)
		.Clipping(EWidgetClipping::ClipToBounds)
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(SelectedProfile->BackgroundColor)
		[
			Session->GetCanvas()->TakeWidget()
		]
	];
	if (SelectedProfile->bShowSafeZone)
	{
		PreviewSurface->AddSlot()
		.Padding(ComputeSafeZonePadding(LogicalPreviewSize, SelectedProfile->SafeZonePaddingPercent))
		[
			SNew(SBorder)
			.Visibility(EVisibility::HitTestInvisible)
			.Padding(0.0f)
			.BorderImage(FAppStyle::GetBrush(TEXT("Debug.Border")))
			.BorderBackgroundColor(SelectedProfile->SafeZoneColor)
		];
	}

	TSharedRef<SWidget> DpiPreview =
		SNew(SDPIScaler)
		.DPIScale(SafeDpiScale)
		[
			SNew(SBox)
			.WidthOverride(LogicalPreviewSize.X)
			.HeightOverride(LogicalPreviewSize.Y)
			[
				PreviewSurface
			]
		];

	if (bFitPreview)
	{
		return SNew(SScaleBox)
			.Stretch(EStretch::ScaleToFit)
			[DpiPreview];
	}

	return SNew(SScrollBox)
		.Orientation(Orient_Vertical)
		+ SScrollBox::Slot()
		[
			SNew(SScrollBox)
			.Orientation(Orient_Horizontal)
			+ SScrollBox::Slot()
			[
				SNew(SScaleBox)
				.Stretch(EStretch::UserSpecified)
				.UserSpecifiedScale(PreviewZoom)
				[DpiPreview]
			]
		];
}

FVector2D SWidgetLayoutPreviewTab::ComputeLogicalPreviewSize(
	FIntPoint PhysicalResolution,
	float DpiScale)
{
	const float SafeDpiScale = FMath::Max(KINDA_SMALL_NUMBER, DpiScale);
	return FVector2D(
		static_cast<float>(PhysicalResolution.X) / SafeDpiScale,
		static_cast<float>(PhysicalResolution.Y) / SafeDpiScale);
}

FMargin SWidgetLayoutPreviewTab::ComputeSafeZonePadding(
	FVector2D LogicalPreviewSize,
	const FMargin& NormalizedPadding)
{
	return FMargin(
		LogicalPreviewSize.X * NormalizedPadding.Left,
		LogicalPreviewSize.Y * NormalizedPadding.Top,
		LogicalPreviewSize.X * NormalizedPadding.Right,
		LogicalPreviewSize.Y * NormalizedPadding.Bottom);
}

// 선택 항목의 layout 값을 profile에 기록하는 상세 편집 패널을 만든다.
TSharedRef<SWidget> SWidgetLayoutPreviewTab::BuildSelectedEntryEditor()
{
	auto MakeFloatEntry = [this](
		const FText& Label,
		TFunction<float(const FWidgetLayoutPreviewEntry&)> Getter,
		TFunction<void(FWidgetLayoutPreviewEntry&, float)> Setter)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(SBox)
				.WidthOverride(78.0f)
				[
					SNew(STextBlock)
					.Text(Label)
					.ColorAndOpacity_Lambda([this, Getter]()
					{
						const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
						const FWidgetLayoutPreviewEntry* Baseline = Entry ? BaselineEntries.Find(Entry->EntryName) : nullptr;
						const bool bChanged = Entry && Baseline && !FMath::IsNearlyEqual(Getter(*Entry), Getter(*Baseline));
						return bChanged
							? FSlateColor(FLinearColor(1.0f, 0.68f, 0.15f, 1.0f))
							: FSlateColor::UseForeground();
					})
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SNumericEntryBox<float>)
				.Value_Lambda([this, Getter]() -> TOptional<float>
				{
					if (const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry())
					{
						return Getter(*Entry);
					}
					return {};
				})
				.OnValueCommitted_Lambda([this, Setter](float Value, ETextCommit::Type)
				{
					ModifySelectedEntry([&](FWidgetLayoutPreviewEntry& Entry) { Setter(Entry, Value); });
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FCoreStyle::Get(), TEXT("NoBorder"))
				.ContentPadding(FMargin(2.0f, 0.0f))
				.Text(LOCTEXT("ResetField", "↺"))
				.ToolTipText(LOCTEXT("ResetFieldTip", "Restore this field to the value captured when the profile was opened or last saved."))
				.IsEnabled_Lambda([this, Getter]()
				{
					const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
					const FWidgetLayoutPreviewEntry* Baseline = Entry ? BaselineEntries.Find(Entry->EntryName) : nullptr;
					return Entry && Baseline && !FMath::IsNearlyEqual(Getter(*Entry), Getter(*Baseline));
				})
				.OnClicked_Lambda([this, Getter, Setter]()
				{
					const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
					const FWidgetLayoutPreviewEntry* Baseline = Entry ? BaselineEntries.Find(Entry->EntryName) : nullptr;
					if (Baseline)
					{
						const float BaselineValue = Getter(*Baseline);
						ModifySelectedEntry([&](FWidgetLayoutPreviewEntry& MutableEntry)
						{
							Setter(MutableEntry, BaselineValue);
						});
					}
					return FReply::Handled();
				})
			];
	};

	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
		.Padding(6.0f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(STextBlock).Text(this, &SWidgetLayoutPreviewTab::GetSelectedEntryText)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("SaveProfile", "Apply"))
					.IsEnabled_Lambda([this]() { return CanPersistSelectedProfile(); })
					.OnClicked(this, &SWidgetLayoutPreviewTab::SaveProfile)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("ResetSelected", "Reset"))
					.IsEnabled_Lambda([this]() { return GetSelectedProfileEntry() != nullptr; })
					.OnClicked(this, &SWidgetLayoutPreviewTab::ResetSelectedEntryLayout)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("OpenSelectedWidgetEditor", "Open"))
					.ToolTipText(LOCTEXT("OpenSelectedWidgetEditorTip", "Open the selected Widget Blueprint."))
					.IsEnabled_Lambda([this]() { return GetSelectedProfileEntry() != nullptr; })
					.OnClicked(this, &SWidgetLayoutPreviewTab::OpenSelectedWidget)
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text_Lambda([this]()
				{
					const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
					return Entry
						? FText::FromString(FString::Printf(TEXT("Path: %s"), *Entry->WidgetBlueprint.ToString()))
						: FText::GetEmpty();
				})
				.AutoWrapText(true)
				.ColorAndOpacity(FLinearColor(0.75f, 0.75f, 0.75f, 1.0f))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 5.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(78.0f)
					[SNew(STextBlock).Text(LOCTEXT("Category", "Category"))]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SEditableTextBox)
					.Text_Lambda([this]()
					{
						const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
						return Entry ? FText::FromName(Entry->Category) : FText::GetEmpty();
					})
					.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
					{
						ModifySelectedEntry([&Text](FWidgetLayoutPreviewEntry& Entry)
						{
							Entry.Category = FName(*Text.ToString().TrimStartAndEnd());
						});
					})
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 5.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
					return Entry && Entry->bAutoSize ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					ModifySelectedEntry([State](FWidgetLayoutPreviewEntry& Entry)
					{
						Entry.bAutoSize = State == ECheckBoxState::Checked;
					});
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AutoSize", "Auto Size"))
					.ColorAndOpacity_Lambda([this]()
					{
						const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
						const FWidgetLayoutPreviewEntry* Baseline = Entry ? BaselineEntries.Find(Entry->EntryName) : nullptr;
						return Entry && Baseline && Entry->bAutoSize != Baseline->bAutoSize
							? FSlateColor(FLinearColor(1.0f, 0.68f, 0.15f, 1.0f))
							: FSlateColor::UseForeground();
					})
				]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f)
				[
					SNew(SButton)
					.ButtonStyle(FCoreStyle::Get(), TEXT("NoBorder"))
					.ContentPadding(FMargin(2.0f, 0.0f))
					.Text(LOCTEXT("ResetAutoSize", "↺"))
					.ToolTipText(LOCTEXT("ResetAutoSizeTip", "Restore Auto Size to the value captured when the profile was opened or last saved."))
					.IsEnabled_Lambda([this]()
					{
						const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
						const FWidgetLayoutPreviewEntry* Baseline = Entry ? BaselineEntries.Find(Entry->EntryName) : nullptr;
						return Entry && Baseline && Entry->bAutoSize != Baseline->bAutoSize;
					})
					.OnClicked_Lambda([this]()
					{
						const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
						const FWidgetLayoutPreviewEntry* Baseline = Entry ? BaselineEntries.Find(Entry->EntryName) : nullptr;
						if (Baseline)
						{
							const bool bBaselineAutoSize = Baseline->bAutoSize;
							ModifySelectedEntry([bBaselineAutoSize](FWidgetLayoutPreviewEntry& MutableEntry)
							{
								MutableEntry.bAutoSize = bBaselineAutoSize;
							});
						}
						return FReply::Handled();
					})
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12.0f, 0.0f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]()
					{
						const FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
						return Entry && Entry->bFragment ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						ModifySelectedEntry([State](FWidgetLayoutPreviewEntry& Entry)
						{
							Entry.bFragment = State == ECheckBoxState::Checked;
						});
					})
					[SNew(STextBlock).Text(LOCTEXT("Fragment", "Fragment / Piece"))]
				]
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("AnchorMinX", "Anchor Min X"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Anchors.Minimum.X; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Anchors.Minimum.X = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("AnchorMinY", "Anchor Min Y"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Anchors.Minimum.Y; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Anchors.Minimum.Y = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("AnchorMaxX", "Anchor Max X"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Anchors.Maximum.X; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Anchors.Maximum.X = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("AnchorMaxY", "Anchor Max Y"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Anchors.Maximum.Y; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Anchors.Maximum.Y = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("AlignmentX", "Alignment X"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Alignment.X; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Alignment.X = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("AlignmentY", "Alignment Y"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Alignment.Y; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Alignment.Y = Value; })
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("PositionX", "Position X"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Offsets.Left; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Offsets.Left = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("PositionY", "Position Y"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Offsets.Top; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Offsets.Top = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("SizeX", "Size X"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Offsets.Right; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Offsets.Right = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("SizeY", "Size Y"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return Entry.CanvasLayout.Offsets.Bottom; },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.CanvasLayout.Offsets.Bottom = Value; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				MakeFloatEntry(
					LOCTEXT("ZOrder", "Z Order"),
					[](const FWidgetLayoutPreviewEntry& Entry) { return static_cast<float>(Entry.ZOrder); },
					[](FWidgetLayoutPreviewEntry& Entry, float Value) { Entry.ZOrder = FMath::RoundToInt(Value); })
			]
			]
		];
}

// 검색/카테고리/즐겨찾기 필터를 반영해 프로필 항목 목록을 갱신한다.
void SWidgetLayoutPreviewTab::RebuildProfileEntryList()
{
	const FName PreviousSelection = SelectedProfileEntryName;
	const FName PreviousCategory = SelectedCategory.IsValid() ? *SelectedCategory : NAME_None;
	AllProfileEntryIndices.Reset();
	FilteredProfileEntryIndices.Reset();
	CategoryOptions.Reset();
	CategoryOptions.Add(MakeShared<FName>(NAME_None));
	if (SelectedProfile.IsValid())
	{
		TSet<FName> Categories;
		for (int32 Index = 0; Index < SelectedProfile->Entries.Num(); ++Index)
		{
			AllProfileEntryIndices.Add(MakeShared<int32>(Index));
			if (!SelectedProfile->Entries[Index].Category.IsNone())
			{
				Categories.Add(SelectedProfile->Entries[Index].Category);
			}
		}
		TArray<FName> SortedCategories = Categories.Array();
		SortedCategories.Sort(FNameLexicalLess());
		for (const FName Category : SortedCategories)
		{
			CategoryOptions.Add(MakeShared<FName>(Category));
		}
	}
	SelectedCategory = CategoryOptions[0];
	for (const TSharedPtr<FName>& Category : CategoryOptions)
	{
		if (Category.IsValid() && *Category == PreviousCategory)
		{
			SelectedCategory = Category;
			break;
		}
	}
	if (CategoryCombo.IsValid())
	{
		CategoryCombo->RefreshOptions();
		CategoryCombo->SetSelectedItem(SelectedCategory);
	}
	for (const TSharedPtr<int32>& Index : AllProfileEntryIndices)
	{
		if (!Index.IsValid() || !SelectedProfile->Entries.IsValidIndex(*Index))
		{
			continue;
		}
		const FWidgetLayoutPreviewEntry& Entry = SelectedProfile->Entries[*Index];
		const FString Searchable = FString::Printf(
			TEXT("%s %s %s %s"),
			*Entry.EntryName.ToString(),
			*Entry.WidgetBlueprint.ToString(),
			*Entry.Category.ToString(),
			Entry.bFragment ? TEXT("fragment") : TEXT("screen")).ToLower();
		const bool bMatchesSearch = EntrySearchLower.IsEmpty() || Searchable.Contains(EntrySearchLower);
		const bool bMatchesCategory = !SelectedCategory.IsValid()
			|| SelectedCategory->IsNone()
			|| Entry.Category == *SelectedCategory;
		const bool bMatchesFavorite = !bFavoritesOnly || IsEntryFavorite(*Index);
		const bool bMatchesFragment = bShowFragments || !Entry.bFragment;
		if (bMatchesSearch && bMatchesCategory && bMatchesFavorite && bMatchesFragment)
		{
			FilteredProfileEntryIndices.Add(Index);
		}
	}
	if (ProfileEntryList.IsValid())
	{
		ProfileEntryList->RequestListRefresh();
	}
	if (!PreviousSelection.IsNone())
	{
		for (const TSharedPtr<int32>& Index : FilteredProfileEntryIndices)
		{
			if (Index.IsValid() && SelectedProfile->Entries.IsValidIndex(*Index) &&
				SelectedProfile->Entries[*Index].EntryName == PreviousSelection)
			{
				if (ProfileEntryList.IsValid()) ProfileEntryList->SetSelection(Index);
				SelectedProfileEntryName = PreviousSelection;
				break;
			}
		}
	}
}

TSharedRef<ITableRow> SWidgetLayoutPreviewTab::GenerateProfileEntryRow(
	TSharedPtr<int32> EntryIndex,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	const int32 Index = EntryIndex.IsValid() ? *EntryIndex : INDEX_NONE;
	const bool bValid = SelectedProfile.IsValid() && SelectedProfile->Entries.IsValidIndex(Index);
	const FName EntryName = bValid ? SelectedProfile->Entries[Index].EntryName : NAME_None;
	const FString WidgetName = bValid ? SelectedProfile->Entries[Index].WidgetBlueprint.GetAssetName() : FString();
	const FName Category = bValid ? SelectedProfile->Entries[Index].Category : NAME_None;
	const bool bFragment = bValid && SelectedProfile->Entries[Index].bFragment;

	return SNew(STableRow<TSharedPtr<int32>>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("PreviewToggleTip", "Keep this widget visible on the composed preview Canvas. The selected widget remains visible for inspection even when unchecked."))
				.IsChecked_Lambda([this, Index]()
				{
					return SelectedProfile.IsValid() && SelectedProfile->Entries.IsValidIndex(Index) &&
						SelectedProfile->Entries[Index].bVisible
						? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, Index](ECheckBoxState) { ToggleEntryVisible(Index); })
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FCoreStyle::Get(), TEXT("NoBorder"))
				.ContentPadding(FMargin(2.0f, 0.0f))
				.ToolTipText(LOCTEXT("FavoriteEntryTip", "Toggle favorite."))
				.Text_Lambda([this, Index]()
				{
					return IsEntryFavorite(Index) ? LOCTEXT("FavoriteEntryOn", "★") : LOCTEXT("FavoriteEntryOff", "☆");
				})
				.ForegroundColor_Lambda([this, Index]()
				{
					return IsEntryFavorite(Index)
						? FSlateColor(FLinearColor(1.0f, 0.84f, 0.20f, 1.0f))
						: FSlateColor(FLinearColor(0.55f, 0.55f, 0.55f, 1.0f));
				})
				.OnClicked_Lambda([this, Index]() { ToggleEntryFavorite(Index); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FCoreStyle::Get(), TEXT("NoBorder"))
				.ContentPadding(FMargin(2.0f, 0.0f))
				.Text(LOCTEXT("ResetEntry", "↺"))
				.ToolTipText(LOCTEXT("ResetEntryTip", "Restore this entry to the layout captured when the profile was opened or last saved."))
				.IsEnabled_Lambda([this, Index]() { return IsEntryModified(Index); })
				.OnClicked_Lambda([this, Index]() { ResetEntryLayout(Index); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this, Index, EntryName, WidgetName, Category, bFragment]()
				{
					const FString CategoryPrefix = Category.IsNone()
						? FString()
						: FString::Printf(TEXT("[%s] "), *Category.ToString());
					return FText::FromString(FString::Printf(
						TEXT("%s%s%s  (%s)%s"),
						*CategoryPrefix,
						*EntryName.ToString(),
						bFragment ? TEXT(" [Fragment]") : TEXT(""),
						*WidgetName,
						IsEntryModified(Index) ? TEXT("  *") : TEXT("")));
				})
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
				.ColorAndOpacity_Lambda([this, Index, bFragment]()
				{
					if (Session.IsValid())
					{
						for (const FWidgetLayoutPreviewRuntimeEntry& RuntimeEntry : Session->GetEntries())
						{
							if (SelectedProfile.IsValid() && SelectedProfile->Entries.IsValidIndex(Index)
								&& RuntimeEntry.EntryName == SelectedProfile->Entries[Index].EntryName
								&& !RuntimeEntry.Error.IsEmpty())
							{
								return FSlateColor(FLinearColor(1.0f, 0.35f, 0.30f, 1.0f));
							}
						}
					}
					return bFragment
						? FSlateColor(FLinearColor(1.0f, 0.62f, 0.15f, 1.0f))
						: FSlateColor::UseForeground();
				})
				.ToolTipText_Lambda([this, Index]()
				{
					if (!SelectedProfile.IsValid() || !SelectedProfile->Entries.IsValidIndex(Index))
					{
						return FText::GetEmpty();
					}
					const FWidgetLayoutPreviewEntry& Entry = SelectedProfile->Entries[Index];
					FString Tooltip = Entry.WidgetBlueprint.ToString();
					if (Session.IsValid())
					{
						for (const FWidgetLayoutPreviewRuntimeEntry& RuntimeEntry : Session->GetEntries())
						{
							if (RuntimeEntry.EntryName == Entry.EntryName && !RuntimeEntry.Error.IsEmpty())
							{
								Tooltip += TEXT("\n") + RuntimeEntry.Error;
								break;
							}
						}
					}
					return FText::FromString(Tooltip);
				})
			]
		];
}

void SWidgetLayoutPreviewTab::OnProfileEntrySelected(
	TSharedPtr<int32> EntryIndex,
	ESelectInfo::Type SelectInfo)
{
	if (!EntryIndex.IsValid() || !SelectedProfile.IsValid() || !SelectedProfile->Entries.IsValidIndex(*EntryIndex))
	{
		return;
	}
	const FName EntryName = SelectedProfile->Entries[*EntryIndex].EntryName;
	SelectedProfileEntryName = EntryName;
	if (SelectInfo != ESelectInfo::Direct)
	{
		RebuildPreview();
	}
}

void SWidgetLayoutPreviewTab::OnEntrySearchChanged(const FText& Text)
{
	EntrySearchLower = Text.ToString().TrimStartAndEnd().ToLower();
	RebuildProfileEntryList();
}

void SWidgetLayoutPreviewTab::OnFavoritesOnlyChanged(ECheckBoxState State)
{
	bFavoritesOnly = State == ECheckBoxState::Checked;
	RebuildProfileEntryList();
}

void SWidgetLayoutPreviewTab::OnShowFragmentsChanged(ECheckBoxState State)
{
	bShowFragments = State == ECheckBoxState::Checked;
	RebuildProfileEntryList();
}

TSharedRef<SWidget> SWidgetLayoutPreviewTab::GenerateCategoryOption(
	TSharedPtr<FName> Option) const
{
	return SNew(STextBlock).Text(!Option.IsValid() || Option->IsNone()
		? LOCTEXT("AllCategories", "All categories")
		: FText::FromName(*Option));
}

void SWidgetLayoutPreviewTab::OnCategorySelected(
	TSharedPtr<FName> Option,
	ESelectInfo::Type SelectInfo)
{
	if (!Option.IsValid())
	{
		return;
	}
	SelectedCategory = Option;
	if (SelectInfo == ESelectInfo::Direct)
	{
		return;
	}
	RebuildProfileEntryList();
}

FText SWidgetLayoutPreviewTab::GetSelectedCategoryText() const
{
	return !SelectedCategory.IsValid() || SelectedCategory->IsNone()
		? LOCTEXT("AllCategories", "All categories")
		: FText::FromName(*SelectedCategory);
}

FReply SWidgetLayoutPreviewTab::ClearVisibleEntries()
{
	if (!SelectedProfile.IsValid()) return FReply::Handled();
	const FScopedTransaction Transaction(LOCTEXT("ClearPreviewEntries", "Clear Widget Layout Preview Entries"));
	SelectedProfile->Modify();
	for (FWidgetLayoutPreviewEntry& Entry : SelectedProfile->Entries) Entry.bVisible = false;
	SelectedProfile->MarkPackageDirty();
	RebuildProfileEntryList();
	RebuildPreview();
	return FReply::Handled();
}

FReply SWidgetLayoutPreviewTab::SaveProfile()
{
	if (CanPersistSelectedProfile())
	{
		TArray<UPackage*> PackagesToSave;
		PackagesToSave.Add(SelectedProfile->GetOutermost());
		if (FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave, false, false)
			== FEditorFileUtils::PR_Success)
		{
			CaptureBaseline();
			RebuildProfileEntryList();
		}
	}
	return FReply::Handled();
}

FReply SWidgetLayoutPreviewTab::ResetSelectedEntryLayout()
{
	if (!SelectedProfile.IsValid()) return FReply::Handled();
	const FWidgetLayoutPreviewEntry* Selected = GetSelectedProfileEntry();
	if (!Selected) return FReply::Handled();
	const int32 EntryIndex = SelectedProfile->Entries.IndexOfByPredicate([this](const FWidgetLayoutPreviewEntry& Entry)
	{
		const FWidgetLayoutPreviewEntry* SelectedEntryData = GetSelectedProfileEntry();
		return SelectedEntryData && Entry.EntryName == SelectedEntryData->EntryName;
	});
	ResetEntryLayout(EntryIndex);
	return FReply::Handled();
}

void SWidgetLayoutPreviewTab::ResetEntryLayout(int32 EntryIndex)
{
	if (!SelectedProfile.IsValid() || !SelectedProfile->Entries.IsValidIndex(EntryIndex))
	{
		return;
	}
	const FWidgetLayoutPreviewEntry* Baseline = BaselineEntries.Find(
		SelectedProfile->Entries[EntryIndex].EntryName);
	if (!Baseline)
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("ResetPreviewEntry", "Reset Widget Layout Preview Entry"));
	SelectedProfile->Modify();
	FWidgetLayoutPreviewEntry& Entry = SelectedProfile->Entries[EntryIndex];
	Entry.CanvasLayout = Baseline->CanvasLayout;
	Entry.bAutoSize = Baseline->bAutoSize;
	Entry.ZOrder = Baseline->ZOrder;
	SelectedProfile->MarkPackageDirty();
	RebuildPreview();
	RebuildProfileEntryList();
}

bool SWidgetLayoutPreviewTab::IsEntryModified(int32 EntryIndex) const
{
	if (!SelectedProfile.IsValid() || !SelectedProfile->Entries.IsValidIndex(EntryIndex))
	{
		return false;
	}
	const FWidgetLayoutPreviewEntry& Entry = SelectedProfile->Entries[EntryIndex];
	const FWidgetLayoutPreviewEntry* Baseline = BaselineEntries.Find(Entry.EntryName);
	if (!Baseline)
	{
		return true;
	}
	return Entry.CanvasLayout.Anchors.Minimum != Baseline->CanvasLayout.Anchors.Minimum
		|| Entry.CanvasLayout.Anchors.Maximum != Baseline->CanvasLayout.Anchors.Maximum
		|| Entry.CanvasLayout.Alignment != Baseline->CanvasLayout.Alignment
		|| Entry.CanvasLayout.Offsets != Baseline->CanvasLayout.Offsets
		|| Entry.bAutoSize != Baseline->bAutoSize
		|| Entry.ZOrder != Baseline->ZOrder;
}

void SWidgetLayoutPreviewTab::CaptureBaseline()
{
	BaselineEntries.Reset();
	if (!SelectedProfile.IsValid())
	{
		return;
	}
	for (const FWidgetLayoutPreviewEntry& Entry : SelectedProfile->Entries)
	{
		BaselineEntries.Add(Entry.EntryName, Entry);
	}
}

void SWidgetLayoutPreviewTab::ToggleEntryVisible(int32 EntryIndex)
{
	if (!SelectedProfile.IsValid() || !SelectedProfile->Entries.IsValidIndex(EntryIndex)) return;
	const FScopedTransaction Transaction(LOCTEXT("TogglePreviewEntry", "Toggle Widget Layout Preview Entry"));
	SelectedProfile->Modify();
	SelectedProfile->Entries[EntryIndex].bVisible = !SelectedProfile->Entries[EntryIndex].bVisible;
	SelectedProfile->MarkPackageDirty();
	RebuildPreview();
	RebuildProfileEntryList();
}

void SWidgetLayoutPreviewTab::ToggleEntryFavorite(int32 EntryIndex)
{
	if (!SelectedProfile.IsValid() || !SelectedProfile->Entries.IsValidIndex(EntryIndex)) return;
	const FString Key = SelectedProfile->Entries[EntryIndex].WidgetBlueprint.ToString();
	if (FavoriteEntries.Contains(Key)) FavoriteEntries.Remove(Key);
	else FavoriteEntries.Add(Key);
	SaveFavorites();
	if (ProfileEntryList.IsValid()) ProfileEntryList->RequestListRefresh();
}

bool SWidgetLayoutPreviewTab::IsEntryFavorite(int32 EntryIndex) const
{
	return SelectedProfile.IsValid() && SelectedProfile->Entries.IsValidIndex(EntryIndex) &&
		FavoriteEntries.Contains(SelectedProfile->Entries[EntryIndex].WidgetBlueprint.ToString());
}

FWidgetLayoutPreviewEntry* SWidgetLayoutPreviewTab::GetSelectedProfileEntry()
{
	if (!SelectedProfile.IsValid()) return nullptr;
	const FName EntryName = !SelectedProfileEntryName.IsNone()
		? SelectedProfileEntryName
		: SelectedEntry.IsValid() ? *SelectedEntry : NAME_None;
	if (EntryName.IsNone()) return nullptr;
	return SelectedProfile->Entries.FindByPredicate([this](const FWidgetLayoutPreviewEntry& Entry)
	{
		const FName EntryName = !SelectedProfileEntryName.IsNone()
			? SelectedProfileEntryName
			: SelectedEntry.IsValid() ? *SelectedEntry : NAME_None;
		return Entry.EntryName == EntryName;
	});
}

const FWidgetLayoutPreviewEntry* SWidgetLayoutPreviewTab::GetSelectedProfileEntry() const
{
	if (!SelectedProfile.IsValid()) return nullptr;
	const FName EntryName = !SelectedProfileEntryName.IsNone()
		? SelectedProfileEntryName
		: SelectedEntry.IsValid() ? *SelectedEntry : NAME_None;
	if (EntryName.IsNone()) return nullptr;
	return SelectedProfile->Entries.FindByPredicate([this](const FWidgetLayoutPreviewEntry& Entry)
	{
		const FName EntryName = !SelectedProfileEntryName.IsNone()
			? SelectedProfileEntryName
			: SelectedEntry.IsValid() ? *SelectedEntry : NAME_None;
		return Entry.EntryName == EntryName;
	});
}

void SWidgetLayoutPreviewTab::ModifySelectedEntry(
	TFunctionRef<void(FWidgetLayoutPreviewEntry&)> Mutator)
{
	FWidgetLayoutPreviewEntry* Entry = GetSelectedProfileEntry();
	if (!Entry || !SelectedProfile.IsValid()) return;
	const FScopedTransaction Transaction(LOCTEXT("EditPreviewEntry", "Edit Widget Layout Preview Entry"));
	SelectedProfile->Modify();
	Mutator(*Entry);
	SelectedProfile->MarkPackageDirty();
	RebuildPreview();
	RebuildProfileEntryList();
}

void SWidgetLayoutPreviewTab::LoadFavorites()
{
	TArray<FString> Values;
	if (GConfig) GConfig->GetArray(FavoriteConfigSection, FavoriteConfigKey, Values, GEditorPerProjectIni);
	FavoriteEntries.Append(Values);
}

void SWidgetLayoutPreviewTab::SaveFavorites() const
{
	if (!GConfig) return;
	TArray<FString> Values = FavoriteEntries.Array();
	Values.Sort();
	GConfig->SetArray(FavoriteConfigSection, FavoriteConfigKey, Values, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);
}

void SWidgetLayoutPreviewTab::RebuildEntryOptions()
{
	const FName PreviousSelection = !SelectedProfileEntryName.IsNone()
		? SelectedProfileEntryName
		: SelectedEntry.IsValid() ? *SelectedEntry : NAME_None;
	EntryOptions.Reset();
	if (Session.IsValid())
	{
		for (const FWidgetLayoutPreviewRuntimeEntry& Entry : Session->GetEntries())
		{
			if (Entry.Widget)
			{
				EntryOptions.Add(MakeShared<FName>(Entry.EntryName));
			}
		}
	}
	if (EntryCombo.IsValid())
	{
		EntryCombo->RefreshOptions();
		EntryCombo->ClearSelection();
	}
	SelectedEntry.Reset();
	for (const TSharedPtr<FName>& Option : EntryOptions)
	{
		if (Option.IsValid() && *Option == PreviousSelection)
		{
			SelectedEntry = Option;
			break;
		}
	}
	if (!SelectedEntry.IsValid() && !EntryOptions.IsEmpty())
	{
		SelectedEntry = EntryOptions[0];
	}
	if (SelectedEntry.IsValid() && EntryCombo.IsValid())
	{
		EntryCombo->SetSelectedItem(SelectedEntry);
	}
	RebuildAnimationOptions();
}

// 선택 위젯의 애니메이션 목록을 다시 읽고 기존 재생 상태를 초기화한다.
void SWidgetLayoutPreviewTab::RebuildAnimationOptions()
{
	bPlaying = false;
	if (AnimationPlayer.IsValid())
	{
		AnimationPlayer->Reset();
	}
	PlaybackTime = 0.0f;
	SelectedAnimation.Reset();
	AnimationOptions.Reset();
	for (FWidgetLayoutPreviewAnimationInfo& Info : FWidgetLayoutPreviewAnimation::Discover(GetSelectedPreviewWidget()))
	{
		AnimationOptions.Add(MakeShared<FWidgetLayoutPreviewAnimationInfo>(MoveTemp(Info)));
	}
	if (AnimationCombo.IsValid())
	{
		AnimationCombo->RefreshOptions();
		AnimationCombo->ClearSelection();
	}
}

TSharedRef<SWidget> SWidgetLayoutPreviewTab::GenerateEntryOption(TSharedPtr<FName> Option) const
{
	return SNew(STextBlock)
		.Text(Option.IsValid() ? FText::FromName(*Option) : FText::GetEmpty());
}

void SWidgetLayoutPreviewTab::OnEntrySelected(
	TSharedPtr<FName> Option,
	ESelectInfo::Type SelectInfo)
{
	SelectedEntry = MoveTemp(Option);
	RebuildAnimationOptions();
}

FText SWidgetLayoutPreviewTab::GetSelectedEntryText() const
{
	return SelectedEntry.IsValid()
		? FText::FromName(*SelectedEntry)
		: LOCTEXT("SelectEntry", "Select preview entry");
}

TSharedRef<SWidget> SWidgetLayoutPreviewTab::GenerateAnimationOption(
	TSharedPtr<FWidgetLayoutPreviewAnimationInfo> Option) const
{
	return SNew(STextBlock)
		.Text(Option.IsValid() ? Option->DisplayName : FText::GetEmpty());
}

void SWidgetLayoutPreviewTab::OnAnimationSelected(
	TSharedPtr<FWidgetLayoutPreviewAnimationInfo> Option,
	ESelectInfo::Type SelectInfo)
{
	bPlaying = false;
	PlaybackTime = 0.0f;
	if (AnimationPlayer.IsValid())
	{
		AnimationPlayer->Reset();
	}
	SelectedAnimation = MoveTemp(Option);
	if (SelectedAnimation.IsValid() && AnimationPlayer.IsValid())
	{
		AnimationPlayer->Initialize(
			GetSelectedPreviewWidget(),
			SelectedAnimation->Animation.Get(),
			SelectedAnimation->Duration);
	}
}

FText SWidgetLayoutPreviewTab::GetSelectedAnimationText() const
{
	return SelectedAnimation.IsValid()
		? SelectedAnimation->DisplayName
		: LOCTEXT("SelectAnimation", "Select animation");
}

// 실제 UUserWidget 콜백을 호출하지 않는 preview 전용 재생을 시작한다.
FReply SWidgetLayoutPreviewTab::PlayPlayback()
{
	if (!SelectedAnimation.IsValid()
		|| !AnimationPlayer.IsValid()
		|| !AnimationPlayer->IsReady()
		|| SelectedAnimation->Duration <= SMALL_NUMBER)
	{
		bPlaying = false;
		return FReply::Handled();
	}

	if (!bPlaying)
	{
		if (PlaybackTime >= SelectedAnimation->Duration)
		{
			PlaybackTime = 0.0f;
		}
		bPlaying = AnimationPlayer->Play(PlaybackTime, bLoop, PlaybackSpeed);
	}
	return FReply::Handled();
}

FReply SWidgetLayoutPreviewTab::PausePlayback()
{
	if (AnimationPlayer.IsValid() && AnimationPlayer->IsReady())
	{
		AnimationPlayer->Pause();
		PlaybackTime = AnimationPlayer->GetCurrentTime();
	}
	bPlaying = false;
	return FReply::Handled();
}

FReply SWidgetLayoutPreviewTab::StopPlayback()
{
	bPlaying = false;
	PlaybackTime = 0.0f;
	if (AnimationPlayer.IsValid())
	{
		AnimationPlayer->Stop();
	}
	return FReply::Handled();
}

void SWidgetLayoutPreviewTab::OnLoopChanged(ECheckBoxState State)
{
	bLoop = State == ECheckBoxState::Checked;
	if (AnimationPlayer.IsValid())
	{
		AnimationPlayer->SetLooping(bLoop);
	}
}

void SWidgetLayoutPreviewTab::OnScrubChanged(float NormalizedValue)
{
	if (!SelectedAnimation.IsValid())
	{
		return;
	}
	bPlaying = false;
	PlaybackTime = FMath::Clamp(NormalizedValue, 0.0f, 1.0f) * SelectedAnimation->Duration;
	if (AnimationPlayer.IsValid())
	{
		AnimationPlayer->SetPose(PlaybackTime);
	}
}

float SWidgetLayoutPreviewTab::GetScrubValue() const
{
	return SelectedAnimation.IsValid() && SelectedAnimation->Duration > SMALL_NUMBER
		? PlaybackTime / SelectedAnimation->Duration
		: 0.0f;
}

UUserWidget* SWidgetLayoutPreviewTab::GetSelectedPreviewWidget() const
{
	if (!SelectedEntry.IsValid() || !Session.IsValid())
	{
		return nullptr;
	}
	for (const FWidgetLayoutPreviewRuntimeEntry& Entry : Session->GetEntries())
	{
		if (Entry.EntryName == *SelectedEntry)
		{
			return Entry.Widget;
		}
	}
	return nullptr;
}

void SWidgetLayoutPreviewTab::Tick(
	const FGeometry& AllottedGeometry,
	const double InCurrentTime,
	const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (bRebuildRequested)
	{
		bRebuildRequested = false;
		RebuildPreview();
		return;
	}
	if (!bPlaying
		|| !SelectedAnimation.IsValid()
		|| !AnimationPlayer.IsValid()
		|| !AnimationPlayer->IsReady())
	{
		return;
	}

	AnimationPlayer->Tick(InDeltaTime);
	PlaybackTime = AnimationPlayer->GetCurrentTime();
	bPlaying = AnimationPlayer->IsPlaying();
}

void SWidgetLayoutPreviewTab::OnBlueprintCompiled()
{
	bRebuildRequested = true;
}

#undef LOCTEXT_NAMESPACE
