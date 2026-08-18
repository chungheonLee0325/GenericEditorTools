// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

enum class ETextControlSource : uint8
{
	Cpp,
	Blueprint
};

enum class ETextLocalizationStatus : uint8
{
	NotText,
	Empty,
	LocalizedIdentity,
	CultureInvariant,
	UnkeyedLiteral,
	CodeControlled,
	OtherText
};

struct GENERICBINDWIDGETVISUALIZER_API FTextControlUsageInfo
{
	FString WidgetKey;
	FString MethodName;
	FString ArgumentText;
	FString Context;
	FString FilePath;
	int32 LineNumber = 0;
	ETextControlSource Source = ETextControlSource::Cpp;
	bool bLocalizedArgument = false;
	bool bEmptyArgument = false;
	bool bNumericArgument = false;
	bool bHardcodedLiteral = false;
	bool bInjectedArgument = false;
	bool bDataDrivenArgument = false;

	bool operator==(const FTextControlUsageInfo& Other) const
	{
		return WidgetKey == Other.WidgetKey
			&& MethodName == Other.MethodName
			&& FilePath == Other.FilePath
			&& LineNumber == Other.LineNumber
			&& Source == Other.Source
			&& Context == Other.Context;
	}

	FString GetSourceLabel() const
	{
		return Source == ETextControlSource::Blueprint ? TEXT("BP") : TEXT("CPP");
	}
};

inline bool IsLocalizedTextControlArgument(const FString& ArgumentText)
{
	return ArgumentText.Contains(TEXT("LOCTEXT"))
		|| ArgumentText.Contains(TEXT("NSLOCTEXT"))
		|| ArgumentText.Contains(TEXT("FText::FromStringTable"))
		|| ArgumentText.Contains(TEXT("FText::Format"));
}

inline bool IsEmptyTextControlArgument(const FString& ArgumentText)
{
	return ArgumentText.IsEmpty()
		|| ArgumentText.Contains(TEXT("FText::GetEmpty"))
		|| ArgumentText.Contains(TEXT("TEXT(\"\")"))
		|| ArgumentText.Contains(TEXT("FText()"));
}

inline bool IsEscapedTextControlChar(const FString& Text, const int32 Index)
{
	int32 BackslashCount = 0;
	for (int32 CharIndex = Index - 1; CharIndex >= 0 && Text[CharIndex] == TEXT('\\'); --CharIndex)
	{
		++BackslashCount;
	}
	return BackslashCount % 2 != 0;
}

inline void ExtractTextControlStringLiterals(const FString& ArgumentText, TArray<FString>& OutLiterals)
{
	for (int32 Index = 0; Index < ArgumentText.Len(); ++Index)
	{
		if (ArgumentText[Index] != TEXT('"') || IsEscapedTextControlChar(ArgumentText, Index))
		{
			continue;
		}

		const int32 LiteralStart = Index + 1;
		++Index;
		while (Index < ArgumentText.Len())
		{
			if (ArgumentText[Index] == TEXT('"') && !IsEscapedTextControlChar(ArgumentText, Index))
			{
				OutLiterals.Add(ArgumentText.Mid(LiteralStart, Index - LiteralStart));
				break;
			}
			++Index;
		}
	}
}

inline bool IsIgnorableTextControlLiteral(FString LiteralText)
{
	LiteralText.ReplaceInline(TEXT("\\\\n"), TEXT(""));
	LiteralText.ReplaceInline(TEXT("\\\\r"), TEXT(""));
	LiteralText.ReplaceInline(TEXT("\\\\t"), TEXT(""));
	LiteralText.ReplaceInline(TEXT("\\n"), TEXT(""));
	LiteralText.ReplaceInline(TEXT("\\r"), TEXT(""));
	LiteralText.ReplaceInline(TEXT("\\t"), TEXT(""));
	LiteralText.ReplaceInline(TEXT("\n"), TEXT(""));
	LiteralText.ReplaceInline(TEXT("\r"), TEXT(""));
	LiteralText.ReplaceInline(TEXT("\t"), TEXT(""));
	return LiteralText.TrimStartAndEnd().IsEmpty();
}

inline bool IsPrintfSpecifierStart(const FString& Text, const int32 Index)
{
	return Text[Index] == TEXT('%')
		&& Index + 1 < Text.Len()
		&& Text[Index + 1] != TEXT('%');
}

