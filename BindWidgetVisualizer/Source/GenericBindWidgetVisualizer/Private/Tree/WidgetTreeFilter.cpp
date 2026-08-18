// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tree/WidgetTreeFilter.h"

FWidgetTreeFilter::FWidgetTreeFilter()
{
	// 기본 필터 상태 - BindWidget 상태 필터
	FilterState.bFilterShowBound = true;
	FilterState.bFilterShowMissing = true;
	FilterState.bFilterShowOptional = true;
	FilterState.bFilterShowNameLookup = true;
	FilterState.bFilterShowNormal = true;
	FilterState.bFilterShowSlot = true;
	FilterState.bFilterShowAnimation = true;
	FilterState.bShowInheritedWidgets = true;

	// 기본 필터 상태 - Visibility 상태 필터
	FilterState.bVisibilityModeEnabled = false;
	FilterState.bVisFilterVisible = true;
	FilterState.bVisFilterHidden = true;
	FilterState.bVisFilterCollapsed = true;
	FilterState.bVisFilterHitTestInvisible = true;
	FilterState.bVisFilterSelfHitTestInvisible = true;

	// 기본 필터 상태 - Visibility Control 필터
	FilterState.bVisFilterAnim = true;
	FilterState.bVisFilterCpp = true;
	FilterState.bVisFilterBP = true;

	// 기본 필터 상태 - Localization
	FilterState.bLocalizationModeEnabled = false;
	FilterState.bTextShowIssueRoot = true;
	FilterState.bTextFilterUnkeyedLiteral = true;
	FilterState.bTextFilterEmpty = true;
	FilterState.bTextFilterCodeControlled = true;
	FilterState.bTextFilterHardcoded = true;
	FilterState.bTextFilterLocalized = true;
	FilterState.bTextFilterOther = false;
}

void FWidgetTreeFilter::SetFilterState(const FTreeFilterState& InState)
{
	FilterState = InState;
	FilterState.SearchTextLower = FilterState.SearchText.ToLower();
}

void FWidgetTreeFilter::SetSearchText(const FString& InSearchText)
{
	FilterState.SearchText = InSearchText.TrimStartAndEnd();
	FilterState.SearchTextLower = FilterState.SearchText.ToLower();
}

bool FWidgetTreeFilter::DoesNodeMatchSearch(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid() || FilterState.SearchTextLower.IsEmpty())
	{
		return false;
	}

	auto Contains = [this](const FString& In) -> bool
	{
		return !In.IsEmpty() && In.ToLower().Contains(FilterState.SearchTextLower);
	};

	const TSharedPtr<FWidgetHierarchyNode> SearchNode = Node->bIsLocalizationIssueProxy && Node->SourceNode.IsValid()
		? Node->SourceNode.Pin()
		: Node;

	// 위젯 이름 검색
	if (Contains(SearchNode->WidgetName.ToString()))
	{
		return true;
	}

	// 클래스 이름 검색
	if (Contains(SearchNode->WidgetClassName))
	{
		return true;
	}

	// 슬롯 정보 검색
	if (Contains(SearchNode->SlotSimpleName) || Contains(SearchNode->SlotFullClassName))
	{
		return true;
	}

	// Entry Widget 클래스 검색
	if (Contains(SearchNode->EntryWidgetClassName))
	{
		return true;
	}

	if (Contains(SearchNode->TextNamespace) || Contains(SearchNode->TextKey) || Contains(SearchNode->TextSourceValue) || Contains(SearchNode->TextPreview))
	{
		return true;
	}

	if (Contains(Node->LocalizationIssueLabel))
	{
		return true;
	}

	return false;
}

