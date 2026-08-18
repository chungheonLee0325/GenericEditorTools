#include "GCViewerBatchReferenceAnalyzer.h"

namespace
{
	// 모든 CSV 셀을 따옴표로 감싸 한글, 쉼표, 개행이 포함돼도 열이 깨지지 않게 한다.
	FString EscapeBatchCsv(FString Value)
	{
		Value.ReplaceInline(TEXT("\""), TEXT("\"\""));
		return FString::Printf(TEXT("\"%s\""), *Value);
	}

	FString GetDeltaStateLabel(EGCViewerObjectState State)
	{
		switch (State)
		{
		case EGCViewerObjectState::Added: return TEXT("Added");
		case EGCViewerObjectState::Removed: return TEXT("Removed");
		default: return TEXT("Existing");
		}
	}
}

void FGCViewerBatchReferenceAnalyzer::Start(const TArray<FGCViewerBatchReferenceTarget>& InTargets,
	int32 ComparisonGeneration, int32 InMaxChainsPerTarget)
{
	Clear();
	Session.SessionId = FGuid::NewGuid();
	Session.StartedAt = FDateTime::Now();
	Session.SourceSnapshotGeneration = ComparisonGeneration;
	// 시작 시 대상 목록과 비교 세대를 고정한다. 이후 행 필터가 바뀌어도 분석 집합은 변하지 않는다.
	Session.Targets = InTargets;
	Session.TotalTargetCount = InTargets.Num();
	Session.bRunning = InTargets.Num() > 0;
	MaxChainsPerTarget = FMath::Max(1, InMaxChainsPerTarget);
	for (const FGCViewerBatchReferenceTarget& Target : InTargets)
	{
		FGCViewerPerTargetReferenceResult Result;
		Result.Target = Target;
		Result.Status = EGCViewerBatchTargetStatus::Pending;
		Session.TargetResults.Add(Target.Key, MoveTemp(Result));
	}
}

bool FGCViewerBatchReferenceAnalyzer::ProcessNextTarget(int32 CurrentComparisonGeneration)
{
	// FReferenceChainSearch는 UObject 그래프를 읽으므로 Worker Thread로 보내지 않는다.
	check(IsInGameThread());
	if (!Session.bRunning)
	{
		return false;
	}
	if (CurrentComparisonGeneration != Session.SourceSnapshotGeneration)
	{
		Finish(false, true);
		return false;
	}
	if (bCancelRequested)
	{
		Finish(true, false);
		return false;
	}
	if (!Session.Targets.IsValidIndex(NextTargetIndex))
	{
		Finish(false, false);
		return false;
	}

	const FGCViewerBatchReferenceTarget& Target = Session.Targets[NextTargetIndex++];
	Session.CurrentTargetName = Target.ObjectName;
	if (FGCViewerPerTargetReferenceResult* PendingResult = Session.TargetResults.Find(Target.Key))
	{
		PendingResult->Status = EGCViewerBatchTargetStatus::Running;
	}
	// 한 번 호출할 때 Target 하나만 처리해 Target 사이에 Slate 갱신과 취소 기회를 준다.
	FGCViewerPerTargetReferenceResult Result = ReferenceService.AnalyzeBatchTarget(Target, MaxChainsPerTarget);
	Session.TargetResults.Add(Target.Key, MoveTemp(Result));
	RebuildGroupsAndStatistics();

	if (NextTargetIndex >= Session.Targets.Num())
	{
		Finish(false, false);
	}
	return Session.bRunning;
}

void FGCViewerBatchReferenceAnalyzer::RequestCancel()
{
	bCancelRequested = true;
}

void FGCViewerBatchReferenceAnalyzer::MarkStale()
{
	if (Session.bRunning)
	{
		Finish(false, true);
	}
}

void FGCViewerBatchReferenceAnalyzer::Clear()
{
	Session = FGCViewerBatchReferenceSession();
	NextTargetIndex = 0;
	bCancelRequested = false;
}

void FGCViewerBatchReferenceAnalyzer::Finish(bool bCanceled, bool bStale)
{
	Session.bRunning = false;
	Session.bCanceled = bCanceled;
	Session.bStale = bStale;
	Session.CurrentTargetName.Reset();
	Session.CompletedAt = FDateTime::Now();
	for (TPair<FObjectKey, FGCViewerPerTargetReferenceResult>& Pair : Session.TargetResults)
	{
		if (Pair.Value.Status == EGCViewerBatchTargetStatus::Pending || Pair.Value.Status == EGCViewerBatchTargetStatus::Running)
		{
			Pair.Value.Status = bStale ? EGCViewerBatchTargetStatus::Stale : EGCViewerBatchTargetStatus::Canceled;
		}
	}
	RebuildGroupsAndStatistics();
}

