// Copyright Epic Games, Inc. All Rights Reserved.

#include "Analysis/WidgetAnalyzer.h"
#include "Analysis/CompositeCppPatternDetector.h"
#include "Analysis/BlueprintUsageAnalyzer.h"
#include "Analysis/AnimationVisibilityAnalyzer.h"
#include "Utils/CppParserUtils.h"
#include "Tree/WidgetHierarchyNode.h"
#include "Tree/WidgetTreeBuilder.h"
#include "WidgetBlueprint.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Animation/WidgetAnimation.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "UObject/UnrealType.h"
#include "Components/Widget.h"

namespace
{
	void AddSourceUsageLocation(TArray<FSourceUsageLocation>& InOutLocations, const FString& FilePath, int32 LineNumber)
	{
		if (FilePath.IsEmpty() || LineNumber <= 0)
		{
			return;
		}

		FSourceUsageLocation Location;
		Location.FilePath = FilePath;
		Location.LineNumber = LineNumber;
		InOutLocations.Add(Location);
	}

	void SortAndUniqueLocations(TArray<FSourceUsageLocation>& InOutLocations)
	{
		InOutLocations.Sort([](const FSourceUsageLocation& A, const FSourceUsageLocation& B)
		{
			return A.FilePath == B.FilePath ? A.LineNumber < B.LineNumber : A.FilePath < B.FilePath;
		});

		InOutLocations.SetNum(Algo::Unique(InOutLocations));
	}

	void SortAndUniqueTextControls(TArray<FTextControlUsageInfo>& InOutTextControls)
	{
		InOutTextControls.Sort([](const FTextControlUsageInfo& A, const FTextControlUsageInfo& B)
		{
			if (A.Source != B.Source)
			{
				return A.Source < B.Source;
			}
			if (A.FilePath != B.FilePath)
			{
				return A.FilePath < B.FilePath;
			}
			if (A.LineNumber != B.LineNumber)
			{
				return A.LineNumber < B.LineNumber;
			}
			return A.Context < B.Context;
		});

		InOutTextControls.SetNum(Algo::Unique(InOutTextControls));
	}

	FString GetDynamicWidgetDisplayType(const FString& CppTypeName)
	{
		FString DisplayType = CppTypeName;
		int32 NamespaceSeparator = INDEX_NONE;
		if (DisplayType.FindLastChar(TEXT(':'), NamespaceSeparator))
		{
			DisplayType.RightChopInline(NamespaceSeparator + 1);
		}
		if (DisplayType.StartsWith(TEXT("U")) && DisplayType.Len() > 1)
		{
			DisplayType.RightChopInline(1);
		}
		return DisplayType;
	}

	bool HasWildcardPattern(const FString& WidgetKey)
	{
		return WidgetKey.Contains(TEXT("*"));
	}

