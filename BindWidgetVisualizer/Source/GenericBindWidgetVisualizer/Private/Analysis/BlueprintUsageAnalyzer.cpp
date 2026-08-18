// Copyright Epic Games, Inc. All Rights Reserved.

#include "Analysis/BlueprintUsageAnalyzer.h"
#include "WidgetBlueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "FindInBlueprintManager.h"
#include "K2Node.h"
#include "K2Node_Variable.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "K2Node_CallFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace
{
	void AddUsageContext(TMap<FString, TArray<FString>>& InOutMap, const FString& Name, const FString& Context)
	{
		if (Name.IsEmpty() || Context.IsEmpty())
		{
			return;
		}

		InOutMap.FindOrAdd(Name).AddUnique(Context);
	}

	bool AddMatchedReference(
		const FString& CandidateName,
		const TSet<FString>& BindWidgetNames,
		const TSet<FString>& BindAnimNames,
		FBlueprintUsageResult& OutResult,
		const FString& Context = FString())
	{
		bool bMatched = false;

		if (BindWidgetNames.Contains(CandidateName))
		{
			OutResult.UsedWidgetNames.Add(CandidateName);
			AddUsageContext(OutResult.WidgetUsageContexts, CandidateName, Context);
			bMatched = true;
		}

		if (BindAnimNames.Contains(CandidateName))
		{
			OutResult.UsedAnimationNames.Add(CandidateName);
			AddUsageContext(OutResult.AnimationUsageContexts, CandidateName, Context);
			bMatched = true;
		}

		return bMatched;
	}

	bool IsReferenceFieldName(const FString& FieldName)
	{
		return FieldName == TEXT("MemberName")
			|| FieldName == TEXT("Binding")
			|| FieldName == TEXT("ComponentPropertyName");
	}

	void CollectReferenceMatchesFromValue(
		const TSharedPtr<FJsonValue>& JsonValue,
		const TSet<FString>& BindWidgetNames,
		const TSet<FString>& BindAnimNames,
		FBlueprintUsageResult& OutResult)
	{
		if (!JsonValue.IsValid())
		{
			return;
		}

		if (JsonValue->Type == EJson::Object)
		{
			const TSharedPtr<FJsonObject> JsonObject = JsonValue->AsObject();
			if (!JsonObject.IsValid())
			{
				return;
			}

			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
			{
				if (IsReferenceFieldName(Pair.Key)
					&& Pair.Value.IsValid()
					&& Pair.Value->Type == EJson::String)
				{
					AddMatchedReference(
						Pair.Value->AsString(),
						BindWidgetNames,
						BindAnimNames,
						OutResult,
						TEXT("Find in Blueprints reference"));
				}

				CollectReferenceMatchesFromValue(Pair.Value, BindWidgetNames, BindAnimNames, OutResult);
			}
			return;
		}

		if (JsonValue->Type == EJson::Array)
		{
			for (const TSharedPtr<FJsonValue>& ArrayValue : JsonValue->AsArray())
			{
				CollectReferenceMatchesFromValue(ArrayValue, BindWidgetNames, BindAnimNames, OutResult);
			}
		}
	}

	bool IsTextControlFunction(const FString& FunctionName)
	{
		return FunctionName == TEXT("SetText")
			|| FunctionName == TEXT("SetRichText")
			|| FunctionName == TEXT("SetEditableText")
			|| FunctionName == TEXT("SetTextAsNumber");
	}

	FString ExtractTextArgumentFromCallNode(const UK2Node_CallFunction* CallNode)
	{
		if (!CallNode)
		{
			return FString();
		}

		for (UEdGraphPin* Pin : CallNode->Pins)
		{
			if (!Pin || Pin->Direction != EGPD_Input || Pin->PinName == UEdGraphSchema_K2::PN_Self)
			{
				continue;
			}

			if (!Pin->DefaultTextValue.IsEmpty())
			{
				return Pin->DefaultTextValue.ToString();
			}
			if (!Pin->DefaultValue.IsEmpty())
			{
				return Pin->DefaultValue;
			}
		}

		return FString();
	}

	void AddBlueprintTextControl(
		FBlueprintUsageResult& OutResult,
		const FString& WidgetName,
		const FString& FunctionName,
		const FString& Context,
		const FString& ArgumentText = FString())
	{
		if (WidgetName.IsEmpty() || !IsTextControlFunction(FunctionName))
		{
			return;
		}

		FTextControlUsageInfo Info;
		Info.WidgetKey = WidgetName;
		Info.MethodName = FunctionName;
		Info.Context = Context;
		Info.ArgumentText = ArgumentText.TrimStartAndEnd();
		Info.Source = ETextControlSource::Blueprint;
		ClassifyTextControlUsageArgument(Info);
		OutResult.TextControls.Add(Info);
	}

	void CollectMatchedWidgetReferencesFromValue(
		const TSharedPtr<FJsonValue>& JsonValue,
		const TSet<FString>& BindWidgetNames,
		TSet<FString>& OutMatchedWidgetNames)
	{
		if (!JsonValue.IsValid())
		{
			return;
		}

		if (JsonValue->Type == EJson::Object)
		{
			const TSharedPtr<FJsonObject> JsonObject = JsonValue->AsObject();
			if (!JsonObject.IsValid())
			{
				return;
			}

			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
			{
				if (IsReferenceFieldName(Pair.Key)
					&& Pair.Value.IsValid()
					&& Pair.Value->Type == EJson::String)
				{
					const FString CandidateName = Pair.Value->AsString();
					if (BindWidgetNames.Contains(CandidateName))
					{
						OutMatchedWidgetNames.Add(CandidateName);
					}
				}

				CollectMatchedWidgetReferencesFromValue(Pair.Value, BindWidgetNames, OutMatchedWidgetNames);
			}
			return;
		}

		if (JsonValue->Type == EJson::Array)
		{
			for (const TSharedPtr<FJsonValue>& ArrayValue : JsonValue->AsArray())
			{
				CollectMatchedWidgetReferencesFromValue(ArrayValue, BindWidgetNames, OutMatchedWidgetNames);
			}
		}
	}

	FString ExtractBoundEventWidgetName(const FString& NodeTitle)
	{
		int32 CloseParenIndex = INDEX_NONE;
		if (!NodeTitle.FindLastChar(TEXT(')'), CloseParenIndex))
		{
			return FString();
		}

		int32 OpenParenIndex = INDEX_NONE;
		for (int32 Index = CloseParenIndex - 1; Index >= 0; --Index)
		{
			if (NodeTitle[Index] == TEXT('('))
			{
				OpenParenIndex = Index;
				break;
			}
		}

		if (OpenParenIndex == INDEX_NONE || OpenParenIndex + 1 >= CloseParenIndex)
		{
			return FString();
		}

		return NodeTitle.Mid(OpenParenIndex + 1, CloseParenIndex - OpenParenIndex - 1).TrimStartAndEnd();
	}

	void CollectComponentBoundEventMatches(
		const TSharedPtr<FJsonValue>& JsonValue,
		const TSet<FString>& BindWidgetNames,
		FBlueprintUsageResult& OutResult)
	{
		if (!JsonValue.IsValid())
		{
			return;
		}

		if (JsonValue->Type == EJson::Object)
		{
			const TSharedPtr<FJsonObject> JsonObject = JsonValue->AsObject();
			if (!JsonObject.IsValid())
			{
				return;
			}

			FString NodeClassName;
			FString NodeTitle;
			if (JsonObject->TryGetStringField(FFindInBlueprintSearchTags::FiB_ClassName.ToString(), NodeClassName)
				&& JsonObject->TryGetStringField(FFindInBlueprintSearchTags::FiB_Name.ToString(), NodeTitle)
				&& NodeClassName == TEXT("K2Node_ComponentBoundEvent"))
			{
				const FString WidgetName = ExtractBoundEventWidgetName(NodeTitle);
				if (BindWidgetNames.Contains(WidgetName))
				{
					OutResult.UsedWidgetNames.Add(WidgetName);
					AddUsageContext(
						OutResult.WidgetUsageContexts,
						WidgetName,
						FString::Printf(TEXT("Find in Blueprints - %s"), *NodeTitle));
				}
			}

			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
			{
				CollectComponentBoundEventMatches(Pair.Value, BindWidgetNames, OutResult);
			}
			return;
		}

		if (JsonValue->Type == EJson::Array)
		{
			for (const TSharedPtr<FJsonValue>& ArrayValue : JsonValue->AsArray())
			{
				CollectComponentBoundEventMatches(ArrayValue, BindWidgetNames, OutResult);
			}
		}
	}

	void CollectVisibilityControlMatches(
		const TSharedPtr<FJsonValue>& JsonValue,
		const TSet<FString>& BindWidgetNames,
		FBlueprintUsageResult& OutResult)
	{
		if (!JsonValue.IsValid())
		{
			return;
		}

		if (JsonValue->Type == EJson::Object)
		{
			const TSharedPtr<FJsonObject> JsonObject = JsonValue->AsObject();
			if (!JsonObject.IsValid())
			{
				return;
			}

			FString NodeClassName;
			FString FunctionNativeName;
			if (JsonObject->TryGetStringField(FFindInBlueprintSearchTags::FiB_ClassName.ToString(), NodeClassName)
				&& NodeClassName == TEXT("K2Node_CallFunction")
				&& JsonObject->TryGetStringField(FFindInBlueprintSearchTags::FiB_NativeName.ToString(), FunctionNativeName))
			{
				static const TSet<FString> VisibilityFunctions = {
					TEXT("SetVisibility"),
					TEXT("SetRenderOpacity"),
					TEXT("SetColorAndOpacity"),
					TEXT("SetIsEnabled")
				};

				if (VisibilityFunctions.Contains(FunctionNativeName))
				{
					TSet<FString> NodeWidgetMatches;
					CollectMatchedWidgetReferencesFromValue(
						MakeShared<FJsonValueObject>(JsonObject),
						BindWidgetNames,
						NodeWidgetMatches);

					for (const FString& WidgetName : NodeWidgetMatches)
					{
						OutResult.VisibilityControlledWidgets.Add(WidgetName);
					}
				}
			}

			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
			{
				CollectVisibilityControlMatches(Pair.Value, BindWidgetNames, OutResult);
			}
			return;
		}

		if (JsonValue->Type == EJson::Array)
		{
			for (const TSharedPtr<FJsonValue>& ArrayValue : JsonValue->AsArray())
			{
				CollectVisibilityControlMatches(ArrayValue, BindWidgetNames, OutResult);
			}
		}
	}

	void CollectTextControlMatches(
		const TSharedPtr<FJsonValue>& JsonValue,
		const TSet<FString>& BindWidgetNames,
		FBlueprintUsageResult& OutResult)
	{
		if (!JsonValue.IsValid())
		{
			return;
		}

		if (JsonValue->Type == EJson::Object)
		{
			const TSharedPtr<FJsonObject> JsonObject = JsonValue->AsObject();
			if (!JsonObject.IsValid())
			{
				return;
			}

			FString NodeClassName;
			FString FunctionNativeName;
			if (JsonObject->TryGetStringField(FFindInBlueprintSearchTags::FiB_ClassName.ToString(), NodeClassName)
				&& NodeClassName == TEXT("K2Node_CallFunction")
				&& JsonObject->TryGetStringField(FFindInBlueprintSearchTags::FiB_NativeName.ToString(), FunctionNativeName)
				&& IsTextControlFunction(FunctionNativeName))
			{
				TSet<FString> NodeWidgetMatches;
				CollectMatchedWidgetReferencesFromValue(
					MakeShared<FJsonValueObject>(JsonObject),
					BindWidgetNames,
					NodeWidgetMatches);

				FString NodeTitle;
				JsonObject->TryGetStringField(FFindInBlueprintSearchTags::FiB_Name.ToString(), NodeTitle);
				const FString Context = NodeTitle.IsEmpty()
					? TEXT("Find in Blueprints text control")
					: FString::Printf(TEXT("Find in Blueprints - %s"), *NodeTitle);

				for (const FString& WidgetName : NodeWidgetMatches)
				{
					AddBlueprintTextControl(OutResult, WidgetName, FunctionNativeName, Context);
				}
			}

			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
			{
				CollectTextControlMatches(Pair.Value, BindWidgetNames, OutResult);
			}
			return;
		}

		if (JsonValue->Type == EJson::Array)
		{
			for (const TSharedPtr<FJsonValue>& ArrayValue : JsonValue->AsArray())
			{
				CollectTextControlMatches(ArrayValue, BindWidgetNames, OutResult);
			}
		}
	}
}