inline bool IsPrintfConversionChar(const TCHAR Char)
{
	switch (Char)
	{
	case TEXT('d'):
	case TEXT('i'):
	case TEXT('u'):
	case TEXT('o'):
	case TEXT('x'):
	case TEXT('X'):
	case TEXT('f'):
	case TEXT('F'):
	case TEXT('e'):
	case TEXT('E'):
	case TEXT('g'):
	case TEXT('G'):
	case TEXT('a'):
	case TEXT('A'):
	case TEXT('c'):
	case TEXT('s'):
	case TEXT('p'):
	case TEXT('n'):
		return true;
	default:
		return false;
	}
}

inline void SkipPrintfSpecifier(const FString& Text, int32& Index)
{
	++Index;
	while (Index < Text.Len())
	{
		const TCHAR Char = Text[Index];
		if (IsPrintfConversionChar(Char))
		{
			return;
		}
		if (Char == TEXT('%'))
		{
			--Index;
			return;
		}
		++Index;
	}
}

inline bool IsFormatPlaceholderStart(const FString& Text, const int32 Index)
{
	return Text[Index] == TEXT('{')
		&& Index + 1 < Text.Len();
}

inline void SkipFormatPlaceholder(const FString& Text, int32& Index)
{
	++Index;
	while (Index < Text.Len())
	{
		if (Text[Index] == TEXT('}'))
		{
			return;
		}
		++Index;
	}
}

inline bool IsKnownFormatSymbol(const TCHAR Char)
{
	// Common UI glyphs used with numeric/stat formatting.
	return Char == 0x25B2	// BLACK UP-POINTING TRIANGLE
		|| Char == 0x25BC	// BLACK DOWN-POINTING TRIANGLE
		|| Char == 0x25B3	// WHITE UP-POINTING TRIANGLE
		|| Char == 0x25BD;	// WHITE DOWN-POINTING TRIANGLE
}

inline bool IsNumericOrFormatOnlyLiteral(const FString& LiteralText)
{
	const FString Text = LiteralText.TrimStartAndEnd();
	if (Text.IsEmpty())
	{
		return true;
	}

	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		const TCHAR Char = Text[Index];
		if (FChar::IsWhitespace(Char) || FChar::IsDigit(Char))
		{
			continue;
		}

		if (IsKnownFormatSymbol(Char))
		{
			continue;
		}

		if (IsPrintfSpecifierStart(Text, Index))
		{
			SkipPrintfSpecifier(Text, Index);
			continue;
		}

		if (IsFormatPlaceholderStart(Text, Index))
		{
			SkipFormatPlaceholder(Text, Index);
			continue;
		}

		if (FChar::IsAlpha(Char) || Char > 127)
		{
			return false;
		}
	}

	return true;
}

inline bool IsNumericExpressionArgument(const FString& ArgumentText)
{
	const FString Text = ArgumentText.TrimStartAndEnd();
	if (Text.IsEmpty())
	{
		return false;
	}

	for (const TCHAR Char : Text)
	{
		if (FChar::IsWhitespace(Char) || FChar::IsDigit(Char))
		{
			continue;
		}

		if (Char == TEXT('+') || Char == TEXT('-') || Char == TEXT('*') || Char == TEXT('/')
			|| Char == TEXT('.') || Char == TEXT(',') || Char == TEXT('(') || Char == TEXT(')'))
		{
			continue;
		}

		return false;
	}

	return true;
}

inline bool IsKnownNumericTextFactoryArgument(const FString& ArgumentText)
{
	return ArgumentText.Contains(TEXT("FText::AsNumber"))
		|| ArgumentText.Contains(TEXT("FText::AsPercent"))
		|| ArgumentText.Contains(TEXT("FText::AsMemory"))
		|| ArgumentText.Contains(TEXT("FString::FromInt"))
		|| ArgumentText.Contains(TEXT("FString::FormatAsNumber"))
		|| ArgumentText.Contains(TEXT("FString::SanitizeFloat"))
		|| ArgumentText.Contains(TEXT("LexToString"));
}

inline bool IsKnownDataDrivenTextControlArgument(const FString& ArgumentText)
{
	return ArgumentText.Contains(TEXT("FText::FromStringTable"));
}

inline bool IsNumericOrFormatOnlyTextControlArgument(const FTextControlUsageInfo& Info, const FString& ArgumentText)
{
	if (Info.MethodName == TEXT("SetTextAsNumber"))
	{
		return true;
	}

	if (IsKnownNumericTextFactoryArgument(ArgumentText))
	{
		return true;
	}

	if (Info.Source == ETextControlSource::Blueprint)
	{
		return IsNumericOrFormatOnlyLiteral(ArgumentText);
	}

	TArray<FString> StringLiterals;
	ExtractTextControlStringLiterals(ArgumentText, StringLiterals);
	if (StringLiterals.Num() == 0)
	{
		return IsNumericExpressionArgument(ArgumentText);
	}

	for (const FString& Literal : StringLiterals)
	{
		if (IsIgnorableTextControlLiteral(Literal))
		{
			continue;
		}
		if (!IsNumericOrFormatOnlyLiteral(Literal))
		{
			return false;
		}
	}

	return true;
}