	bool MatchesWildcardPattern(const FString& Pattern, const FString& Candidate)
	{
		if (!HasWildcardPattern(Pattern))
		{
			return Pattern == Candidate;
		}

		const int32 FirstWildcardIndex = Pattern.Find(TEXT("*"));
		const int32 LastWildcardIndex = Pattern.Find(TEXT("*"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		if (FirstWildcardIndex != INDEX_NONE &&
			FirstWildcardIndex == LastWildcardIndex &&
			LastWildcardIndex == Pattern.Len() - 1)
		{
			const FString Prefix = Pattern.Left(FirstWildcardIndex);
			return Prefix.IsEmpty() || Candidate.StartsWith(Prefix);
		}

		TArray<FString> Segments;
		Pattern.ParseIntoArray(Segments, TEXT("*"), false);

		int32 SearchIndex = 0;
		bool bAtStart = true;
		for (const FString& Segment : Segments)
		{
			if (Segment.IsEmpty())
			{
				continue;
			}

			const int32 FoundIndex = Candidate.Find(Segment, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchIndex);
			if (FoundIndex == INDEX_NONE)
			{
				return false;
			}

			if (bAtStart && !Pattern.StartsWith(TEXT("*")) && FoundIndex != 0)
			{
				return false;
			}

			SearchIndex = FoundIndex + Segment.Len();
			bAtStart = false;
		}

		if (!Pattern.EndsWith(TEXT("*")) && Segments.Num() > 0)
		{
			const FString& LastSegment = Segments.Last();
			if (!LastSegment.IsEmpty() && !Candidate.EndsWith(LastSegment))
			{
				return false;
			}
		}

		return true;
	}

	void CollectAvailableWidgetNames(UWidgetBlueprint* WidgetBP, TSet<FString>& OutWidgetNames)
	{
		if (!WidgetBP)
		{
			return;
		}

		auto AddWidgetsFromTree = [&OutWidgetNames](UWidgetTree* WidgetTree)
		{
			if (!WidgetTree)
			{
				return;
			}

			TArray<UWidget*> AllWidgets;
			WidgetTree->GetAllWidgets(AllWidgets);
			for (UWidget* Widget : AllWidgets)
			{
				if (Widget)
				{
					OutWidgetNames.Add(Widget->GetName());
				}
			}
		};

		AddWidgetsFromTree(WidgetBP->WidgetTree);

		if (UWidgetBlueprintGeneratedClass* GeneratedClass = Cast<UWidgetBlueprintGeneratedClass>(WidgetBP->GeneratedClass))
		{
			if (UWidgetBlueprintGeneratedClass* WidgetTreeOwnerClass = GeneratedClass->FindWidgetTreeOwningClass())
			{
				AddWidgetsFromTree(WidgetTreeOwnerClass->GetWidgetTreeArchetype());
			}
		}
	}
}

FWidgetAnalyzer::FWidgetAnalyzer()
{
}

bool FWidgetAnalyzer::AnalyzeCppCode(UWidgetBlueprint* WidgetBP, bool bForceReload)
{
	return AnalyzeCppCode(WidgetBP, false, bForceReload);
}

bool FWidgetAnalyzer::AnalyzeCppCode(UWidgetBlueprint* WidgetBP, bool bIncludeParentCpp, bool bForceReload)
{
	return AnalyzeCppCode(WidgetBP, bIncludeParentCpp, bForceReload, true);
}

bool FWidgetAnalyzer::AnalyzeCppCode(
	UWidgetBlueprint* WidgetBP,
	bool bIncludeParentCpp,
	bool bForceReload,
	bool bAnalyzeTextControls)
{
	if (!WidgetBP)
	{
		AnalysisData.Reset();
		return false;
	}

	const FString BlueprintPath = WidgetBP->GetPathName();
	if (!bForceReload &&
		AnalysisData.bIsLoaded &&
		AnalysisData.BlueprintPath == BlueprintPath &&
		AnalysisData.bIncludedParentCpp == bIncludeParentCpp &&
		(!bAnalyzeTextControls || AnalysisData.bAnalyzedLocalizationTextControls) &&
		AnalysisData.AnalyzedCppFilePaths.Num() > 0)
	{
		bool bAllFilesUnchanged = true;
		for (const FString& ExistingCppPath : AnalysisData.AnalyzedCppFilePaths)
		{
			const FDateTime* CachedTime = AnalysisData.AnalyzedCppFileModifiedMap.Find(ExistingCppPath);
			if (!CachedTime || IFileManager::Get().GetTimeStamp(*ExistingCppPath) != *CachedTime)
			{
				bAllFilesUnchanged = false;
				break;
			}
		}

		if (bAllFilesUnchanged)
		{
			for (const FString& ExistingHeaderPath : AnalysisData.AnalyzedHeaderFilePaths)
			{
				const FDateTime* CachedTime = AnalysisData.AnalyzedHeaderFileModifiedMap.Find(ExistingHeaderPath);
				if (!CachedTime || IFileManager::Get().GetTimeStamp(*ExistingHeaderPath) != *CachedTime)
				{
					bAllFilesUnchanged = false;
					break;
				}
			}
		}

		if (bAllFilesUnchanged)
		{
			return true;
		}
	}

	const TArray<FCppSourceScanTarget> ScanTargets = FCppParserUtils::FindSourceScanTargetsForBlueprint(WidgetBP, bIncludeParentCpp);
	TArray<FString> CppPaths;
	TArray<FString> HeaderPaths;
	for (const FCppSourceScanTarget& Target : ScanTargets)
	{
		if (Target.bHeader)
		{
			HeaderPaths.AddUnique(Target.FilePath);
		}
		else
		{
			CppPaths.AddUnique(Target.FilePath);
		}
	}

	if (ScanTargets.Num() == 0)
	{
		AnalysisData.Reset();
		return false;
	}

	if (!bForceReload &&
		AnalysisData.bIncludedParentCpp == bIncludeParentCpp &&
		(!bAnalyzeTextControls || AnalysisData.bAnalyzedLocalizationTextControls) &&
		AnalysisData.AnalyzedCppFilePaths == CppPaths &&
		AnalysisData.AnalyzedHeaderFilePaths == HeaderPaths &&
		AnalysisData.bIsLoaded)
	{
		bool bAllFilesUnchanged = true;
		for (const FString& ExistingCppPath : CppPaths)
		{
			const FDateTime* CachedTime = AnalysisData.AnalyzedCppFileModifiedMap.Find(ExistingCppPath);
			if (!CachedTime || IFileManager::Get().GetTimeStamp(*ExistingCppPath) != *CachedTime)
			{
				bAllFilesUnchanged = false;
				break;
			}
		}

		if (bAllFilesUnchanged)
		{
			for (const FString& ExistingHeaderPath : HeaderPaths)
			{
				const FDateTime* CachedTime = AnalysisData.AnalyzedHeaderFileModifiedMap.Find(ExistingHeaderPath);
				if (!CachedTime || IFileManager::Get().GetTimeStamp(*ExistingHeaderPath) != *CachedTime)
				{
					bAllFilesUnchanged = false;
					break;
				}
			}
		}

		if (bAllFilesUnchanged)
		{
			return true;
		}
	}

	// 결과 초기화
	AnalysisData.Reset();
	AnalysisData.bIncludedParentCpp = bIncludeParentCpp;
	AnalysisData.bAnalyzedLocalizationTextControls = bAnalyzeTextControls;
	AnalysisData.BlueprintPath = BlueprintPath;
	AnalysisData.AnalyzedCppFilePaths = CppPaths;
	AnalysisData.AnalyzedHeaderFilePaths = HeaderPaths;
	AnalysisData.CppFilePath = CppPaths.Num() > 0 ? CppPaths[0] : HeaderPaths[0];
	AnalysisData.CppFileLastModified = IFileManager::Get().GetTimeStamp(*AnalysisData.CppFilePath);
	for (const FString& CppPath : CppPaths)
	{
		AnalysisData.AnalyzedCppFileModifiedMap.Add(CppPath, IFileManager::Get().GetTimeStamp(*CppPath));
	}
	if (HeaderPaths.Num() > 0)
	{
		AnalysisData.HeaderFilePath = HeaderPaths[0];
		for (const FCppSourceScanTarget& Target : ScanTargets)
		{
			if (Target.bHeader && Target.OwnerClass.Get() == WidgetBP->ParentClass)
			{
				AnalysisData.HeaderFilePath = Target.FilePath;
				break;
			}
		}
		AnalysisData.HeaderFileLastModified = IFileManager::Get().GetTimeStamp(*AnalysisData.HeaderFilePath);
		for (const FString& HeaderPath : HeaderPaths)
		{
			AnalysisData.AnalyzedHeaderFileModifiedMap.Add(HeaderPath, IFileManager::Get().GetTimeStamp(*HeaderPath));
		}
	}

	// 디버그 로그
	if (bEnableDebugLogs)
	{
		UE_LOG(LogTemp, Warning, TEXT("[WidgetAnalyzer] Analyzing %d cpp file(s)%s%s"),
			CppPaths.Num(),
			bIncludeParentCpp ? TEXT(" with parent classes") : TEXT(""),
			bAnalyzeTextControls ? TEXT(" with text controls") : TEXT(" without text controls"));
	}

	// BindWidget/BindWidgetAnim 프로퍼티 이름 수집
	TSet<FString> BindWidgetNames;
	TSet<FString> BindAnimNames;
	if (UClass* GeneratedClass = WidgetBP->GeneratedClass)
	{
		for (TFieldIterator<FProperty> PropIt(GeneratedClass, EFieldIteratorFlags::IncludeSuper); PropIt; ++PropIt)
		{
			FProperty* Property = *PropIt;
			if (Property->HasMetaData(TEXT("BindWidget")) || Property->HasMetaData(TEXT("BindWidgetOptional")))
			{
				// FObjectPropertyBase인 경우에만 (위젯 프로퍼티)
				if (FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Property))
				{
					if (ObjProp->PropertyClass && ObjProp->PropertyClass->IsChildOf(UWidget::StaticClass()))
					{
						BindWidgetNames.Add(Property->GetName());
					}
				}
			}
			else if (Property->HasMetaData(TEXT("BindWidgetAnim")) || Property->HasMetaData(TEXT("BindWidgetAnimOptional")))
			{
				if (FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Property))
				{
					if (ObjProp->PropertyClass && ObjProp->PropertyClass->IsChildOf(UWidgetAnimation::StaticClass()))
					{
						BindAnimNames.Add(Property->GetName());
					}
				}
			}
		}
	}