void FGCViewerBatchReferenceAnalyzer::RebuildGroupsAndStatistics()
{
	Session.Groups.Reset();
	Session.CompletedTargetCount = 0;
	Session.AnalyzedTargetCount = 0;
	Session.PathTargetCount = 0;
	Session.NoPathTargetCount = 0;
	Session.InvalidTargetCount = 0;
	Session.FailedTargetCount = 0;
	Session.MultiRetainerTargetCount = 0;
	Session.TotalMembershipCount = 0;
	Session.TotalRootChainCount = 0;
	Session.SlowestTargetSeconds = 0.0;
	Session.SlowestTargetName.Reset();

	TMap<FGCViewerRetainerGroupKey, int32> GroupIndices;
	for (const FGCViewerBatchReferenceTarget& Target : Session.Targets)
	{
		const FGCViewerPerTargetReferenceResult* Result = Session.TargetResults.Find(Target.Key);
		if (!Result || Result->Status == EGCViewerBatchTargetStatus::Pending || Result->Status == EGCViewerBatchTargetStatus::Running)
		{
			continue;
		}
		if (Result->Status != EGCViewerBatchTargetStatus::Canceled && Result->Status != EGCViewerBatchTargetStatus::Stale)
		{
			++Session.CompletedTargetCount;
		}
		if (Result->Status == EGCViewerBatchTargetStatus::Analyzed)
		{
			++Session.AnalyzedTargetCount;
			++Session.PathTargetCount;
			Session.TotalRootChainCount += Result->SearchResult.Chains.Num();
			if (Result->DistinctRetainerCount >= 2)
			{
				++Session.MultiRetainerTargetCount;
			}
		}
		else if (Result->Status == EGCViewerBatchTargetStatus::NoRootPath)
		{
			++Session.AnalyzedTargetCount;
			++Session.NoPathTargetCount;
		}
		else if (Result->Status == EGCViewerBatchTargetStatus::SkippedInvalid)
		{
			++Session.InvalidTargetCount;
		}
		else if (Result->Status == EGCViewerBatchTargetStatus::Failed)
		{
			++Session.FailedTargetCount;
		}
		if (Result->SearchDurationSeconds > Session.SlowestTargetSeconds)
		{
			Session.SlowestTargetSeconds = Result->SearchDurationSeconds;
			Session.SlowestTargetName = Target.ObjectName;
		}

		// 동일 Target이 같은 그룹으로 이어지는 Root 경로가 여러 개여도 멤버십은 한 번만 센다.
		// ChainCount와 RootCount는 별도로 누적해 실제 경로 다양성은 잃지 않는다.
		TSet<FGCViewerRetainerGroupKey> TargetGroups;
		for (const FGCViewerRetainerMembership& Membership : Result->Memberships)
		{
			int32* ExistingIndex = GroupIndices.Find(Membership.GroupKey);
			if (!ExistingIndex)
			{
				FGCViewerRetainerGroup& NewGroup = Session.Groups.AddDefaulted_GetRef();
				NewGroup.Key = Membership.GroupKey;
				const FString RetainerLabel = Membership.RetainerClassName.IsEmpty()
					? Membership.GroupKey.RetainerClassPath : Membership.RetainerClassName;
				NewGroup.DisplayName = RetainerLabel + TEXT(" :: ") + Membership.GroupKey.ReferenceSignature;
				const int32 NewIndex = Session.Groups.Num() - 1;
				GroupIndices.Add(Membership.GroupKey, NewIndex);
				ExistingIndex = GroupIndices.Find(Membership.GroupKey);
			}
			FGCViewerRetainerGroup& Group = Session.Groups[*ExistingIndex];
			++Group.ChainCount;
			Group.UniqueTargetKeys.Add(Membership.TargetKey);
			if (!Membership.RetainerObjectPath.IsEmpty())
			{
				Group.UniqueRetainerObjectKeys.Add(Membership.RetainerKey);
			}
			if (!Membership.RootObjectPath.IsEmpty())
			{
				Group.UniqueRootPaths.Add(Membership.RootObjectPath);
			}
			if (!TargetGroups.Contains(Membership.GroupKey))
			{
				Group.Memberships.Add(Membership);
				Group.TotalSearchDurationSeconds += Result->SearchDurationSeconds;
				TargetGroups.Add(Membership.GroupKey);
				++Session.TotalMembershipCount;
			}
		}
	}

	for (FGCViewerRetainerGroup& Group : Session.Groups)
	{
		Group.UniqueTargetCount = Group.UniqueTargetKeys.Num();
		Group.RetainerInstanceCount = Group.UniqueRetainerObjectKeys.Num();
		Group.RootCount = Group.UniqueRootPaths.Num();
		Group.Memberships.Sort([](const FGCViewerRetainerMembership& A, const FGCViewerRetainerMembership& B)
		{
			return A.TargetPath < B.TargetPath;
		});
	}
	Session.Groups.Sort([](const FGCViewerRetainerGroup& A, const FGCViewerRetainerGroup& B)
	{
		return A.UniqueTargetCount != B.UniqueTargetCount
			? A.UniqueTargetCount > B.UniqueTargetCount
			: A.DisplayName < B.DisplayName;
	});
	Session.DistinctGroupCount = Session.Groups.Num();
	Session.TotalDurationSeconds = Session.StartedAt.GetTicks() > 0
		? (FDateTime::Now() - Session.StartedAt).GetTotalSeconds() : 0.0;
}

