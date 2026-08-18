#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"

enum class EGCViewerObjectState : uint8
{
	Added,
	Removed,
	Existing
};

// 배치 분석 대상 하나가 현재 어느 단계에 있는지 나타낸다.
// NoRootPath는 검색 실패가 아니라 검색은 끝났지만 표시 가능한 루트 경로가 없다는 뜻이다.
enum class EGCViewerBatchTargetStatus : uint8
{
	Pending,
	Running,
	Analyzed,
	NoRootPath,
	SkippedInvalid,
	Failed,
	Canceled,
	Stale
};

// 자동 GC + 비교의 허용 주기와 진행률 계산을 한곳에서 관리한다.
struct FGCViewerAutoComparePolicy
{
	static constexpr float DefaultIntervalSeconds = 10.0f;
	static constexpr float MinimumIntervalSeconds = 5.0f;
	static constexpr float MaximumIntervalSeconds = 300.0f;

	static float ClampInterval(float IntervalSeconds)
	{
		return FMath::Clamp(IntervalSeconds, MinimumIntervalSeconds, MaximumIntervalSeconds);
	}

	static float CalculateProgress(double CurrentTimeSeconds, double NextRunTimeSeconds, float IntervalSeconds,
		bool bEnabled, bool bExecuting)
	{
		if (!bEnabled)
		{
			return 0.0f;
		}
		if (bExecuting)
		{
			return 1.0f;
		}

		const double ClampedInterval = ClampInterval(IntervalSeconds);
		const double RemainingSeconds = FMath::Clamp(NextRunTimeSeconds - CurrentTimeSeconds, 0.0, ClampedInterval);
		return static_cast<float>(1.0 - RemainingSeconds / ClampedInterval);
	}
};

// 스냅샷 비교 표의 한 행이다. UObject는 수명을 연장하지 않도록 약참조로만 보관한다.
struct FGCViewerObjectInfo
{
	FObjectKey Key;
	FString Name;
	FString Path;
	FString ClassName;
	FString OuterPath;
	int64 Size = 0;
	EGCViewerObjectState State = EGCViewerObjectState::Existing;
	TWeakObjectPtr<UObject> Object;
	TOptional<EGCViewerBatchTargetStatus> BatchReferenceStatus;
	int32 BatchRetainerCount = INDEX_NONE;
	FString BatchPrimaryRetainer;
	FString BatchDirectRetainerObject;
	FString BatchReferenceSignature;
	FString BatchRootObject;
	FString BatchChainSummary;
	bool bBatchReferenceTruncated = false;
};

// 엔진이 제공한 루트 정보와 진단용으로 추론한 루트 분류를 구분하기 위한 표시 타입이다.
enum class EGCViewerReferenceRootType : uint8
{
	Unknown,
	RootSet,
	Native,
	Engine,
	Editor,
	GameInstance,
	World,
	Level,
	Player,
	Subsystem
};

// 경로 노드를 엔진/프로젝트/플러그인 코드로 구분해 사용자가 먼저 볼 지점을 강조한다.
enum class EGCViewerClassOrigin : uint8
{
	Unknown,
	Engine,
	ProjectNative,
	ProjectBlueprint,
	Plugin
};

// FReferenceChainSearch의 객체 노드를 UI와 CSV에서 안전하게 사용할 수 있는 값으로 복사한 자료형이다.
struct FGCViewerReferenceNode
{
	FObjectKey ObjectKey;
	TWeakObjectPtr<UObject> Object;
	FString ObjectName;
	FString ObjectPath;
	FString ClassName;
	FString ClassPath;
	FString ReferenceInfo;
	FString ReferencePropertyName;
	TArray<FString> StrongReferencePropertyPaths;
	FString BlueprintAssetPath;
	FString NativeParentClassName;
	FString WorldName;
	EWorldType::Type WorldType = EWorldType::None;
	int32 PIEInstanceId = INDEX_NONE;
	bool bIsRoot = false;
	bool bIsTarget = false;
	bool bIsRooted = false;
	bool bIsNative = false;
	bool bIsTransient = false;
	bool bIsWidget = false;
	EGCViewerClassOrigin ClassOrigin = EGCViewerClassOrigin::Unknown;
	EGCViewerReferenceRootType RootType = EGCViewerReferenceRootType::Unknown;
	bool bRootTypeInferred = false;
};

