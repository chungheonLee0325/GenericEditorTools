// Copyright Epic Games, Inc. All Rights Reserved.

#include "Export/WidgetExportManager.h"
#include "HAL/PlatformApplicationMisc.h"

FWidgetExportManager::FWidgetExportManager()
{
}

FString FWidgetExportManager::BuildBindWidgetExportLine(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid() || Node->bIsAnimationSeparator)
	{
		return FString();
	}

	FString Meta = TEXT("BindWidget");
	FString ClassName = TEXT("UWidget");

	if (Node->bIsAnimation)
	{
		Meta = TEXT("BindWidgetAnim");
		ClassName = TEXT("UWidgetAnimation");
	}
	else
	{
		if (Node->bIsBindWidgetOptional)
		{
			Meta = TEXT("BindWidgetOptional");
		}

		UClass* WidgetClass = Node->WidgetClass.Get();
		if (WidgetClass)
		{
			UClass* ExportClass = WidgetClass;

			// Blueprint 생성 클래스인 경우 부모 클래스 사용
			if (WidgetClass->ClassGeneratedBy)
			{
				if (UClass* SuperClass = WidgetClass->GetSuperClass())
				{
					ExportClass = SuperClass;
				}
			}

			const FString Prefix = ExportClass->GetPrefixCPP();
			ClassName = FString::Printf(TEXT("%s%s"), *Prefix, *ExportClass->GetName());
		}
		else if (!Node->WidgetClassName.IsEmpty() &&
				 !Node->WidgetClassName.Contains(TEXT(" ")) &&
				 !Node->WidgetClassName.Contains(TEXT("Missing")))
		{
			ClassName = Node->WidgetClassName;
		}
	}

	const FString VarName = Node->WidgetName.ToString();
	const TCHAR* TransientSpec = Node->bIsAnimation ? TEXT("Transient,") : TEXT("");

	return FString::Printf(
		TEXT("UPROPERTY(%s meta=(%s))%sTObjectPtr<%s> %s;"),
		TransientSpec,
		*Meta,
		LINE_TERMINATOR,
		*ClassName,
		*VarName
	);
}

FString FWidgetExportManager::GenerateExportText(
	const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
	TFunction<FString(const TSharedPtr<FWidgetHierarchyNode>&)> GetNodeKey) const
{
	if (SelectedKeys.Num() == 0)
	{
		return FString();
	}

	TArray<FString> Lines;
	Lines.Reserve(SelectedKeys.Num());

	ForEachNode(RootNodes, [&](const TSharedPtr<FWidgetHierarchyNode>& Node)
	{
		const FString Key = GetNodeKey(Node);
		if (!Key.IsEmpty() && SelectedKeys.Contains(Key))
		{
			const FString Line = BuildBindWidgetExportLine(Node);
			if (!Line.IsEmpty())
			{
				Lines.Add(Line);
			}
		}
	});

	return FString::Join(Lines, TEXT("\n\n"));
}

void FWidgetExportManager::CopyToClipboard(const FString& Text) const
{
	if (Text.IsEmpty())
	{
		return;
	}

	FPlatformApplicationMisc::ClipboardCopy(*Text);
}

void FWidgetExportManager::SetNodeSelected(const FString& NodeKey, bool bSelected)
{
	if (NodeKey.IsEmpty())
	{
		return;
	}

	if (bSelected)
	{
		SelectedKeys.Add(NodeKey);
	}
	else
	{
		SelectedKeys.Remove(NodeKey);
	}
}

bool FWidgetExportManager::IsNodeSelected(const FString& NodeKey) const
{
	return SelectedKeys.Contains(NodeKey);
}

void FWidgetExportManager::ClearSelection()
{
	SelectedKeys.Reset();
}

FString FWidgetExportManager::GenerateForwardDeclarations(
	const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
	TFunction<FString(const TSharedPtr<FWidgetHierarchyNode>&)> GetNodeKey) const
{
	if (SelectedKeys.Num() == 0)
	{
		return FString();
	}

	TSet<FString> ClassNames;

	// 선택된 노드들의 클래스 수집
	ForEachNode(RootNodes, [&](const TSharedPtr<FWidgetHierarchyNode>& Node)
	{
		const FString Key = GetNodeKey(Node);
		if (!Key.IsEmpty() && SelectedKeys.Contains(Key))
		{
			if (Node->bIsAnimation)
			{
				ClassNames.Add(TEXT("UWidgetAnimation"));
			}
			else if (UClass* WidgetClass = Node->WidgetClass.Get())
			{
				UClass* ExportClass = WidgetClass;
				if (WidgetClass->ClassGeneratedBy)
				{
					if (UClass* SuperClass = WidgetClass->GetSuperClass())
					{
						ExportClass = SuperClass;
					}
				}
				const FString Prefix = ExportClass->GetPrefixCPP();
				const FString ClassName = FString::Printf(TEXT("%s%s"), *Prefix, *ExportClass->GetName());
				ClassNames.Add(ClassName);
			}
		}
	});

	if (ClassNames.Num() == 0)
	{
		return FString();
	}

	// 정렬하여 일관된 출력
	TArray<FString> SortedClassNames = ClassNames.Array();
	SortedClassNames.Sort();

	TArray<FString> Lines;
	Lines.Reserve(SortedClassNames.Num());
	for (const FString& ClassName : SortedClassNames)
	{
		Lines.Add(FString::Printf(TEXT("class %s;"), *ClassName));
	}

	return FString::Join(Lines, LINE_TERMINATOR);
}

