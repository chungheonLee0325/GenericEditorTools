#include "GCViewerReferenceService.h"

#include "Editor/EditorEngine.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/Subsystem.h"
#include "Components/Widget.h"
#include "UObject/GCObjectInfo.h"
#include "UObject/Package.h"
#include "UObject/ReferenceChainSearch.h"
#include "UObject/UnrealType.h"

namespace
{
	// FReferenceChainSearch가 제공하는 edge 종류를 사용자가 복사 가능한 문자열로 변환한다.
	FString GetReferenceTypeLabel(FReferenceChainSearch::EReferenceType Type)
	{
		switch (Type)
		{
		case FReferenceChainSearch::EReferenceType::Property: return TEXT("Property");
		case FReferenceChainSearch::EReferenceType::AddReferencedObjects: return TEXT("AddReferencedObjects");
		case FReferenceChainSearch::EReferenceType::OuterChain: return TEXT("Outer Chain");
		default: return TEXT("Unknown");
		}
	}

	bool IsLowActionabilityReference(const FString& ReferenceName)
	{
		return ReferenceName == TEXT("Outer") || ReferenceName == TEXT("Slot") || ReferenceName == TEXT("Slots")
			|| ReferenceName == TEXT("Content") || ReferenceName == TEXT("WidgetTree")
			|| ReferenceName == TEXT("GameInstance")
			|| ReferenceName == TEXT("ViewportClient") || ReferenceName == TEXT("Player");
	}

	bool IsStrongObjectProperty(const FObjectPropertyBase* Property)
	{
		return Property
			&& !Property->IsA<FWeakObjectProperty>()
			&& !Property->IsA<FSoftObjectProperty>()
			&& !Property->IsA<FLazyObjectProperty>();
	}

	FString BuildGCViewerStructuralPropertyPath(const FPropertyValueIterator& PropertyIterator)
	{
		// GetPropertyPathDebugString은 Map 값 전체를 직렬화할 수 있어 대형 위젯 배열이 UI를 덮는다.
		// 컨테이너의 실제 값/인덱스는 버리고 구조적 필드명만 "Widgets[].Entries[]" 형태로 남긴다.
		TArray<const FProperty*> PropertyChain;
		PropertyIterator.GetPropertyChain(PropertyChain);

		FString Path;
		FString PreviousName;
		for (int32 ChainIndex = PropertyChain.Num() - 1; ChainIndex >= 0; --ChainIndex)
		{
			const FProperty* Property = PropertyChain[ChainIndex];
			if (!Property)
			{
				continue;
			}

			const FString PropertyName = Property->GetAuthoredName();
			if (PropertyName.IsEmpty() || PropertyName == PreviousName)
			{
				continue;
			}
			if (!Path.IsEmpty())
			{
				Path += TEXT(".");
			}
			Path += PropertyName;
			if (Property->IsA<FArrayProperty>() || Property->IsA<FSetProperty>() || Property->IsA<FMapProperty>())
			{
				Path += TEXT("[]");
			}
			PreviousName = PropertyName;
		}
		return Path;
	}
}

