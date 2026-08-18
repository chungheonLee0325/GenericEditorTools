#pragma once

#include "CoreMinimal.h"
#include "Analysis/WidgetAnalyzer.h"
#include "AssetRegistry/AssetData.h"

class UWidgetBlueprint;

struct FWidgetUsedByEvidenceRow
{
	FString Category;
	FString Title;
	FString Detail;
	FSourceUsageLocation SourceLocation;
	FAssetData AssetData;
	bool bHasSourceLocation = false;
	bool bHasAsset = false;
	FLinearColor AccentColor = FLinearColor::Gray;
};

struct FWidgetUsedByResult
{
	TArray<FWidgetUsedByEvidenceRow> DirectAssetRows;
	TArray<FWidgetUsedByEvidenceRow> CodeRows;
	TArray<FWidgetUsedByEvidenceRow> TableRows;
	TArray<FWidgetUsedByEvidenceRow> InferredRows;
};

struct FWidgetUsedByAnalysisContext
{
	FName CurrentPackageName;
	FString AssetName;
	FString PackageNameString;
	FString ObjectPath;
	FString GeneratedClassObjectPath;
	FString GeneratedClassName;
};

struct FWidgetUsedByAnalyzeOptions
{
	bool bIncludeCodeScan = true;
	bool bIncludeTableScan = true;
	bool bFullScan = false;
};

class FWidgetUsedByAnalyzer
{
public:
	static FWidgetUsedByAnalysisContext BuildContext(UWidgetBlueprint* WidgetBP);
	static FWidgetUsedByResult Analyze(UWidgetBlueprint* WidgetBP);
	static FWidgetUsedByResult Analyze(
		const FWidgetUsedByAnalysisContext& Context,
		const FWidgetUsedByAnalyzeOptions& Options,
		TFunction<void(const FString&)> ProgressCallback = nullptr);
	static FWidgetUsedByResult Analyze(
		const FWidgetUsedByAnalysisContext& Context,
		TFunction<void(const FString&)> ProgressCallback = nullptr);
};