FBlueprintUsageResult FBlueprintUsageAnalyzer::Analyze(
	UWidgetBlueprint* WidgetBP,
	const TSet<FString>& BindWidgetNames,
	const TSet<FString>& BindAnimNames,
	bool bInAnalyzeTextControls)
{
	FBlueprintUsageResult Result;
	bAnalyzeTextControls = bInAnalyzeTextControls;

	if (!WidgetBP)
	{
		return Result;
	}

	AnalyzeAllGraphs(WidgetBP, BindWidgetNames, BindAnimNames, Result);
	AnalyzeSearchIndex(WidgetBP, BindWidgetNames, BindAnimNames, Result);

	if (bEnableDebugLogs && !Result.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("[BlueprintUsageAnalyzer] Found %d widgets, %d animations, %d text controls used in Blueprint graphs"),
			Result.UsedWidgetNames.Num(), Result.UsedAnimationNames.Num(), Result.TextControls.Num());
		for (const FString& Name : Result.UsedWidgetNames)
		{
			UE_LOG(LogTemp, Warning, TEXT("  Widget: %s"), *Name);
		}
		for (const FString& Name : Result.UsedAnimationNames)
		{
			UE_LOG(LogTemp, Warning, TEXT("  Animation: %s"), *Name);
		}
	}

	return Result;
}