FGCViewerReferenceSearchResult FGCViewerReferenceService::Search(UObject* TargetObject, int32 MaxDisplayedChains, bool bPopulateDerivedData) const
{
	FGCViewerReferenceSearchResult Result;
	if (!IsValid(TargetObject))
	{
		Result.ErrorMessage = TEXT("Target object is no longer valid.");
		return Result;
	}
	if (!IsInGameThread())
	{
		Result.ErrorMessage = TEXT("Reference chain search must run on the Game Thread.");
		return Result;
	}

	Result.TargetKey = FObjectKey(TargetObject);
	Result.TargetObject = TargetObject;
	Result.TargetPath = TargetObject->GetPathName();
	const double TotalStart = FPlatformTime::Seconds();
	const double SearchStart = FPlatformTime::Seconds();
	// UObject 그래프 접근은 Game Thread에서만 수행하며 엔진의 최단 경로 정책을 그대로 사용한다.
	FReferenceChainSearch Search(TargetObject, EReferenceChainSearchMode::Shortest);
	Result.SearchDurationSeconds = FPlatformTime::Seconds() - SearchStart;

	const TArray<FReferenceChainSearch::FReferenceChain*>& EngineChains = Search.GetReferenceChains();
	Result.TotalChainsFound = EngineChains.Num();
	const double ConversionStart = FPlatformTime::Seconds();

	for (const FReferenceChainSearch::FReferenceChain* EngineChain : EngineChains)
	{
		if (!EngineChain || EngineChain->Num() == 0)
		{
			continue;
		}

		FGCViewerReferenceChain Chain;
		Chain.PathLength = EngineChain->Num();
		Chain.Nodes.Reserve(EngineChain->Num());
		// 엔진 결과는 Target -> Root 순서이므로 UI 자료형에는 Root -> Target 순서로 복사한다.
		for (int32 SourceIndex = EngineChain->Num() - 1; SourceIndex >= 0; --SourceIndex)
		{
			FReferenceChainSearch::FGraphNode* GraphNode = EngineChain->GetNode(SourceIndex);
			if (!GraphNode || !GraphNode->ObjectInfo)
			{
				continue;
			}

			FGCObjectInfo* ObjectInfo = GraphNode->ObjectInfo;
			UObject* Object = ObjectInfo->TryResolveObject();
			FGCViewerReferenceNode Node;
			Node.ObjectName = Object ? Object->GetName() : ObjectInfo->GetPathName();
			Node.ObjectPath = ObjectInfo->GetPathName();
			Node.ClassName = ObjectInfo->GetClassName();
			Node.ClassPath = Node.ClassName;
			Node.bIsRoot = SourceIndex == EngineChain->Num() - 1;
			Node.bIsTarget = SourceIndex == 0;
			Node.bIsRooted = ObjectInfo->IsRooted();
			Node.bIsNative = ObjectInfo->IsNative();
			if (Object)
			{
				Node.ObjectKey = FObjectKey(Object);
				Node.Object = Object;
				Node.ClassPath = Object->GetClass()->GetPathName();
				PopulateLiveObjectInfo(Node, Object);
			}
			if (Node.bIsRoot)
			{
				ClassifyRoot(Node, *ObjectInfo);
			}

			if (!Node.bIsTarget)
			{
				const FReferenceChainSearch::FNodeReferenceInfo* ReferenceInfo = EngineChain->GetReferenceInfo(SourceIndex);
				if (ReferenceInfo)
				{
					Node.ReferenceInfo = GetReferenceTypeLabel(ReferenceInfo->Type);
					if (!ReferenceInfo->ReferencerName.IsNone())
					{
						Node.ReferencePropertyName = ReferenceInfo->ReferencerName.ToString();
					}
				}
			}
			Chain.Nodes.Add(MoveTemp(Node));
		}

		if (Chain.Nodes.Num() > 0)
		{
			Chain.RootLabel = GetRootTypeLabel(Chain.Nodes[0].RootType, Chain.Nodes[0].bRootTypeInferred);
			Result.Chains.Add(MoveTemp(Chain));
		}
	}

	Result.Chains.Sort([](const FGCViewerReferenceChain& A, const FGCViewerReferenceChain& B)
	{
		if (A.PathLength != B.PathLength)
		{
			return A.PathLength < B.PathLength;
		}
		return A.RootLabel < B.RootLabel;
	});

	Result.TotalChainsFound = Result.Chains.Num();
	// 발견 수는 보존하되 비용과 화면 노이즈를 제한하기 위해 표시 경로만 자른다.
	const int32 DisplayLimit = FMath::Max(1, MaxDisplayedChains);
	if (Result.Chains.Num() > DisplayLimit)
	{
		Result.Chains.SetNum(DisplayLimit);
		Result.bTruncated = true;
	}
	for (int32 ChainIndex = 0; ChainIndex < Result.Chains.Num(); ++ChainIndex)
	{
		Result.Chains[ChainIndex].ChainIndex = ChainIndex;
	}
	if (bPopulateDerivedData)
	{
		TMap<FString, TArray<FString>> StrongReferenceCache;
		for (FGCViewerReferenceChain& Chain : Result.Chains)
		{
			PopulateDerivedChainData(Chain, StrongReferenceCache);
		}
	}

	Result.DisplayedChainCount = Result.Chains.Num();
	Result.ConversionDurationSeconds = FPlatformTime::Seconds() - ConversionStart;
	Result.TotalDurationSeconds = FPlatformTime::Seconds() - TotalStart;
	Result.bSucceeded = true;
	if (Result.Chains.Num() == 0)
	{
		Result.LimitationMessage = TEXT("현재 UObject 그래프에서 GC 시작점 경로를 찾지 못했습니다. 필요하면 '참조 로그'를 보조 수단으로 사용하세요.");
	}
	else
	{
		Result.LimitationMessage = TEXT("'(inferred)'는 객체 타입 기반의 진단 분류이며 엔진이 보장하는 공식 GC Root category는 아닙니다.");
	}
	return Result;
}

