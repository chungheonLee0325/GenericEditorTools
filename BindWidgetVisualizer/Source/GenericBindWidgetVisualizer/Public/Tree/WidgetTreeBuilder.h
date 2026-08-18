// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tree/WidgetHierarchyNode.h"

class UWidgetBlueprint;
class UWidget;

/**
 * 위젯 트리 빌더
 *
 * UWidgetBlueprint에서 FWidgetHierarchyNode 트리를 생성합니다.
 * BindWidget 속성 수집, 위젯 계층 구조 구축, Visibility 계산을 담당합니다.
 */
class GENERICBINDWIDGETVISUALIZER_API FWidgetTreeBuilder
{
public:
	FWidgetTreeBuilder();
	~FWidgetTreeBuilder() = default;

	/**
	 * 위젯 트리 빌드
	 * @param WidgetBP 대상 Widget Blueprint
	 * @return 루트 노드 배열
	 */
	TArray<TSharedPtr<FWidgetHierarchyNode>> BuildTree(UWidgetBlueprint* WidgetBP);

	/**
	 * BindWidget 속성만 수집 (트리 빌드 없이)
	 * @param WidgetBP 대상 Widget Blueprint
	 * @return BindWidget 맵 (위젯 이름 -> 노드 정보)
	 */
	TMap<FName, TSharedPtr<FWidgetHierarchyNode>> CollectBindWidgetProperties(UWidgetBlueprint* WidgetBP);

	/**
	 * 마지막으로 수집된 BindWidget 맵 반환
	 */
	const TMap<FName, TSharedPtr<FWidgetHierarchyNode>>& GetBindWidgetMap() const { return BindWidgetMap; }

	/**
	 * 트리에서 위젯 이름 집합 수집
	 */
	static TSet<FName> CollectWidgetNamesInTree(const TArray<TSharedPtr<FWidgetHierarchyNode>>& Nodes);

	/** Resolve an exact, unique native UWidget C++ type such as UButton. */
	static UClass* ResolveNativeWidgetClassFromCppName(const FString& CppTypeName);

	/**
	 * Missing 위젯 노드 생성
	 * @param MissingWidgetName 누락된 위젯 이름
	 * @param bIsNameLookup Name Lookup 누락인지 여부
	 * @return 생성된 노드
	 */
	static TSharedPtr<FWidgetHierarchyNode> CreateMissingNode(const FString& MissingWidgetName, bool bIsNameLookup);

	/**
	 * 애니메이션 노드 생성
	 * @param Animation 대상 애니메이션
	 * @param bUsedInCpp C++ 코드에서 사용 여부
	 * @return 생성된 노드
	 */
	static TSharedPtr<FWidgetHierarchyNode> CreateAnimationNode(class UWidgetAnimation* Animation, bool bUsedInCpp);

	/**
	 * 섹션 루트 노드 생성 (Missing Widgets, Widget Tree, Animations 등)
	 * @param SectionName 섹션 이름
	 * @param Description 설명 (위젯 개수 등)
	 * @return 생성된 섹션 루트 노드
	 */
	static TSharedPtr<FWidgetHierarchyNode> CreateSectionRoot(const FString& SectionName, const FString& Description);

	/**
	 * Missing 위젯을 자식에서 제거
	 */
	static void RemoveMissingFromChildren(TSharedPtr<FWidgetHierarchyNode> Node, const TSet<FName>& MissingWidgetNames);

private:
	/**
	 * 재귀적 트리 빌드
	 */
	void BuildTreeRecursive(UWidget* Widget, TSharedPtr<FWidgetHierarchyNode> ParentNode,
							TArray<TSharedPtr<FWidgetHierarchyNode>>& OutRootNodes);

	/**
	 * 위젯의 Visibility 정보 계산
	 */
	void ComputeVisibilityInfo(UWidget* Widget, FWidgetHierarchyNode& Node);

	/** 마지막으로 수집된 BindWidget 맵 */
	TMap<FName, TSharedPtr<FWidgetHierarchyNode>> BindWidgetMap;
};