void FBlueprintUsageAnalyzer::AnalyzeAllGraphs(
	UWidgetBlueprint* WidgetBP,
	const TSet<FString>& BindWidgetNames,
	const TSet<FString>& BindAnimNames,
	FBlueprintUsageResult& OutResult)
{
	if (!WidgetBP)
	{
		return;
	}

	TArray<UEdGraph*> PendingGraphs;
	TSet<UEdGraph*> VisitedGraphs;

	auto EnqueueGraph = [&PendingGraphs, &VisitedGraphs](UEdGraph* Graph)
	{
		if (Graph && !VisitedGraphs.Contains(Graph))
		{
			VisitedGraphs.Add(Graph);
			PendingGraphs.Add(Graph);
		}
	};

	for (UEdGraph* Graph : WidgetBP->UbergraphPages)
	{
		EnqueueGraph(Graph);
	}

	for (UEdGraph* Graph : WidgetBP->FunctionGraphs)
	{
		EnqueueGraph(Graph);
	}

	for (UEdGraph* Graph : WidgetBP->MacroGraphs)
	{
		EnqueueGraph(Graph);
	}

	for (int32 GraphIndex = 0; GraphIndex < PendingGraphs.Num(); ++GraphIndex)
	{
		UEdGraph* Graph = PendingGraphs[GraphIndex];
		if (!Graph)
		{
			continue;
		}

		AnalyzeGraph(Graph, BindWidgetNames, BindAnimNames, OutResult);

		TArray<UEdGraph*> ChildGraphs;
		Graph->GetAllChildrenGraphs(ChildGraphs);
		for (UEdGraph* ChildGraph : ChildGraphs)
		{
			EnqueueGraph(ChildGraph);
		}
	}
}

