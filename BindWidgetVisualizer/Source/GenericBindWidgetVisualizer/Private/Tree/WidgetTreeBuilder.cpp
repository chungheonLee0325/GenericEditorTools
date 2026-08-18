// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tree/WidgetTreeBuilder.h"
#include "WidgetBlueprint.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Components/PanelWidget.h"
#include "Components/NamedSlotInterface.h"
#include "Components/ListView.h"
#include "Animation/WidgetAnimation.h"

FWidgetTreeBuilder::FWidgetTreeBuilder()
{
}

TArray<TSharedPtr<FWidgetHierarchyNode>> FWidgetTreeBuilder::BuildTree(UWidgetBlueprint* WidgetBP)
{
	TArray<TSharedPtr<FWidgetHierarchyNode>> RootNodes;

	if (!WidgetBP || !WidgetBP->WidgetTree)
	{
		return RootNodes;
	}

	// BindWidget 속성 수집
	CollectBindWidgetProperties(WidgetBP);

	// 루트 위젯에서 트리 빌드
	UWidget* RootWidget = WidgetBP->WidgetTree->RootWidget;
	if (RootWidget)
	{
		BuildTreeRecursive(RootWidget, nullptr, RootNodes);
	}

	return RootNodes;
}

TMap<FName, TSharedPtr<FWidgetHierarchyNode>> FWidgetTreeBuilder::CollectBindWidgetProperties(UWidgetBlueprint* WidgetBP)
{
	BindWidgetMap.Empty();

	if (!WidgetBP)
	{
		return BindWidgetMap;
	}

	UClass* GenClass = WidgetBP->GeneratedClass;
	if (!GenClass)
	{
		return BindWidgetMap;
	}

	// BindWidget 프로퍼티 순회
	for (TFieldIterator<FObjectProperty> It(GenClass); It; ++It)
	{
		FObjectProperty* Prop = *It;

		// UWidget 서브클래스인지 확인
		if (!Prop->PropertyClass->IsChildOf(UWidget::StaticClass()))
		{
			continue;
		}

		bool bIsBindWidget = Prop->HasMetaData(TEXT("BindWidget"));
		bool bIsOptional = Prop->HasMetaData(TEXT("BindWidgetOptional"));

		if (!bIsBindWidget && !bIsOptional)
		{
			continue;
		}

		FName WidgetName = Prop->GetFName();

		auto BindInfo = MakeShared<FWidgetHierarchyNode>();
		BindInfo->WidgetName = WidgetName;
		BindInfo->WidgetClassName = Prop->PropertyClass->GetName();
		BindInfo->bIsBindWidget = bIsBindWidget;
		BindInfo->bIsBindWidgetOptional = bIsOptional;
		BindInfo->bIsBound = false;

		BindWidgetMap.Add(WidgetName, BindInfo);
	}

	return BindWidgetMap;
}

void FWidgetTreeBuilder::BuildTreeRecursive(UWidget* Widget, TSharedPtr<FWidgetHierarchyNode> ParentNode,
											TArray<TSharedPtr<FWidgetHierarchyNode>>& OutRootNodes)
{
	if (!Widget)
	{
		return;
	}

	auto Node = MakeShared<FWidgetHierarchyNode>();
	Node->WidgetName = Widget->GetFName();
	Node->WidgetClass = Widget->GetClass();
	Node->WidgetClassName = Widget->GetClass()->GetName();
	Node->Widget = Widget;
	Node->Parent = ParentNode;

	// BindWidget 상태 체크
	if (TSharedPtr<FWidgetHierarchyNode>* BindInfo = BindWidgetMap.Find(Node->WidgetName))
	{
		Node->bIsBindWidget = (*BindInfo)->bIsBindWidget;
		Node->bIsBindWidgetOptional = (*BindInfo)->bIsBindWidgetOptional;
		Node->bIsBound = true;
		(*BindInfo)->bIsBound = true;
	}

	// Visibility 정보 계산
	ComputeVisibilityInfo(Widget, *Node);

	// 트리에 추가
	if (ParentNode.IsValid())
	{
		ParentNode->Children.Add(Node);
	}
	else
	{
		OutRootNodes.Add(Node);
	}

	// 자식 위젯 처리
	if (UPanelWidget* PanelWidget = Cast<UPanelWidget>(Widget))
	{
		for (int32 i = 0; i < PanelWidget->GetChildrenCount(); ++i)
		{
			if (UWidget* Child = PanelWidget->GetChildAt(i))
			{
				BuildTreeRecursive(Child, Node, OutRootNodes);
			}
		}
	}

	// Named Slot 처리
	if (INamedSlotInterface* NamedSlotHost = Cast<INamedSlotInterface>(Widget))
	{
		TArray<FName> SlotNames;
		NamedSlotHost->GetSlotNames(SlotNames);
		for (const FName& SlotName : SlotNames)
		{
			if (UWidget* SlotContent = NamedSlotHost->GetContentForSlot(SlotName))
			{
				BuildTreeRecursive(SlotContent, Node, OutRootNodes);
			}
		}
	}

	// ListView/TileView Entry Widget Class 처리
	if (UListView* ListView = Cast<UListView>(Widget))
	{
		TSubclassOf<UUserWidget> EntryClass = ListView->GetEntryWidgetClass();
		if (EntryClass)
		{
			Node->bIsEntryWidgetClass = true;
			Node->EntryWidgetClassName = EntryClass->GetName();
		}
	}
}

