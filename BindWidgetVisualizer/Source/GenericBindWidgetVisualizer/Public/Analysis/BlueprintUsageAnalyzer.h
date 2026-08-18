// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Analysis/LocalizationAuditTypes.h"

class UWidgetBlueprint;
class UEdGraph;
class UK2Node;

/**
 * 블루프린트 사용 분석 결과
 */
struct GENERICBINDWIDGETVISUALIZER_API FBlueprintUsageResult
{
	/** BP 그래프에서 참조된 위젯 변수명 */
	TSet<FString> UsedWidgetNames;

	/** BP 그래프에서 참조된 애니메이션 변수명 */
	TSet<FString> UsedAnimationNames;

	/** BP 그래프에서 참조된 위젯 usage context */
	TMap<FString, TArray<FString>> WidgetUsageContexts;

	/** BP 그래프에서 참조된 애니메이션 usage context */
	TMap<FString, TArray<FString>> AnimationUsageContexts;

	/** BP 그래프에서 가시성이 제어되는 위젯 변수명 */
	TSet<FString> VisibilityControlledWidgets;

	/** BP 그래프에서 텍스트가 제어되는 위젯 */
	TArray<FTextControlUsageInfo> TextControls;

	/** 결과가 비어있는지 확인 */
	bool IsEmpty() const
	{
		return UsedWidgetNames.Num() == 0 && UsedAnimationNames.Num() == 0 && TextControls.Num() == 0;
	}

	void Reset()
	{
		UsedWidgetNames.Empty();
		UsedAnimationNames.Empty();
		WidgetUsageContexts.Empty();
		AnimationUsageContexts.Empty();
		VisibilityControlledWidgets.Empty();
		TextControls.Empty();
	}
};

/**
 * 블루프린트 그래프 사용 분석기
 *
 * Widget Blueprint의 이벤트 그래프와 함수 그래프를 순회하여
 * BindWidget/BindWidgetAnim 변수의 사용 여부를 감지합니다.
 * 기본적으로 그래프를 직접 순회하고, 누락 보완용으로
 * Find In Blueprints 검색 인덱스도 함께 확인합니다.
 *
 * 감지 대상:
 * - UK2Node_VariableGet/Set: 변수 Get/Set 노드
 * - UK2Node_CallFunction: 위젯 메서드 호출 (Self 핀이 위젯 변수인 경우)
 * - UK2Node_ComponentBoundEvent: 이벤트 바인딩 (OnClicked 등)
 * - Find In Blueprints 검색 인덱스: macro/subgraph 포함 참조 fallback
 */
class GENERICBINDWIDGETVISUALIZER_API FBlueprintUsageAnalyzer
{
public:
	/**
	 * 블루프린트에서 사용된 위젯/애니메이션 이름 수집
	 * @param WidgetBP 분석 대상 Widget Blueprint
	 * @param BindWidgetNames 알려진 BindWidget 변수명 (필터링용)
	 * @param BindAnimNames 알려진 BindWidgetAnim 변수명 (필터링용)
	 * @return 분석 결과
	 */
	FBlueprintUsageResult Analyze(
		UWidgetBlueprint* WidgetBP,
		const TSet<FString>& BindWidgetNames,
		const TSet<FString>& BindAnimNames,
		bool bAnalyzeTextControls = true);

	/** 디버그 로그 활성화/비활성화 */
	void SetDebugLogsEnabled(bool bEnabled) { bEnableDebugLogs = bEnabled; }

private:
	/**
	 * Widget Blueprint의 관련 그래프(Uber/Function/Macro/SubGraph)를 순회합니다.
	 */
	void AnalyzeAllGraphs(
		UWidgetBlueprint* WidgetBP,
		const TSet<FString>& BindWidgetNames,
		const TSet<FString>& BindAnimNames,
		FBlueprintUsageResult& OutResult);

	/**
	 * 단일 그래프 분석
	 */
	void AnalyzeGraph(
		UEdGraph* Graph,
		const TSet<FString>& BindWidgetNames,
		const TSet<FString>& BindAnimNames,
		FBlueprintUsageResult& OutResult);

	/**
	 * Find In Blueprints 검색 인덱스를 기반으로 참조를 보강 감지합니다.
	 */
	void AnalyzeSearchIndex(
		UWidgetBlueprint* WidgetBP,
		const TSet<FString>& BindWidgetNames,
		const TSet<FString>& BindAnimNames,
		FBlueprintUsageResult& OutResult);

	/** 디버그 로그 */
	bool bEnableDebugLogs = false;

	bool bAnalyzeTextControls = true;
};
