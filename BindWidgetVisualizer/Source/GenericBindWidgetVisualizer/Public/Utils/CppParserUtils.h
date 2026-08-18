#pragma once

#include "CoreMinimal.h"

class UWidgetBlueprint;

struct FCppSourceScanTarget
{
	TWeakObjectPtr<UClass> OwnerClass;
	FString FilePath;
	bool bHeader = false;
};

class GENERICBINDWIDGETVISUALIZER_API FCppParserUtils
{
public:
	static FString RemoveComments(const FString& Line);
	static FString NormalizeLineEndings(const FString& Content);
	static TArray<FString> SplitLines(const FString& Content);
	static FString BuildLexicalCodeMask(const FString& Content);
	static FString FindCppFileForBlueprint(UWidgetBlueprint* Blueprint);
	static TArray<FString> FindCppFilesForBlueprint(UWidgetBlueprint* Blueprint, bool bIncludeParentClasses);
	static FString FindHeaderFileForBlueprint(UWidgetBlueprint* Blueprint);
	static TArray<FString> FindHeaderFilesForBlueprint(UWidgetBlueprint* Blueprint, bool bIncludeParentClasses);

	static TArray<FCppSourceScanTarget> FindSourceScanTargetsForBlueprint(
		UWidgetBlueprint* Blueprint,
		bool bIncludeParentClasses);

	static FString ExtractCodeForOwner(
		const FString& Content,
		const FString& OwnerCppClassName,
		bool bHeader);

	static bool LoadSourceFile(const FString& FilePath, FString& OutContent);
	static bool LoadCppFile(const FString& FilePath, FString& OutContent);
};
