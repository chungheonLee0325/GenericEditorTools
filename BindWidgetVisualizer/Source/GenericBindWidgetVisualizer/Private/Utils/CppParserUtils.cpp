#include "Utils/CppParserUtils.h"

#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SourceCodeNavigation.h"
#include "WidgetBlueprint.h"

namespace
{
	bool NormalizeScannableSourcePath(FString& InOutPath)
	{
		if (InOutPath.IsEmpty())
		{
			return false;
		}

		InOutPath = FPaths::ConvertRelativePathToFull(InOutPath);
		FPaths::NormalizeFilename(InOutPath);
		if (!FPaths::FileExists(InOutPath))
		{
			return false;
		}

		FString ProjectDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		FString EngineDirectory = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
		FPaths::NormalizeDirectoryName(ProjectDirectory);
		FPaths::NormalizeDirectoryName(EngineDirectory);
		return FPaths::IsUnderDirectory(InOutPath, ProjectDirectory)
			|| !FPaths::IsUnderDirectory(InOutPath, EngineDirectory);
	}

	void AddSourceTarget(
		UClass* OwnerClass,
		const FString& FilePath,
		bool bHeader,
		TArray<FCppSourceScanTarget>& OutTargets)
	{
		FString NormalizedPath = FilePath;
		if (!NormalizeScannableSourcePath(NormalizedPath))
		{
			return;
		}

		const bool bAlreadyPresent = OutTargets.ContainsByPredicate(
			[&](const FCppSourceScanTarget& Existing)
			{
				return Existing.OwnerClass == OwnerClass
					&& Existing.FilePath == NormalizedPath
					&& Existing.bHeader == bHeader;
			});
		if (!bAlreadyPresent)
		{
			FCppSourceScanTarget Target;
			Target.OwnerClass = OwnerClass;
			Target.FilePath = MoveTemp(NormalizedPath);
			Target.bHeader = bHeader;
			OutTargets.Add(MoveTemp(Target));
		}
	}

	int32 FindMatchingBrace(const FString& CodeMask, int32 OpenBraceIndex)
	{
		if (!CodeMask.IsValidIndex(OpenBraceIndex) || CodeMask[OpenBraceIndex] != TEXT('{'))
		{
			return INDEX_NONE;
		}

		int32 Depth = 0;
		for (int32 Index = OpenBraceIndex; Index < CodeMask.Len(); ++Index)
		{
			if (CodeMask[Index] == TEXT('{'))
			{
				++Depth;
			}
			else if (CodeMask[Index] == TEXT('}'))
			{
				--Depth;
				if (Depth == 0)
				{
					return Index;
				}
			}
		}
		return INDEX_NONE;
	}

	FString CopyOnlyRanges(
		const FString& Content,
		const TArray<TPair<int32, int32>>& InclusiveRanges)
	{
		FString Result;
		Result.Reserve(Content.Len());
		for (const TCHAR Character : Content)
		{
			Result.AppendChar(Character == TEXT('\n') ? TEXT('\n') : TEXT(' '));
		}

		for (const TPair<int32, int32>& Range : InclusiveRanges)
		{
			const int32 Start = FMath::Clamp(Range.Key, 0, Content.Len());
			const int32 End = FMath::Clamp(Range.Value, -1, Content.Len() - 1);
			for (int32 Index = Start; Index <= End; ++Index)
			{
				Result[Index] = Content[Index];
			}
		}
		return Result;
	}
}

FString FCppParserUtils::RemoveComments(const FString& Line)
{
	bool bInString = false;
	bool bEscaped = false;
	for (int32 Index = 0; Index + 1 < Line.Len(); ++Index)
	{
		const TCHAR Character = Line[Index];
		if (bInString)
		{
			if (bEscaped)
			{
				bEscaped = false;
			}
			else if (Character == TEXT('\\'))
			{
				bEscaped = true;
			}
			else if (Character == TEXT('"'))
			{
				bInString = false;
			}
			continue;
		}

		if (Character == TEXT('"'))
		{
			bInString = true;
		}
		else if (Character == TEXT('/') && Line[Index + 1] == TEXT('/'))
		{
			return Line.Left(Index);
		}
	}
	return Line;
}

FString FCppParserUtils::NormalizeLineEndings(const FString& Content)
{
	FString Result = Content;
	Result.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
	Result.ReplaceInline(TEXT("\r"), TEXT("\n"));
	return Result;
}

TArray<FString> FCppParserUtils::SplitLines(const FString& Content)
{
	TArray<FString> Lines;
	NormalizeLineEndings(Content).ParseIntoArray(Lines, TEXT("\n"), false);
	return Lines;
}

