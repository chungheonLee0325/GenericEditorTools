// Copyright Epic Games, Inc. All Rights Reserved.

#include "Analysis/UEDefaultPatternDetector.h"
#include "Utils/CppParserUtils.h"
#include "Internationalization/Regex.h"

namespace
{
	bool IsLikelyUEDefaultTextWrapperMethod(const FString& MethodName)
	{
		return MethodName.StartsWith(TEXT("Set"))
			&& MethodName.Contains(TEXT("Text"))
			&& !MethodName.Contains(TEXT("Color"))
			&& !MethodName.Contains(TEXT("Font"))
			&& !MethodName.Contains(TEXT("Style"));
	}

	bool IsUEDefaultTextControlMethod(const FString& MethodName)
	{
		return MethodName == TEXT("SetText")
			|| MethodName == TEXT("SetInnerText")
			|| MethodName == TEXT("SetRichText")
			|| MethodName == TEXT("SetEditableText")
			|| MethodName == TEXT("SetTextAsNumber")
			|| IsLikelyUEDefaultTextWrapperMethod(MethodName);
	}

	int32 GetLineNumberAtOffset(const FString& Content, int32 Offset)
	{
		int32 LineNumber = 1;
		for (int32 Index = 0; Index < FMath::Min(Offset, Content.Len()); ++Index)
		{
			if (Content[Index] == TEXT('\n'))
			{
				++LineNumber;
			}
		}
		return LineNumber;
	}

	void RegisterLiteralNameConstant(
		const FString& Identifier,
		const FString& Value,
		TMap<FString, FString>& OutConstants,
		TSet<FString>& OutAmbiguousConstants)
	{
		if (OutAmbiguousConstants.Contains(Identifier))
		{
			return;
		}
		if (const FString* Existing = OutConstants.Find(Identifier))
		{
			if (*Existing != Value)
			{
				OutConstants.Remove(Identifier);
				OutAmbiguousConstants.Add(Identifier);
			}
			return;
		}
		OutConstants.Add(Identifier, Value);
	}

	void CollectLiteralNameConstants(
		const FString& Content,
		const FString& CodeMask,
		TMap<FString, FString>& OutConstants,
		TSet<FString>& OutAmbiguousConstants)
	{
		const FRegexPattern AssignmentPattern(
			TEXT("\\b(?:static\\s+)?const\\s+FName\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*=\\s*(?:FName\\s*\\(\\s*)?TEXT\\s*\\(\\s*\"([^\"]+)\"\\s*\\)\\s*\\)?\\s*;"));
		FRegexMatcher AssignmentMatcher(AssignmentPattern, Content);
		while (AssignmentMatcher.FindNext())
		{
			if (CodeMask.IsValidIndex(AssignmentMatcher.GetMatchBeginning())
				&& !FChar::IsWhitespace(CodeMask[AssignmentMatcher.GetMatchBeginning()]))
			{
				RegisterLiteralNameConstant(
					AssignmentMatcher.GetCaptureGroup(1),
					AssignmentMatcher.GetCaptureGroup(2),
					OutConstants,
					OutAmbiguousConstants);
			}
		}

		const FRegexPattern ConstructorPattern(
			TEXT("\\b(?:static\\s+)?const\\s+FName\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*\\(\\s*TEXT\\s*\\(\\s*\"([^\"]+)\"\\s*\\)\\s*\\)\\s*;"));
		FRegexMatcher ConstructorMatcher(ConstructorPattern, Content);
		while (ConstructorMatcher.FindNext())
		{
			if (CodeMask.IsValidIndex(ConstructorMatcher.GetMatchBeginning())
				&& !FChar::IsWhitespace(CodeMask[ConstructorMatcher.GetMatchBeginning()]))
			{
				RegisterLiteralNameConstant(
					ConstructorMatcher.GetCaptureGroup(1),
					ConstructorMatcher.GetCaptureGroup(2),
					OutConstants,
					OutAmbiguousConstants);
			}
		}
	}

