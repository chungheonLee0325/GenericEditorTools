// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Analysis/ICppPatternDetector.h"

/**
 * UE 표준 패턴 감지기
 * - BindWidget 멤버 직접 접근 패턴 (Widget->Method())
 * - 표준 UUserWidget 애니메이션 메서드 (PlayAnimation, StopAnimation 등)
 *
 * 이 감지기는 프로젝트에 관계없이 Unreal Engine 표준 패턴만 감지합니다.
 */
class GENERICBINDWIDGETVISUALIZER_API FUEDefaultPatternDetector : public ICppPatternDetector
{
public:
	explicit FUEDefaultPatternDetector(bool bInAnalyzeTextControls = true)
		: bAnalyzeTextControls(bInAnalyzeTextControls)
	{
	}

	virtual FCppAnalysisResult Analyze(const FString& CppContent, const TSet<FString>* BindWidgetNames = nullptr) override;
	virtual FString GetDetectorName() const override { return TEXT("UE Default"); }
	virtual FString GetDetectorDescription() const override { return TEXT("Standard Unreal Engine BindWidget and Animation patterns"); }

private:
	bool bAnalyzeTextControls = true;

	/**
	 * BindWidget 멤버 직접 접근 패턴 감지
	 * 예: BtnStart->SetVisibility(ESlateVisibility::Visible);
	 *     TxtTitle->SetText(FText::FromString("Hello"));
	 */
	void FindBindWidgetMemberPatterns(const FString& CppContent, const TSet<FString>& BindWidgetNames, FCppAnalysisResult& OutResult);

	/**
	 * 표준 UUserWidget 애니메이션 패턴 감지
	 * 예: PlayAnimation(Anim_Open);
	 *     StopAnimation(Anim_Close);
	 */
	void FindStandardAnimationPatterns(const FString& CppContent, FCppAnalysisResult& OutResult);

	/**
	 * BindWidget 멤버 가시성 제어 패턴 감지
	 * 예: BtnStart->SetVisibility(ESlateVisibility::Hidden);
	 *     TxtTitle->SetRenderOpacity(0.5f);
	 *     PanelMain->SetColorAndOpacity(FLinearColor::White);
	 */
	void FindVisibilityControlPatterns(const FString& CppContent, const TSet<FString>& BindWidgetNames, FCppAnalysisResult& OutResult);

	/**
	 * BindWidget 멤버 텍스트 제어 패턴 감지
	 * 예: TxtTitle->SetText(LOCTEXT(...));
	 */
	void FindTextControlPatterns(const FString& CppContent, const TSet<FString>& BindWidgetNames, FCppAnalysisResult& OutResult);

	void FindDynamicWidgetUsagePatterns(
		const FString& CppContent,
		const TSet<FString>& BindWidgetNames,
		FCppAnalysisResult& OutResult);
};