	if (bEnableDebugLogs)
	{
		UE_LOG(LogTemp, Warning, TEXT("[WidgetAnalyzer] Found %d BindWidget properties"), BindWidgetNames.Num());
	}

	TSharedPtr<FCompositeCppPatternDetector> Detector = MakeShared<FCompositeCppPatternDetector>(false, bAnalyzeTextControls);
	TSet<FString> AvailableWidgetNames;
	CollectAvailableWidgetNames(WidgetBP, AvailableWidgetNames);
	for (const FCppSourceScanTarget& Target : ScanTargets)
	{
		const FString& SourcePath = Target.FilePath;
		const bool bIsParentSource = Target.OwnerClass.Get() != WidgetBP->ParentClass;
		FString SourceContent;
		if (!FFileHelper::LoadFileToString(SourceContent, *SourcePath))
		{
			continue;
		}

		if (bEnableDebugLogs)
		{
			TArray<FString> LoadedLines;
			SourceContent.ParseIntoArrayLines(LoadedLines);
			UE_LOG(LogTemp, Warning, TEXT("[WidgetAnalyzer]   %s (%d lines)"),
				*FPaths::GetCleanFilename(SourcePath), LoadedLines.Num());
		}

		const UClass* OwnerClass = Target.OwnerClass.Get();
		if (!OwnerClass)
		{
			continue;
		}
		const FString OwnerCppClassName = FString(OwnerClass->GetPrefixCPP()) + OwnerClass->GetName();
		const FString OwnerScopedContent = FCppParserUtils::ExtractCodeForOwner(SourceContent, OwnerCppClassName, Target.bHeader);
		if (OwnerScopedContent.IsEmpty())
		{
			continue;
		}
		const FCppAnalysisResult Result = Detector->Analyze(OwnerScopedContent, &BindWidgetNames);

		for (const FWidgetUsageInfo& Info : Result.WidgetUsages)
		{
			TArray<FString> ResolvedWidgetKeys;
			if (HasWildcardPattern(Info.WidgetKey))
			{
				for (const FString& CandidateWidgetName : AvailableWidgetNames)
				{
					if (MatchesWildcardPattern(Info.WidgetKey, CandidateWidgetName))
					{
						ResolvedWidgetKeys.Add(CandidateWidgetName);
					}
				}
			}
			else
			{
				ResolvedWidgetKeys.Add(Info.WidgetKey);
			}

			for (const FString& ResolvedWidgetKey : ResolvedWidgetKeys)
			{
				if (Info.UsageType == EWidgetUsageType::NameLookup)
				{
					AnalysisData.NameLookupWidgets.Add(ResolvedWidgetKey);
					if (!Info.ExplicitType.IsEmpty())
					{
						FString* ExistingType = AnalysisData.NameLookupExpectedTypeMap.Find(ResolvedWidgetKey);
						if (!ExistingType)
						{
							AnalysisData.NameLookupExpectedTypeMap.Add(ResolvedWidgetKey, Info.ExplicitType);
						}
						else if (*ExistingType != Info.ExplicitType)
						{
							ExistingType->Reset();
						}
					}
					if (bIsParentSource)
					{
						AnalysisData.ParentNameLookupWidgets.Add(ResolvedWidgetKey);
						AddSourceUsageLocation(AnalysisData.ParentNameLookupUsageLocationsMap.FindOrAdd(ResolvedWidgetKey), SourcePath, Info.LineNumber);
					}
				}

				AnalysisData.UsedWidgets.Add(ResolvedWidgetKey);
				AnalysisData.WidgetUsageLinesMap.FindOrAdd(ResolvedWidgetKey).Add(Info.LineNumber);
				AddSourceUsageLocation(AnalysisData.WidgetUsageLocationsMap.FindOrAdd(ResolvedWidgetKey), SourcePath, Info.LineNumber);
			}
		}

		for (const FAnimationUsageInfo& Info : Result.AnimationUsages)
		{
			AnalysisData.UsedAnimations.Add(Info.AnimationName);
			AnalysisData.AnimationUsageLinesMap.FindOrAdd(Info.AnimationName).Add(Info.LineNumber);
			AddSourceUsageLocation(AnalysisData.AnimationUsageLocationsMap.FindOrAdd(Info.AnimationName), SourcePath, Info.LineNumber);
		}

		for (const FDynamicWidgetUsageInfo& Info : Result.DynamicWidgetUsages)
		{
			FString& DisplayTypes = AnalysisData.SlotUsageMap.FindOrAdd(Info.ContainerName);
			TArray<FString> Types;
			DisplayTypes.ParseIntoArray(Types, TEXT(", "), true);
			Types.AddUnique(GetDynamicWidgetDisplayType(Info.WidgetTypeName));
			Types.Sort();
			DisplayTypes = FString::Join(Types, TEXT(", "));

			FString& FullTypes = AnalysisData.SlotFullClassMap.FindOrAdd(Info.ContainerName);
			TArray<FString> FullTypeNames;
			FullTypes.ParseIntoArray(FullTypeNames, TEXT(", "), true);
			FullTypeNames.AddUnique(Info.WidgetTypeName);
			FullTypeNames.Sort();
			FullTypes = FString::Join(FullTypeNames, TEXT(", "));
			AnalysisData.SlotUsageLinesMap.FindOrAdd(Info.ContainerName).Add(Info.LineNumber);
			AddSourceUsageLocation(
				AnalysisData.SlotUsageLocationsMap.FindOrAdd(Info.ContainerName),
				SourcePath,
				Info.LineNumber);
		}

		for (const FCppVisibilityControlInfo& Info : Result.VisibilityControls)
		{
			TArray<FString> ResolvedWidgetKeys;
			if (HasWildcardPattern(Info.WidgetKey))
			{
				for (const FString& CandidateWidgetName : AvailableWidgetNames)
				{
					if (MatchesWildcardPattern(Info.WidgetKey, CandidateWidgetName))
					{
						ResolvedWidgetKeys.Add(CandidateWidgetName);
					}
				}
			}
			else
			{
				ResolvedWidgetKeys.Add(Info.WidgetKey);
			}

			for (const FString& ResolvedWidgetKey : ResolvedWidgetKeys)
			{
				FCppVisibilityControlInfo ResolvedInfo = Info;
				ResolvedInfo.WidgetKey = ResolvedWidgetKey;
				AnalysisData.CppVisibilityControlledWidgets.Add(ResolvedWidgetKey);
				AnalysisData.CppVisibilityControlMap.FindOrAdd(ResolvedWidgetKey).Add(ResolvedInfo);
			}
		}

		if (bAnalyzeTextControls)
		{
			for (const FTextControlUsageInfo& Info : Result.TextControls)
			{
				TArray<FString> ResolvedWidgetKeys;
				if (HasWildcardPattern(Info.WidgetKey))
				{
					for (const FString& CandidateWidgetName : AvailableWidgetNames)
					{
						if (MatchesWildcardPattern(Info.WidgetKey, CandidateWidgetName))
						{
							ResolvedWidgetKeys.Add(CandidateWidgetName);
						}
					}
				}
				else
				{
					ResolvedWidgetKeys.Add(Info.WidgetKey);
				}

				for (const FString& ResolvedWidgetKey : ResolvedWidgetKeys)
				{
					FTextControlUsageInfo ResolvedInfo = Info;
					ResolvedInfo.WidgetKey = ResolvedWidgetKey;
					ResolvedInfo.FilePath = SourcePath;
					ResolvedInfo.Source = ETextControlSource::Cpp;
					AnalysisData.CppTextControlledWidgets.Add(ResolvedWidgetKey);
					if (ResolvedInfo.bHardcodedLiteral)
					{
						AnalysisData.HardcodedTextControlledWidgets.Add(ResolvedWidgetKey);
					}
					AnalysisData.TextControlMap.FindOrAdd(ResolvedWidgetKey).Add(ResolvedInfo);
				}
			}
		}
	}
	// 라인 번호 정렬 및 중복 제거
	for (auto& Pair : AnalysisData.WidgetUsageLinesMap)
	{
		Pair.Value.Sort();
		Pair.Value.SetNum(Algo::Unique(Pair.Value));
	}
	for (auto& Pair : AnalysisData.WidgetUsageLocationsMap)
	{
		SortAndUniqueLocations(Pair.Value);
	}
	for (auto& Pair : AnalysisData.ParentNameLookupUsageLocationsMap)
	{
		SortAndUniqueLocations(Pair.Value);
	}