FString FWidgetExportManager::GenerateNullChecks(
	const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
	TFunction<FString(const TSharedPtr<FWidgetHierarchyNode>&)> GetNodeKey,
	const FString& ClassName) const
{
	if (SelectedKeys.Num() == 0)
	{
		return FString();
	}

	TArray<FString> WidgetNames;
	TArray<FString> AnimationNames;

	// 선택된 노드 수집 (Declarations/ForwardDecls와 동일하게 상태 무관)
	ForEachNode(RootNodes, [&](const TSharedPtr<FWidgetHierarchyNode>& Node)
	{
		const FString Key = GetNodeKey(Node);
		if (Key.IsEmpty() || !SelectedKeys.Contains(Key))
		{
			return;
		}

		// Animation 노드 처리
		if (Node->bIsAnimation)
		{
			AnimationNames.Add(Node->WidgetName.ToString());
			return;
		}

		// Widget 노드 처리
		WidgetNames.Add(Node->WidgetName.ToString());
	});

	if (WidgetNames.Num() == 0 && AnimationNames.Num() == 0)
	{
		return FString();
	}

	// 코드 생성
	FString Result;

	// 헤더 주석
	if (!ClassName.IsEmpty())
	{
		Result += FString::Printf(TEXT("// === Null Checks for %s ===%s"), *ClassName, LINE_TERMINATOR);
	}
	Result += FString::Printf(TEXT("// Paste this in NativeOnInitialized()%s%s"), LINE_TERMINATOR, LINE_TERMINATOR);

	// #if !UE_BUILD_SHIPPING
	Result += FString::Printf(TEXT("#if !UE_BUILD_SHIPPING%s"), LINE_TERMINATOR);

	// Widget checkf 라인들
	for (const FString& WidgetName : WidgetNames)
	{
		Result += FString::Printf(
			TEXT("\tcheckf(%s, TEXT(\"Missing Widget: %s in %%s\"), *GetNameSafe(GetClass()));%s"),
			*WidgetName, *WidgetName, LINE_TERMINATOR);
	}

	// Animation checkf 라인들
	for (const FString& AnimName : AnimationNames)
	{
		Result += FString::Printf(
			TEXT("\tcheckf(%s, TEXT(\"Missing Animation: %s in %%s\"), *GetNameSafe(GetClass()));%s"),
			*AnimName, *AnimName, LINE_TERMINATOR);
	}

	// #else
	Result += FString::Printf(TEXT("#else%s"), LINE_TERMINATOR);

	// Early return 조건: Widget과 Animation 모두 포함
	TArray<FString> AllNames;
	AllNames.Append(WidgetNames);
	AllNames.Append(AnimationNames);

	Result += TEXT("\tif (");
	for (int32 i = 0; i < AllNames.Num(); ++i)
	{
		if (i > 0)
		{
			Result += TEXT(" || ");
		}
		Result += FString::Printf(TEXT("!%s"), *AllNames[i]);
	}
	Result += FString::Printf(TEXT(") { return; }%s"), LINE_TERMINATOR);

	// #endif
	Result += TEXT("#endif");

	return Result;
}

void FWidgetExportManager::ForEachNode(
	const TArray<TSharedPtr<FWidgetHierarchyNode>>& RootNodes,
	TFunction<void(const TSharedPtr<FWidgetHierarchyNode>&)> Callback) const
{
	TFunction<void(const TSharedPtr<FWidgetHierarchyNode>&)> TraverseRecursive;
	TraverseRecursive = [&](const TSharedPtr<FWidgetHierarchyNode>& Node)
	{
		if (!Node.IsValid())
		{
			return;
		}

		// Separator가 아닌 경우에만 콜백 호출
		if (!Node->bIsAnimationSeparator)
		{
			Callback(Node);
		}

		// Children은 항상 처리 (separator의 children 포함)
		for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
		{
			TraverseRecursive(Child);
		}
	};

	for (const TSharedPtr<FWidgetHierarchyNode>& Root : RootNodes)
	{
		TraverseRecursive(Root);
	}
}
