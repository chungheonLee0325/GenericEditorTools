// Copyright Epic Games, Inc. All Rights Reserved.

#include "Analysis/CompositeCppPatternDetector.h"
#include "Analysis/UEDefaultPatternDetector.h"

FCompositeCppPatternDetector::FCompositeCppPatternDetector()
{
	AddDefaultDetectors(true);
}

FCompositeCppPatternDetector::FCompositeCppPatternDetector(bool bCreateEmpty)
{
	// bCreateEmpty가 true면 빈 상태로 유지
	if (!bCreateEmpty)
	{
		AddDefaultDetectors(true);
	}
}

FCompositeCppPatternDetector::FCompositeCppPatternDetector(bool bCreateEmpty, bool bAnalyzeTextControls)
{
	if (!bCreateEmpty)
	{
		AddDefaultDetectors(bAnalyzeTextControls);
	}
}

void FCompositeCppPatternDetector::AddDefaultDetectors(bool bAnalyzeTextControls)
{
	AddDetector(MakeShared<FUEDefaultPatternDetector>(bAnalyzeTextControls));
}

void FCompositeCppPatternDetector::AddDetector(TSharedPtr<ICppPatternDetector> Detector)
{
	if (Detector.IsValid())
	{
		// 동일 이름 감지기 중복 방지
		FString Name = Detector->GetDetectorName();
		for (const auto& Existing : Detectors)
		{
			if (Existing->GetDetectorName() == Name)
			{
				return; // 이미 등록됨
			}
		}
		Detectors.Add(Detector);
	}
}

void FCompositeCppPatternDetector::RemoveDetector(const FString& DetectorName)
{
	Detectors.RemoveAll([&DetectorName](const TSharedPtr<ICppPatternDetector>& Detector)
	{
		return Detector->GetDetectorName() == DetectorName;
	});
}

void FCompositeCppPatternDetector::ClearDetectors()
{
	Detectors.Empty();
}

TArray<FString> FCompositeCppPatternDetector::GetActiveDetectorNames() const
{
	TArray<FString> Names;
	for (const auto& Detector : Detectors)
	{
		Names.Add(Detector->GetDetectorName());
	}
	return Names;
}

FString FCompositeCppPatternDetector::GetDetectorDescription() const
{
	FString Description = TEXT("Combined detector: ");
	for (int32 i = 0; i < Detectors.Num(); ++i)
	{
		if (i > 0)
		{
			Description += TEXT(", ");
		}
		Description += Detectors[i]->GetDetectorName();
	}
	return Description;
}

FCppAnalysisResult FCompositeCppPatternDetector::Analyze(const FString& CppContent, const TSet<FString>* BindWidgetNames)
{
	TArray<FCppAnalysisResult> Results;

	// 모든 감지기 실행
	for (const auto& Detector : Detectors)
	{
		FCppAnalysisResult Result = Detector->Analyze(CppContent, BindWidgetNames);
		Results.Add(MoveTemp(Result));
	}

	// 결과 병합
	FCppAnalysisResult MergedResult = MergeResults(Results);

	return MergedResult;
}

FCppAnalysisResult FCompositeCppPatternDetector::MergeResults(const TArray<FCppAnalysisResult>& Results) const
{
	FCppAnalysisResult MergedResult;

	for (const FCppAnalysisResult& Result : Results)
	{
		// 위젯 사용 정보 병합 (중복 제거)
		for (const FWidgetUsageInfo& Usage : Result.WidgetUsages)
		{
			bool bIsDuplicate = false;
			for (const FWidgetUsageInfo& Existing : MergedResult.WidgetUsages)
			{
				if (Existing.WidgetKey == Usage.WidgetKey && Existing.LineNumber == Usage.LineNumber)
				{
					bIsDuplicate = true;
					break;
				}
			}
			if (!bIsDuplicate)
			{
				MergedResult.WidgetUsages.Add(Usage);
			}
		}

		// 애니메이션 사용 정보 병합 (중복 제거)
		for (const FAnimationUsageInfo& Anim : Result.AnimationUsages)
		{
			bool bIsDuplicate = false;
			for (const FAnimationUsageInfo& Existing : MergedResult.AnimationUsages)
			{
				if (Existing.AnimationName == Anim.AnimationName && Existing.LineNumber == Anim.LineNumber)
				{
					bIsDuplicate = true;
					break;
				}
			}
			if (!bIsDuplicate)
			{
				MergedResult.AnimationUsages.Add(Anim);
			}
		}

		// 가시성 제어 정보 병합 (중복 제거)
		for (const FCppVisibilityControlInfo& VisibilityControl : Result.VisibilityControls)
		{
			bool bIsDuplicate = false;
			for (const FCppVisibilityControlInfo& Existing : MergedResult.VisibilityControls)
			{
				if (Existing == VisibilityControl)
				{
					bIsDuplicate = true;
					break;
				}
			}
			if (!bIsDuplicate)
			{
				MergedResult.VisibilityControls.Add(VisibilityControl);
			}
		}

		// 텍스트 제어 정보 병합 (중복 제거)
		for (const FTextControlUsageInfo& TextControl : Result.TextControls)
		{
			bool bIsDuplicate = false;
			for (const FTextControlUsageInfo& Existing : MergedResult.TextControls)
			{
				if (Existing == TextControl)
				{
					bIsDuplicate = true;
					break;
				}
			}
			if (!bIsDuplicate)
			{
				MergedResult.TextControls.Add(TextControl);
			}
		}

		for (const FDynamicWidgetUsageInfo& DynamicUsage : Result.DynamicWidgetUsages)
		{
			if (!MergedResult.DynamicWidgetUsages.Contains(DynamicUsage))
			{
				MergedResult.DynamicWidgetUsages.Add(DynamicUsage);
			}
		}

	}

	return MergedResult;
}