	for (auto& Pair : AnalysisData.SlotUsageLinesMap)
	{
		Pair.Value.Sort();
		Pair.Value.SetNum(Algo::Unique(Pair.Value));
	}
	for (auto& Pair : AnalysisData.SlotUsageLocationsMap)
	{
		SortAndUniqueLocations(Pair.Value);
	}

	for (auto& Pair : AnalysisData.AnimationUsageLinesMap)
	{
		Pair.Value.Sort();
		Pair.Value.SetNum(Algo::Unique(Pair.Value));
	}
	for (auto& Pair : AnalysisData.AnimationUsageLocationsMap)
	{
		SortAndUniqueLocations(Pair.Value);
	}
	if (bAnalyzeTextControls)
	{
		for (auto& Pair : AnalysisData.TextControlMap)
		{
			SortAndUniqueTextControls(Pair.Value);
		}
	}

	// 헤더 파일 파싱 (BindWidget 선언 직접 감지 - UClass 리플렉션 보충)
	if (!AnalysisData.HeaderFilePath.IsEmpty())
	{
		ParseHeaderBindWidgets(AnalysisData.HeaderFilePath);
	}

	// 블루프린트 그래프 사용 분석
	AnalyzeBlueprintUsage(WidgetBP, BindWidgetNames, BindAnimNames, bAnalyzeTextControls);

