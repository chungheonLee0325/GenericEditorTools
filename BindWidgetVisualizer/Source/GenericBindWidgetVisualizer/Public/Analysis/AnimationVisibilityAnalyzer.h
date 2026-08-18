// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWidgetBlueprint;
class UWidgetAnimation;

/**
 * 애니메이션이 위젯에 미치는 가시성 영향 타입
 */
enum class EAnimVisibilityType : uint8
{
	None = 0,
	Opacity = 1 << 0,           // Render Opacity 제어
	Visibility = 1 << 1,        // Visibility 제어 (Visible/Hidden/Collapsed)
	ColorAlpha = 1 << 2,        // Color and Opacity (Alpha) 제어
};
ENUM_CLASS_FLAGS(EAnimVisibilityType);

/**
 * 단일 애니메이션의 위젯 가시성 영향 정보
 */
struct GENERICBINDWIDGETVISUALIZER_API FAnimVisibilityInfo
{
	/** 애니메이션 이름 */
	FString AnimationName;

	/** 애니메이션 객체 참조 (에디터 열기용) */
	TWeakObjectPtr<UWidgetAnimation> Animation;

	/** 영향 타입 (비트 플래그) */
	EAnimVisibilityType VisibilityType = EAnimVisibilityType::None;

	/** 표시용 문자열 생성 */
	FString GetTypeString() const
	{
		TArray<FString> Types;
		if (EnumHasAnyFlags(VisibilityType, EAnimVisibilityType::Opacity))
		{
			Types.Add(TEXT("Opacity"));
		}
		if (EnumHasAnyFlags(VisibilityType, EAnimVisibilityType::Visibility))
		{
			Types.Add(TEXT("Visibility"));
		}
		if (EnumHasAnyFlags(VisibilityType, EAnimVisibilityType::ColorAlpha))
		{
			Types.Add(TEXT("Alpha"));
		}
		return FString::Join(Types, TEXT(", "));
	}
};

/**
 * 위젯별 애니메이션 가시성 영향 정보
 */
struct GENERICBINDWIDGETVISUALIZER_API FWidgetAnimVisibilityData
{
	/** 이 위젯에 영향을 주는 애니메이션 목록 */
	TArray<FAnimVisibilityInfo> AffectingAnimations;

	bool HasAnyVisibilityControl() const
	{
		return AffectingAnimations.Num() > 0;
	}
};

/**
 * 애니메이션 가시성 분석 결과
 */
struct GENERICBINDWIDGETVISUALIZER_API FAnimationVisibilityResult
{
	/** 위젯 이름 → 가시성 영향 정보 매핑 */
	TMap<FString, FWidgetAnimVisibilityData> WidgetVisibilityMap;

	void Reset()
	{
		WidgetVisibilityMap.Empty();
	}

	bool IsEmpty() const
	{
		return WidgetVisibilityMap.Num() == 0;
	}
};

/**
 * 애니메이션 가시성 분석기
 *
 * Widget Blueprint의 애니메이션을 분석하여 어떤 위젯이
 * Opacity, Visibility, Color Alpha 등의 가시성 관련 속성을
 * 애니메이션으로 제어하는지 감지합니다.
 */
class GENERICBINDWIDGETVISUALIZER_API FAnimationVisibilityAnalyzer
{
public:
	/**
	 * 블루프린트의 모든 애니메이션 분석
	 * @param WidgetBP 분석 대상 Widget Blueprint
	 * @return 분석 결과
	 */
	FAnimationVisibilityResult Analyze(UWidgetBlueprint* WidgetBP);

	/** 디버그 로그 활성화/비활성화 */
	void SetDebugLogsEnabled(bool bEnabled) { bEnableDebugLogs = bEnabled; }

private:
	/**
	 * 단일 애니메이션 분석
	 */
	void AnalyzeAnimation(UWidgetAnimation* Animation, FAnimationVisibilityResult& OutResult);

	/** 디버그 로그 */
	bool bEnableDebugLogs = false;
};
