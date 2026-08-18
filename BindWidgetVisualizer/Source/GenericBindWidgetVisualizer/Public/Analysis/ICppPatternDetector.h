// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Analysis/LocalizationAuditTypes.h"

/**
 * 위젯 사용 유형
 */
enum class EWidgetUsageType : uint8
{
	MemberAccess,  // BindWidgetName-> 멤버 접근
	NameLookup     // GetWidgetFromName / WidgetTree->FindWidget
};

/**
 * 위젯 사용 정보
 */
struct FWidgetUsageInfo
{
	FString WidgetKey;       // 위젯 키 (TEXT("Key")에서 추출)
	FString ExplicitType;    // 명시된 위젯 타입 (있는 경우)
	FString LookupFunction;  // 표준 이름 조회 함수
	int32 LineNumber = 0;    // 소스 코드 라인 번호
	EWidgetUsageType UsageType = EWidgetUsageType::MemberAccess;

	bool operator==(const FWidgetUsageInfo& Other) const
	{
		return WidgetKey == Other.WidgetKey
			&& ExplicitType == Other.ExplicitType
			&& LookupFunction == Other.LookupFunction
			&& LineNumber == Other.LineNumber
			&& UsageType == Other.UsageType;
	}
};

/**
 * 애니메이션 사용 정보
 */
struct FAnimationUsageInfo
{
	FString AnimationName;   // Anim_Open 등 애니메이션 이름
	FString MethodName;      // PlayAnimation, StopAnimation 등
	int32 LineNumber = 0;

	bool operator==(const FAnimationUsageInfo& Other) const
	{
		return AnimationName == Other.AnimationName && LineNumber == Other.LineNumber;
	}
};

/**
 * 가시성 제어 유형
 */
enum class EVisibilityControlType : uint8
{
	SetVisibility,       // SetVisibility(ESlateVisibility::...)
	SetRenderOpacity,    // SetRenderOpacity(float)
	SetColorAndOpacity,  // SetColorAndOpacity(FLinearColor)
};

/**
 * C++ 가시성 제어 정보
 */
struct FCppVisibilityControlInfo
{
	FString WidgetKey;       // 위젯 키 또는 변수명
	EVisibilityControlType ControlType = EVisibilityControlType::SetVisibility;
	int32 LineNumber = 0;
	FString ValueText;       // 설정값 텍스트 (예: "ESlateVisibility::Hidden", "0.5f")

	bool operator==(const FCppVisibilityControlInfo& Other) const
	{
		return WidgetKey == Other.WidgetKey && LineNumber == Other.LineNumber;
	}
};

/**
 * C++ 분석 결과 통합 구조체
 */
struct FDynamicWidgetUsageInfo
{
	FString ContainerName;
	FString WidgetTypeName;
	FString MethodName;
	int32 LineNumber = 0;

	bool operator==(const FDynamicWidgetUsageInfo& Other) const
	{
		return ContainerName == Other.ContainerName
			&& WidgetTypeName == Other.WidgetTypeName
			&& MethodName == Other.MethodName
			&& LineNumber == Other.LineNumber;
	}
};

struct FCppAnalysisResult
{
	TArray<FDynamicWidgetUsageInfo> DynamicWidgetUsages;
	TArray<FWidgetUsageInfo> WidgetUsages;       // 위젯 사용 목록
	TArray<FAnimationUsageInfo> AnimationUsages; // 애니메이션 사용 목록
	TArray<FCppVisibilityControlInfo> VisibilityControls; // 가시성 제어 목록
	TArray<FTextControlUsageInfo> TextControls;  // 텍스트 제어 목록

	void Append(const FCppAnalysisResult& Other)
	{
		WidgetUsages.Append(Other.WidgetUsages);
		AnimationUsages.Append(Other.AnimationUsages);
		VisibilityControls.Append(Other.VisibilityControls);
		TextControls.Append(Other.TextControls);
		DynamicWidgetUsages.Append(Other.DynamicWidgetUsages);
	}

	void Reset()
	{
		WidgetUsages.Empty();
		AnimationUsages.Empty();
		VisibilityControls.Empty();
		TextControls.Empty();
		DynamicWidgetUsages.Empty();
	}
};

/**
 * C++ 패턴 감지기 인터페이스
 * UE 표준 패턴과 프로젝트 특화 패턴을 분리하기 위한 추상화
 */
class ICppPatternDetector
{
public:
	virtual ~ICppPatternDetector() = default;

	/**
	 * C++ 코드 분석 실행
	 * @param CppContent C++ 소스 코드 내용
	 * @param BindWidgetNames (선택) BindWidget 멤버 이름 목록 - 멤버 접근 패턴 감지용
	 * @return 분석 결과
	 */
	virtual FCppAnalysisResult Analyze(const FString& CppContent, const TSet<FString>* BindWidgetNames = nullptr) = 0;

	/**
	 * 감지기 이름 반환 (디버깅/로깅용)
	 */
	virtual FString GetDetectorName() const = 0;

	/**
	 * 감지기 설명 반환
	 */
	virtual FString GetDetectorDescription() const { return TEXT(""); }
};