FString FCppParserUtils::BuildLexicalCodeMask(const FString& Content)
{
	const FString NormalizedContent = NormalizeLineEndings(Content);
	FString Result = NormalizedContent;

	enum class ELexicalState : uint8
	{
		Code,
		LineComment,
		BlockComment,
		StringLiteral,
		CharacterLiteral
	};

	ELexicalState State = ELexicalState::Code;
	bool bEscaped = false;
	for (int32 Index = 0; Index < NormalizedContent.Len(); ++Index)
	{
		const TCHAR Character = NormalizedContent[Index];
		const TCHAR NextCharacter = Index + 1 < NormalizedContent.Len()
			? NormalizedContent[Index + 1]
			: TEXT('\0');

		if (State == ELexicalState::Code
			&& Character == TEXT('R')
			&& NextCharacter == TEXT('"'))
		{
			const int32 DelimiterEnd = NormalizedContent.Find(
				TEXT("("),
				ESearchCase::CaseSensitive,
				ESearchDir::FromStart,
				Index + 2);
			if (DelimiterEnd != INDEX_NONE && DelimiterEnd - (Index + 2) <= 16)
			{
				const FString Delimiter = NormalizedContent.Mid(Index + 2, DelimiterEnd - (Index + 2));
				const FString Terminator = TEXT(")") + Delimiter + TEXT("\"");
				const int32 LiteralEnd = NormalizedContent.Find(
					Terminator,
					ESearchCase::CaseSensitive,
					ESearchDir::FromStart,
					DelimiterEnd + 1);
				const int32 MaskEnd = LiteralEnd == INDEX_NONE
					? NormalizedContent.Len() - 1
					: LiteralEnd + Terminator.Len() - 1;
				for (; Index <= MaskEnd; ++Index)
				{
					if (NormalizedContent[Index] != TEXT('\n'))
					{
						Result[Index] = TEXT(' ');
					}
				}
				--Index;
				continue;
			}
		}

		switch (State)
		{
		case ELexicalState::Code:
			if (Character == TEXT('/') && NextCharacter == TEXT('/'))
			{
				Result[Index] = TEXT(' ');
				Result[Index + 1] = TEXT(' ');
				++Index;
				State = ELexicalState::LineComment;
			}
			else if (Character == TEXT('/') && NextCharacter == TEXT('*'))
			{
				Result[Index] = TEXT(' ');
				Result[Index + 1] = TEXT(' ');
				++Index;
				State = ELexicalState::BlockComment;
			}
			else if (Character == TEXT('"'))
			{
				Result[Index] = TEXT(' ');
				State = ELexicalState::StringLiteral;
				bEscaped = false;
			}
			else if (Character == TEXT('\''))
			{
				Result[Index] = TEXT(' ');
				State = ELexicalState::CharacterLiteral;
				bEscaped = false;
			}
			break;

		case ELexicalState::LineComment:
			if (Character == TEXT('\n'))
			{
				State = ELexicalState::Code;
			}
			else
			{
				Result[Index] = TEXT(' ');
			}
			break;

		case ELexicalState::BlockComment:
			if (Character == TEXT('*') && NextCharacter == TEXT('/'))
			{
				Result[Index] = TEXT(' ');
				Result[Index + 1] = TEXT(' ');
				++Index;
				State = ELexicalState::Code;
			}
			else if (Character != TEXT('\n'))
			{
				Result[Index] = TEXT(' ');
			}
			break;

		case ELexicalState::StringLiteral:
		case ELexicalState::CharacterLiteral:
			if (Character != TEXT('\n'))
			{
				Result[Index] = TEXT(' ');
			}
			if (bEscaped)
			{
				bEscaped = false;
			}
			else if (Character == TEXT('\\'))
			{
				bEscaped = true;
			}
			else if ((State == ELexicalState::StringLiteral && Character == TEXT('"'))
				|| (State == ELexicalState::CharacterLiteral && Character == TEXT('\'')))
			{
				State = ELexicalState::Code;
			}
			break;
		}
	}

	return Result;
}

TArray<FCppSourceScanTarget> FCppParserUtils::FindSourceScanTargetsForBlueprint(
	UWidgetBlueprint* Blueprint,
	bool bIncludeParentClasses)
{
	TArray<FCppSourceScanTarget> Result;
	if (!Blueprint)
	{
		return Result;
	}

	for (UClass* CurrentClass = Blueprint->ParentClass;
		CurrentClass;
		CurrentClass = CurrentClass->GetSuperClass())
	{
		if (!CurrentClass->HasAnyClassFlags(CLASS_Native))
		{
			continue;
		}

		FString HeaderPath;
		if (FSourceCodeNavigation::FindClassHeaderPath(CurrentClass, HeaderPath))
		{
			AddSourceTarget(CurrentClass, HeaderPath, true, Result);
		}

		FString SourcePath;
		if (FSourceCodeNavigation::FindClassSourcePath(CurrentClass, SourcePath))
		{
			AddSourceTarget(CurrentClass, SourcePath, false, Result);
		}

		if (!bIncludeParentClasses)
		{
			break;
		}
	}

	Result.Sort([](const FCppSourceScanTarget& Left, const FCppSourceScanTarget& Right)
	{
		if (Left.FilePath != Right.FilePath)
		{
			return Left.FilePath < Right.FilePath;
		}
		const UClass* LeftClass = Left.OwnerClass.Get();
		const UClass* RightClass = Right.OwnerClass.Get();
		return GetNameSafe(LeftClass) < GetNameSafe(RightClass);
	});
	return Result;
}