	// 애니메이션 가시성 제어 분석
	AnalyzeAnimationVisibility(WidgetBP);

	AnalysisData.bIsLoaded = true;

	if (bEnableDebugLogs)
	{
		UE_LOG(LogTemp, Warning, TEXT("[WidgetAnalyzer] Analysis complete: %d widgets, %d animations, %d slots, %d header BindWidgets, BP: %d widgets, %d animations, %d anim-visibility"),
			AnalysisData.UsedWidgets.Num(),
			AnalysisData.UsedAnimations.Num(),
			AnalysisData.SlotUsageMap.Num(),
			AnalysisData.HeaderBindWidgets.Num(),
			AnalysisData.BlueprintUsedWidgets.Num(),
			AnalysisData.BlueprintUsedAnimations.Num(),
			AnalysisData.AnimVisibilityResult.WidgetVisibilityMap.Num());
	}

	return true;
}

void FWidgetAnalyzer::ApplyAnalysisToTree(TArray<TSharedPtr<FWidgetHierarchyNode>>& Nodes)
{
	for (const TSharedPtr<FWidgetHierarchyNode>& Node : Nodes)
	{
		ApplyAnalysisToNodeRecursive(Node);
	}
}

void FWidgetAnalyzer::ApplyAnalysisToNodeRecursive(TSharedPtr<FWidgetHierarchyNode> Node)
{
	if (!Node.IsValid())
	{
		return;
	}

	const FString WidgetKey = Node->WidgetName.ToString();
	if (Node->bIsNestedWidgetTemplateChild)
	{
		for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
		{
			ApplyAnalysisToNodeRecursive(Child);
		}
		return;
	}

	// 위젯 사용 정보 적용
	if (AnalysisData.UsedWidgets.Contains(WidgetKey))
	{
		Node->bUsedInCpp = true;

		// 사용 라인 정보
		if (const TArray<int32>* Lines = AnalysisData.WidgetUsageLinesMap.Find(WidgetKey))
		{
			Node->UsageLines = *Lines;
		}
	}

	// Name Lookup 상태 적용
	if (AnalysisData.NameLookupWidgets.Contains(WidgetKey))
	{
		Node->bUsedInCpp = true;
		if (const FString* ExpectedTypeName = AnalysisData.NameLookupExpectedTypeMap.Find(WidgetKey))
		{
			if (!ExpectedTypeName->IsEmpty())
			{
				Node->ExpectedBindClassName = *ExpectedTypeName;
				if (UClass* ExpectedClass = FWidgetTreeBuilder::ResolveNativeWidgetClassFromCppName(*ExpectedTypeName))
				{
					Node->ExpectedBindClass = ExpectedClass;
					if (UClass* ActualClass = Node->WidgetClass.Get())
					{
						Node->bHasClassMismatch = !ActualClass->IsChildOf(ExpectedClass);
					}
				}
			}
		}
		// Missing 판정은 외부에서 UMG 위젯 목록과 비교하여 설정
	}

	// 슬롯 정보 적용
	if (const FString* SlotSimpleName = AnalysisData.SlotUsageMap.Find(WidgetKey))
	{
		Node->bIsContainer = true;
		Node->SlotSimpleName = *SlotSimpleName;
	}
	if (const FString* SlotFullClass = AnalysisData.SlotFullClassMap.Find(WidgetKey))
	{
		Node->SlotFullClassName = *SlotFullClass;
	}
	if (const TArray<int32>* SlotLines = AnalysisData.SlotUsageLinesMap.Find(WidgetKey))
	{
		Node->SlotUsageLines = *SlotLines;
	}

	// 블루프린트 사용 정보 적용
	if (AnalysisData.BlueprintUsedWidgets.Contains(WidgetKey))
	{
		Node->bUsedInBlueprint = true;
	}
	if (AnalysisData.BlueprintWidgetTreeReferencedWidgets.Contains(WidgetKey))
	{
		Node->bUsedInBlueprint = true;
		Node->bUsedInBlueprintWidgetTreeReference = true;
	}

	// 애니메이션 가시성 제어 정보 적용
	if (const FWidgetAnimVisibilityData* AnimVisData = AnalysisData.AnimVisibilityResult.WidgetVisibilityMap.Find(WidgetKey))
	{
		Node->AnimVisibilityData = *AnimVisData;
	}

	// C++ 가시성 제어 정보 적용
	if (AnalysisData.CppVisibilityControlledWidgets.Contains(WidgetKey))
	{
		Node->bHasCppVisibilityControl = true;
		if (const TArray<FCppVisibilityControlInfo>* VisControls = AnalysisData.CppVisibilityControlMap.Find(WidgetKey))
		{
			Node->CppVisibilityControlLines.Empty();
			for (const FCppVisibilityControlInfo& Info : *VisControls)
			{
				Node->CppVisibilityControlLines.AddUnique(Info.LineNumber);
			}
			Node->CppVisibilityControlLines.Sort();
		}
	}

	// Blueprint 가시성 제어 정보 적용
	if (AnalysisData.BlueprintVisibilityControlledWidgets.Contains(WidgetKey))
	{
		Node->bHasBlueprintVisibilityControl = true;
	}

	if (AnalysisData.CppTextControlledWidgets.Contains(WidgetKey))
	{
		Node->bHasCppTextControl = true;
	}
	if (AnalysisData.BlueprintTextControlledWidgets.Contains(WidgetKey))
	{
		Node->bHasBlueprintTextControl = true;
	}
	if (AnalysisData.HardcodedTextControlledWidgets.Contains(WidgetKey))
	{
		Node->bHasHardcodedTextControl = true;
	}
	if (const TArray<FTextControlUsageInfo>* TextControls = AnalysisData.TextControlMap.Find(WidgetKey))
	{
		Node->TextControlUsages = *TextControls;
	}

	// 애니메이션 노드 처리
	if (Node->bIsAnimation)
	{
		if (AnalysisData.UsedAnimations.Contains(WidgetKey))
		{
			Node->bUsedInCppAnimation = true;

			if (const TArray<int32>* AnimLines = AnalysisData.AnimationUsageLinesMap.Find(WidgetKey))
			{
				Node->UsageLines = *AnimLines;
			}
		}

		// 블루프린트 애니메이션 사용
		if (AnalysisData.BlueprintUsedAnimations.Contains(WidgetKey))
		{
			Node->bUsedInBlueprint = true;
		}
	}

	// 자식 노드 재귀 처리
	for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
	{
		ApplyAnalysisToNodeRecursive(Child);
	}
}

