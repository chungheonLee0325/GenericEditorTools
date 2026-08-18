// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/BindWidgetPanelSettings.h"

FBindWidgetPanelSettings& FBindWidgetPanelSettings::Get()
{
	static FBindWidgetPanelSettings Instance;
	return Instance;
}

FBindWidgetPanelSettings::FBindWidgetPanelSettings()
{
	ResetToDefaults();
}

void FBindWidgetPanelSettings::ResetToDefaults()
{
	// Status Colors
	BoundColor = FLinearColor::Green;
	MissingColor = FLinearColor::Red;
	OptionalColor = FLinearColor::Yellow;
	NameLookupColor = FLinearColor(0.0f, 0.5f, 1.0f); // Blue

	// Visibility Colors
	VisibleColor = FLinearColor(0.2f, 0.8f, 0.2f);
	HiddenColor = FLinearColor(0.5f, 0.5f, 0.5f);
	CollapsedColor = FLinearColor(0.5f, 0.5f, 0.5f);
	HitTestInvisibleColor = FLinearColor(0.3f, 0.8f, 0.9f);
	ParentHiddenBgColor = FLinearColor(0.5f, 0.5f, 0.5f, 0.15f);
	ParentHitBlockedBgColor = FLinearColor(0.3f, 0.7f, 0.8f, 0.15f);

	// Visibility Typography
	HiddenOpacity = 0.65f;
	CollapsedOpacity = 0.35f;
	bCollapsedItalic = true;
	bShowHitTestTag = true;

	// BindWidget Filters (기존 필터)
	bFilterShowBound = true;
	bFilterShowMissing = true;
	bFilterShowOptional = true;
	bFilterShowNameLookup = true;
	bFilterShowNormal = true;
	bFilterShowSlot = true;
	bFilterShowAnimation = true;
	bShowInheritedWidgets = true;
	bIncludeParentCpp = true;
	InheritedOpacity = 0.6f;
	bInheritedItalic = true;

	// Mode Buttons
	bBindWidgetModeEnabled = true;  // BINDWIDGET 기본 ON
	bShowVisibilityInfo = false;
	bShowLocalizationInfo = false;
	bNameCopyMode = false;
	bShowDeveloperMode = false;
	bShowUsagePanel = false;
	bShowWidgetType = false;
	bShowBPBadge = true;
	bShowBPRefBadge = true;
	bShowParentCppBadge = true;
	bShowLocalizationBadges = true;
	bShowVisibilityBadges = true;

	// Visibility Filters - Widget State (VISIBILITY 버튼 활성화 시 표시)
	bVisFilterVisible = true;
	bVisFilterHidden = true;
	bVisFilterCollapsed = true;
	bVisFilterHitTestInvisible = true;
	bVisFilterSelfHitTestInvisible = true;

	// Visibility Filters - Control Source
	bVisFilterAnim = true;
	bVisFilterCpp = true;
	bVisFilterBP = true;
	bVisFilterHiddenOnly = false;

	// Localization Filters
	bTextShowIssueRoot = true;
	bTextFilterUnkeyedLiteral = true;
	bTextFilterEmpty = true;
	bTextFilterCodeControlled = true;
	bTextFilterHardcoded = true;
	bTextFilterLocalized = true;
	bTextFilterOther = false;

	// Misc
	bLogBindWidgetOnClick = false;
	bEnableDebugLogs = false;

	// Auto Refresh
	bAutoRefreshEnabled = true;
	AutoRefreshInterval = 1.0f;

	// Persistence
	LastSearchText = TEXT("");

	// Export
	ExportMode = EExportMode::Declarations;
}

void FBindWidgetPanelSettings::SaveToConfig()
{
	// TODO: GConfig를 사용하여 에디터 설정 파일에 저장
	// 현재는 static 변수로 세션 내 유지
}

void FBindWidgetPanelSettings::LoadFromConfig()
{
	// TODO: GConfig를 사용하여 에디터 설정 파일에서 로드
	// 현재는 기본값 사용
}
