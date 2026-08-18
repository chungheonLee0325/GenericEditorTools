// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Analysis/ICppPatternDetector.h"

/**
 * 복합 C++ 패턴 감지기
 *
 * 여러 패턴 감지기를 조합하여 하나의 감지기처럼 사용합니다.
 * 기본적으로 Unreal Engine 표준 패턴 감지기만 포함합니다.
 *
 * 사용 예:
 *   TSharedPtr<FCompositeCppPatternDetector> Detector = MakeShared<FCompositeCppPatternDetector>();
 *   FCppAnalysisResult Result = Detector->Analyze(CppContent, &BindWidgetNames);
 */
class GENERICBINDWIDGETVISUALIZER_API FCompositeCppPatternDetector : public ICppPatternDetector
{
public:
	/**
	 * 기본 생성자: Unreal Engine 표준 감지기 자동 등록
	 */
	FCompositeCppPatternDetector();

	/**
	 * 빈 상태로 생성 (감지기 수동 등록 필요)
	 */
	explicit FCompositeCppPatternDetector(bool bCreateEmpty);
	FCompositeCppPatternDetector(bool bCreateEmpty, bool bAnalyzeTextControls);

	virtual ~FCompositeCppPatternDetector() = default;

	/**
	 * 감지기 등록
	 */
	void AddDetector(TSharedPtr<ICppPatternDetector> Detector);

	/**
	 * 감지기 제거 (이름으로)
	 */
	void RemoveDetector(const FString& DetectorName);

	/**
	 * 모든 감지기 제거
	 */
	void ClearDetectors();

	/**
	 * 등록된 감지기 수
	 */
	int32 GetDetectorCount() const { return Detectors.Num(); }

	/**
	 * 활성화된 감지기 이름 목록
	 */
	TArray<FString> GetActiveDetectorNames() const;

	// ICppPatternDetector 구현
	virtual FCppAnalysisResult Analyze(const FString& CppContent, const TSet<FString>* BindWidgetNames = nullptr) override;
	virtual FString GetDetectorName() const override { return TEXT("Composite"); }
	virtual FString GetDetectorDescription() const override;

private:
	TArray<TSharedPtr<ICppPatternDetector>> Detectors;

	void AddDefaultDetectors(bool bAnalyzeTextControls);

	/**
	 * 여러 분석 결과 병합
	 */
	FCppAnalysisResult MergeResults(const TArray<FCppAnalysisResult>& Results) const;

};