void FBlueprintUsageAnalyzer::AnalyzeGraph(
	UEdGraph* Graph,
	const TSet<FString>& BindWidgetNames,
	const TSet<FString>& BindAnimNames,
	FBlueprintUsageResult& OutResult)
{
	if (!Graph)
	{
		return;
	}

	for (UEdGraphNode* Node : Graph->Nodes)
	{
		if (!Node)
		{
			continue;
		}

		const FString GraphContext = Graph->GetName();
		const FString NodeTitle = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
		const FString NodeContext = NodeTitle.IsEmpty()
			? GraphContext
			: FString::Printf(TEXT("%s - %s"), *GraphContext, *NodeTitle);

		// 변수 Get/Set 노드
		if (UK2Node_Variable* VarNode = Cast<UK2Node_Variable>(Node))
		{
			FName VarName = VarNode->GetVarName();
			FString VarNameStr = VarName.ToString();

			if (BindWidgetNames.Contains(VarNameStr))
			{
				OutResult.UsedWidgetNames.Add(VarNameStr);
				AddUsageContext(OutResult.WidgetUsageContexts, VarNameStr, NodeContext);
			}
			else if (BindAnimNames.Contains(VarNameStr))
			{
				OutResult.UsedAnimationNames.Add(VarNameStr);
				AddUsageContext(OutResult.AnimationUsageContexts, VarNameStr, NodeContext);
			}
			continue;
		}

		// 함수 호출 노드 - Self 핀이 위젯 변수를 참조하는 경우
		if (UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Node))
		{
			FName FuncName = CallNode->FunctionReference.GetMemberName();
			FString FuncNameStr = FuncName.ToString();

			// 가시성 제어 함수 목록
			static const TSet<FString> VisibilityFunctions = {
				TEXT("SetVisibility"),
				TEXT("SetRenderOpacity"),
				TEXT("SetColorAndOpacity"),
				TEXT("SetIsEnabled")
			};

			// 함수의 Self 핀에 연결된 변수 확인
			if (UEdGraphPin* SelfPin = CallNode->FindPin(UEdGraphSchema_K2::PN_Self))
			{
				for (UEdGraphPin* LinkedPin : SelfPin->LinkedTo)
				{
					if (LinkedPin && LinkedPin->GetOwningNode())
					{
						if (UK2Node_Variable* LinkedVarNode = Cast<UK2Node_Variable>(LinkedPin->GetOwningNode()))
						{
							FString LinkedVarName = LinkedVarNode->GetVarName().ToString();
							if (BindWidgetNames.Contains(LinkedVarName))
							{
								OutResult.UsedWidgetNames.Add(LinkedVarName);
								AddUsageContext(OutResult.WidgetUsageContexts, LinkedVarName, NodeContext);

								// 가시성 제어 함수인 경우 별도 등록
								if (VisibilityFunctions.Contains(FuncNameStr))
								{
									OutResult.VisibilityControlledWidgets.Add(LinkedVarName);
								}

								if (bAnalyzeTextControls && IsTextControlFunction(FuncNameStr))
								{
									AddBlueprintTextControl(
										OutResult,
										LinkedVarName,
										FuncNameStr,
										NodeContext,
										ExtractTextArgumentFromCallNode(CallNode));
								}
							}
						}
					}
				}
			}

			// PlayAnimation/StopAnimation 등의 함수에서 애니메이션 인자 확인
			if (FuncNameStr == TEXT("PlayAnimation") ||
				FuncNameStr == TEXT("PlayAnimationForward") ||
				FuncNameStr == TEXT("PlayAnimationReverse") ||
				FuncNameStr == TEXT("StopAnimation") ||
				FuncNameStr == TEXT("PauseAnimation") ||
				FuncNameStr == TEXT("ReverseAnimation") ||
				FuncNameStr == TEXT("IsAnimationPlaying"))
			{
				// InAnimation 핀 확인
				if (UEdGraphPin* AnimPin = CallNode->FindPin(TEXT("InAnimation")))
				{
					for (UEdGraphPin* LinkedPin : AnimPin->LinkedTo)
					{
						if (LinkedPin && LinkedPin->GetOwningNode())
						{
							if (UK2Node_Variable* LinkedVarNode = Cast<UK2Node_Variable>(LinkedPin->GetOwningNode()))
							{
								FString AnimVarName = LinkedVarNode->GetVarName().ToString();
								if (BindAnimNames.Contains(AnimVarName))
								{
									OutResult.UsedAnimationNames.Add(AnimVarName);
									AddUsageContext(OutResult.AnimationUsageContexts, AnimVarName, NodeContext);
								}
							}
						}
					}
				}
			}
			continue;
		}

		// 컴포넌트 바운드 이벤트 노드 (OnClicked, OnHovered 등)
		if (UK2Node_ComponentBoundEvent* EventNode = Cast<UK2Node_ComponentBoundEvent>(Node))
		{
			FString ComponentName = EventNode->ComponentPropertyName.ToString();
			if (BindWidgetNames.Contains(ComponentName))
			{
				OutResult.UsedWidgetNames.Add(ComponentName);
				AddUsageContext(OutResult.WidgetUsageContexts, ComponentName, NodeContext);
			}
			continue;
		}
	}
}