void FWidgetAnalyzer::InvalidateCache()
{
	AnalysisData.Reset();
}

bool FWidgetAnalyzer::IsCacheValid(UWidgetBlueprint* WidgetBP) const
{
	return IsCacheValid(WidgetBP, false);
}

bool FWidgetAnalyzer::IsCacheValid(UWidgetBlueprint* WidgetBP, bool bIncludeParentCpp) const
{
	if (!WidgetBP || !AnalysisData.bIsLoaded)
	{
		return false;
	}

	if (AnalysisData.bIncludedParentCpp != bIncludeParentCpp)
	{
		return false;
	}

	if (AnalysisData.AnalyzedCppFilePaths.Num() == 0)
	{
		return false;
	}

	for (const FString& CppPath : AnalysisData.AnalyzedCppFilePaths)
	{
		const FDateTime* CachedTime = AnalysisData.AnalyzedCppFileModifiedMap.Find(CppPath);
		if (!CachedTime || IFileManager::Get().GetTimeStamp(*CppPath) != *CachedTime)
		{
			return false;
		}
	}

	for (const FString& HeaderPath : AnalysisData.AnalyzedHeaderFilePaths)
	{
		const FDateTime* CachedTime = AnalysisData.AnalyzedHeaderFileModifiedMap.Find(HeaderPath);
		if (!CachedTime || IFileManager::Get().GetTimeStamp(*HeaderPath) != *CachedTime)
		{
			return false;
		}
	}

	return true;
}

FString FWidgetAnalyzer::FindCppFileForBlueprint(UWidgetBlueprint* WidgetBP)
{
	return FCppParserUtils::FindCppFileForBlueprint(WidgetBP);
}