bool FWidgetTreeFilter::DoesNodePassStatusFilter(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid())
	{
		return false;
	}

	// 섹션 구분선(애니메이션 섹션 등)은 항상 통과
	if (Node->bIsAnimationSeparator)
	{
		if (Node->bIsLocalizationIssueRoot || Node->bIsLocalizationIssueGroup)
		{
			return FilterState.bTextShowIssueRoot;
		}

		return true;
	}

	const TSharedPtr<FWidgetHierarchyNode> FilterNode = Node->bIsLocalizationIssueProxy && Node->SourceNode.IsValid()
		? Node->SourceNode.Pin()
		: Node;

	auto PassesLocalizationFilter = [this](const TSharedPtr<FWidgetHierarchyNode>& TestNode) -> bool
	{
		bool bPassesLocalizationFilter = false;
		const ETextLocalizationStatus LocStatus = TestNode->GetTextLocalizationStatus();

		if (TestNode->bHasHardcodedTextControl && FilterState.bTextFilterHardcoded)
		{
			bPassesLocalizationFilter = true;
		}

		switch (LocStatus)
		{
		case ETextLocalizationStatus::UnkeyedLiteral:
			bPassesLocalizationFilter |= FilterState.bTextFilterUnkeyedLiteral;
			break;
		case ETextLocalizationStatus::Empty:
			bPassesLocalizationFilter |= FilterState.bTextFilterEmpty;
			break;
		case ETextLocalizationStatus::CodeControlled:
			bPassesLocalizationFilter |= FilterState.bTextFilterCodeControlled;
			break;
		case ETextLocalizationStatus::LocalizedIdentity:
			bPassesLocalizationFilter |= FilterState.bTextFilterLocalized;
			break;
		case ETextLocalizationStatus::CultureInvariant:
		case ETextLocalizationStatus::OtherText:
		case ETextLocalizationStatus::NotText:
		default:
			bPassesLocalizationFilter |= FilterState.bTextFilterOther;
			break;
		}

		return bPassesLocalizationFilter;
	};

	if (Node->bIsLocalizationIssueProxy)
	{
		if (!FilterState.bTextShowIssueRoot)
		{
			return false;
		}

		return !FilterState.bLocalizationModeEnabled || PassesLocalizationFilter(FilterNode);
	}

	// 애니메이션 노드 필터
	if (FilterNode->bIsAnimation)
	{
		return FilterState.bFilterShowAnimation;
	}

	if (!FilterState.bShowInheritedWidgets && FilterNode->bIsInherited)
	{
		return false;
	}

	if (FilterState.bLocalizationModeEnabled)
	{
		if (!PassesLocalizationFilter(FilterNode))
		{
			return false;
		}
	}

	// Slot 컨테이너 필터 (bIsContainer이면서 SlotSimpleName이 있는 경우)
	if (FilterNode->bIsContainer && !FilterNode->SlotSimpleName.IsEmpty())
	{
		// Slot 필터가 꺼져있으면 Slot 정보는 숨기지만, 위젯 자체는 다른 필터로 판단
		// 단, Slot 전용 필터이므로 Slot 자체의 표시 여부는 bFilterShowSlot로 결정
		// 여기서는 일반 위젯처럼 처리하고, Slot 정보 표시는 UI 단에서 처리
	}

	// Visibility 모드가 활성화되어 있으면 visibility 상태 필터도 적용
	if (FilterState.bVisibilityModeEnabled)
	{
		// Missing 노드는 실제 위젯이 없으므로 visibility 필터 적용 안함
		if (FilterNode->GetBindStatus() != EWidgetBindStatus::Missing)
		{
			bool bPassesVisFilter = false;

			const EWidgetVisibilityStatus VisStatus = FilterNode->GetVisibilityStatus();
			switch (VisStatus)
			{
			case EWidgetVisibilityStatus::VisibleAndHitTestable:
				bPassesVisFilter = FilterState.bVisFilterVisible;
				break;
			case EWidgetVisibilityStatus::SelfHidden:
			case EWidgetVisibilityStatus::ParentHidden:
				bPassesVisFilter = FilterState.bVisFilterHidden;
				break;
			case EWidgetVisibilityStatus::SelfCollapsed:
				bPassesVisFilter = FilterState.bVisFilterCollapsed;
				break;
			case EWidgetVisibilityStatus::SelfHitTestInvisible:
			case EWidgetVisibilityStatus::ParentHitTestInvisible:
				bPassesVisFilter = FilterState.bVisFilterHitTestInvisible;
				break;
			case EWidgetVisibilityStatus::SelfHitTestInvisibleSelf:
				bPassesVisFilter = FilterState.bVisFilterSelfHitTestInvisible;
				break;
			case EWidgetVisibilityStatus::Unknown:
			default:
				bPassesVisFilter = FilterState.bVisFilterVisible; // Unknown은 Visible로 처리
				break;
			}

			if (!bPassesVisFilter)
			{
				return false;
			}
		}

		const bool bAnyControlSourceFilterDisabled =
			!FilterState.bVisFilterAnim ||
			!FilterState.bVisFilterCpp ||
			!FilterState.bVisFilterBP;

		if (bAnyControlSourceFilterDisabled)
		{
			const bool bHasAnimVisibilityControl = FilterNode->AnimVisibilityData.HasAnyVisibilityControl();
			const bool bHasCppVisibilityControl = FilterNode->bHasCppVisibilityControl;
			const bool bHasBlueprintVisibilityControl = FilterNode->bHasBlueprintVisibilityControl;

			const bool bMatchesControlSource =
				(FilterState.bVisFilterAnim && bHasAnimVisibilityControl) ||
				(FilterState.bVisFilterCpp && bHasCppVisibilityControl) ||
				(FilterState.bVisFilterBP && bHasBlueprintVisibilityControl);

			if (!bMatchesControlSource)
			{
				return false;
			}
		}
	}

	const EWidgetBindStatus Status = FilterNode->GetBindStatus();
	switch (Status)
	{
	case EWidgetBindStatus::Bound:
		return FilterState.bFilterShowBound;
	case EWidgetBindStatus::Missing:
	case EWidgetBindStatus::ClassMismatch:
		return FilterState.bFilterShowMissing;
	case EWidgetBindStatus::Optional:
		return FilterState.bFilterShowOptional;
	case EWidgetBindStatus::NameLookup:
		return FilterState.bFilterShowNameLookup;
	case EWidgetBindStatus::NotBindWidget:
	default:
		return FilterState.bFilterShowNormal;
	}
}

