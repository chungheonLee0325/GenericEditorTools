// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tree/WidgetHierarchyNode.h"

/**
 * 위젯 내보내기 관리자
 *
 * BindWidget 선언문 생성 및 클립보드 복사를 담당합니다.
 * UI 로직과 분리된 순수 데이터 처리 클래스입니다.
 */
class GENERICBINDWIDGETVISUALIZER_API FWidgetExportManager
{
public:
	FWidgetExportManager();
	~FWidgetExportManager() = default;

	/**
	 * 노드에 대한 BindWidget 선언문 생성
	 * @param Node 대상 노드
	 * @return UPROPERTY 선언문 문자열
	 */
	FString BuildBindWidgetExportLine(const TSharedPtr<FWidgetHierarchyNode>& Node) const;

	/**
	 * 선택된 노드들의 내보내기 텍스트 생성
	 * @param RootNodes 루트 노드 배열
	 * @param GetNodeKey 노드의 고유 키를 반환하는 함수
	 * @return 내보내기 텍스트
	 */
	FString GenerateExportText(
		const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
		TFunction<FString(const TSharedPtr<FWidgetHierarchyNode>&)> GetNodeKey) const;

	/**
	 * 텍스트를 클립보드에 복사
	 * @param Text 복사할 텍스트
	 */
	void CopyToClipboard(const FString& Text) const;

	// =========================================
	// 선택 상태 관리
	// =========================================

	/**
	 * 노드 선택 상태 설정
	 */
	void SetNodeSelected(const FString& NodeKey, bool bSelected);

	/**
	 * 노드 선택 상태 반환
	 */
	bool IsNodeSelected(const FString& NodeKey) const;

	/**
	 * 모든 선택 해제
	 */
	void ClearSelection();

	/**
	 * 선택된 노드 키 개수
	 */
	int32 GetSelectedCount() const { return SelectedKeys.Num(); }

	/**
	 * 선택된 노드 키 집합 반환
	 */
	const TSet<FString>& GetSelectedKeys() const { return SelectedKeys; }

	// =========================================
	// 코드 생성
	// =========================================

	/**
	 * 전방 선언 코드 생성
	 * @param RootNodes 루트 노드 배열
	 * @param GetNodeKey 노드의 고유 키를 반환하는 함수
	 * @return 전방 선언 코드 (class UButton; 형태)
	 */
	FString GenerateForwardDeclarations(
		const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
		TFunction<FString(const TSharedPtr<FWidgetHierarchyNode>&)> GetNodeKey) const;

	/**
	 * Null 체크 검증 코드 생성
	 * @param RootNodes 루트 노드 배열
	 * @param GetNodeKey 노드의 고유 키를 반환하는 함수
	 * @param ClassName 클래스 이름 (주석용)
	 * @return NativeOnInitialized용 검증 코드
	 */
	FString GenerateNullChecks(
		const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
		TFunction<FString(const TSharedPtr<FWidgetHierarchyNode>&)> GetNodeKey,
		const FString& ClassName = TEXT("")) const;

private:
	/** 선택된 노드 키 집합 */
	TSet<FString> SelectedKeys;

	/**
	 * 모든 노드를 재귀적으로 순회 (separator는 스킵하고 children은 처리)
	 * @param RootNodes 루트 노드 배열
	 * @param Callback 각 노드에 대해 호출할 콜백 (separator가 아닌 노드만)
	 */
	void ForEachNode(
		const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
		TFunction<void(const TSharedPtr<FWidgetHierarchyNode>&)> Callback) const;
};