// 전체 루트 경로 중 프로젝트 코드가 실제로 다음 객체를 붙잡는 첫 유효 경계를 요약한다.
struct FGCViewerActionableBoundary
{
	int32 HolderNodeIndex = INDEX_NONE;
	int32 RetainedNodeIndex = INDEX_NONE;
	FString HolderObjectName;
	FString HolderClassName;
	FString HolderBlueprintAssetPath;
	EGCViewerClassOrigin HolderClassOrigin = EGCViewerClassOrigin::Unknown;
	FString RetainedObjectName;
	FString RetainedClassName;
	TArray<FString> StrongReferencePropertyPaths;
	FString RepresentativeReference;
	bool bWidgetToWidgetBoundary = false;

	bool IsValid() const
	{
		return HolderNodeIndex != INDEX_NONE && RetainedNodeIndex != INDEX_NONE;
	}
};

// GC Root에서 Target까지 정규화된 단일 강참조 경로다.
struct FGCViewerReferenceChain
{
	int32 ChainIndex = INDEX_NONE;
	TArray<FGCViewerReferenceNode> Nodes;
	int32 PathLength = 0;
	FString RootLabel;
	FGCViewerActionableBoundary ActionableBoundary;
};

// 단일 Target 검색 결과다. TotalChainsFound와 Chains.Num()은 경로 표시 제한 때문에 다를 수 있다.
struct FGCViewerReferenceSearchResult
{
	FObjectKey TargetKey;
	TWeakObjectPtr<UObject> TargetObject;
	FString TargetPath;
	TArray<FGCViewerReferenceChain> Chains;
	double SearchDurationSeconds = 0.0;
	double ConversionDurationSeconds = 0.0;
	double TotalDurationSeconds = 0.0;
	int32 TotalChainsFound = 0;
	int32 DisplayedChainCount = 0;
	bool bSucceeded = false;
	bool bTruncated = false;
	FString ErrorMessage;
	FString LimitationMessage;

	void Reset()
	{
		*this = FGCViewerReferenceSearchResult();
	}
};

// 배치 시작 시 고정하는 대상 메타데이터다. 분석 도중 소멸할 수 있으므로 강참조를 저장하지 않는다.
struct FGCViewerBatchReferenceTarget
{
	FObjectKey Key;
	TWeakObjectPtr<UObject> Object;
	FString ObjectName;
	FString ObjectPath;
	FString ClassName;
	EGCViewerObjectState DeltaState = EGCViewerObjectState::Existing;
	int32 SourceRowIndex = INDEX_NONE;
};

// 같은 보유 클래스와 참조 필드를 하나의 원인 그룹으로 묶는 키다.
struct FGCViewerRetainerGroupKey
{
	FString RetainerClassPath;
	FString ReferenceSignature;

	bool operator==(const FGCViewerRetainerGroupKey& Other) const
	{
		return RetainerClassPath == Other.RetainerClassPath && ReferenceSignature == Other.ReferenceSignature;
	}
};

FORCEINLINE uint32 GetTypeHash(const FGCViewerRetainerGroupKey& Key)
{
	return HashCombine(GetTypeHash(Key.RetainerClassPath), GetTypeHash(Key.ReferenceSignature));
}

// Target 하나가 특정 보유 원인 그룹에 속한다는 관계다. 한 Target은 여러 그룹에 포함될 수 있다.
struct FGCViewerRetainerMembership
{
	FGCViewerRetainerGroupKey GroupKey;
	FObjectKey TargetKey;
	FString TargetName;
	FString TargetPath;
	FString TargetClassName;
	FObjectKey RetainerKey;
	FString RetainerObjectName;
	FString RetainerObjectPath;
	FString RetainerClassName;
	FString RetainerClassPath;
	FString ReferencePropertyName;
	FString ReferenceInfo;
	FString NormalizedReferenceSignature;
	FString RootObjectName;
	FString RootObjectPath;
	FString RootClassName;
	FString RootType;
	int32 ChainIndex = INDEX_NONE;
	int32 ChainLength = 0;
	bool bPrimaryChain = false;
};