bool FWidgetTreeFilter::UpdateFilterStateRecursive(const TSharedPtr<FWidgetHierarchyNode>& Node)
{
	if (!Node.IsValid())
	{
		return false;
	}

	const bool bSearchActive = FilterState.HasSearchText();
	const bool bStatusPass = DoesNodePassStatusFilter(Node);

	// 검색 매칭 상태 업데이트
	Node->bMatchesSearchSelf = bSearchActive && DoesNodeMatchSearch(Node);

	// 필터 통과 상태 업데이트
	Node->bPassesFiltersSelf = bStatusPass && (!bSearchActive || Node->bMatchesSearchSelf);

	// 자식 노드들 재귀 처리
	bool bAnyChildVisible = false;
	for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
	{
		bAnyChildVisible |= UpdateFilterStateRecursive(Child);
	}

	// 자신 또는 자식 중 하나라도 표시되면 표시
	Node->bIsVisibleByFilters = Node->bPassesFiltersSelf || bAnyChildVisible;
	return Node->bIsVisibleByFilters;
}

void FWidgetTreeFilter::CollectSearchMatches(
	const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
	TArray<TSharedPtr<FWidgetHierarchyNode>>& OutMatches) const
{
	OutMatches.Reset();

	if (!FilterState.HasSearchText())
	{
		return;
	}

	for (const TSharedPtr<FWidgetHierarchyNode>& Root : RootNodes)
	{
		CollectSearchMatchesRecursive(Root, OutMatches);
	}
}

void FWidgetTreeFilter::CollectSearchMatchesRecursive(
	const TSharedPtr<FWidgetHierarchyNode>& Node,
	TArray<TSharedPtr<FWidgetHierarchyNode>>& OutMatches) const
{
	if (!Node.IsValid())
	{
		return;
	}

	// 애니메이션 구분선은 제외하고, 매칭되고 표시 가능한 노드만 수집
	if (!Node->bIsAnimationSeparator && Node->bMatchesSearchSelf && Node->bIsVisibleByFilters)
	{
		OutMatches.Add(Node);
	}

	// 자식들 순서대로 처리 (트리 순서 유지)
	for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
	{
		CollectSearchMatchesRecursive(Child, OutMatches);
	}
}

bool FWidgetTreeFilter::ShouldShowNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid())
	{
		return false;
	}

	return Node->bIsVisibleByFilters;
}