FGCViewerPerTargetReferenceResult FGCViewerReferenceService::AnalyzeBatchTarget(
	const FGCViewerBatchReferenceTarget& Target, int32 MaxChainsPerTarget) const
{
	FGCViewerPerTargetReferenceResult Result;
	Result.Target = Target;
	UObject* TargetObject = Target.Object.Get();
	if (!IsValid(TargetObject))
	{
		Result.Status = EGCViewerBatchTargetStatus::SkippedInvalid;
		Result.ErrorMessage = TEXT("Target object became invalid before analysis.");
		return Result;
	}

	const int32 ChainLimit = FMath::Max(1, MaxChainsPerTarget);
	Result.Status = EGCViewerBatchTargetStatus::Running;
	Result.SearchResult = Search(TargetObject, FMath::Max(ChainLimit, 64), false);
	Result.SearchDurationSeconds = Result.SearchResult.TotalDurationSeconds;
	if (!Result.SearchResult.bSucceeded)
	{
		Result.Status = EGCViewerBatchTargetStatus::Failed;
		Result.ErrorMessage = Result.SearchResult.ErrorMessage;
		return Result;
	}

	TArray<FGCViewerReferenceChain> PreferredChains;
	TArray<FGCViewerReferenceChain> SlateSelfChains;
	TArray<FGCViewerReferenceChain> DuplicateRetainerChains;
	TArray<FGCViewerReferenceChain> DuplicateSlateSelfChains;
	TSet<FGCViewerRetainerGroupKey> SeenRetainers;
	// 먼저 서로 다른 직접 보유 원인을 채우고, Slate self wrapper와 중복 원인은 뒤로 보낸다.
	// MaxChains가 작아도 실질적으로 다른 해제 후보가 최대한 보존되게 하는 우선순위다.
	for (FGCViewerReferenceChain& Chain : Result.SearchResult.Chains)
	{
		FGCViewerRetainerGroupKey Key;
		bool bSlateSelfReference = false;
		if (Chain.Nodes.Num() == 1 && Chain.Nodes[0].bIsRoot && Chain.Nodes[0].bIsTarget)
		{
			Key.RetainerClassPath = TEXT("RootSet");
			Key.ReferenceSignature = TEXT("RootSet");
		}
		else if (Chain.Nodes.Num() >= 2)
		{
			const FGCViewerReferenceNode& Retainer = Chain.Nodes[Chain.Nodes.Num() - 2];
			Key.RetainerClassPath = Retainer.ClassPath.IsEmpty() ? Retainer.ClassName : Retainer.ClassPath;
			Key.ReferenceSignature = NormalizeRetainerSignature(Retainer, Target.ObjectName);
			bSlateSelfReference = Key.ReferenceSignature == TEXT("Slate Wrapper (Self)");
		}

		if (!SeenRetainers.Contains(Key))
		{
			SeenRetainers.Add(Key);
			(bSlateSelfReference ? SlateSelfChains : PreferredChains).Add(MoveTemp(Chain));
		}
		else
		{
			(bSlateSelfReference ? DuplicateSlateSelfChains : DuplicateRetainerChains).Add(MoveTemp(Chain));
		}
	}
	for (FGCViewerReferenceChain& Chain : SlateSelfChains)
	{
		PreferredChains.Add(MoveTemp(Chain));
	}
	for (FGCViewerReferenceChain& Chain : DuplicateRetainerChains)
	{
		PreferredChains.Add(MoveTemp(Chain));
	}
	for (FGCViewerReferenceChain& Chain : DuplicateSlateSelfChains)
	{
		PreferredChains.Add(MoveTemp(Chain));
	}

	Result.SearchResult.Chains = MoveTemp(PreferredChains);
	if (Result.SearchResult.Chains.Num() > ChainLimit)
	{
		Result.SearchResult.Chains.SetNum(ChainLimit);
		Result.SearchResult.bTruncated = true;
	}
	for (int32 ChainIndex = 0; ChainIndex < Result.SearchResult.Chains.Num(); ++ChainIndex)
	{
		Result.SearchResult.Chains[ChainIndex].ChainIndex = ChainIndex;
	}
	TMap<FString, TArray<FString>> StrongReferenceCache;
	for (FGCViewerReferenceChain& Chain : Result.SearchResult.Chains)
	{
		PopulateDerivedChainData(Chain, StrongReferenceCache);
	}
	Result.SearchResult.DisplayedChainCount = Result.SearchResult.Chains.Num();
	ExtractRetainerMemberships(Result, Result.Memberships);

	TSet<FGCViewerRetainerGroupKey> DistinctGroups;
	for (const FGCViewerRetainerMembership& Membership : Result.Memberships)
	{
		DistinctGroups.Add(Membership.GroupKey);
		if (Membership.bPrimaryChain)
		{
			Result.PrimaryRetainer = Membership.GroupKey.RetainerClassPath + TEXT(" :: ") + Membership.GroupKey.ReferenceSignature;
		}
	}
	Result.DistinctRetainerCount = DistinctGroups.Num();
	Result.Status = Result.SearchResult.Chains.IsEmpty()
		? EGCViewerBatchTargetStatus::NoRootPath
		: EGCViewerBatchTargetStatus::Analyzed;
	return Result;
}