	bool ExtractFirstArgument(
		const FString& Content,
		const FString& CodeMask,
		int32 ArgumentStart,
		FString& OutArgument)
	{
		int32 ParenthesisDepth = 0;
		for (int32 Index = ArgumentStart; Index < CodeMask.Len(); ++Index)
		{
			const TCHAR Character = CodeMask[Index];
			if (Character == TEXT('('))
			{
				++ParenthesisDepth;
			}
			else if (Character == TEXT(')'))
			{
				if (ParenthesisDepth == 0)
				{
					OutArgument = Content.Mid(ArgumentStart, Index - ArgumentStart).TrimStartAndEnd();
					return true;
				}
				--ParenthesisDepth;
			}
			else if (Character == TEXT(',') && ParenthesisDepth == 0)
			{
				OutArgument = Content.Mid(ArgumentStart, Index - ArgumentStart).TrimStartAndEnd();
				return true;
			}
		}
		return false;
	}

	bool MatchWholeExpression(const FString& Expression, const FRegexPattern& Pattern, FString& OutCapture)
	{
		FRegexMatcher Matcher(Pattern, Expression);
		if (!Matcher.FindNext() || Matcher.GetMatchBeginning() != 0 || Matcher.GetMatchEnding() != Expression.Len())
		{
			return false;
		}
		OutCapture = Matcher.GetCaptureGroup(1);
		return true;
	}

	bool ResolveWidgetName(
		const FString& Argument,
		const TMap<FString, FString>& LiteralConstants,
		const TSet<FString>& AmbiguousConstants,
		FString& OutWidgetName)
	{
		const FString TrimmedArgument = Argument.TrimStartAndEnd();
		if (MatchWholeExpression(
			TrimmedArgument,
			FRegexPattern(TEXT("^TEXT\\s*\\(\\s*\"([^\"]+)\"\\s*\\)$")),
			OutWidgetName))
		{
			return true;
		}
		if (MatchWholeExpression(
			TrimmedArgument,
			FRegexPattern(TEXT("^FName\\s*\\(\\s*TEXT\\s*\\(\\s*\"([^\"]+)\"\\s*\\)\\s*\\)$")),
			OutWidgetName))
		{
			return true;
		}
		if (MatchWholeExpression(
			TrimmedArgument,
			FRegexPattern(TEXT("^FName\\s*\\(\\s*\"([^\"]+)\"\\s*\\)$")),
			OutWidgetName))
		{
			return true;
		}

		FString Identifier;
		if (MatchWholeExpression(
			TrimmedArgument,
			FRegexPattern(TEXT("^([A-Za-z_][A-Za-z0-9_]*)$")),
			Identifier)
			&& !AmbiguousConstants.Contains(Identifier))
		{
			if (const FString* LiteralValue = LiteralConstants.Find(Identifier))
			{
				OutWidgetName = *LiteralValue;
				return true;
			}
		}
		return false;
	}

	bool ResolveEnclosingCastType(const FString& CodeMask, int32 TokenStart, FString& OutTypeName)
	{
		const FString Prefix = CodeMask.Left(FMath::Clamp(TokenStart, 0, CodeMask.Len()));
		const FRegexPattern CastPattern(
			TEXT("\\bCast(?:Checked)?\\s*<\\s*([A-Za-z_][A-Za-z0-9_:]*)\\s*>\\s*\\(\\s*(?:this\\s*->\\s*)?$"));
		FRegexMatcher CastMatcher(CastPattern, Prefix);
		if (!CastMatcher.FindNext())
		{
			return false;
		}

		OutTypeName = CastMatcher.GetCaptureGroup(1);
		return !OutTypeName.IsEmpty();
	}

	int32 SkipWhitespaceBackward(const FString& Content, int32 Index)
	{
		while (Index >= 0 && FChar::IsWhitespace(Content[Index]))
		{
			--Index;
		}
		return Index;
	}