void FWidgetTreeBuilder::ComputeVisibilityInfo(UWidget* Widget, FWidgetHierarchyNode& Node)
{
	Node.SelfVisibility = Widget->GetVisibility();

	// 자신의 visibility로 초기값 설정
	Node.bIsEffectivelyVisible = (Node.SelfVisibility != ESlateVisibility::Hidden &&
								  Node.SelfVisibility != ESlateVisibility::Collapsed);
	Node.bIsEffectivelyHitTestable = (Node.SelfVisibility == ESlateVisibility::Visible ||
									  Node.SelfVisibility == ESlateVisibility::SelfHitTestInvisible);
	Node.bHiddenByParent = false;
	Node.bHitTestBlockedByParent = false;

	// 부모 체인 순회하여 effective visibility 계산
	UWidget* ParentWidget = Widget->GetParent();
	while (ParentWidget)
	{
		ESlateVisibility ParentVis = ParentWidget->GetVisibility();

		// 부모가 Hidden/Collapsed → 자식 안보임
		if (ParentVis == ESlateVisibility::Hidden || ParentVis == ESlateVisibility::Collapsed)
		{
			Node.bIsEffectivelyVisible = false;
			Node.bIsEffectivelyHitTestable = false;
			Node.bHiddenByParent = true;
			break;
		}

		// 부모가 HitTestInvisible → 자식 터치 불가 (SelfHitTestInvisible은 자식에 영향 안 줌)
		if (ParentVis == ESlateVisibility::HitTestInvisible)
		{
			Node.bIsEffectivelyHitTestable = false;
			Node.bHitTestBlockedByParent = true;
			// 계속 순회 (더 위에 Hidden 부모가 있을 수 있음)
		}

		ParentWidget = ParentWidget->GetParent();
	}
}

TSet<FName> FWidgetTreeBuilder::CollectWidgetNamesInTree(const TArray<TSharedPtr<FWidgetHierarchyNode>>& Nodes)
{
	TSet<FName> WidgetNames;

	TArray<TSharedPtr<FWidgetHierarchyNode>> Stack;
	Stack.Append(Nodes);

	while (Stack.Num() > 0)
	{
		auto Node = Stack.Pop();
		if (Node.IsValid())
		{
			WidgetNames.Add(Node->WidgetName);
			Stack.Append(Node->Children);
		}
	}

	return WidgetNames;
}

UClass* FWidgetTreeBuilder::ResolveNativeWidgetClassFromCppName(const FString& CppTypeName)
{
	FString UnqualifiedTypeName = CppTypeName.TrimStartAndEnd();
	const int32 NamespaceSeparator = UnqualifiedTypeName.Find(
		TEXT("::"),
		ESearchCase::CaseSensitive,
		ESearchDir::FromEnd);
	if (NamespaceSeparator != INDEX_NONE)
	{
		UnqualifiedTypeName.RightChopInline(NamespaceSeparator + 2);
	}
	if (UnqualifiedTypeName.IsEmpty())
	{
		return nullptr;
	}

	TArray<UClass*> Candidates;
	Candidates.Add(UWidget::StaticClass());
	GetDerivedClasses(UWidget::StaticClass(), Candidates, true);

	UClass* ExactMatch = nullptr;
	for (UClass* Candidate : Candidates)
	{
		if (!Candidate
			|| !Candidate->HasAnyClassFlags(CLASS_Native)
			|| !Candidate->IsChildOf(UWidget::StaticClass()))
		{
			continue;
		}

		const FString CandidateCppName = FString(Candidate->GetPrefixCPP()) + Candidate->GetName();
		if (CandidateCppName != UnqualifiedTypeName)
		{
			continue;
		}
		if (ExactMatch && ExactMatch != Candidate)
		{
			return nullptr;
		}
		ExactMatch = Candidate;
	}
	return ExactMatch;
}

TSharedPtr<FWidgetHierarchyNode> FWidgetTreeBuilder::CreateMissingNode(const FString& MissingWidgetName, bool bIsNameLookup)
{
	auto Node = MakeShared<FWidgetHierarchyNode>();
	Node->WidgetName = FName(*MissingWidgetName);
	Node->WidgetClassName = bIsNameLookup ? TEXT("Name Lookup (Missing)") : TEXT("BindWidget (Missing)");
	Node->bMissingInUMG = true;
	Node->bUsedInCpp = bIsNameLookup;
	Node->bIsBound = false;
	return Node;
}

TSharedPtr<FWidgetHierarchyNode> FWidgetTreeBuilder::CreateAnimationNode(UWidgetAnimation* Animation, bool bUsedInCpp)
{
	if (!Animation)
	{
		return nullptr;
	}

	auto Node = MakeShared<FWidgetHierarchyNode>();
	Node->WidgetName = Animation->GetFName();
	Node->WidgetClassName = TEXT("WidgetAnimation");
	Node->bIsAnimation = true;
	Node->bUsedInCppAnimation = bUsedInCpp;
	return Node;
}

TSharedPtr<FWidgetHierarchyNode> FWidgetTreeBuilder::CreateSectionRoot(const FString& SectionName, const FString& Description)
{
	auto Node = MakeShared<FWidgetHierarchyNode>();
	Node->WidgetName = FName(*SectionName);
	Node->WidgetClassName = Description;
	Node->bIsAnimationSeparator = true; // 섹션 루트는 구분선처럼 취급
	return Node;
}

void FWidgetTreeBuilder::RemoveMissingFromChildren(TSharedPtr<FWidgetHierarchyNode> Node, const TSet<FName>& MissingWidgetNames)
{
	if (!Node.IsValid())
	{
		return;
	}

	TArray<TSharedPtr<FWidgetHierarchyNode>> FilteredChildren;
	for (const auto& Child : Node->Children)
	{
		if (!MissingWidgetNames.Contains(Child->WidgetName))
		{
			// 재귀적으로 자식들도 정리
			RemoveMissingFromChildren(Child, MissingWidgetNames);
			FilteredChildren.Add(Child);
		}
	}
	Node->Children = FilteredChildren;
}
