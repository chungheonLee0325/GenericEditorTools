#pragma once

#include "CoreMinimal.h"
#include "GCViewerModel.h"

class FGCViewerReferenceService
{
public:
	// FReferenceChainSearch 결과를 Root -> Target 순서의 플러그인 자료형으로 변환한다.
	FGCViewerReferenceSearchResult Search(UObject* TargetObject, int32 MaxDisplayedChains, bool bPopulateDerivedData = true) const;
	// 단일 검색 결과에서 직접 보유자, 참조 필드, 중복 제거된 그룹 멤버십을 계산한다.
	FGCViewerPerTargetReferenceResult AnalyzeBatchTarget(const FGCViewerBatchReferenceTarget& Target, int32 MaxChainsPerTarget) const;
	void ExtractRetainerMemberships(const FGCViewerPerTargetReferenceResult& TargetResult,
		TArray<FGCViewerRetainerMembership>& OutMemberships) const;
	FString NormalizeReferenceSignature(const FString& ReferencePropertyName, const FString& ReferenceInfo) const;
	FString NormalizeRetainerSignature(const FGCViewerReferenceNode& Retainer, const FString& TargetObjectName) const;
	FString BuildChainText(const FGCViewerReferenceSearchResult& Result, int32 ChainIndex = INDEX_NONE) const;
	TArray<FString> FindStrongReferencePropertyPaths(UObject* Referencer, UObject* ReferencedObject) const;
	// 엔진 경로에서 사용자가 프로젝트 코드에서 먼저 확인할 보유 경계를 선택한다.
	FGCViewerActionableBoundary FindActionableBoundary(const FGCViewerReferenceChain& Chain) const;
	static FString GetBatchStatusLabel(EGCViewerBatchTargetStatus Status);
	static FString GetRootTypeLabel(EGCViewerReferenceRootType RootType, bool bInferred);
	static FString GetWorldTypeLabel(EWorldType::Type WorldType);
	static FString GetClassOriginLabel(EGCViewerClassOrigin Origin);
	static bool IsProjectClassOrigin(EGCViewerClassOrigin Origin);
	static EGCViewerClassOrigin ClassifyNativeModuleOrigin(const FString& ModuleName);

private:
	// UObject를 장기 보관하지 않고 현재 유효한 동안만 표시용 메타데이터를 추출한다.
	void PopulateLiveObjectInfo(FGCViewerReferenceNode& Node, UObject* Object) const;
	void PopulateClassOrigin(FGCViewerReferenceNode& Node, UObject* Object) const;
	void PopulateDerivedChainData(FGCViewerReferenceChain& Chain,
		TMap<FString, TArray<FString>>& StrongReferenceCache) const;
	// 공식 루트 카테고리가 없는 경우 객체 타입을 바탕으로 진단용 라벨만 추론한다.
	void ClassifyRoot(FGCViewerReferenceNode& Node, const class FGCObjectInfo& ObjectInfo) const;
};