void FGCViewerReferenceService::ExtractRetainerMemberships(const FGCViewerPerTargetReferenceResult& TargetResult,
	TArray<FGCViewerRetainerMembership>& OutMemberships) const
{
	// Root -> Target 경로에서 마지막 직전 노드를 Direct Retainer로 정의한다.
	OutMemberships.Reset();
	for (const FGCViewerReferenceChain& Chain : TargetResult.SearchResult.Chains)
	{
		if (Chain.Nodes.IsEmpty())
		{
			continue;
		}

		const FGCViewerReferenceNode& Root = Chain.Nodes[0];
		FGCViewerRetainerMembership Membership;
		Membership.TargetKey = TargetResult.Target.Key;
		Membership.TargetName = TargetResult.Target.ObjectName;
		Membership.TargetPath = TargetResult.Target.ObjectPath;
		Membership.TargetClassName = TargetResult.Target.ClassName;
		Membership.RootObjectName = Root.ObjectName;
		Membership.RootObjectPath = Root.ObjectPath;
		Membership.RootClassName = Root.ClassName;
		Membership.RootType = GetRootTypeLabel(Root.RootType, Root.bRootTypeInferred);
		Membership.ChainIndex = Chain.ChainIndex;
		Membership.ChainLength = Chain.PathLength;
		Membership.bPrimaryChain = Chain.ChainIndex == 0;

		if (Chain.Nodes.Num() == 1 && Root.bIsTarget)
		{
			Membership.GroupKey.RetainerClassPath = TEXT("RootSet");
			Membership.GroupKey.ReferenceSignature = TEXT("RootSet");
			Membership.RetainerKey = Root.ObjectKey;
			Membership.RetainerObjectName = Root.ObjectName;
			Membership.RetainerObjectPath = Root.ObjectPath;
			Membership.RetainerClassName = Root.ClassName;
			Membership.RetainerClassPath = Root.ClassPath;
			Membership.NormalizedReferenceSignature = TEXT("RootSet");
		}
		else if (Chain.Nodes.Num() >= 2)
		{
			const FGCViewerReferenceNode& Retainer = Chain.Nodes[Chain.Nodes.Num() - 2];
			Membership.RetainerKey = Retainer.ObjectKey;
			Membership.RetainerObjectName = Retainer.ObjectName;
			Membership.RetainerObjectPath = Retainer.ObjectPath;
			Membership.RetainerClassName = Retainer.ClassName;
			Membership.RetainerClassPath = Retainer.ClassPath.IsEmpty() ? Retainer.ClassName : Retainer.ClassPath;
			Membership.ReferencePropertyName = Retainer.ReferencePropertyName;
			Membership.ReferenceInfo = Retainer.ReferenceInfo;
			Membership.NormalizedReferenceSignature = NormalizeRetainerSignature(
				Retainer, TargetResult.Target.ObjectName);
			Membership.GroupKey.RetainerClassPath = Membership.RetainerClassPath;
			Membership.GroupKey.ReferenceSignature = Membership.NormalizedReferenceSignature;
		}
		OutMemberships.Add(MoveTemp(Membership));
	}
}

FString FGCViewerReferenceService::NormalizeReferenceSignature(
	const FString& ReferencePropertyName, const FString& ReferenceInfo) const
{
	// 확실한 숫자 인덱스만 []로 치환한다. Map key나 필드명은 임의로 제거하지 않는다.
	FString Signature = !ReferencePropertyName.IsEmpty()
		? ReferencePropertyName
		: (!ReferenceInfo.IsEmpty() ? ReferenceInfo : TEXT("<Unknown Reference>"));
	FString Normalized;
	Normalized.Reserve(Signature.Len());
	for (int32 Index = 0; Index < Signature.Len(); ++Index)
	{
		if (Signature[Index] == TEXT('['))
		{
			int32 CloseIndex = Index + 1;
			while (CloseIndex < Signature.Len() && FChar::IsDigit(Signature[CloseIndex]))
			{
				++CloseIndex;
			}
			if (CloseIndex > Index + 1 && CloseIndex < Signature.Len() && Signature[CloseIndex] == TEXT(']'))
			{
				Normalized += TEXT("[]");
				Index = CloseIndex;
				continue;
			}
		}
		Normalized.AppendChar(Signature[Index]);
	}
	return Normalized;
}

FString FGCViewerReferenceService::NormalizeRetainerSignature(
	const FGCViewerReferenceNode& Retainer, const FString& TargetObjectName) const
{
	const FString Signature = NormalizeReferenceSignature(Retainer.ReferencePropertyName, Retainer.ReferenceInfo);
	const bool bIsGCObjectReferencer = Retainer.ClassName == TEXT("GCObjectReferencer")
		|| Retainer.ClassPath.EndsWith(TEXT(".GCObjectReferencer"));
	const bool bIsExactSelfWrapper = !TargetObjectName.IsEmpty()
		&& Retainer.ReferenceInfo == TEXT("AddReferencedObjects")
		&& Retainer.ReferencePropertyName == FString::Printf(TEXT("SObjectWidget(%s)"), *TargetObjectName);
	// SObjectWidget이 자기 UObject를 보유하는 경로는 게임 코드의 해제 필드와 구분해 낮은 우선순위로 표시한다.
	return bIsGCObjectReferencer && bIsExactSelfWrapper ? TEXT("Slate Wrapper (Self)") : Signature;
}