	bool HasAllowedReceiver(const FString& CodeMask, int32 TokenStart)
	{
		int32 Previous = SkipWhitespaceBackward(CodeMask, TokenStart - 1);
		if (Previous < 0)
		{
			return true;
		}
		if (Previous >= 1 && CodeMask[Previous - 1] == TEXT('-') && CodeMask[Previous] == TEXT('>'))
		{
			const int32 ReceiverEnd = SkipWhitespaceBackward(CodeMask, Previous - 2);
			int32 ReceiverStart = ReceiverEnd;
			while (ReceiverStart >= 0
				&& (FChar::IsAlnum(CodeMask[ReceiverStart]) || CodeMask[ReceiverStart] == TEXT('_')))
			{
				--ReceiverStart;
			}
			return CodeMask.Mid(ReceiverStart + 1, ReceiverEnd - ReceiverStart) == TEXT("this");
		}
		return CodeMask[Previous] != TEXT('.') && CodeMask[Previous] != TEXT(':');
	}

	void AddUniqueUsage(FCppAnalysisResult& OutResult, FWidgetUsageInfo&& Usage)
	{
		if (!OutResult.WidgetUsages.Contains(Usage))
		{
			OutResult.WidgetUsages.Add(MoveTemp(Usage));
		}
	}

	void RegisterWidgetVariableType(
		const FString& VariableName,
		const FString& WidgetTypeName,
		TMap<FString, FString>& OutVariableTypes,
		TSet<FString>& OutAmbiguousVariables)
	{
		if (VariableName.IsEmpty() || WidgetTypeName.IsEmpty() || OutAmbiguousVariables.Contains(VariableName))
		{
			return;
		}

		if (const FString* ExistingType = OutVariableTypes.Find(VariableName))
		{
			if (*ExistingType != WidgetTypeName)
			{
				OutVariableTypes.Remove(VariableName);
				OutAmbiguousVariables.Add(VariableName);
			}
			return;
		}

		OutVariableTypes.Add(VariableName, WidgetTypeName);
	}

	void CollectWidgetVariableTypes(
		const FString& CodeMask,
		TMap<FString, FString>& OutVariableTypes,
		TSet<FString>& OutAmbiguousVariables)
	{
		const FRegexPattern RawPointerPattern(
			TEXT("\\b((?:[A-Za-z_][A-Za-z0-9_]*::)*U[A-Za-z0-9_]*)\\s*\\*+\\s*([A-Za-z_][A-Za-z0-9_]*)\\b"));
		FRegexMatcher RawPointerMatcher(RawPointerPattern, CodeMask);
		while (RawPointerMatcher.FindNext())
		{
			RegisterWidgetVariableType(
				RawPointerMatcher.GetCaptureGroup(2),
				RawPointerMatcher.GetCaptureGroup(1),
				OutVariableTypes,
				OutAmbiguousVariables);
		}

		const FRegexPattern ObjectPointerPattern(
			TEXT("\\bTObjectPtr\\s*<\\s*((?:[A-Za-z_][A-Za-z0-9_]*::)*U[A-Za-z0-9_]*)\\s*>\\s*([A-Za-z_][A-Za-z0-9_]*)\\b"));
		FRegexMatcher ObjectPointerMatcher(ObjectPointerPattern, CodeMask);
		while (ObjectPointerMatcher.FindNext())
		{
			RegisterWidgetVariableType(
				ObjectPointerMatcher.GetCaptureGroup(2),
				ObjectPointerMatcher.GetCaptureGroup(1),
				OutVariableTypes,
				OutAmbiguousVariables);
		}

		const FRegexPattern ConstructorAssignmentPattern(
			TEXT("\\b([A-Za-z_][A-Za-z0-9_]*)\\s*=\\s*(?:(?:CreateWidget(?:Deferred)?|NewObject)\\s*<\\s*([A-Za-z_][A-Za-z0-9_:]*)\\s*>|(?:this\\s*->\\s*)?WidgetTree\\s*->\\s*ConstructWidget\\s*<\\s*([A-Za-z_][A-Za-z0-9_:]*)\\s*>)"));
		FRegexMatcher ConstructorAssignmentMatcher(ConstructorAssignmentPattern, CodeMask);
		while (ConstructorAssignmentMatcher.FindNext())
		{
			FString WidgetTypeName = ConstructorAssignmentMatcher.GetCaptureGroup(2);
			if (WidgetTypeName.IsEmpty())
			{
				WidgetTypeName = ConstructorAssignmentMatcher.GetCaptureGroup(3);
			}
			RegisterWidgetVariableType(
				ConstructorAssignmentMatcher.GetCaptureGroup(1),
				WidgetTypeName,
				OutVariableTypes,
				OutAmbiguousVariables);
		}
	}

