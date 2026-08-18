// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * Export 모드 타입
 */
enum class EExportMode : uint8
{
	Declarations,       // UPROPERTY 선언문
	ForwardDecls,       // 전방 선언 (class UButton;)
	NullChecks          // Null 체크 검증 코드
};

/**
 * BindWidget Visualizer 패널 설정
 * 모든 설정과 색상을 중앙에서 관리합니다.
 * 싱글턴 패턴으로 전역 접근 가능.
 */
class GENERICBINDWIDGETVISUALIZER_API FBindWidgetPanelSettings
{
public:
	/**
	 * 싱글턴 인스턴스 반환
	 */
	static FBindWidgetPanelSettings& Get();

	// =========================================
	// Status Color Configuration
	// =========================================

	/** Bound: BindWidget이 연결된 상태 (Green) */
	FLinearColor BoundColor;

	/** Missing: 필수 BindWidget이 누락된 상태 (Red) */
	FLinearColor MissingColor;

	/** Optional: BindWidgetOptional이 연결되지 않은 상태 (Yellow) */
	FLinearColor OptionalColor;

	/** NameLookup: standard name-based lookup으로 참조되는 위젯 (Blue) */
	FLinearColor NameLookupColor;

	// =========================================
	// Visibility Color Configuration
	// =========================================

	/** Visible 상태 색상 (사용 안 함 - 타이포그래피로 대체) */
	FLinearColor VisibleColor;

	/** Hidden 상태 색상 (사용 안 함 - 타이포그래피로 대체) */
	FLinearColor HiddenColor;

	/** Collapsed 상태 색상 (사용 안 함 - 타이포그래피로 대체) */
	FLinearColor CollapsedColor;

	/** HitTestInvisible 태그 색상 */
	FLinearColor HitTestInvisibleColor;

	/** 부모가 Hidden/Collapsed인 경우 배경색 */
	FLinearColor ParentHiddenBgColor;

	/** 부모가 HitTestInvisible인 경우 배경색 */
	FLinearColor ParentHitBlockedBgColor;

	// =========================================
	// Visibility Typography Settings
	// =========================================

	/** Hidden 상태 Opacity (0.0 ~ 1.0) */
	float HiddenOpacity;

	/** Collapsed 상태 Opacity (0.0 ~ 1.0) */
	float CollapsedOpacity;

	/** Collapsed 상태 Italic 표시 */
	bool bCollapsedItalic;

	/** HT/SHT 태그 표시 */
	bool bShowHitTestTag;

	// =========================================
	// Filter Settings
	// =========================================

	/** Bound 필터 표시 */
	bool bFilterShowBound;

	/** Missing 필터 표시 */
	bool bFilterShowMissing;

	/** Optional 필터 표시 */
	bool bFilterShowOptional;

	/** NameLookup 필터 표시 */
	bool bFilterShowNameLookup;

	/** Normal(NotBindWidget) 필터 표시 */
	bool bFilterShowNormal;

	// =========================================
	// Mode Settings (Top Buttons)
	// =========================================

	/** BINDWIDGET 모드 활성화 (기본 ON) */
	bool bBindWidgetModeEnabled;

	/** Visibility 정보 표시 */
	bool bShowVisibilityInfo;

	/** Localization Audit 정보 표시 */
	bool bShowLocalizationInfo;

	/** Localization 모드에서 위젯 이름 복사 체크박스 표시 */
	bool bNameCopyMode;

	/** Developer 모드 (Usage Panel + Export Buffer) */
	bool bShowDeveloperMode;

	/** Usage Panel 표시 */
	bool bShowUsagePanel;

	/** 트리 row에서 위젯 타입 표시 */
	bool bShowWidgetType;

	/** Row badge 표시 옵션 */
	bool bShowBPBadge;
	bool bShowBPRefBadge;
	bool bShowParentCppBadge;
	bool bShowLocalizationBadges;
	bool bShowVisibilityBadges;