TArray<FString> FGCViewerReferenceService::FindStrongReferencePropertyPaths(
	UObject* Referencer, UObject* ReferencedObject) const
{
	TArray<FString> Paths;
	if (!IsValid(Referencer) || !IsValid(ReferencedObject))
	{
		return Paths;
	}

	// Weak/Soft/Lazy는 GC 생존 원인이 아니므로 reflected 강참조 Object Property만 복구한다.
	for (TPropertyValueIterator<FObjectPropertyBase> PropertyIt(Referencer->GetClass(), Referencer,
		EPropertyValueIteratorFlags::FullRecursion, EFieldIteratorFlags::ExcludeDeprecated); PropertyIt; ++PropertyIt)
	{
		const FObjectPropertyBase* ObjectProperty = PropertyIt.Key();
		if (IsStrongObjectProperty(ObjectProperty)
			&& ObjectProperty->GetObjectPropertyValue(PropertyIt.Value()) == ReferencedObject)
		{
			Paths.AddUnique(BuildGCViewerStructuralPropertyPath(PropertyIt));
		}
	}
	for (TPropertyValueIterator<FInterfaceProperty> PropertyIt(Referencer->GetClass(), Referencer,
		EPropertyValueIteratorFlags::FullRecursion, EFieldIteratorFlags::ExcludeDeprecated); PropertyIt; ++PropertyIt)
	{
		const FInterfaceProperty* InterfaceProperty = PropertyIt.Key();
		if (InterfaceProperty && InterfaceProperty->GetPropertyValue(PropertyIt.Value()).GetObject() == ReferencedObject)
		{
			Paths.AddUnique(BuildGCViewerStructuralPropertyPath(PropertyIt));
		}
	}
	Paths.Sort();
	return Paths;
}

FGCViewerActionableBoundary FGCViewerReferenceService::FindActionableBoundary(
	const FGCViewerReferenceChain& Chain) const
{
	auto MakeBoundary = [&Chain](int32 HolderIndex)
	{
		FGCViewerActionableBoundary Boundary;
		if (!Chain.Nodes.IsValidIndex(HolderIndex) || !Chain.Nodes.IsValidIndex(HolderIndex + 1))
		{
			return Boundary;
		}
		const FGCViewerReferenceNode& Holder = Chain.Nodes[HolderIndex];
		const FGCViewerReferenceNode& Retained = Chain.Nodes[HolderIndex + 1];
		Boundary.HolderNodeIndex = HolderIndex;
		Boundary.RetainedNodeIndex = HolderIndex + 1;
		Boundary.HolderObjectName = Holder.ObjectName;
		Boundary.HolderClassName = Holder.ClassName;
		Boundary.HolderBlueprintAssetPath = Holder.BlueprintAssetPath;
		Boundary.HolderClassOrigin = Holder.ClassOrigin;
		Boundary.RetainedObjectName = Retained.ObjectName;
		Boundary.RetainedClassName = Retained.ClassName;
		Boundary.StrongReferencePropertyPaths = Holder.StrongReferencePropertyPaths;
		Boundary.RepresentativeReference = Holder.ReferencePropertyName;
		Boundary.bWidgetToWidgetBoundary = Holder.bIsWidget && Retained.bIsWidget;
		return Boundary;
	};

	// 1) 프로젝트 Widget -> Widget 경계, 2) 일반 컨테이너 필드, 3) 첫 프로젝트 객체 순으로 제안한다.
	// 이 값은 진단 편의를 위한 추천 지점이며 엔진의 공식 GC Root 판정 자체를 바꾸지 않는다.
	for (int32 NodeIndex = 0; NodeIndex + 1 < Chain.Nodes.Num(); ++NodeIndex)
	{
		const FGCViewerReferenceNode& Holder = Chain.Nodes[NodeIndex];
		const FGCViewerReferenceNode& Retained = Chain.Nodes[NodeIndex + 1];
		if (IsProjectClassOrigin(Holder.ClassOrigin) && IsProjectClassOrigin(Retained.ClassOrigin)
			&& Holder.bIsWidget && Retained.bIsWidget)
		{
			return MakeBoundary(NodeIndex);
		}
	}
	for (int32 NodeIndex = 0; NodeIndex + 1 < Chain.Nodes.Num(); ++NodeIndex)
	{
		const FGCViewerReferenceNode& Holder = Chain.Nodes[NodeIndex];
		const FGCViewerReferenceNode& Retained = Chain.Nodes[NodeIndex + 1];
		if (IsProjectClassOrigin(Holder.ClassOrigin) && IsProjectClassOrigin(Retained.ClassOrigin)
			&& !IsLowActionabilityReference(Holder.ReferencePropertyName))
		{
			return MakeBoundary(NodeIndex);
		}
	}
	for (int32 NodeIndex = 0; NodeIndex + 1 < Chain.Nodes.Num(); ++NodeIndex)
	{
		if (IsProjectClassOrigin(Chain.Nodes[NodeIndex].ClassOrigin))
		{
			return MakeBoundary(NodeIndex);
		}
	}
	return FGCViewerActionableBoundary();
}

