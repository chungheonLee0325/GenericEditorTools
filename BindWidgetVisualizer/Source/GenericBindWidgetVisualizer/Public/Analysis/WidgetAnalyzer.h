// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Analysis/ICppPatternDetector.h"
#include "Analysis/BlueprintUsageAnalyzer.h"
#include "Analysis/AnimationVisibilityAnalyzer.h"
#include "Analysis/LocalizationAuditTypes.h"

class UWidgetBlueprint;
struct FWidgetHierarchyNode;

struct GENERICBINDWIDGETVISUALIZER_API FSourceUsageLocation
{
	FString FilePath;
	int32 LineNumber = 0;

	bool operator==(const FSourceUsageLocation& Other) const
	{
		return FilePath == Other.FilePath && LineNumber == Other.LineNumber;
	}
};

/**
 * 위젯 분석 결과
 * C++ 코드 분석을 통해 얻은 위젯 사용 정보
 */
struct GENERICBINDWIDGETVISUALIZER_API FWidgetAnalysisData
{
	/** Standard name-based lookup APIs에서 참조되는 위젯들 */
	TSet<FString> NameLookupWidgets;
	TSet<FString> ParentNameLookupWidgets;
	TMap<FString, FString> NameLookupExpectedTypeMap;

	/** C++에서 참조된 모든 위젯 */
	TSet<FString> UsedWidgets;

	/** C++에서 사용하지만 UMG에 없는 위젯 */
	TSet<FString> MissingWidgets;

	/** Missing 위젯별 사용 라인 번호들 */
	TMap<FString, TArray<int32>> MissingWidgetLines;

	/** C++에서 사용하는 애니메이션 */
	TSet<FString> UsedAnimations;

	/** 컨테이너 -> 슬롯 간소화 이름 */
	TMap<FString, FString> SlotUsageMap;

	/** 컨테이너 -> 슬롯 전체 클래스명 */
	TMap<FString, FString> SlotFullClassMap;

	/** 위젯별 사용 라인 번호들 */
	TMap<FString, TArray<int32>> WidgetUsageLinesMap;
	TMap<FString, TArray<FSourceUsageLocation>> WidgetUsageLocationsMap;
	TMap<FString, TArray<FSourceUsageLocation>> ParentNameLookupUsageLocationsMap;

	/** 슬롯별 사용 라인 번호들 */
	TMap<FString, TArray<int32>> SlotUsageLinesMap;
	TMap<FString, TArray<FSourceUsageLocation>> SlotUsageLocationsMap;

	/** 애니메이션별 사용 라인 번호들 */
	TMap<FString, TArray<int32>> AnimationUsageLinesMap;
	TMap<FString, TArray<FSourceUsageLocation>> AnimationUsageLocationsMap;

	/** 분석된 C++ 파일 경로 */
	FString CppFilePath;

	/** 분석 대상 Widget Blueprint 경로 */
	FString BlueprintPath;

	/** 헤더 파일 경로 */
	FString HeaderFilePath;

	/** C++ 파일 마지막 수정 시간 */
	FDateTime CppFileLastModified;

	/** 헤더 파일 마지막 수정 시간 */
	FDateTime HeaderFileLastModified;

	/** 블루프린트에서 사용된 위젯 변수명 */
	TSet<FString> BlueprintUsedWidgets;

	/** BindWidget 프로퍼티가 아니지만 블루프린트에서 위젯 트리 이름으로 참조된 위젯 */
	TSet<FString> BlueprintWidgetTreeReferencedWidgets;

	/** 블루프린트에서 사용된 애니메이션 변수명 */
	TSet<FString> BlueprintUsedAnimations;

	/** 블루프린트에서 사용된 위젯 usage context */
	TMap<FString, TArray<FString>> BlueprintWidgetUsageContextsMap;

	/** 블루프린트에서 사용된 애니메이션 usage context */
	TMap<FString, TArray<FString>> BlueprintAnimationUsageContextsMap;

	/** 위젯별 애니메이션 가시성 제어 정보 */
	FAnimationVisibilityResult AnimVisibilityResult;

	/** C++에서 가시성을 제어하는 위젯 */
	TSet<FString> CppVisibilityControlledWidgets;

	/** 위젯별 C++ 가시성 제어 정보 */
	TMap<FString, TArray<FCppVisibilityControlInfo>> CppVisibilityControlMap;