FString FCppParserUtils::FindCppFileForBlueprint(UWidgetBlueprint* Blueprint)
{
	const TArray<FString> Files = FindCppFilesForBlueprint(Blueprint, false);
	return Files.IsEmpty() ? FString() : Files[0];
}

TArray<FString> FCppParserUtils::FindCppFilesForBlueprint(
	UWidgetBlueprint* Blueprint,
	bool bIncludeParentClasses)
{
	TArray<FString> Files;
	for (const FCppSourceScanTarget& Target : FindSourceScanTargetsForBlueprint(Blueprint, bIncludeParentClasses))
	{
		if (!Target.bHeader)
		{
			Files.AddUnique(Target.FilePath);
		}
	}
	return Files;
}

FString FCppParserUtils::FindHeaderFileForBlueprint(UWidgetBlueprint* Blueprint)
{
	const TArray<FString> Files = FindHeaderFilesForBlueprint(Blueprint, false);
	return Files.IsEmpty() ? FString() : Files[0];
}

TArray<FString> FCppParserUtils::FindHeaderFilesForBlueprint(
	UWidgetBlueprint* Blueprint,
	bool bIncludeParentClasses)
{
	TArray<FString> Files;
	for (const FCppSourceScanTarget& Target : FindSourceScanTargetsForBlueprint(Blueprint, bIncludeParentClasses))
	{
		if (Target.bHeader)
		{
			Files.AddUnique(Target.FilePath);
		}
	}
	return Files;
}

FString FCppParserUtils::ExtractCodeForOwner(
	const FString& Content,
	const FString& OwnerCppClassName,
	bool bHeader)
{
	const FString NormalizedContent = NormalizeLineEndings(Content);
	if (NormalizedContent.IsEmpty() || OwnerCppClassName.IsEmpty())
	{
		return FString();
	}

	const FString CodeMask = BuildLexicalCodeMask(NormalizedContent);
	TArray<TPair<int32, int32>> Ranges;
	TArray<int32> BraceDepthAtOffset;
	BraceDepthAtOffset.SetNumUninitialized(CodeMask.Len());
	int32 BraceDepth = 0;
	for (int32 Index = 0; Index < CodeMask.Len(); ++Index)
	{
		BraceDepthAtOffset[Index] = BraceDepth;
		if (CodeMask[Index] == TEXT('{'))
		{
			++BraceDepth;
		}
		else if (CodeMask[Index] == TEXT('}'))
		{
			BraceDepth = FMath::Max(0, BraceDepth - 1);
		}
	}
	const FString PatternText = bHeader
		? FString::Printf(
			TEXT("\\b(?:class|struct)\\s+(?:[A-Za-z_][A-Za-z0-9_]*\\s+)*%s\\b"),
			*OwnerCppClassName)
		: FString::Printf(
			TEXT("\\b%s\\s*::\\s*(?:~\\s*)?[A-Za-z_][A-Za-z0-9_]*\\s*\\("),
			*OwnerCppClassName);

	FRegexMatcher Matcher(FRegexPattern(PatternText), CodeMask);
	while (Matcher.FindNext())
	{
		const int32 MatchBeginning = Matcher.GetMatchBeginning();
		if (!BraceDepthAtOffset.IsValidIndex(MatchBeginning)
			|| BraceDepthAtOffset[MatchBeginning] != 0)
		{
			continue;
		}

		int32 OpenBrace = INDEX_NONE;
		for (int32 Index = Matcher.GetMatchEnding(); Index < CodeMask.Len(); ++Index)
		{
			if (CodeMask[Index] == TEXT(';'))
			{
				break;
			}
			if (CodeMask[Index] == TEXT('{'))
			{
				OpenBrace = Index;
				break;
			}
		}

		const int32 CloseBrace = FindMatchingBrace(CodeMask, OpenBrace);
		if (CloseBrace != INDEX_NONE)
		{
			Ranges.Emplace(MatchBeginning, CloseBrace);
		}
	}

	return CopyOnlyRanges(NormalizedContent, Ranges);
}

bool FCppParserUtils::LoadSourceFile(const FString& FilePath, FString& OutContent)
{
	return !FilePath.IsEmpty() && FFileHelper::LoadFileToString(OutContent, *FilePath);
}

bool FCppParserUtils::LoadCppFile(const FString& FilePath, FString& OutContent)
{
	return LoadSourceFile(FilePath, OutContent);
}