FString FGCViewerReferenceService::GetBatchStatusLabel(EGCViewerBatchTargetStatus Status)
{
	switch (Status)
	{
	case EGCViewerBatchTargetStatus::Pending: return TEXT("Pending");
	case EGCViewerBatchTargetStatus::Running: return TEXT("Running");
	case EGCViewerBatchTargetStatus::Analyzed: return TEXT("Analyzed");
	case EGCViewerBatchTargetStatus::NoRootPath: return TEXT("No Root Path");
	case EGCViewerBatchTargetStatus::SkippedInvalid: return TEXT("Invalid");
	case EGCViewerBatchTargetStatus::Failed: return TEXT("Failed");
	case EGCViewerBatchTargetStatus::Canceled: return TEXT("Canceled");
	case EGCViewerBatchTargetStatus::Stale: return TEXT("Stale");
	default: return TEXT("Unknown");
	}
}

void FGCViewerReferenceService::PopulateLiveObjectInfo(FGCViewerReferenceNode& Node, UObject* Object) const
{
	Node.bIsTransient = Object->HasAnyFlags(RF_Transient);
	Node.bIsWidget = Object->IsA<UWidget>();
	PopulateClassOrigin(Node, Object);
	UWorld* World = Cast<UWorld>(Object);
	if (!World)
	{
		World = Object->GetWorld();
	}
	if (World)
	{
		Node.WorldName = World->GetName();
		Node.WorldType = World->WorldType;
		Node.PIEInstanceId = World->GetPackage() ? World->GetPackage()->GetPIEInstanceID() : INDEX_NONE;
	}
}

void FGCViewerReferenceService::PopulateClassOrigin(FGCViewerReferenceNode& Node, UObject* Object) const
{
	UClass* ObjectClass = IsValid(Object) ? Object->GetClass() : nullptr;
	if (!ObjectClass)
	{
		return;
	}

	// BP 생성 클래스는 에셋 패키지 경로로, Native 클래스는 모듈 DLL 위치로 출처를 판정한다.
	if (UBlueprint* Blueprint = Cast<UBlueprint>(ObjectClass->ClassGeneratedBy))
	{
		Node.BlueprintAssetPath = Blueprint->GetPathName();
		const FString BlueprintPackage = Blueprint->GetOutermost()->GetName();
		Node.ClassOrigin = BlueprintPackage.StartsWith(TEXT("/Game/"))
			? EGCViewerClassOrigin::ProjectBlueprint
			: (BlueprintPackage.StartsWith(TEXT("/Engine/")) ? EGCViewerClassOrigin::Engine : EGCViewerClassOrigin::Plugin);
		UClass* NativeParent = ObjectClass->GetSuperClass();
		while (NativeParent && NativeParent->ClassGeneratedBy)
		{
			NativeParent = NativeParent->GetSuperClass();
		}
		Node.NativeParentClassName = NativeParent ? NativeParent->GetName() : FString();
		return;
	}

	FString ScriptPackage = ObjectClass->GetOutermost()->GetName();
	FString ModuleName;
	if (!ScriptPackage.RemoveFromStart(TEXT("/Script/")))
	{
		Node.ClassOrigin = ScriptPackage.StartsWith(TEXT("/Engine/")) ? EGCViewerClassOrigin::Engine : EGCViewerClassOrigin::Unknown;
		return;
	}
	if (ModuleName.IsEmpty())
	{
		ModuleName = ScriptPackage;
	}
	Node.ClassOrigin = ClassifyNativeModuleOrigin(ModuleName);
	return;
}

EGCViewerClassOrigin FGCViewerReferenceService::ClassifyNativeModuleOrigin(const FString& ModuleName)
{
	if (ModuleName.IsEmpty())
	{
		return EGCViewerClassOrigin::Unknown;
	}
	if (ModuleName == FApp::GetProjectName())
	{
		return EGCViewerClassOrigin::ProjectNative;
	}

	FModuleStatus ModuleStatus;
	// GetModuleFilename은 미등록 모듈에서 check될 수 있으므로 실패 가능한 QueryModule만 사용한다.
	if (!FModuleManager::Get().QueryModule(FName(*ModuleName), ModuleStatus))
	{
		return EGCViewerClassOrigin::Unknown;
	}

	FString ModuleFilename = ModuleStatus.FilePath;
	FPaths::NormalizeFilename(ModuleFilename);
	FString ProjectDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FString EngineDirectory = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
	FPaths::NormalizeDirectoryName(ProjectDirectory);
	FPaths::NormalizeDirectoryName(EngineDirectory);
	if (!ModuleFilename.IsEmpty() && ModuleFilename.StartsWith(ProjectDirectory))
	{
		return ModuleFilename.Contains(TEXT("/Plugins/"))
			? EGCViewerClassOrigin::Plugin : EGCViewerClassOrigin::ProjectNative;
	}
	if (!ModuleFilename.IsEmpty() && ModuleFilename.StartsWith(EngineDirectory))
	{
		return ModuleFilename.Contains(TEXT("/Plugins/"))
			? EGCViewerClassOrigin::Plugin : EGCViewerClassOrigin::Engine;
	}
	return EGCViewerClassOrigin::Unknown;
}

