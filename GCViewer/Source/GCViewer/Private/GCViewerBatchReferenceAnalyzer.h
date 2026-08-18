#pragma once

#include "CoreMinimal.h"
#include "GCViewerModel.h"
#include "GCViewerReferenceService.h"

class FGCViewerBatchReferenceAnalyzer
{
public:
	// Slate Tick마다 Target 하나만 처리할 수 있도록 배치 큐와 누적 결과를 소유한다.
	static constexpr int32 DefaultMaxChainsPerTarget = 3;

	void Start(const TArray<FGCViewerBatchReferenceTarget>& InTargets, int32 ComparisonGeneration,
		int32 InMaxChainsPerTarget = DefaultMaxChainsPerTarget);
	bool ProcessNextTarget(int32 CurrentComparisonGeneration);
	void RequestCancel();
	void MarkStale();
	void Clear();
	bool IsRunning() const { return Session.bRunning; }
	const FGCViewerBatchReferenceSession& GetSession() const { return Session; }
	FGCViewerBatchReferenceSession& GetMutableSession() { return Session; }
	FString BuildSummaryText() const;
	FString BuildSelectedGroupText(const FGCViewerRetainerGroup& Group) const;
	TArray<FString> BuildCsvLines() const;
	void RebuildGroupsAndStatistics();

private:
	// 완료, 사용자 취소, 비교 세대 변경을 하나의 종료 경로로 정리한다.
	void Finish(bool bCanceled, bool bStale);

	FGCViewerReferenceService ReferenceService;
	FGCViewerBatchReferenceSession Session;
	int32 NextTargetIndex = 0;
	int32 MaxChainsPerTarget = DefaultMaxChainsPerTarget;
	bool bCancelRequested = false;
};