// Target 하나에 대한 검색 상태, 원본 경로, 그룹 멤버십을 함께 보관한다.
struct FGCViewerPerTargetReferenceResult
{
	FGCViewerBatchReferenceTarget Target;
	EGCViewerBatchTargetStatus Status = EGCViewerBatchTargetStatus::Pending;
	FGCViewerReferenceSearchResult SearchResult;
	TArray<FGCViewerRetainerMembership> Memberships;
	int32 DistinctRetainerCount = 0;
	FString PrimaryRetainer;
	double SearchDurationSeconds = 0.0;
	FString ErrorMessage;
};

// 동일한 직접 보유 클래스/참조 필드로 살아 있는 Target들을 집계한 결과다.
struct FGCViewerRetainerGroup
{
	FGCViewerRetainerGroupKey Key;
	FString DisplayName;
	TSet<FObjectKey> UniqueTargetKeys;
	TSet<FObjectKey> UniqueRetainerObjectKeys;
	TSet<FString> UniqueRootPaths;
	TArray<FGCViewerRetainerMembership> Memberships;
	int32 UniqueTargetCount = 0;
	int32 ChainCount = 0;
	int32 RetainerInstanceCount = 0;
	int32 RootCount = 0;
	double TotalSearchDurationSeconds = 0.0;
};

// 한 번의 배치 분석에서 고정된 대상, 누적 결과, 진행률과 통계를 소유한다.
struct FGCViewerBatchReferenceSession
{
	FGuid SessionId;
	FDateTime StartedAt;
	FDateTime CompletedAt;
	int32 SourceSnapshotGeneration = INDEX_NONE;
	TArray<FGCViewerBatchReferenceTarget> Targets;
	TMap<FObjectKey, FGCViewerPerTargetReferenceResult> TargetResults;
	TArray<FGCViewerRetainerGroup> Groups;
	int32 TotalTargetCount = 0;
	int32 CompletedTargetCount = 0;
	int32 AnalyzedTargetCount = 0;
	int32 PathTargetCount = 0;
	int32 NoPathTargetCount = 0;
	int32 InvalidTargetCount = 0;
	int32 FailedTargetCount = 0;
	int32 MultiRetainerTargetCount = 0;
	int32 DistinctGroupCount = 0;
	int32 TotalMembershipCount = 0;
	int32 TotalRootChainCount = 0;
	double TotalDurationSeconds = 0.0;
	double SlowestTargetSeconds = 0.0;
	FString SlowestTargetName;
	FString CurrentTargetName;
	bool bRunning = false;
	bool bCanceled = false;
	bool bStale = false;
};

// Slate 화면이 공유하는 스냅샷/비교/선택 상태다.
struct FGCViewerSessionModel
{
	TMap<FObjectKey, FGCViewerObjectInfo> BaselineObjects;
	TArray<TSharedPtr<FGCViewerObjectInfo>> AllRows;
	TSharedPtr<FGCViewerObjectInfo> SelectedRow;
	FGCViewerReferenceSearchResult ReferenceResult;
	bool bHasBaseline = false;
	int32 AddedCount = 0;
	int32 RemovedCount = 0;
	int32 ExistingCount = 0;
	int32 ComparisonGeneration = 0;

	void InvalidateReferenceResult()
	{
		ReferenceResult.Reset();
	}

	void ResetBatchDisplay()
	{
		// 비교 행 자체는 유지하고 배치 분석으로 덧붙인 표시 정보만 제거한다.
		for (const TSharedPtr<FGCViewerObjectInfo>& Row : AllRows)
		{
			Row->BatchReferenceStatus.Reset();
			Row->BatchRetainerCount = INDEX_NONE;
			Row->BatchPrimaryRetainer.Reset();
			Row->BatchDirectRetainerObject.Reset();
			Row->BatchReferenceSignature.Reset();
			Row->BatchRootObject.Reset();
			Row->BatchChainSummary.Reset();
			Row->bBatchReferenceTruncated = false;
		}
	}

	void Reset()
	{
		BaselineObjects.Reset();
		AllRows.Reset();
		SelectedRow.Reset();
		ReferenceResult.Reset();
		bHasBaseline = false;
		AddedCount = RemovedCount = ExistingCount = 0;
		// 이전 배치 결과가 새 비교 세대의 결과처럼 재사용되지 않도록 세대를 올린다.
		++ComparisonGeneration;
	}
};