inline bool HasHardcodedTextLiteral(const FTextControlUsageInfo& Info, const FString& ArgumentText)
{
	if (Info.Source == ETextControlSource::Blueprint)
	{
		return !ArgumentText.IsEmpty()
			&& !IsNumericOrFormatOnlyTextControlArgument(Info, ArgumentText);
	}

	TArray<FString> StringLiterals;
	ExtractTextControlStringLiterals(ArgumentText, StringLiterals);
	for (const FString& Literal : StringLiterals)
	{
		if (!IsNumericOrFormatOnlyLiteral(Literal))
		{
			return true;
		}
	}

	return false;
}

inline void ClassifyTextControlUsageArgument(FTextControlUsageInfo& Info)
{
	const FString ArgumentText = Info.ArgumentText.TrimStartAndEnd();
	Info.bEmptyArgument = IsEmptyTextControlArgument(ArgumentText);
	Info.bNumericArgument = IsNumericOrFormatOnlyTextControlArgument(Info, ArgumentText);
	Info.bLocalizedArgument = IsLocalizedTextControlArgument(ArgumentText);
	Info.bDataDrivenArgument = IsKnownDataDrivenTextControlArgument(ArgumentText);
	Info.bHardcodedLiteral = !Info.bEmptyArgument
		&& !Info.bNumericArgument
		&& !Info.bLocalizedArgument
		&& !Info.bDataDrivenArgument
		&& HasHardcodedTextLiteral(Info, ArgumentText);
}

inline bool IsLocalizationAuditNumericOrFormatText(const FString& Text)
{
	return IsNumericOrFormatOnlyLiteral(Text);
}

inline bool IsLocalizationAuditTokenLikeText(const FString& InText)
{
	const FString Text = InText.TrimStartAndEnd();
	if (Text.IsEmpty())
	{
		return false;
	}

	if (Text.Equals(TEXT("SPACE"), ESearchCase::IgnoreCase)
		|| Text.Equals(TEXT("SKIP"), ESearchCase::IgnoreCase)
		|| Text.Equals(TEXT("ON"), ESearchCase::IgnoreCase)
		|| Text.Equals(TEXT("OFF"), ESearchCase::IgnoreCase)
		|| Text.Equals(TEXT("PC"), ESearchCase::IgnoreCase)
		|| Text.Equals(TEXT("NPC"), ESearchCase::IgnoreCase)
		|| Text.Equals(TEXT("MAX"), ESearchCase::IgnoreCase)
		|| Text.Equals(TEXT("MIN"), ESearchCase::IgnoreCase)
		|| Text.Equals(TEXT("N/A"), ESearchCase::IgnoreCase))
	{
		return true;
	}

	if (Text.Len() > 16)
	{
		return false;
	}

	bool bHasAsciiAlpha = false;
	for (const TCHAR Char : Text)
	{
		if (Char > 127)
		{
			return false;
		}
		if (FChar::IsLower(Char))
		{
			return false;
		}
		if (FChar::IsAlpha(Char))
		{
			bHasAsciiAlpha = true;
			continue;
		}
		if (FChar::IsDigit(Char) || FChar::IsWhitespace(Char)
			|| Char == TEXT('_') || Char == TEXT('-') || Char == TEXT('/') || Char == TEXT('+'))
		{
			continue;
		}
		return false;
	}

	return bHasAsciiAlpha;
}

inline bool IsLocalizationAuditDeveloperOnlyAsset(const FString& AssetPathOrName)
{
	const FString UpperText = AssetPathOrName.ToUpper();
	return UpperText.Contains(TEXT("CHEAT"))
		|| UpperText.Contains(TEXT("DEBUG"))
		|| UpperText.Contains(TEXT("UIDEBUG"))
		|| UpperText.Contains(TEXT("/DEV"))
		|| UpperText.Contains(TEXT("_DEV"));
}

inline FString GetLocalizationAuditStaticTextKindLabel(const FString& Text)
{
	if (Text.TrimStartAndEnd().IsEmpty())
	{
		return TEXT("빈 값");
	}
	if (IsLocalizationAuditNumericOrFormatText(Text))
	{
		return TEXT("숫자/포맷");
	}
	if (IsLocalizationAuditTokenLikeText(Text))
	{
		return TEXT("키/토큰");
	}
	return TEXT("텍스트");
}