void FGCViewerReferenceService::PopulateDerivedChainData(FGCViewerReferenceChain& Chain,
	TMap<FString, TArray<FString>>& StrongReferenceCache) const
{
	// 같은 Holder -> Retained 쌍의 reflected 탐색은 여러 Root Chain에서 재사용한다.
	for (int32 NodeIndex = 0; NodeIndex + 1 < Chain.Nodes.Num(); ++NodeIndex)
	{
		FGCViewerReferenceNode& Holder = Chain.Nodes[NodeIndex];
		const FGCViewerReferenceNode& Retained = Chain.Nodes[NodeIndex + 1];
		if (!IsProjectClassOrigin(Holder.ClassOrigin))
		{
			continue;
		}
		UObject* HolderObject = Holder.Object.Get();
		UObject* RetainedObject = Retained.Object.Get();
		if (!IsValid(HolderObject) || !IsValid(RetainedObject))
		{
			continue;
		}
		const FString CacheKey = Holder.ObjectPath + TEXT("\n") + Retained.ObjectPath;
		if (const TArray<FString>* CachedPaths = StrongReferenceCache.Find(CacheKey))
		{
			Holder.StrongReferencePropertyPaths = *CachedPaths;
		}
		else
		{
			Holder.StrongReferencePropertyPaths = FindStrongReferencePropertyPaths(HolderObject, RetainedObject);
			StrongReferenceCache.Add(CacheKey, Holder.StrongReferencePropertyPaths);
		}
	}
	Chain.ActionableBoundary = FindActionableBoundary(Chain);
}

FString FGCViewerReferenceService::GetClassOriginLabel(EGCViewerClassOrigin Origin)
{
	switch (Origin)
	{
	case EGCViewerClassOrigin::Engine: return TEXT("Engine");
	case EGCViewerClassOrigin::ProjectNative: return TEXT("Project C++");
	case EGCViewerClassOrigin::ProjectBlueprint: return TEXT("Project BP");
	case EGCViewerClassOrigin::Plugin: return TEXT("Plugin");
	default: return TEXT("Unknown");
	}
}

bool FGCViewerReferenceService::IsProjectClassOrigin(EGCViewerClassOrigin Origin)
{
	return Origin == EGCViewerClassOrigin::ProjectNative || Origin == EGCViewerClassOrigin::ProjectBlueprint;
}

void FGCViewerReferenceService::ClassifyRoot(FGCViewerReferenceNode& Node, const FGCObjectInfo& ObjectInfo) const
{
	if (ObjectInfo.IsRooted())
	{
		Node.RootType = EGCViewerReferenceRootType::RootSet;
		return;
	}
	if (ObjectInfo.IsNative())
	{
		Node.RootType = EGCViewerReferenceRootType::Native;
		return;
	}

	UObject* Object = Node.Object.Get();
	Node.bRootTypeInferred = true;
	if (Object && Object->IsA<UEditorEngine>()) Node.RootType = EGCViewerReferenceRootType::Editor;
	else if (Object && Object->IsA<UEngine>()) Node.RootType = EGCViewerReferenceRootType::Engine;
	else if (Object && Object->IsA<UGameInstance>()) Node.RootType = EGCViewerReferenceRootType::GameInstance;
	else if (Object && Object->IsA<UWorld>()) Node.RootType = EGCViewerReferenceRootType::World;
	else if (Object && Object->IsA<ULevel>()) Node.RootType = EGCViewerReferenceRootType::Level;
	else if (Object && (Object->IsA<ULocalPlayer>() || Object->IsA<APlayerController>())) Node.RootType = EGCViewerReferenceRootType::Player;
	else if (Object && Object->IsA<USubsystem>()) Node.RootType = EGCViewerReferenceRootType::Subsystem;
	else Node.RootType = EGCViewerReferenceRootType::Unknown;
}