	bool ResolveDynamicWidgetType(
		const FString& Argument,
		const TMap<FString, FString>& VariableTypes,
		const TSet<FString>& AmbiguousVariables,
		FString& OutWidgetTypeName)
	{
		const FString TrimmedArgument = Argument.TrimStartAndEnd();
		const FRegexPattern DirectConstructorPattern(
			TEXT("^(?:CreateWidget(?:Deferred)?|NewObject)\\s*<\\s*([A-Za-z_][A-Za-z0-9_:]*)\\s*>\\s*\\("));
		FRegexMatcher DirectConstructorMatcher(DirectConstructorPattern, TrimmedArgument);
		if (DirectConstructorMatcher.FindNext())
		{
			OutWidgetTypeName = DirectConstructorMatcher.GetCaptureGroup(1);
			return true;
		}

		const FRegexPattern TreeConstructorPattern(
			TEXT("^(?:this\\s*->\\s*)?WidgetTree\\s*->\\s*ConstructWidget\\s*<\\s*([A-Za-z_][A-Za-z0-9_:]*)\\s*>\\s*\\("));
		FRegexMatcher TreeConstructorMatcher(TreeConstructorPattern, TrimmedArgument);
		if (TreeConstructorMatcher.FindNext())
		{
			OutWidgetTypeName = TreeConstructorMatcher.GetCaptureGroup(1);
			return true;
		}

		FString VariableName;
		if (!MatchWholeExpression(
			TrimmedArgument,
			FRegexPattern(TEXT("^([A-Za-z_][A-Za-z0-9_]*)$")),
			VariableName)
			|| AmbiguousVariables.Contains(VariableName))
		{
			return false;
		}

		if (const FString* VariableType = VariableTypes.Find(VariableName))
		{
			OutWidgetTypeName = *VariableType;
			return true;
		}
		return false;
	}

	void FindNameLookupPatterns(const FString& Content, FCppAnalysisResult& OutResult)
	{
		const FString NormalizedContent = FCppParserUtils::NormalizeLineEndings(Content);
		const FString CodeMask = FCppParserUtils::BuildLexicalCodeMask(NormalizedContent);
		TMap<FString, FString> LiteralConstants;
		TSet<FString> AmbiguousConstants;
		CollectLiteralNameConstants(
			NormalizedContent,
			CodeMask,
			LiteralConstants,
			AmbiguousConstants);

		const FRegexPattern GetWidgetFromNamePattern(TEXT("\\bGetWidgetFromName\\s*\\("));
		const FRegexPattern WidgetTreeFindPattern(
			TEXT("\\bWidgetTree\\s*->\\s*FindWidget\\s*(?:<\\s*([A-Za-z_][A-Za-z0-9_:]*)\\s*>)?\\s*\\("));

		auto CollectMatches = [&](const FRegexPattern& Pattern, const FString& FunctionName, bool bHasTypeCapture)
		{
			FRegexMatcher Matcher(Pattern, CodeMask);
			while (Matcher.FindNext())
			{
				if (!HasAllowedReceiver(CodeMask, Matcher.GetMatchBeginning()))
				{
					continue;
				}
				FString Argument;
				if (!ExtractFirstArgument(NormalizedContent, CodeMask, Matcher.GetMatchEnding(), Argument))
				{
					continue;
				}
				FString WidgetName;
				if (!ResolveWidgetName(Argument, LiteralConstants, AmbiguousConstants, WidgetName))
				{
					continue;
				}

				FWidgetUsageInfo Usage;
				Usage.WidgetKey = WidgetName;
				Usage.ExplicitType = bHasTypeCapture ? Matcher.GetCaptureGroup(1) : FString();
				if (!bHasTypeCapture)
				{
					ResolveEnclosingCastType(CodeMask, Matcher.GetMatchBeginning(), Usage.ExplicitType);
				}
				Usage.LookupFunction = FunctionName;
				Usage.LineNumber = GetLineNumberAtOffset(NormalizedContent, Matcher.GetMatchBeginning());
				Usage.UsageType = EWidgetUsageType::NameLookup;
				AddUniqueUsage(OutResult, MoveTemp(Usage));
			}
		};

		CollectMatches(GetWidgetFromNamePattern, TEXT("GetWidgetFromName"), false);
		CollectMatches(WidgetTreeFindPattern, TEXT("WidgetTree->FindWidget"), true);
	}

}