	/** Blueprint에서 가시성을 제어하는 위젯 */
	TSet<FString> BlueprintVisibilityControlledWidgets;

	/** C++/Blueprint에서 텍스트가 제어되는 위젯 */
	TSet<FString> CppTextControlledWidgets;
	TSet<FString> BlueprintTextControlledWidgets;
	TSet<FString> HardcodedTextControlledWidgets;
	TMap<FString, TArray<FTextControlUsageInfo>> TextControlMap;

	/** Blueprint usage/text analysis cache state */
	bool bBlueprintUsageAnalyzed = false;
	bool bBlueprintUsageAnalyzedTextControls = false;

	/** 분석 로드 완료 여부 */
	bool bIsLoaded = false;

	/** 부모 C++ 분석 포함 여부 */
	bool bIncludedParentCpp = false;

	/** 텍스트 제어/로컬라이제이션 분석 포함 여부 */
	bool bAnalyzedLocalizationTextControls = false;

	/** 실제 분석한 C++ 파일 경로 목록 */
	TArray<FString> AnalyzedCppFilePaths;
	TMap<FString, FDateTime> AnalyzedCppFileModifiedMap;

	/** 실제 분석한 헤더 파일 경로 목록 */
	TArray<FString> AnalyzedHeaderFilePaths;
	TMap<FString, FDateTime> AnalyzedHeaderFileModifiedMap;

	/**
	 * 헤더 파일에서 파싱한 BindWidget 선언 정보
	 * UClass 리플렉션이 핫 리로드 전까지 갱신되지 않으므로
	 * .h 파일을 직접 파싱하여 보충합니다.
	 */
	struct FHeaderBindWidgetInfo
	{
		FString VariableName;     // 변수 이름
		FString ClassName;        // 위젯 클래스 이름 (예: UButton)
		bool bIsOptional = false; // BindWidgetOptional 여부
		bool bIsAnim = false;     // BindWidgetAnim 여부
	};
	TArray<FHeaderBindWidgetInfo> HeaderBindWidgets;

	void Reset()
	{
		NameLookupWidgets.Empty();
		ParentNameLookupWidgets.Empty();
		NameLookupExpectedTypeMap.Empty();
		UsedWidgets.Empty();
		MissingWidgets.Empty();
		MissingWidgetLines.Empty();
		UsedAnimations.Empty();
		SlotUsageMap.Empty();
		SlotFullClassMap.Empty();
		WidgetUsageLinesMap.Empty();
		WidgetUsageLocationsMap.Empty();
		ParentNameLookupUsageLocationsMap.Empty();
		SlotUsageLinesMap.Empty();
		SlotUsageLocationsMap.Empty();
		AnimationUsageLinesMap.Empty();
		AnimationUsageLocationsMap.Empty();
		CppFilePath.Empty();
		BlueprintPath.Empty();
		HeaderFilePath.Empty();
		HeaderBindWidgets.Empty();
		BlueprintUsedWidgets.Empty();
		BlueprintWidgetTreeReferencedWidgets.Empty();
		BlueprintUsedAnimations.Empty();
		BlueprintWidgetUsageContextsMap.Empty();
		BlueprintAnimationUsageContextsMap.Empty();
		AnimVisibilityResult.Reset();
		CppVisibilityControlledWidgets.Empty();
		CppVisibilityControlMap.Empty();
		BlueprintVisibilityControlledWidgets.Empty();
		CppTextControlledWidgets.Empty();
		BlueprintTextControlledWidgets.Empty();
		HardcodedTextControlledWidgets.Empty();
		TextControlMap.Empty();
		bBlueprintUsageAnalyzed = false;
		bBlueprintUsageAnalyzedTextControls = false;
		bIsLoaded = false;
		bIncludedParentCpp = false;
		bAnalyzedLocalizationTextControls = false;
		AnalyzedCppFilePaths.Empty();
		AnalyzedCppFileModifiedMap.Empty();
		AnalyzedHeaderFilePaths.Empty();
		AnalyzedHeaderFileModifiedMap.Empty();
	}
};

/**
 * 위젯 분석기
 *
 * C++ 코드 분석을 오케스트레이션하고 결과를 캐싱합니다.
 * CompositeCppPatternDetector를 사용하여 패턴을 분석합니다.
 */