void FWidgetAnalyzer::ParseHeaderBindWidgets(const FString& HeaderPath)
{
	AnalysisData.HeaderBindWidgets.Empty();

	FString HeaderContent;
	if (!FFileHelper::LoadFileToString(HeaderContent, *HeaderPath))
	{
		return;
	}

	// 라인 단위 처리
	TArray<FString> Lines = FCppParserUtils::SplitLines(HeaderContent);

	// UPROPERTY 라인을 찾은 후 다음 변수 선언 라인에서 이름을 추출합니다.
	// 패턴:
	//   UPROPERTY(..., meta=(BindWidget), ...)
	//   TObjectPtr<UButton> MyButton;
	// 또는:
	//   UPROPERTY(Transient, meta=(BindWidgetAnim))
	//   TObjectPtr<UWidgetAnimation> Anim_FadeIn;

	bool bPendingBindWidget = false;
	bool bPendingOptional = false;
	bool bPendingAnim = false;

	for (const FString& RawLine : Lines)
	{
		FString Line = FCppParserUtils::RemoveComments(RawLine).TrimStartAndEnd();

		if (Line.IsEmpty())
		{
			continue;
		}

		// UPROPERTY 라인 감지
		if (Line.Contains(TEXT("UPROPERTY")))
		{
			bPendingBindWidget = false;
			bPendingOptional = false;
			bPendingAnim = false;

			if (Line.Contains(TEXT("BindWidgetAnimOptional")))
			{
				bPendingAnim = true;
				bPendingOptional = true;
				bPendingBindWidget = true;
			}
			else if (Line.Contains(TEXT("BindWidgetAnim")))
			{
				bPendingAnim = true;
				bPendingBindWidget = true;
			}
			else if (Line.Contains(TEXT("BindWidgetOptional")))
			{
				bPendingOptional = true;
				bPendingBindWidget = true;
			}
			else if (Line.Contains(TEXT("BindWidget")))
			{
				bPendingBindWidget = true;
			}
			continue;
		}

		// UPROPERTY 이후 변수 선언 라인 파싱
		if (bPendingBindWidget && Line.Contains(TEXT(";")))
		{
			FWidgetAnalysisData::FHeaderBindWidgetInfo Info;
			Info.bIsOptional = bPendingOptional;
			Info.bIsAnim = bPendingAnim;

			// 변수 이름 추출: 세미콜론 앞의 마지막 토큰
			// 예: TObjectPtr<UButton> MyButton;
			// 예: UButton* MyButton;
			// 예: class UWidgetAnimation* Anim_FadeIn;
			FString DeclLine = Line;
			DeclLine.RemoveFromEnd(TEXT(";"));
			DeclLine = DeclLine.TrimEnd();

			// "= nullptr" 등 초기화 표현 제거
			int32 EqualIdx = INDEX_NONE;
			if (DeclLine.FindChar(TEXT('='), EqualIdx))
			{
				DeclLine = DeclLine.Left(EqualIdx).TrimEnd();
			}

			// 마지막 공백 이후가 변수 이름
			int32 LastSpaceIdx = INDEX_NONE;
			DeclLine.FindLastChar(TEXT(' '), LastSpaceIdx);
			int32 LastTabIdx = INDEX_NONE;
			DeclLine.FindLastChar(TEXT('\t'), LastTabIdx);
			int32 NameStartIdx = FMath::Max(LastSpaceIdx, LastTabIdx) + 1;

			if (NameStartIdx > 0 && NameStartIdx < DeclLine.Len())
			{
				// 포인터 기호 제거
				FString VarName = DeclLine.Mid(NameStartIdx);
				VarName.RemoveFromStart(TEXT("*"));

				if (!VarName.IsEmpty())
				{
					Info.VariableName = VarName;

					// 클래스 이름 추출: TObjectPtr<ClassName> 또는 ClassName*
					FString TypePart = DeclLine.Left(NameStartIdx).TrimEnd();

					// TObjectPtr<UButton> 패턴
					int32 OpenBracket = INDEX_NONE;
					int32 CloseBracket = INDEX_NONE;
					if (TypePart.FindChar(TEXT('<'), OpenBracket) && TypePart.FindChar(TEXT('>'), CloseBracket))
					{
						Info.ClassName = TypePart.Mid(OpenBracket + 1, CloseBracket - OpenBracket - 1).TrimStartAndEnd();
					}
					else
					{
						// UButton* 패턴 - 포인터 기호와 class 키워드 제거
						TypePart.RemoveFromEnd(TEXT("*"));
						TypePart = TypePart.TrimEnd();
						TypePart.RemoveFromStart(TEXT("class "));
						TypePart = TypePart.TrimStartAndEnd();
						Info.ClassName = TypePart;
					}

					AnalysisData.HeaderBindWidgets.Add(Info);
				}
			}

			bPendingBindWidget = false;
			bPendingOptional = false;
			bPendingAnim = false;
		}
		else if (bPendingBindWidget && !Line.StartsWith(TEXT("UPROPERTY")) && !Line.StartsWith(TEXT("/")))
		{
			// UPROPERTY 다음에 변수 선언이 바로 오지 않는 경우 (빈 줄이 아닌 다른 내용)
			// 멀티라인 UPROPERTY일 수 있으므로 세미콜론이 없으면 계속 대기
		}
	}

	if (bEnableDebugLogs && AnalysisData.HeaderBindWidgets.Num() > 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("[WidgetAnalyzer] Parsed %d BindWidget declarations from header: %s"),
			AnalysisData.HeaderBindWidgets.Num(), *FPaths::GetCleanFilename(HeaderPath));
		for (const auto& Info : AnalysisData.HeaderBindWidgets)
		{
			UE_LOG(LogTemp, Warning, TEXT("  - %s (%s) %s%s"),
				*Info.VariableName, *Info.ClassName,
				Info.bIsOptional ? TEXT("[Optional]") : TEXT(""),
				Info.bIsAnim ? TEXT("[Anim]") : TEXT(""));
		}
	}
}

