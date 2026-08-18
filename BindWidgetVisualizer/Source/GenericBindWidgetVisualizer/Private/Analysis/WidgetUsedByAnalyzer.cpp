#include "Analysis/WidgetUsedByAnalyzer.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "WidgetBlueprint.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Modules/ModuleManager.h"

namespace
{
	bool LineContainsAny(const FString& Line, const TArray<FString>& Tokens)
	{
		for (const FString& Token : Tokens)
		{
			if (!Token.IsEmpty() && Line.Contains(Token, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	void AddEvidenceRow(
		TArray<FWidgetUsedByEvidenceRow>& TargetRows,
		TSet<FString>& UniqueEvidenceKeys,
		const FString& Category,
		const FString& Title,
		const FString& Detail,
		const FLinearColor& AccentColor,
		const FSourceUsageLocation* SourceLocation,
		const FAssetData* AssetData)
	{
		const FString UniqueKey = FString::Printf(TEXT("%s|%s|%s"), *Category, *Title, *Detail);
		if (UniqueEvidenceKeys.Contains(UniqueKey))
		{
			return;
		}

		UniqueEvidenceKeys.Add(UniqueKey);

		FWidgetUsedByEvidenceRow Row;
		Row.Category = Category;
		Row.Title = Title;
		Row.Detail = Detail;
		Row.AccentColor = AccentColor;
		if (SourceLocation)
		{
			Row.SourceLocation = *SourceLocation;
			Row.bHasSourceLocation = true;
		}
		if (AssetData)
		{
			Row.AssetData = *AssetData;
			Row.bHasAsset = true;
		}
		TargetRows.Add(Row);
	}

	void SortEvidenceRows(TArray<FWidgetUsedByEvidenceRow>& Rows)
	{
		Rows.Sort([](const FWidgetUsedByEvidenceRow& A, const FWidgetUsedByEvidenceRow& B)
		{
			if (A.Category != B.Category)
			{
				return A.Category < B.Category;
			}
			if (A.Title != B.Title)
			{
				return A.Title < B.Title;
			}
			return A.Detail < B.Detail;
		});
	}

	void CollectDirectAssetReferences(
		const FName CurrentPackageName,
		TSet<FString>& UniqueEvidenceKeys,
		TArray<FWidgetUsedByEvidenceRow>& OutRows)
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		TArray<FName> ReferencerPackageNames;
		AssetRegistry.GetReferencers(
			CurrentPackageName,
			ReferencerPackageNames,
			UE::AssetRegistry::EDependencyCategory::Package);
		ReferencerPackageNames.Sort([](const FName& A, const FName& B)
		{
			return A.LexicalLess(B);
		});

		for (const FName& ReferencerPackageName : ReferencerPackageNames)
		{
			if (ReferencerPackageName == CurrentPackageName)
			{
				continue;
			}

			TArray<FAssetData> PackageAssets;
			AssetRegistry.GetAssetsByPackageName(ReferencerPackageName, PackageAssets, true);
			for (const FAssetData& AssetData : PackageAssets)
			{
				if (!AssetData.IsValid() || AssetData.PackageName == CurrentPackageName)
				{
					continue;
				}

				AddEvidenceRow(
					OutRows,
					UniqueEvidenceKeys,
					AssetData.AssetClassPath.GetAssetName().ToString(),
					AssetData.AssetName.ToString(),
					AssetData.PackageName.ToString(),
					FLinearColor(0.45f, 0.75f, 1.0f),
					nullptr,
					&AssetData);
				break;
			}
		}
	}

	void ScanTextFiles(
		const FString& RootDir,
		const TArray<FString>& Extensions,
		bool bCodeScan,
		const TArray<FString>& ExactPathTokens,
		const TArray<FString>& NameTokens,
		const TArray<FString>& StrongCodeTokens,
		const TArray<FString>& WeakContextTokens,
		TSet<FString>& UniqueEvidenceKeys,
		FWidgetUsedByResult& Result)
	{
		if (RootDir.IsEmpty() || !IFileManager::Get().DirectoryExists(*RootDir))
		{
			return;
		}

		TArray<FString> Files;
		for (const FString& Extension : Extensions)
		{
			IFileManager::Get().FindFilesRecursive(Files, *RootDir, *FString::Printf(TEXT("*.%s"), *Extension), true, false, false);
		}

		for (const FString& FilePath : Files)
		{
			TArray<FString> Lines;
			if (!FFileHelper::LoadFileToStringArray(Lines, *FilePath))
			{
				continue;
			}

			for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
			{
				const FString& Line = Lines[LineIndex];
				const bool bHasExactPath = LineContainsAny(Line, ExactPathTokens);
				const bool bHasAssetName = LineContainsAny(Line, NameTokens);
				if (!bHasExactPath && !bHasAssetName)
				{
					continue;
				}

				const int32 LineNumber = LineIndex + 1;
				const FString CleanFileName = FPaths::GetCleanFilename(FilePath);
				const FString TrimmedLine = Line.TrimStartAndEnd();
				FSourceUsageLocation Location;
				Location.FilePath = FilePath;
				Location.LineNumber = LineNumber;

				if (bCodeScan)
				{
					if (bHasExactPath)
					{
						AddEvidenceRow(
							Result.CodeRows,
							UniqueEvidenceKeys,
							TEXT("CPP PATH"),
							FString::Printf(TEXT("%s:%d"), *CleanFileName, LineNumber),
							TrimmedLine,
							FLinearColor(0.95f, 0.62f, 0.25f),
							&Location,
							nullptr);
					}
					else if (LineContainsAny(Line, StrongCodeTokens))
					{
						AddEvidenceRow(
							Result.CodeRows,
							UniqueEvidenceKeys,
							TEXT("CPP DYNAMIC"),
							FString::Printf(TEXT("%s:%d"), *CleanFileName, LineNumber),
							TrimmedLine,
							FLinearColor(0.95f, 0.62f, 0.25f),
							&Location,
							nullptr);
					}
					else if (LineContainsAny(Line, WeakContextTokens))
					{
						AddEvidenceRow(
							Result.InferredRows,
							UniqueEvidenceKeys,
							TEXT("INFER CPP"),
							FString::Printf(TEXT("%s:%d"), *CleanFileName, LineNumber),
							TrimmedLine,
							FLinearColor(0.65f, 0.65f, 0.65f),
							&Location,
							nullptr);
					}
				}
				else
				{
					if (bHasExactPath)
					{
						AddEvidenceRow(
							Result.TableRows,
							UniqueEvidenceKeys,
							TEXT("TABLE PATH"),
							FString::Printf(TEXT("%s:%d"), *CleanFileName, LineNumber),
							TrimmedLine,
							FLinearColor(0.55f, 0.9f, 0.55f),
							&Location,
							nullptr);
					}
					else if (LineContainsAny(Line, WeakContextTokens))
					{
						AddEvidenceRow(
							Result.InferredRows,
							UniqueEvidenceKeys,
							TEXT("INFER TABLE"),
							FString::Printf(TEXT("%s:%d"), *CleanFileName, LineNumber),
							TrimmedLine,
							FLinearColor(0.65f, 0.65f, 0.65f),
							&Location,
							nullptr);
					}
				}
			}
		}
	}
}

FWidgetUsedByAnalysisContext FWidgetUsedByAnalyzer::BuildContext(UWidgetBlueprint* WidgetBP)
{
	FWidgetUsedByAnalysisContext Context;
	if (!WidgetBP)
	{
		return Context;
	}

	Context.CurrentPackageName = WidgetBP->GetOutermost()->GetFName();
	Context.AssetName = WidgetBP->GetName();
	Context.PackageNameString = WidgetBP->GetOutermost()->GetName();
	Context.ObjectPath = WidgetBP->GetPathName();
	Context.GeneratedClassObjectPath = FString::Printf(TEXT("%s.%s_C"), *Context.PackageNameString, *Context.AssetName);
	Context.GeneratedClassName = WidgetBP->GeneratedClass ? WidgetBP->GeneratedClass->GetName() : FString::Printf(TEXT("%s_C"), *Context.AssetName);
	return Context;
}

FWidgetUsedByResult FWidgetUsedByAnalyzer::Analyze(UWidgetBlueprint* WidgetBP)
{
	if (!WidgetBP)
	{
		return FWidgetUsedByResult();
	}

	return Analyze(BuildContext(WidgetBP));
}

FWidgetUsedByResult FWidgetUsedByAnalyzer::Analyze(
	const FWidgetUsedByAnalysisContext& Context,
	TFunction<void(const FString&)> ProgressCallback)
{
	FWidgetUsedByAnalyzeOptions Options;
	return Analyze(Context, Options, MoveTemp(ProgressCallback));
}

FWidgetUsedByResult FWidgetUsedByAnalyzer::Analyze(
	const FWidgetUsedByAnalysisContext& Context,
	const FWidgetUsedByAnalyzeOptions& Options,
	TFunction<void(const FString&)> ProgressCallback)
{
	FWidgetUsedByResult Result;
	if (Context.CurrentPackageName.IsNone() || Context.AssetName.IsEmpty())
	{
		return Result;
	}

	auto ReportProgress = [&ProgressCallback](const FString& Message)
	{
		if (ProgressCallback)
		{
			ProgressCallback(Message);
		}
	};

	TSet<FString> UniqueEvidenceKeys;
	ReportProgress(TEXT("직접 에셋 참조 확인 중..."));
	CollectDirectAssetReferences(Context.CurrentPackageName, UniqueEvidenceKeys, Result.DirectAssetRows);

	if (!Options.bIncludeCodeScan && !Options.bIncludeTableScan)
	{
		ReportProgress(TEXT("직접 에셋 참조 확인 완료"));
		SortEvidenceRows(Result.DirectAssetRows);
		return Result;
	}

	const TArray<FString> ExactPathTokens = {
		Context.PackageNameString,
		Context.ObjectPath,
		Context.GeneratedClassObjectPath
	};
	const TArray<FString> NameTokens = {
		Context.AssetName,
		Context.GeneratedClassName
	};
	const TArray<FString> StrongCodeTokens = {
		TEXT("CreateWidget"),
		TEXT("ShowUI"),
		TEXT("OpenUI"),
		TEXT("LoadClass"),
		TEXT("LoadObject"),
		TEXT("ConstructorHelpers"),
		TEXT("TSoftClassPtr"),
		TEXT("TSoftObjectPtr"),
		TEXT("TSubclassOf"),
		TEXT("SetEntryWidgetClass"),
		TEXT("EntryWidgetClass"),
		TEXT("AddChild"),
		TEXT("SetContent")
	};
	const TArray<FString> WeakContextTokens = {
		TEXT("Widget"),
		TEXT("UMG"),
		TEXT("UI"),
		TEXT("Path"),
		TEXT("Class")
	};
	const TArray<FString> CodeExtensions = {
		TEXT("cpp"),
		TEXT("h"),
		TEXT("hpp"),
		TEXT("inl")
	};
	const TArray<FString> TextTableExtensions = {
		TEXT("csv"),
		TEXT("tsv"),
		TEXT("json"),
		TEXT("ini"),
		TEXT("txt"),
		TEXT("xml")
	};
	TArray<FString> CodeScanRoots{ FPaths::Combine(FPaths::ProjectDir(), TEXT("Source")) };
	if (Options.bFullScan)
	{
		CodeScanRoots.Add(FPaths::ProjectPluginsDir());
	}
	const TArray<FString> TextScanRoots = Options.bFullScan
		? TArray<FString>{ FPaths::ProjectContentDir(), FPaths::ProjectConfigDir() }
		: TArray<FString>{ FPaths::ProjectConfigDir() };

	if (Options.bIncludeCodeScan)
	{
		ReportProgress(Options.bFullScan ? TEXT("C++ 전체 경로 참조 스캔 중...") : TEXT("C++ 주요 경로 참조 스캔 중..."));
		for (const FString& CodeScanRoot : CodeScanRoots)
		{
			ScanTextFiles(
				CodeScanRoot,
				CodeExtensions,
				true,
				ExactPathTokens,
				NameTokens,
				StrongCodeTokens,
				WeakContextTokens,
				UniqueEvidenceKeys,
				Result);
		}
	}
	if (Options.bIncludeTableScan)
	{
		ReportProgress(Options.bFullScan ? TEXT("전체 테이블/텍스트 경로 참조 스캔 중...") : TEXT("주요 테이블/텍스트 경로 참조 스캔 중..."));
		for (const FString& TextScanRoot : TextScanRoots)
		{
			ScanTextFiles(
				TextScanRoot,
				TextTableExtensions,
				false,
				ExactPathTokens,
				NameTokens,
				StrongCodeTokens,
				WeakContextTokens,
				UniqueEvidenceKeys,
				Result);
		}
	}

	ReportProgress(TEXT("결과 정렬 중..."));
	SortEvidenceRows(Result.DirectAssetRows);
	SortEvidenceRows(Result.CodeRows);
	SortEvidenceRows(Result.TableRows);
	SortEvidenceRows(Result.InferredRows);

	ReportProgress(TEXT("완료"));
	return Result;
}
