// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tree/WidgetHierarchyNode.h"

/**
 * 트리 필터 상태
 */
struct GENERICBINDWIDGETVISUALIZER_API FTreeFilterState
{
	FString SearchText;
	FString SearchTextLower;

	// BindWidget 상태 필터
	bool bFilterShowBound = true;
	bool bFilterShowMissing = true;
	bool bFilterShowOptional = true;
	bool bFilterShowNameLookup = true;
	bool bFilterShowNormal = true;

	// 추가 필터
	bool bFilterShowSlot = true;
	bool bFilterShowAnimation = true;
	bool bShowInheritedWidgets = true;

	// Visibility 모드 활성화 여부
	bool bVisibilityModeEnabled = false;

	// Visibility 상태 필터 (위젯의 현재 visibility 상태)
	bool bVisFilterVisible = true;
	bool bVisFilterHidden = true;
	bool bVisFilterCollapsed = true;
	bool bVisFilterHitTestInvisible = true;
	bool bVisFilterSelfHitTestInvisible = true;

	// Visibility Control 필터 (가시성을 제어하는 소스)
	bool bVisFilterAnim = true;      // Animation 가시성 제어
	bool bVisFilterCpp = true;       // C++ 가시성 제어
	bool bVisFilterBP = true;        // Blueprint 가시성 제어

	// Localization 모드 활성화 여부
	bool bLocalizationModeEnabled = false;

	// Localization 필터
	bool bTextShowIssueRoot = true;
	bool bTextFilterUnkeyedLiteral = true;
	bool bTextFilterEmpty = true;
	bool bTextFilterCodeControlled = true;
	bool bTextFilterHardcoded = true;
	bool bTextFilterLocalized = true;
	bool bTextFilterOther = false;

	bool HasSearchText() const { return !SearchText.IsEmpty(); }
};

/**
 * 위젯 트리 필터링 로직
 *
 * 검색 및 상태 필터링을 담당합니다.
 * UI 로직과 분리된 순수 데이터 처리 클래스입니다.
 */
class GENERICBINDWIDGETVISUALIZER_API FWidgetTreeFilter
{
public:
	FWidgetTreeFilter();
	~FWidgetTreeFilter() = default;

	/**
	 * 필터 상태 설정
	 */
	void SetFilterState(const FTreeFilterState& InState);

	/**
	 * 현재 필터 상태 반환
	 */
	const FTreeFilterState& GetFilterState() const { return FilterState; }

	/**
	 * 검색 텍스트 설정
	 */
	void SetSearchText(const FString& InSearchText);

	/**
	 * 노드가 검색 텍스트와 매칭되는지 확인
	 */
	bool DoesNodeMatchSearch(const TSharedPtr<FWidgetHierarchyNode>& Node) const;

	/**
	 * 노드가 상태 필터를 통과하는지 확인
	 */
	bool DoesNodePassStatusFilter(const TSharedPtr<FWidgetHierarchyNode>& Node) const;

	/**
	 * 재귀적으로 모든 노드의 필터 상태 업데이트
	 * @param Node 루트 노드
	 * @return 이 노드 또는 자식 중 하나라도 필터를 통과하면 true
	 */
	bool UpdateFilterStateRecursive(const TSharedPtr<FWidgetHierarchyNode>& Node);

	/**
	 * 트리에서 검색 매칭 노드들 수집
	 * @param RootNodes 루트 노드 배열
	 * @param OutMatches 검색 매칭 노드들이 저장될 배열
	 */
	void CollectSearchMatches(
		const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
		TArray<TSharedPtr<FWidgetHierarchyNode>>& OutMatches) const;

	/**
	 * 노드가 표시되어야 하는지 확인
	 */
	bool ShouldShowNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const;

private:
	FTreeFilterState FilterState;

	/**
	 * 재귀적으로 검색 매칭 수집
	 */
	void CollectSearchMatchesRecursive(
		const TSharedPtr<FWidgetHierarchyNode>& Node,
		TArray<TSharedPtr<FWidgetHierarchyNode>>& OutMatches) const;
};