FCppAnalysisResult FUEDefaultPatternDetector::Analyze(const FString& CppContent, const TSet<FString>* BindWidgetNames)
{
	FCppAnalysisResult Result;

	// BindWidget 멤버 접근 패턴 (BindWidgetNames가 제공된 경우에만)
	if (BindWidgetNames && BindWidgetNames->Num() > 0)
	{
		FindBindWidgetMemberPatterns(CppContent, *BindWidgetNames, Result);
		FindVisibilityControlPatterns(CppContent, *BindWidgetNames, Result);
		FindDynamicWidgetUsagePatterns(CppContent, *BindWidgetNames, Result);
		if (bAnalyzeTextControls)
		{
			FindTextControlPatterns(CppContent, *BindWidgetNames, Result);
		}
	}

	// 표준 애니메이션 패턴
	FindStandardAnimationPatterns(CppContent, Result);
	FindNameLookupPatterns(CppContent, Result);

	return Result;
}

void FUEDefaultPatternDetector::FindDynamicWidgetUsagePatterns(
	const FString& CppContent,
	const TSet<FString>& BindWidgetNames,
	FCppAnalysisResult& OutResult)
{
	if (BindWidgetNames.Num() == 0)
	{
		return;
	}

	const FString NormalizedContent = FCppParserUtils::NormalizeLineEndings(CppContent);
	const FString CodeMask = FCppParserUtils::BuildLexicalCodeMask(NormalizedContent);
	TMap<FString, FString> VariableTypes;
	TSet<FString> AmbiguousVariables;
	CollectWidgetVariableTypes(CodeMask, VariableTypes, AmbiguousVariables);

	const FRegexPattern DynamicAddPattern(
		TEXT("\\b(?:this\\s*->\\s*)?([A-Za-z_][A-Za-z0-9_]*)\\s*(?:\\.\\s*Get\\s*\\(\\s*\\)\\s*)?->\\s*(AddChild(?:To[A-Za-z0-9_]*)?|SetContent)\\s*\\("));
	FRegexMatcher Matcher(DynamicAddPattern, CodeMask);
	while (Matcher.FindNext())
	{
		if (!HasAllowedReceiver(CodeMask, Matcher.GetMatchBeginning()))
		{
			continue;
		}

		const FString ContainerName = Matcher.GetCaptureGroup(1);
		if (!BindWidgetNames.Contains(ContainerName))
		{
			continue;
		}

		FString Argument;
		if (!ExtractFirstArgument(NormalizedContent, CodeMask, Matcher.GetMatchEnding(), Argument))
		{
			continue;
		}

		FString WidgetTypeName;
		if (!ResolveDynamicWidgetType(Argument, VariableTypes, AmbiguousVariables, WidgetTypeName))
		{
			continue;
		}

		FDynamicWidgetUsageInfo Usage;
		Usage.ContainerName = ContainerName;
		Usage.WidgetTypeName = WidgetTypeName;
		Usage.MethodName = Matcher.GetCaptureGroup(2);
		Usage.LineNumber = GetLineNumberAtOffset(NormalizedContent, Matcher.GetMatchBeginning());
		OutResult.DynamicWidgetUsages.AddUnique(MoveTemp(Usage));
	}
}