FString FGCViewerBatchReferenceAnalyzer::BuildSummaryText() const
{
	const double AverageMs = Session.CompletedTargetCount > 0
		? Session.TotalDurationSeconds * 1000.0 / Session.CompletedTargetCount : 0.0;
	return FString::Printf(
		TEXT("GCViewer 배치 참조 분석\n상태: %s\n요청 객체: %d\n분석 객체: %d\nGC 루트 경로 발견: %d\n루트 경로 없음: %d\n무효 객체: %d\n실패 객체: %d\n복수 보유 원인 객체: %d\n보유 원인 그룹: %d\n그룹 멤버십: %d\n전체 루트 경로: %d\n전체 시간: %.3f초\n완료 객체 평균: %.1fms\n가장 느린 객체: %s (%.1fms)"),
		Session.bRunning ? TEXT("분석 중") : (Session.bStale ? TEXT("결과 만료") : (Session.bCanceled ? TEXT("취소됨") : TEXT("완료"))),
		Session.TotalTargetCount, Session.AnalyzedTargetCount, Session.PathTargetCount, Session.NoPathTargetCount,
		Session.InvalidTargetCount, Session.FailedTargetCount, Session.MultiRetainerTargetCount,
		Session.DistinctGroupCount, Session.TotalMembershipCount, Session.TotalRootChainCount,
		Session.TotalDurationSeconds, AverageMs,
		Session.SlowestTargetName.IsEmpty() ? TEXT("—") : *Session.SlowestTargetName,
		Session.SlowestTargetSeconds * 1000.0);
}

FString FGCViewerBatchReferenceAnalyzer::BuildSelectedGroupText(const FGCViewerRetainerGroup& Group) const
{
	FString Text = FString::Printf(TEXT("[대상 %d개]\n붙잡는 클래스: %s\n참조 필드: %s\n보유 객체 수: %d\nGC 루트 수: %d\n경로 수: %d\n"),
		Group.UniqueTargetCount, *Group.Key.RetainerClassPath, *Group.Key.ReferenceSignature,
		Group.RetainerInstanceCount, Group.RootCount, Group.ChainCount);
	for (const FGCViewerRetainerMembership& Membership : Group.Memberships)
	{
		Text += TEXT("- ") + Membership.TargetName + TEXT("\n");
	}
	return Text;
}

TArray<FString> FGCViewerBatchReferenceAnalyzer::BuildCsvLines() const
{
	TArray<FString> Lines;
	Lines.Add(TEXT("TargetStatus,TargetName,TargetClass,TargetPath,DeltaState,RetainerGroup,RetainerObject,RetainerClass,RetainerPath,ReferenceProperty,ReferenceInfo,RootObject,RootClass,RootType,ChainLength,IsPrimaryChain,TargetRetainerCount,TargetChainCount,SearchDurationMs"));
	for (const FGCViewerBatchReferenceTarget& Target : Session.Targets)
	{
		const FGCViewerPerTargetReferenceResult* Result = Session.TargetResults.Find(Target.Key);
		if (!Result)
		{
			continue;
		}
		auto BuildLine = [&](const FGCViewerRetainerMembership* Membership)
		{
			return FString::Printf(TEXT("%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%d,%s,%d,%d,%.3f"),
				*EscapeBatchCsv(FGCViewerReferenceService::GetBatchStatusLabel(Result->Status)),
				*EscapeBatchCsv(Target.ObjectName), *EscapeBatchCsv(Target.ClassName), *EscapeBatchCsv(Target.ObjectPath),
				*EscapeBatchCsv(GetDeltaStateLabel(Target.DeltaState)),
				*EscapeBatchCsv(Membership ? Membership->GroupKey.RetainerClassPath + TEXT(" :: ") + Membership->GroupKey.ReferenceSignature : FString()),
				*EscapeBatchCsv(Membership ? Membership->RetainerObjectName : FString()),
				*EscapeBatchCsv(Membership ? Membership->RetainerClassName : FString()),
				*EscapeBatchCsv(Membership ? Membership->RetainerObjectPath : FString()),
				*EscapeBatchCsv(Membership ? Membership->ReferencePropertyName : FString()),
				*EscapeBatchCsv(Membership ? Membership->ReferenceInfo : FString()),
				*EscapeBatchCsv(Membership ? Membership->RootObjectName : FString()),
				*EscapeBatchCsv(Membership ? Membership->RootClassName : FString()),
				*EscapeBatchCsv(Membership ? Membership->RootType : FString()),
				Membership ? Membership->ChainLength : 0,
				Membership && Membership->bPrimaryChain ? TEXT("true") : TEXT("false"),
				Result->DistinctRetainerCount, Result->SearchResult.Chains.Num(), Result->SearchDurationSeconds * 1000.0);
		};
		if (Result->Memberships.IsEmpty())
		{
			Lines.Add(BuildLine(nullptr));
		}
		else
		{
			for (const FGCViewerRetainerMembership& Membership : Result->Memberships)
			{
				Lines.Add(BuildLine(&Membership));
			}
		}
	}
	return Lines;
}