class GENERICBINDWIDGETVISUALIZER_API FWidgetAnalyzer
{
public:
	FWidgetAnalyzer();
	~FWidgetAnalyzer() = default;

	/**
	 * C++ 코드 분석 실행
	 * @param WidgetBP 대상 Widget Blueprint
	 * @param bForceReload 강제 재분석 여부
	 * @return 분석 성공 여부
	 */
	bool AnalyzeCppCode(UWidgetBlueprint* WidgetBP, bool bForceReload = false);
	bool AnalyzeCppCode(UWidgetBlueprint* WidgetBP, bool bIncludeParentCpp, bool bForceReload);
	bool AnalyzeCppCode(UWidgetBlueprint* WidgetBP, bool bIncludeParentCpp, bool bForceReload, bool bAnalyzeTextControls);

	/**
	 * 분석 결과를 트리에 적용
	 * @param Nodes 적용할 노드 배열
	 */
	void ApplyAnalysisToTree(TArray<TSharedPtr<FWidgetHierarchyNode>>& Nodes);

	/**
	 * 분석 결과 반환
	 */
	const FWidgetAnalysisData& GetAnalysisData() const { return AnalysisData; }

	/**
	 * 분석 결과 반환 (수정 가능)
	 */
	FWidgetAnalysisData& GetAnalysisData() { return AnalysisData; }

	/**
	 * 캐시 무효화
	 */
	void InvalidateCache();

	/**
	 * 캐시 유효성 확인
	 * @param WidgetBP 대상 Blueprint
	 * @return 캐시가 유효하면 true
	 */
	bool IsCacheValid(UWidgetBlueprint* WidgetBP) const;
	bool IsCacheValid(UWidgetBlueprint* WidgetBP, bool bIncludeParentCpp) const;

	/**
	 * 애니메이션 가시성 제어 분석만 실행
	 * C++ 코드 유무와 관계없이 항상 호출 가능
	 * @param WidgetBP 대상 Widget Blueprint
	 */
	void AnalyzeAnimationVisibilityOnly(
		UWidgetBlueprint* WidgetBP,
		bool bAnalyzeTextControls = true,
		bool bForceBlueprintUsageRefresh = false);

	/**
	 * 디버그 로그 활성화/비활성화
	 */
	void SetDebugLogsEnabled(bool bEnabled) { bEnableDebugLogs = bEnabled; }

	/**
	 * 헤더 파일의 BindWidget 선언 정보 반환
	 * UClass 리플렉션 대비 디스크 기반으로 최신 상태를 반영합니다.
	 */
	const TArray<FWidgetAnalysisData::FHeaderBindWidgetInfo>& GetHeaderBindWidgets() const
	{
		return AnalysisData.HeaderBindWidgets;
	}

private:
	/**
	 * C++ 파일 찾기
	 */
	FString FindCppFileForBlueprint(UWidgetBlueprint* WidgetBP);

	/**
	 * 헤더 파일에서 BindWidget 선언 파싱
	 * UPROPERTY(meta=(BindWidget)), BindWidgetOptional, BindWidgetAnim 패턴을 감지합니다.
	 */
	void ParseHeaderBindWidgets(const FString& HeaderPath);

	/**
	 * 블루프린트 그래프 사용 분석
	 * 이벤트 그래프와 함수 그래프에서 BindWidget/BindWidgetAnim 및 위젯 트리 이름 참조를 감지합니다.
	 */
	void AnalyzeBlueprintUsage(
		UWidgetBlueprint* WidgetBP,
		const TSet<FString>& BindWidgetNames,
		const TSet<FString>& BindAnimNames,
		bool bAnalyzeTextControls);

	/**
	 * 애니메이션 가시성 제어 분석
	 * Opacity, Visibility, ColorAlpha 등 가시성 관련 애니메이션 트랙을 감지합니다.
	 */
	void AnalyzeAnimationVisibility(UWidgetBlueprint* WidgetBP);

	/**
	 * 분석 결과를 노드에 재귀적으로 적용
	 */
	void ApplyAnalysisToNodeRecursive(TSharedPtr<FWidgetHierarchyNode> Node);

	/** 분석 결과 캐시 */
	FWidgetAnalysisData AnalysisData;

	/** 디버그 로그 활성화 */
	bool bEnableDebugLogs = false;
};