FString FGCViewerReferenceService::BuildChainText(const FGCViewerReferenceSearchResult& Result, int32 ChainIndex) const
{
	FString Text = FString::Printf(TEXT("Target: %s\nSearch: %.3f ms (graph %.3f ms, conversion %.3f ms)\nPaths: %d found, %d displayed%s\n"),
		*Result.TargetPath, Result.TotalDurationSeconds * 1000.0, Result.SearchDurationSeconds * 1000.0,
		Result.ConversionDurationSeconds * 1000.0, Result.TotalChainsFound, Result.DisplayedChainCount,
		Result.bTruncated ? TEXT(" (truncated)") : TEXT(""));

	for (const FGCViewerReferenceChain& Chain : Result.Chains)
	{
		if (ChainIndex != INDEX_NONE && Chain.ChainIndex != ChainIndex)
		{
			continue;
		}
		Text += FString::Printf(TEXT("\n[Chain %d] %s, Length %d\n"), Chain.ChainIndex + 1, *Chain.RootLabel, Chain.PathLength);
		if (Chain.ActionableBoundary.IsValid())
		{
			const FString BoundaryReference = Chain.ActionableBoundary.StrongReferencePropertyPaths.IsEmpty()
				? (Chain.ActionableBoundary.RepresentativeReference.IsEmpty() ? TEXT("Unknown") : Chain.ActionableBoundary.RepresentativeReference)
				: FString::Join(Chain.ActionableBoundary.StrongReferencePropertyPaths, TEXT(", "));
			Text += FString::Printf(TEXT("Project boundary: %s [%s, %s] --[%s]--> %s [%s]\n"),
				*Chain.ActionableBoundary.HolderObjectName, *Chain.ActionableBoundary.HolderClassName,
				*GetClassOriginLabel(Chain.ActionableBoundary.HolderClassOrigin), *BoundaryReference,
				*Chain.ActionableBoundary.RetainedObjectName, *Chain.ActionableBoundary.RetainedClassName);
		}
		for (int32 NodeIndex = 0; NodeIndex < Chain.Nodes.Num(); ++NodeIndex)
		{
			const FGCViewerReferenceNode& Node = Chain.Nodes[NodeIndex];
			Text += FString::Printf(TEXT("%s%s [%s] [%s]%s%s\n"), *FString::ChrN(NodeIndex * 2, TEXT(' ')), *Node.ObjectName, *Node.ClassName,
				*GetClassOriginLabel(Node.ClassOrigin),
				Node.bIsRoot ? TEXT(" [Root]") : TEXT(""), Node.bIsTarget ? TEXT(" [Target]") : TEXT(""));
			if (!Node.ReferencePropertyName.IsEmpty() || !Node.ReferenceInfo.IsEmpty())
			{
				Text += FString::Printf(TEXT("%sReference: %s%s%s\n"), *FString::ChrN(NodeIndex * 2 + 2, TEXT(' ')),
					Node.ReferencePropertyName.IsEmpty() ? TEXT("Unknown") : *Node.ReferencePropertyName,
					Node.ReferenceInfo.IsEmpty() ? TEXT("") : TEXT(" ("), Node.ReferenceInfo.IsEmpty() ? TEXT("") : *FString(Node.ReferenceInfo + TEXT(")")));
			}
			if (!Node.StrongReferencePropertyPaths.IsEmpty())
			{
				Text += FString::Printf(TEXT("%sExact reflected strong fields: %s\n"),
					*FString::ChrN(NodeIndex * 2 + 2, TEXT(' ')), *FString::Join(Node.StrongReferencePropertyPaths, TEXT(", ")));
			}
			if (!Node.BlueprintAssetPath.IsEmpty())
			{
				Text += FString::Printf(TEXT("%sBlueprint: %s\n"), *FString::ChrN(NodeIndex * 2 + 2, TEXT(' ')), *Node.BlueprintAssetPath);
			}
			Text += FString::Printf(TEXT("%sWorld: %s, PIE: %s, Rooted: %s, Transient: %s\n"), *FString::ChrN(NodeIndex * 2 + 2, TEXT(' ')),
				Node.WorldName.IsEmpty() ? TEXT("No World") : *FString::Printf(TEXT("%s (%s)"), *Node.WorldName, *GetWorldTypeLabel(Node.WorldType)),
				Node.PIEInstanceId == INDEX_NONE ? TEXT("None") : *FString::FromInt(Node.PIEInstanceId),
				Node.bIsRooted ? TEXT("Yes") : TEXT("No"), Node.bIsTransient ? TEXT("Yes") : TEXT("No"));
		}
	}
	return Text;
}

FString FGCViewerReferenceService::GetRootTypeLabel(EGCViewerReferenceRootType RootType, bool bInferred)
{
	FString Label;
	switch (RootType)
	{
	case EGCViewerReferenceRootType::RootSet: Label = TEXT("RootSet"); break;
	case EGCViewerReferenceRootType::Native: Label = TEXT("Native"); break;
	case EGCViewerReferenceRootType::Engine: Label = TEXT("Engine"); break;
	case EGCViewerReferenceRootType::Editor: Label = TEXT("Editor"); break;
	case EGCViewerReferenceRootType::GameInstance: Label = TEXT("GameInstance"); break;
	case EGCViewerReferenceRootType::World: Label = TEXT("World"); break;
	case EGCViewerReferenceRootType::Level: Label = TEXT("Level"); break;
	case EGCViewerReferenceRootType::Player: Label = TEXT("Player"); break;
	case EGCViewerReferenceRootType::Subsystem: Label = TEXT("Subsystem"); break;
	default: Label = TEXT("Unknown"); break;
	}
	return bInferred ? Label + TEXT(" (inferred)") : Label;
}

FString FGCViewerReferenceService::GetWorldTypeLabel(EWorldType::Type WorldType)
{
	switch (WorldType)
	{
	case EWorldType::Game: return TEXT("Game");
	case EWorldType::Editor: return TEXT("Editor");
	case EWorldType::PIE: return TEXT("PIE");
	case EWorldType::EditorPreview: return TEXT("EditorPreview");
	case EWorldType::GamePreview: return TEXT("GamePreview");
	case EWorldType::GameRPC: return TEXT("GameRPC");
	case EWorldType::Inactive: return TEXT("Inactive");
	default: return TEXT("None");
	}
}