void FBlueprintUsageAnalyzer::AnalyzeSearchIndex(
	UWidgetBlueprint* WidgetBP,
	const TSet<FString>& BindWidgetNames,
	const TSet<FString>& BindAnimNames,
	FBlueprintUsageResult& OutResult)
{
	if (!WidgetBP)
	{
		return;
	}

	const bool bRebuildSearchData = true;
	const FSearchData SearchData = FFindInBlueprintSearchManager::Get().QuerySingleBlueprint(WidgetBP, bRebuildSearchData);
	if (!SearchData.IsValid() || SearchData.Value.IsEmpty())
	{
		if (bEnableDebugLogs)
		{
			UE_LOG(LogTemp, Warning, TEXT("[BlueprintUsageAnalyzer] Search index unavailable for %s"), *WidgetBP->GetName());
		}
		return;
	}

	TMap<int32, FText> FTextLookupTable;
	const TSharedPtr<FJsonObject> RootObject = FFindInBlueprintSearchManager::ConvertJsonStringToObject(
		SearchData.VersionInfo,
		SearchData.Value,
		FTextLookupTable);

	if (!RootObject.IsValid())
	{
		if (bEnableDebugLogs)
		{
			UE_LOG(LogTemp, Warning, TEXT("[BlueprintUsageAnalyzer] Failed to parse search index for %s"), *WidgetBP->GetName());
		}
		return;
	}

	const TSharedPtr<FJsonValue> RootValue = MakeShared<FJsonValueObject>(RootObject);

	const int32 PrevWidgetCount = OutResult.UsedWidgetNames.Num();
	const int32 PrevAnimCount = OutResult.UsedAnimationNames.Num();
	const int32 PrevVisibilityCount = OutResult.VisibilityControlledWidgets.Num();

	CollectReferenceMatchesFromValue(RootValue, BindWidgetNames, BindAnimNames, OutResult);
	CollectComponentBoundEventMatches(RootValue, BindWidgetNames, OutResult);
	CollectVisibilityControlMatches(RootValue, BindWidgetNames, OutResult);
	if (bAnalyzeTextControls)
	{
		CollectTextControlMatches(RootValue, BindWidgetNames, OutResult);
	}

	if (bEnableDebugLogs)
	{
		const int32 AddedWidgets = OutResult.UsedWidgetNames.Num() - PrevWidgetCount;
		const int32 AddedAnimations = OutResult.UsedAnimationNames.Num() - PrevAnimCount;
		const int32 AddedVisibilityWidgets = OutResult.VisibilityControlledWidgets.Num() - PrevVisibilityCount;

		if (AddedWidgets > 0 || AddedAnimations > 0 || AddedVisibilityWidgets > 0)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("[BlueprintUsageAnalyzer] Search index fallback added %d widgets, %d animations, %d visibility widgets"),
				AddedWidgets,
				AddedAnimations,
				AddedVisibilityWidgets);
		}
	}
}