	// =========================================
	// Additional BindWidget Filter Settings
	// (기존 bFilterShow* 변수들과 함께 사용)
	// =========================================

	/** Slot 필터 표시 */
	bool bFilterShowSlot;

	/** Animation 필터 표시 */
	bool bFilterShowAnimation;

	/** 부모 클래스에서 상속된 위젯 표시 */
	bool bShowInheritedWidgets;

	/** 부모 native C++ 클래스까지 분석에 포함 */
	bool bIncludeParentCpp;

	/** 상속 위젯 표시 알파값 (0.0 ~ 1.0) */
	float InheritedOpacity;

	/** 상속 위젯 이탤릭 표시 */
	bool bInheritedItalic;

	// =========================================
	// Visibility Filter Settings (Widget State)
	// =========================================

	/** Visible 상태 위젯 표시 */
	bool bVisFilterVisible;

	/** Hidden 상태 위젯 표시 */
	bool bVisFilterHidden;

	/** Collapsed 상태 위젯 표시 */
	bool bVisFilterCollapsed;

	/** HitTestInvisible 상태 위젯 표시 */
	bool bVisFilterHitTestInvisible;

	/** SelfHitTestInvisible 상태 위젯 표시 */
	bool bVisFilterSelfHitTestInvisible;

	// =========================================
	// Visibility Filter Settings (Control Source)
	// =========================================

	/** Animation 가시성 제어 필터 */
	bool bVisFilterAnim;

	/** C++ 가시성 제어 필터 */
	bool bVisFilterCpp;

	/** Blueprint 가시성 제어 필터 */
	bool bVisFilterBP;

	/** Hidden-only 필터 (deprecated, 위 필터들로 대체) */
	bool bVisFilterHiddenOnly;

	// =========================================
	// Localization Filter Settings
	// =========================================

	/** Localization Issues 가상 루트 표시 */
	bool bTextShowIssueRoot;

	/** 기본 UE UTextBlock 표시 */
	bool bTextFilterUnkeyedLiteral;

	/** Identity가 없는 표준 FText 표시 */
	bool bTextFilterEmpty;

	/** 코드나 Blueprint에서 텍스트가 제어되는 위젯 표시 */
	bool bTextFilterCodeControlled;

	/** 하드코딩 의심 텍스트 제어 표시 */
	bool bTextFilterHardcoded;

	/** Namespace/Key 또는 String Table identity가 있는 표준 FText 표시 */
	bool bTextFilterLocalized;

	/** 기타 텍스트/비텍스트 위젯 표시 */
	bool bTextFilterOther;

	/** 클릭 시 로그 출력 */
	bool bLogBindWidgetOnClick;

	/** 디버그 로그 활성화 */
	bool bEnableDebugLogs;

	// =========================================
	// Auto Refresh Settings
	// =========================================

	/** 자동 갱신 활성화 */
	bool bAutoRefreshEnabled;

	/** 자동 갱신 간격 (초) */
	float AutoRefreshInterval;

	// =========================================
	// Persistence
	// =========================================

	/** 마지막 검색 텍스트 */
	FString LastSearchText;

	/** 현재 Export 모드 */
	EExportMode ExportMode;

	// =========================================
	// Methods
	// =========================================

	/**
	 * 기본값으로 초기화
	 */
	void ResetToDefaults();

	/**
	 * 설정 저장 (에디터 설정 파일에)
	 */
	void SaveToConfig();

	/**
	 * 설정 로드 (에디터 설정 파일에서)
	 */
	void LoadFromConfig();

private:
	FBindWidgetPanelSettings();
	~FBindWidgetPanelSettings() = default;

	// 싱글턴 - 복사/이동 금지
	FBindWidgetPanelSettings(const FBindWidgetPanelSettings&) = delete;
	FBindWidgetPanelSettings& operator=(const FBindWidgetPanelSettings&) = delete;
};