void FWidgetAnalyzer::AnalyzeBlueprintUsage(
	UWidgetBlueprint* WidgetBP,
	const TSet<FString>& BindWidgetNames,
	const TSet<FString>& BindAnimNames,
	bool bAnalyzeTextControls)
{
	if (!WidgetBP)
	{
		return;
	}

	FBlueprintUsageAnalyzer BPAnalyzer;
	BPAnalyzer.SetDebugLogsEnabled(bEnableDebugLogs);

	TSet<FString> WidgetTreeNames;
	CollectAvailableWidgetNames(WidgetBP, WidgetTreeNames);

	TSet<FString> BlueprintWidgetCandidateNames = BindWidgetNames;
	for (const FString& WidgetTreeName : WidgetTreeNames)
	{
		BlueprintWidgetCandidateNames.Add(WidgetTreeName);
	}

	FBlueprintUsageResult Result = BPAnalyzer.Analyze(WidgetBP, BlueprintWidgetCandidateNames, BindAnimNames, bAnalyzeTextControls);

	AnalysisData.BlueprintUsedWidgets = MoveTemp(Result.UsedWidgetNames);
	AnalysisData.BlueprintWidgetTreeReferencedWidgets.Empty();
	for (const FString& WidgetName : AnalysisData.BlueprintUsedWidgets)
	{
		if (!BindWidgetNames.Contains(WidgetName) && WidgetTreeNames.Contains(WidgetName))
		{
			AnalysisData.BlueprintWidgetTreeReferencedWidgets.Add(WidgetName);
		}
	}
	AnalysisData.BlueprintUsedAnimations = MoveTemp(Result.UsedAnimationNames);
	AnalysisData.BlueprintWidgetUsageContextsMap = MoveTemp(Result.WidgetUsageContexts);
	AnalysisData.BlueprintAnimationUsageContextsMap = MoveTemp(Result.AnimationUsageContexts);
	AnalysisData.BlueprintVisibilityControlledWidgets = MoveTemp(Result.VisibilityControlledWidgets);
	AnalysisData.bBlueprintUsageAnalyzed = true;
	AnalysisData.bBlueprintUsageAnalyzedTextControls = bAnalyzeTextControls;

	if (!bAnalyzeTextControls)
	{
		return;
	}

	{
		AnalysisData.BlueprintTextControlledWidgets.Empty();
		for (auto It = AnalysisData.TextControlMap.CreateIterator(); It; ++It)
		{
			It.Value().RemoveAll([](const FTextControlUsageInfo& TextControl)
			{
				return TextControl.Source == ETextControlSource::Blueprint;
			});

			if (It.Value().IsEmpty())
			{
				It.RemoveCurrent();
			}
		}

		for (FTextControlUsageInfo& TextControl : Result.TextControls)
		{
			TextControl.Source = ETextControlSource::Blueprint;
			AnalysisData.BlueprintTextControlledWidgets.Add(TextControl.WidgetKey);
			AnalysisData.TextControlMap.FindOrAdd(TextControl.WidgetKey).Add(TextControl);
		}

		AnalysisData.HardcodedTextControlledWidgets.Empty();
		for (auto& Pair : AnalysisData.TextControlMap)
		{
			SortAndUniqueTextControls(Pair.Value);
			for (const FTextControlUsageInfo& TextControl : Pair.Value)
			{
				if (TextControl.bHardcodedLiteral)
				{
					AnalysisData.HardcodedTextControlledWidgets.Add(Pair.Key);
					break;
				}
			}
		}
	}
}

void FWidgetAnalyzer::AnalyzeAnimationVisibility(UWidgetBlueprint* WidgetBP)
{
	if (!WidgetBP)
	{
		return;
	}

	FAnimationVisibilityAnalyzer AnimVisAnalyzer;
	AnimVisAnalyzer.SetDebugLogsEnabled(bEnableDebugLogs);

	AnalysisData.AnimVisibilityResult = AnimVisAnalyzer.Analyze(WidgetBP);
}

void FWidgetAnalyzer::AnalyzeAnimationVisibilityOnly(
	UWidgetBlueprint* WidgetBP,
	bool bAnalyzeTextControls,
	bool bForceBlueprintUsageRefresh)
{
	// C++ 코드 유무와 관계없이 애니메이션 가시성 분석만 실행
	AnalyzeAnimationVisibility(WidgetBP);

	if (!WidgetBP)
	{
		return;
	}

	const bool bNeedsBlueprintUsageAnalysis =
		bForceBlueprintUsageRefresh ||
		!AnalysisData.bBlueprintUsageAnalyzed ||
		(bAnalyzeTextControls && !AnalysisData.bBlueprintUsageAnalyzedTextControls);
	if (!bNeedsBlueprintUsageAnalysis)
	{
		return;
	}

	TSet<FString> BindWidgetNames;
	TSet<FString> BindAnimNames;
	if (UClass* GeneratedClass = WidgetBP->GeneratedClass)
	{
		for (TFieldIterator<FProperty> PropIt(GeneratedClass, EFieldIteratorFlags::IncludeSuper); PropIt; ++PropIt)
		{
			FProperty* Property = *PropIt;
			if (Property->HasMetaData(TEXT("BindWidget")) || Property->HasMetaData(TEXT("BindWidgetOptional")))
			{
				if (FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Property))
				{
					if (ObjProp->PropertyClass && ObjProp->PropertyClass->IsChildOf(UWidget::StaticClass()))
					{
						BindWidgetNames.Add(Property->GetName());
					}
				}
			}
			else if (Property->HasMetaData(TEXT("BindWidgetAnim")) || Property->HasMetaData(TEXT("BindWidgetAnimOptional")))
			{
				if (FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Property))
				{
					if (ObjProp->PropertyClass && ObjProp->PropertyClass->IsChildOf(UWidgetAnimation::StaticClass()))
					{
						BindAnimNames.Add(Property->GetName());
					}
				}
			}
		}
	}

	AnalyzeBlueprintUsage(WidgetBP, BindWidgetNames, BindAnimNames, bAnalyzeTextControls);
}