void FUEDefaultPatternDetector::FindBindWidgetMemberPatterns(const FString& CppContent, const TSet<FString>& BindWidgetNames, FCppAnalysisResult& OutResult)
{
	if (BindWidgetNames.Num() == 0)
	{
		return;
	}

	TArray<FString> Lines = FCppParserUtils::SplitLines(CppContent);

	for (int32 i = 0; i < Lines.Num(); ++i)
	{
		FString Line = Lines[i];
		const int32 LineNum = i + 1;
		const FString ProcessedLine = FCppParserUtils::RemoveComments(Line);

		for (const FString& Name : BindWidgetNames)
		{
			if (Name.IsEmpty())
			{
				continue;
			}

			// 패턴: WidgetName-> (멤버 접근)
			const FString PatternStr = FString::Printf(TEXT("\\b%s\\b\\s*->"), *Name);
			FRegexPattern Pattern(PatternStr);
			FRegexMatcher Matcher(Pattern, ProcessedLine);

			if (Matcher.FindNext())
			{
				FWidgetUsageInfo Info;
				Info.WidgetKey = Name;
				Info.LineNumber = LineNum;
				Info.UsageType = EWidgetUsageType::MemberAccess;
				OutResult.WidgetUsages.Add(Info);
			}
		}
	}
}

void FUEDefaultPatternDetector::FindStandardAnimationPatterns(const FString& CppContent, FCppAnalysisResult& OutResult)
{
	TArray<FString> Lines = FCppParserUtils::SplitLines(CppContent);

	// UUserWidget 표준 애니메이션 메서드
	TArray<FString> AnimationMethods = {
		TEXT("PlayAnimation"),
		TEXT("StopAnimation"),
		TEXT("PlayAnimationForward"),
		TEXT("PlayAnimationReverse"),
		TEXT("IsAnimationPlaying"),
		TEXT("SetAnimationCurrentTime"),
		TEXT("PauseAnimation"),
		TEXT("ReverseAnimation")
	};

	for (int32 LineIdx = 0; LineIdx < Lines.Num(); ++LineIdx)
	{
		FString Line = Lines[LineIdx];
		Line = FCppParserUtils::RemoveComments(Line);

		for (const FString& Method : AnimationMethods)
		{
			if (!Line.Contains(Method))
			{
				continue;
			}

			// 패턴: MethodName(AnimationName) 또는 MethodName( AnimationName )
			FString PatternStr = FString::Printf(TEXT("%s\\s*\\(\\s*(\\w+)"), *Method);
			FRegexPattern Pattern(PatternStr);
			FRegexMatcher Matcher(Pattern, Line);

			while (Matcher.FindNext())
			{
				FString AnimName = Matcher.GetCaptureGroup(1);

				FAnimationUsageInfo Info;
				Info.AnimationName = AnimName;
				Info.MethodName = Method;
				Info.LineNumber = LineIdx + 1;
				OutResult.AnimationUsages.Add(Info);
			}
		}
	}
}

void FUEDefaultPatternDetector::FindTextControlPatterns(const FString& CppContent, const TSet<FString>& BindWidgetNames, FCppAnalysisResult& OutResult)
{
	if (BindWidgetNames.Num() == 0)
	{
		return;
	}

	TArray<FString> Lines = FCppParserUtils::SplitLines(CppContent);

	TArray<FString> TextMethods = {
		TEXT("SetText"),
		TEXT("SetInnerText"),
		TEXT("SetRichText"),
		TEXT("SetEditableText"),
		TEXT("SetTextAsNumber")
	};

	for (int32 LineIdx = 0; LineIdx < Lines.Num(); ++LineIdx)
	{
		const FString ProcessedLine = FCppParserUtils::RemoveComments(Lines[LineIdx]);
		const int32 LineNum = LineIdx + 1;

		for (const FString& WidgetName : BindWidgetNames)
		{
			if (WidgetName.IsEmpty())
			{
				continue;
			}

			for (const FString& Method : TextMethods)
			{
				if (!IsUEDefaultTextControlMethod(Method))
				{
					continue;
				}
				if (!ProcessedLine.Contains(Method))
				{
					continue;
				}

				const FString PatternStr = FString::Printf(TEXT("\\b%s\\b\\s*->\\s*%s\\s*\\((.*)\\)"), *WidgetName, *Method);
				FRegexPattern Pattern(PatternStr);
				FRegexMatcher Matcher(Pattern, ProcessedLine);

				if (Matcher.FindNext())
				{
					FTextControlUsageInfo Info;
					Info.WidgetKey = WidgetName;
					Info.MethodName = Method;
					Info.ArgumentText = Matcher.GetCaptureGroup(1).TrimStartAndEnd();
					Info.LineNumber = LineNum;
					Info.Source = ETextControlSource::Cpp;
					ClassifyTextControlUsageArgument(Info);
					OutResult.TextControls.Add(Info);
				}
			}

			const FString WrapperPatternStr = FString::Printf(TEXT("\\b%s\\b\\s*->\\s*(Set\\w*Text\\w*)\\s*\\((.*)\\)"), *WidgetName);
			FRegexPattern WrapperPattern(WrapperPatternStr);
			FRegexMatcher WrapperMatcher(WrapperPattern, ProcessedLine);
			if (WrapperMatcher.FindNext())
			{
				const FString MethodName = WrapperMatcher.GetCaptureGroup(1);
				if (!TextMethods.Contains(MethodName) && IsUEDefaultTextControlMethod(MethodName))
				{
					FTextControlUsageInfo Info;
					Info.WidgetKey = WidgetName;
					Info.MethodName = MethodName;
					Info.ArgumentText = WrapperMatcher.GetCaptureGroup(2).TrimStartAndEnd();
					Info.LineNumber = LineNum;
					Info.Source = ETextControlSource::Cpp;
					ClassifyTextControlUsageArgument(Info);
					OutResult.TextControls.Add(Info);
				}
			}
		}
	}
}

void FUEDefaultPatternDetector::FindVisibilityControlPatterns(const FString& CppContent, const TSet<FString>& BindWidgetNames, FCppAnalysisResult& OutResult)
{
	if (BindWidgetNames.Num() == 0)
	{
		return;
	}

	TArray<FString> Lines = FCppParserUtils::SplitLines(CppContent);

	// 가시성 제어 메서드와 해당 타입
	struct FVisibilityMethod
	{
		FString MethodName;
		EVisibilityControlType ControlType;
	};

	TArray<FVisibilityMethod> VisibilityMethods = {
		{ TEXT("SetVisibility"), EVisibilityControlType::SetVisibility },
		{ TEXT("SetRenderOpacity"), EVisibilityControlType::SetRenderOpacity },
		{ TEXT("SetColorAndOpacity"), EVisibilityControlType::SetColorAndOpacity }
	};

	for (int32 LineIdx = 0; LineIdx < Lines.Num(); ++LineIdx)
	{
		FString Line = Lines[LineIdx];
		const int32 LineNum = LineIdx + 1;
		const FString ProcessedLine = FCppParserUtils::RemoveComments(Line);

		for (const FString& WidgetName : BindWidgetNames)
		{
			if (WidgetName.IsEmpty())
			{
				continue;
			}

			for (const FVisibilityMethod& Method : VisibilityMethods)
			{
				if (!ProcessedLine.Contains(Method.MethodName))
				{
					continue;
				}

				// 패턴: WidgetName->SetVisibility(...)
				FString PatternStr = FString::Printf(TEXT("\\b%s\\b\\s*->\\s*%s\\s*\\(([^)]+)\\)"), *WidgetName, *Method.MethodName);
				FRegexPattern Pattern(PatternStr);
				FRegexMatcher Matcher(Pattern, ProcessedLine);

				if (Matcher.FindNext())
				{
					FCppVisibilityControlInfo Info;
					Info.WidgetKey = WidgetName;
					Info.ControlType = Method.ControlType;
					Info.LineNumber = LineNum;
					Info.ValueText = Matcher.GetCaptureGroup(1).TrimStartAndEnd();
					OutResult.VisibilityControls.Add(Info);
				}
			}
		}
	}
}
