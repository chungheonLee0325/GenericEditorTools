#include "SBindWidgetPanel.h"
#include "WidgetBlueprintEditor.h"
#include "WidgetBlueprint.h"
#include "Blueprint/BlueprintSupport.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Components/Widget.h"
#include "Components/TextBlock.h"
#include "Components/RichTextBlock.h"
#include "Components/PanelWidget.h"
#include "Components/NamedSlotInterface.h"
#include "Components/ListView.h"
#include "Styling/AppStyle.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SInvalidationPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Styling/SlateIconFinder.h"
#include "Textures/SlateIcon.h"
#include "Styling/SlateColor.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "Modules/ModuleManager.h"
#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"
#include "Animation/WidgetAnimation.h"
#include "MovieScene.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "EditorFontGlyphs.h"
#include "Developer/SourceCodeAccess/Public/ISourceCodeAccessModule.h"
#include "Developer/SourceCodeAccess/Public/ISourceCodeAccessor.h"
#include "SourceCodeNavigation.h"
#include "ScopedTransaction.h"
#include "Async/Async.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "WidgetReference.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

// 분리된 모듈들
#include "Tree/WidgetTreeBuilder.h"
#include "Tree/WidgetTreeFilter.h"
#include "Analysis/WidgetAnalyzer.h"
#include "Export/WidgetExportManager.h"
#include "Settings/BindWidgetPanelSettings.h"
#include "Analysis/WidgetUsedByAnalyzer.h"

#define LOCTEXT_NAMESPACE "SBindWidgetPanel"

// Settings() 헬퍼 매크로 - FBindWidgetPanelSettings::Get() 단축
#define Settings() FBindWidgetPanelSettings::Get()

// 빈 분석 데이터 (Analyzer 미초기화 시 안전한 참조용)
static const FWidgetAnalysisData EmptyAnalysisData;

namespace
{
	constexpr int32 MaxLocalizationNestedTemplateDepth = 1;

	TSharedPtr<FWidgetHierarchyNode> FindNestedTemplateOwnerNode(const FWidgetHierarchyNode& Node);
	bool ShouldExposeLocalizationIssueInCurrentWidget(const FWidgetHierarchyNode& Node);

	struct FDiscoveredAnimationInfo
	{
		FName Name;
		TWeakObjectPtr<UWidgetAnimation> Animation;
		bool bIsInherited = false;
		FString InheritedSourceName;
	};

	void AddAnimationLookupEntry(
		TMap<FName, TWeakObjectPtr<UWidgetAnimation>>& Result,
		FName Key,
		UWidgetAnimation* Animation)
	{
		if (Key.IsNone() || !Animation)
		{
			return;
		}

		Result.FindOrAdd(Key) = Animation;
	}

	UWidgetBlueprint* GetDirectParentWidgetBlueprint(const UWidgetBlueprint* WidgetBP)
	{
		if (!WidgetBP || !WidgetBP->ParentClass)
		{
			return nullptr;
		}

		return Cast<UWidgetBlueprint>(WidgetBP->ParentClass->ClassGeneratedBy);
	}

	bool ShouldMarkAsInherited(const UWidgetBlueprint* CurrentWidgetBP, const UWidgetBlueprint* SourceWidgetBP)
	{
		if (!CurrentWidgetBP || !SourceWidgetBP)
		{
			return false;
		}

		if (SourceWidgetBP == CurrentWidgetBP)
		{
			return false;
		}

		const UWidgetBlueprint* DirectParentWidgetBP = GetDirectParentWidgetBlueprint(CurrentWidgetBP);
		return SourceWidgetBP != DirectParentWidgetBP;
	}

	UWidgetBlueprintGeneratedClass* GetWidgetGeneratedClass(UWidget* Widget)
	{
		return Widget ? Cast<UWidgetBlueprintGeneratedClass>(Widget->GetClass()) : nullptr;
	}

	UWidgetTree* GetWidgetTreeArchetype(UWidgetBlueprintGeneratedClass* GeneratedClass)
	{
		if (!GeneratedClass)
		{
			return nullptr;
		}

		if (UWidgetBlueprintGeneratedClass* WidgetTreeOwnerClass = GeneratedClass->FindWidgetTreeOwningClass())
		{
			return WidgetTreeOwnerClass->GetWidgetTreeArchetype();
		}

		return GeneratedClass->GetWidgetTreeArchetype();
	}

	UWidgetTree* GetNestedWidgetTree(UWidget* Widget)
	{
		if (UUserWidget* UserWidget = Cast<UUserWidget>(Widget))
		{
			if (UserWidget->WidgetTree && UserWidget->WidgetTree->RootWidget)
			{
				return UserWidget->WidgetTree;
			}
		}

		if (UWidgetBlueprintGeneratedClass* GeneratedClass = GetWidgetGeneratedClass(Widget))
		{
			return GetWidgetTreeArchetype(GeneratedClass);
		}

		return nullptr;
	}

	FString GetNestedWidgetTemplateSourceName(UWidget* Widget)
	{
		if (UWidgetBlueprintGeneratedClass* GeneratedClass = GetWidgetGeneratedClass(Widget))
		{
			if (const UWidgetBlueprint* SourceBlueprint = Cast<UWidgetBlueprint>(GeneratedClass->ClassGeneratedBy))
			{
				return SourceBlueprint->GetName();
			}
		}

		return Widget && Widget->GetClass() ? Widget->GetClass()->GetName() : FString();
	}

	bool CanExpandNestedWidgetTemplate(UWidget* Widget)
	{
		if (!Widget || !Cast<UUserWidget>(Widget))
		{
			return false;
		}

		UWidgetTree* NestedWidgetTree = GetNestedWidgetTree(Widget);
		return NestedWidgetTree && NestedWidgetTree->RootWidget;
	}

	bool IsClassNamedOrChild(UClass* Class, const FString& ClassName)
	{
		for (UClass* CurrentClass = Class; CurrentClass; CurrentClass = CurrentClass->GetSuperClass())
		{
			if (CurrentClass->GetName() == ClassName)
			{
				return true;
			}
		}

		return false;
	}

	TSharedPtr<FWidgetAnalyzer> GetCachedWidgetAnalyzer(UWidgetBlueprint* WidgetBP)
	{
		static TMap<FString, TSharedPtr<FWidgetAnalyzer>> AnalyzerCacheByWidgetPath;

		if (!WidgetBP)
		{
			return MakeShared<FWidgetAnalyzer>();
		}

		const FString CacheKey = WidgetBP->GetPathName();
		if (TSharedPtr<FWidgetAnalyzer>* ExistingAnalyzer = AnalyzerCacheByWidgetPath.Find(CacheKey))
		{
			if (ExistingAnalyzer->IsValid())
			{
				return *ExistingAnalyzer;
			}
		}

		TSharedPtr<FWidgetAnalyzer> NewAnalyzer = MakeShared<FWidgetAnalyzer>();
		AnalyzerCacheByWidgetPath.Add(CacheKey, NewAnalyzer);
		return NewAnalyzer;
	}

	struct FWidgetLocTextInfo
	{
		const FTextProperty* Property = nullptr;
		bool bHasText = false;
		bool bCultureInvariant = false;
		FString Namespace;
		FString Key;
		FString Value;

		bool HasProperty() const
		{
			return bHasText;
		}

		bool HasResolvedLocalization() const
		{
			return bCultureInvariant
				|| (!Namespace.IsEmpty() && !Key.IsEmpty());
		}
	};

	bool TryReadBestWidgetLocTextInfo(UWidget* Widget, FWidgetLocTextInfo& OutInfo)
	{
		OutInfo = FWidgetLocTextInfo();
		if (!Widget)
		{
			return false;
		}

		FText WidgetText;
		if (const UTextBlock* TextBlock = Cast<UTextBlock>(Widget))
		{
			WidgetText = TextBlock->GetText();
		}
		else if (const URichTextBlock* RichTextBlock = Cast<URichTextBlock>(Widget))
		{
			WidgetText = RichTextBlock->GetText();
		}
		else
		{
			return false;
		}

		OutInfo.bHasText = true;
		OutInfo.Property = FindFProperty<FTextProperty>(Widget->GetClass(), TEXT("Text"));
		OutInfo.bCultureInvariant = WidgetText.IsCultureInvariant();
		OutInfo.Namespace = FTextInspector::GetNamespace(WidgetText).Get(FString());
		OutInfo.Key = FTextInspector::GetKey(WidgetText).Get(FString());
		if (const FString* SourceString = FTextInspector::GetSourceString(WidgetText))
		{
			OutInfo.Value = *SourceString;
		}
		return true;
	}

	FString GetLocTextPropertyLabel(const FProperty* TextProperty)
	{
		if (!TextProperty)
		{
			return TEXT("FText");
		}

		const FString DisplayName = TextProperty->GetDisplayNameText().ToString();
		return DisplayName.IsEmpty() ? TextProperty->GetName() : DisplayName;
	}

	void PopulateTextLocalizationInfo(UWidget* Widget, FWidgetHierarchyNode& Node)
	{
		if (!Widget)
		{
			return;
		}

		FText WidgetText;
		if (UTextBlock* TextBlock = Cast<UTextBlock>(Widget))
		{
			WidgetText = TextBlock->GetText();
		}
		else if (URichTextBlock* RichTextBlock = Cast<URichTextBlock>(Widget))
		{
			WidgetText = RichTextBlock->GetText();
		}
		else
		{
			return;
		}

		Node.bIsTextWidget = true;
		Node.TextPreview = WidgetText.ToString();
		Node.bTextCultureInvariant = WidgetText.IsCultureInvariant();
		Node.TextNamespace = FTextInspector::GetNamespace(WidgetText).Get(FString());
		Node.TextKey = FTextInspector::GetKey(WidgetText).Get(FString());
		if (const FString* SourceString = FTextInspector::GetSourceString(WidgetText))
		{
			Node.TextSourceValue = *SourceString;
		}
		Node.bTextHasIdentity = WidgetText.IsFromStringTable()
			|| (!Node.TextNamespace.IsEmpty() && !Node.TextKey.IsEmpty());
		Node.bTextIdentityMissing = !Node.bTextHasIdentity;
		Node.bIsLocalizedText = Node.bTextHasIdentity;
		Node.bIsUnkeyedLiteral = !WidgetText.IsEmpty()
			&& !Node.bTextHasIdentity
			&& !Node.bTextCultureInvariant;
	}

	bool IsLocalizationMustFixNode(const FWidgetHierarchyNode& Node)
	{
		const ETextLocalizationStatus LocStatus = Node.GetTextLocalizationStatus();
		const bool bLowRiskStaticText = LocStatus == ETextLocalizationStatus::Empty
			&& !Node.bHasCppTextControl
			&& !Node.bHasBlueprintTextControl
			&& !Node.bTextCultureInvariant
			&& !Node.TextPreview.TrimStartAndEnd().IsEmpty()
			&& (IsLocalizationAuditNumericOrFormatText(Node.TextPreview)
				|| IsLocalizationAuditTokenLikeText(Node.TextPreview));
		return Node.bHasHardcodedTextControl
			|| LocStatus == ETextLocalizationStatus::UnkeyedLiteral
			|| (LocStatus == ETextLocalizationStatus::Empty && !bLowRiskStaticText);
	}

	bool IsUnverifiedTextControlUsage(const FTextControlUsageInfo& TextControl)
	{
		return !TextControl.bLocalizedArgument
			&& !TextControl.bEmptyArgument
			&& !TextControl.bNumericArgument
			&& !TextControl.bDataDrivenArgument
			&& !TextControl.bHardcodedLiteral;
	}

	bool IsLowRiskStaticLocalizationReviewNode(const FWidgetHierarchyNode& Node)
	{
		const ETextLocalizationStatus LocStatus = Node.GetTextLocalizationStatus();
		return LocStatus == ETextLocalizationStatus::Empty
			&& !Node.bHasCppTextControl
			&& !Node.bHasBlueprintTextControl
			&& !Node.bTextCultureInvariant
			&& !Node.TextPreview.TrimStartAndEnd().IsEmpty()
			&& (IsLocalizationAuditNumericOrFormatText(Node.TextPreview)
				|| IsLocalizationAuditTokenLikeText(Node.TextPreview));
	}

	bool HasUnverifiedTextControl(const FWidgetHierarchyNode& Node)
	{
		if (Node.TextControlUsages.Num() == 0)
		{
			return Node.bHasCppTextControl || Node.bHasBlueprintTextControl;
		}

		for (const FTextControlUsageInfo& TextControl : Node.TextControlUsages)
		{
			if (IsUnverifiedTextControlUsage(TextControl))
			{
				return true;
			}
		}

		return false;
	}

	bool IsLocalizationReviewNode(const FWidgetHierarchyNode& Node)
	{
		if (IsLocalizationMustFixNode(Node))
		{
			return false;
		}

		return IsLowRiskStaticLocalizationReviewNode(Node) || HasUnverifiedTextControl(Node);
	}

	TSharedPtr<FWidgetHierarchyNode> FindNestedTemplateOwnerNode(const FWidgetHierarchyNode& Node)
	{
		if (!Node.bIsNestedWidgetTemplateChild)
		{
			return nullptr;
		}

		TSharedPtr<FWidgetHierarchyNode> CurrentNode = Node.Parent.Pin();
		while (CurrentNode.IsValid())
		{
			if (!CurrentNode->bIsNestedWidgetTemplateChild)
			{
				return CurrentNode;
			}

			CurrentNode = CurrentNode->Parent.Pin();
		}

		return nullptr;
	}

	bool TryGetNestedTemplateOwnerLocTextInfo(const FWidgetHierarchyNode& Node, FWidgetLocTextInfo& OutInfo)
	{
		OutInfo = FWidgetLocTextInfo();

		const TSharedPtr<FWidgetHierarchyNode> OwnerNode = FindNestedTemplateOwnerNode(Node);
		if (!OwnerNode.IsValid() || !OwnerNode->Widget.IsValid())
		{
			return false;
		}

		return TryReadBestWidgetLocTextInfo(OwnerNode->Widget.Get(), OutInfo);
	}

	bool ShouldExposeLocalizationIssueInCurrentWidget(const FWidgetHierarchyNode& Node)
	{
		if (!Node.bIsNestedWidgetTemplateChild)
		{
			return true;
		}

		FWidgetLocTextInfo OwnerLocTextInfo;
		if (!TryGetNestedTemplateOwnerLocTextInfo(Node, OwnerLocTextInfo))
		{
			return false;
		}

		const bool bOwnerLocalizationResolved = OwnerLocTextInfo.HasResolvedLocalization();
		if (bOwnerLocalizationResolved
			&& Node.GetTextLocalizationStatus() == ETextLocalizationStatus::Empty
			&& !Node.bHasHardcodedTextControl
			&& !HasUnverifiedTextControl(Node))
		{
			return false;
		}

		return true;
	}

	bool IsExposedLocalizationIssueNode(const FWidgetHierarchyNode& Node)
	{
		return Node.bIsTextWidget
			&& ShouldExposeLocalizationIssueInCurrentWidget(Node)
			&& (IsLocalizationMustFixNode(Node) || IsLocalizationReviewNode(Node));
	}

	bool TryGetEffectiveLocalizationLocTextInfo(const FWidgetHierarchyNode& Node, FWidgetLocTextInfo& OutInfo)
	{
		if (TryGetNestedTemplateOwnerLocTextInfo(Node, OutInfo))
		{
			return true;
		}

		OutInfo = FWidgetLocTextInfo();
		if (!Node.Widget.IsValid())
		{
			return false;
		}

		return TryReadBestWidgetLocTextInfo(Node.Widget.Get(), OutInfo);
	}

	ETextLocalizationStatus GetEffectiveLocalizationStatusForDisplay(const FWidgetHierarchyNode& Node)
	{
		FWidgetLocTextInfo LocTextInfo;
		if (TryGetNestedTemplateOwnerLocTextInfo(Node, LocTextInfo))
		{
			if (!LocTextInfo.Namespace.IsEmpty() && !LocTextInfo.Key.IsEmpty())
			{
				return ETextLocalizationStatus::LocalizedIdentity;
			}
		if (LocTextInfo.bCultureInvariant)
		{
			return ETextLocalizationStatus::CultureInvariant;
			}
			return ETextLocalizationStatus::Empty;
		}

		return Node.GetTextLocalizationStatus();
	}

	const FWidgetHierarchyNode* FindNestedTemplateLocalizationSourceNodeForOwner(
		const FWidgetHierarchyNode& OwnerNode,
		const bool bIssuesOnly)
	{
		if (OwnerNode.bIsNestedWidgetTemplateChild)
		{
			return nullptr;
		}

		const FWidgetHierarchyNode* BestNode = nullptr;
		int32 BestScore = INDEX_NONE;
		TArray<TSharedPtr<FWidgetHierarchyNode>> Stack = OwnerNode.Children;
		while (Stack.Num() > 0)
		{
			const TSharedPtr<FWidgetHierarchyNode> CandidateNode = Stack.Pop();
			if (!CandidateNode.IsValid())
			{
				continue;
			}

			Stack.Append(CandidateNode->Children);

			if (!CandidateNode->bIsNestedWidgetTemplateChild || !CandidateNode->bIsTextWidget)
			{
				continue;
			}

			const TSharedPtr<FWidgetHierarchyNode> CandidateOwnerNode = FindNestedTemplateOwnerNode(*CandidateNode);
			if (CandidateOwnerNode.Get() != &OwnerNode)
			{
				continue;
			}

			FWidgetLocTextInfo OwnerLocTextInfo;
			if (!TryGetNestedTemplateOwnerLocTextInfo(*CandidateNode, OwnerLocTextInfo))
			{
				continue;
			}

			const bool bIsIssue = IsExposedLocalizationIssueNode(*CandidateNode);
			if (bIssuesOnly && !bIsIssue)
			{
				continue;
			}

			int32 CandidateScore = 0;
			if (bIsIssue)
			{
				CandidateScore += IsLocalizationMustFixNode(*CandidateNode) ? 10000 : 8000;
			}
			CandidateScore += OwnerLocTextInfo.HasResolvedLocalization() ? 100 : 1000;
			if (CandidateNode->GetTextLocalizationStatus() == ETextLocalizationStatus::Empty)
			{
				CandidateScore += 50;
			}

			if (CandidateScore > BestScore)
			{
				BestScore = CandidateScore;
				BestNode = CandidateNode.Get();
			}
		}

		return BestNode;
	}

	const FWidgetHierarchyNode* GetRowLocalizationSourceNode(const FWidgetHierarchyNode& Node)
	{
		if (Node.bIsTextWidget)
		{
			return &Node;
		}

		return FindNestedTemplateLocalizationSourceNodeForOwner(Node, false);
	}

	const FWidgetHierarchyNode* GetRowLocalizationHighlightSourceNode(const FWidgetHierarchyNode& Node)
	{
		if (Node.bIsTextWidget)
		{
			return &Node;
		}

		return FindNestedTemplateLocalizationSourceNodeForOwner(Node, true);
	}

	FString GetNestedTemplateOwnerNameText(const FWidgetHierarchyNode& Node)
	{
		if (const TSharedPtr<FWidgetHierarchyNode> OwnerNode = FindNestedTemplateOwnerNode(Node))
		{
			return OwnerNode->WidgetName.ToString();
		}

		if (!Node.NestedTemplateOwnerName.IsNone())
		{
			return Node.NestedTemplateOwnerName.ToString();
		}

		return TEXT("상위 위젯 없음");
	}

	FString GetNestedTemplateOwnerClassText(const FWidgetHierarchyNode& Node)
	{
		if (const TSharedPtr<FWidgetHierarchyNode> OwnerNode = FindNestedTemplateOwnerNode(Node))
		{
			return OwnerNode->WidgetClassName.IsEmpty() ? TEXT("알 수 없음") : OwnerNode->WidgetClassName;
		}

		return Node.NestedTemplateSourceName.IsEmpty() ? TEXT("Embedded WidgetBlueprint") : Node.NestedTemplateSourceName;
	}

	FString BuildLocalizationIssueWidgetNameText(const FWidgetHierarchyNode& Node)
	{
		if (Node.bIsNestedWidgetTemplateChild)
		{
			return GetNestedTemplateOwnerNameText(Node);
		}

		return Node.WidgetName.ToString();
	}

	FString BuildLocalizationIssueClassText(const FWidgetHierarchyNode& Node)
	{
		if (Node.bIsNestedWidgetTemplateChild)
		{
			return GetNestedTemplateOwnerClassText(Node);
		}

		return Node.WidgetClassName.IsEmpty() ? TEXT("알 수 없음") : Node.WidgetClassName;
	}

	FString MakeCompactLocalizationText(const FString& Text, const int32 MaxLength = 90)
	{
		FString Result = Text.TrimStartAndEnd();
		Result.ReplaceInline(TEXT("\r"), TEXT(" "));
		Result.ReplaceInline(TEXT("\n"), TEXT(" "));
		Result.ReplaceInline(TEXT("\t"), TEXT(" "));
		while (Result.Contains(TEXT("  ")))
		{
			Result.ReplaceInline(TEXT("  "), TEXT(" "));
		}

		if (Result.Len() > MaxLength)
		{
			Result = Result.Left(FMath::Max(0, MaxLength - 3)) + TEXT("...");
		}

		return Result.IsEmpty() ? TEXT("<비어있음>") : Result;
	}

	FString BuildTextControlLocationLabel(const FTextControlUsageInfo& TextControl)
	{
		if (TextControl.Source == ETextControlSource::Cpp)
		{
			if (!TextControl.FilePath.IsEmpty() && TextControl.LineNumber > 0)
			{
				return FString::Printf(TEXT("%s:%d"), *FPaths::GetCleanFilename(TextControl.FilePath), TextControl.LineNumber);
			}

			return TEXT("C++ 소스");
		}

		return TextControl.Context.IsEmpty() ? TEXT("Blueprint 그래프") : FString::Printf(TEXT("Blueprint %s"), *TextControl.Context);
	}

	FString BuildLocalizationIssueReason(const FWidgetHierarchyNode& Node)
	{
		const ETextLocalizationStatus LocStatus = Node.GetTextLocalizationStatus();

		if (Node.bHasHardcodedTextControl)
		{
			for (const FTextControlUsageInfo& TextControl : Node.TextControlUsages)
			{
				if (TextControl.bHardcodedLiteral)
				{
					return FString::Printf(
						TEXT("%s에서 하드코딩 텍스트 인자가 감지됨: %s"),
						*BuildTextControlLocationLabel(TextControl),
						*MakeCompactLocalizationText(TextControl.ArgumentText));
				}
			}

			return TEXT("하드코딩 텍스트 제어가 감지됐지만 정확한 인자를 확인하지 못했습니다.");
		}

		if (LocStatus == ETextLocalizationStatus::UnkeyedLiteral)
		{
			if (Node.bHasCppTextControl || Node.bHasBlueprintTextControl)
			{
				return TEXT("코드/Blueprint로 텍스트를 제어하지만 기본 UE UTextBlock이 사용되고 있습니다.");
			}

			return TEXT("표준 FText에 Namespace/Key 또는 String Table identity가 없습니다.");
		}

		if (LocStatus == ETextLocalizationStatus::Empty)
		{
			FWidgetLocTextInfo OwnerLocTextInfo;
			if (TryGetNestedTemplateOwnerLocTextInfo(Node, OwnerLocTextInfo) && !OwnerLocTextInfo.HasResolvedLocalization())
			{
				TArray<FString> OwnerMissingFields;
				if (OwnerLocTextInfo.Namespace.IsEmpty())
				{
					OwnerMissingFields.Add(TEXT("Namespace"));
				}
				if (OwnerLocTextInfo.Key.IsEmpty())
				{
					OwnerMissingFields.Add(TEXT("Key"));
				}

				const FString OwnerMissingFieldLabel = OwnerMissingFields.Num() > 0
					? FString::Join(OwnerMissingFields, TEXT("/"))
					: TEXT("필수 필드");
				return FString::Printf(
					TEXT("상위 위젯의 %s %s 값이 비어있고 텍스트 제어 근거가 감지되지 않았습니다."),
					*GetLocTextPropertyLabel(OwnerLocTextInfo.Property),
					*OwnerMissingFieldLabel);
			}

			if (IsLowRiskStaticLocalizationReviewNode(Node))
			{
				return FString::Printf(
					TEXT("표준 FText가 비어 있고 현재 텍스트가 %s처럼 보입니다. 런타임에서 설정되는 값인지 확인하세요."),
					*GetLocalizationAuditStaticTextKindLabel(Node.TextPreview));
			}

			TArray<FString> MissingFields;
			if (Node.TextNamespace.IsEmpty())
			{
				MissingFields.Add(TEXT("Namespace"));
			}
			if (Node.TextKey.IsEmpty())
			{
				MissingFields.Add(TEXT("Key"));
			}

			const FString MissingFieldLabel = MissingFields.Num() > 0
				? FString::Join(MissingFields, TEXT("/"))
				: TEXT("필수 필드");
			return FString::Printf(
				TEXT("표준 FText의 %s identity가 없고 텍스트 제어 근거가 감지되지 않았습니다."),
				*MissingFieldLabel);
		}

		for (const FTextControlUsageInfo& TextControl : Node.TextControlUsages)
		{
			if (IsUnverifiedTextControlUsage(TextControl))
			{
				if (TextControl.bInjectedArgument)
				{
					return FString::Printf(
						TEXT("%s에서 텍스트를 제어하지만 인자가 함수 파라미터로 주입되어 호출부/원본 확인이 필요합니다: %s"),
						*BuildTextControlLocationLabel(TextControl),
						*MakeCompactLocalizationText(TextControl.ArgumentText));
				}

				return FString::Printf(
					TEXT("%s에서 텍스트를 제어하지만 인자가 동적 값이거나 자동 분류되지 않았습니다: %s"),
					*BuildTextControlLocationLabel(TextControl),
					*MakeCompactLocalizationText(TextControl.ArgumentText));
			}
		}

		if (Node.TextControlUsages.Num() == 0 && (Node.bHasCppTextControl || Node.bHasBlueprintTextControl))
		{
			return TEXT("텍스트 제어 근거는 있지만 상세 SetText 인자 정보를 확인할 수 없습니다.");
		}

		return TEXT("로컬라이제이션 이슈가 감지되지 않았습니다.");
	}

	TArray<FSourceUsageLocation> GetTextControlSourceLocations(const FWidgetHierarchyNode& Node)
	{
		TArray<FSourceUsageLocation> Locations;
		for (const FTextControlUsageInfo& TextControl : Node.TextControlUsages)
		{
			if (TextControl.Source != ETextControlSource::Cpp || TextControl.FilePath.IsEmpty() || TextControl.LineNumber <= 0)
			{
				continue;
			}

			FSourceUsageLocation Location;
			Location.FilePath = TextControl.FilePath;
			Location.LineNumber = TextControl.LineNumber;
			Locations.Add(Location);
		}

		Locations.Sort([](const FSourceUsageLocation& A, const FSourceUsageLocation& B)
		{
			return A.FilePath == B.FilePath ? A.LineNumber < B.LineNumber : A.FilePath < B.FilePath;
		});
		Locations.SetNum(Algo::Unique(Locations));
		return Locations;
	}

	FString BuildLocalizationIssueLabel(const FWidgetHierarchyNode& Node)
	{
		TArray<FString> Labels;
		const ETextLocalizationStatus LocStatus = GetEffectiveLocalizationStatusForDisplay(Node);
		FWidgetLocTextInfo LocTextInfo;
		const bool bHasEffectiveLocTextInfo = TryGetEffectiveLocalizationLocTextInfo(Node, LocTextInfo);
		const bool bEffectiveCodeLocalized = bHasEffectiveLocTextInfo
			? LocTextInfo.bCultureInvariant
			: Node.bTextCultureInvariant;

		if (LocStatus == ETextLocalizationStatus::UnkeyedLiteral)
		{
			Labels.Add(TEXT("기본 UE TextBlock"));
		}
		else if (LocStatus == ETextLocalizationStatus::Empty)
		{
			FWidgetLocTextInfo OwnerLocTextInfo;
			if (TryGetNestedTemplateOwnerLocTextInfo(Node, OwnerLocTextInfo))
			{
				if (!OwnerLocTextInfo.HasResolvedLocalization())
				{
					Labels.Add(FString::Printf(TEXT("%s 비어있음"), *GetLocTextPropertyLabel(OwnerLocTextInfo.Property)));
				}
			}
			else
			{
				Labels.Add(TEXT("FText identity 없음"));
			}
			if (IsLowRiskStaticLocalizationReviewNode(Node))
			{
				Labels.Add(GetLocalizationAuditStaticTextKindLabel(Node.TextPreview));
			}
		}
		else if (LocStatus == ETextLocalizationStatus::CodeControlled)
		{
			Labels.Add(TEXT("코드 제어"));
		}
		else if (LocStatus == ETextLocalizationStatus::LocalizedIdentity)
		{
			Labels.Add(TEXT("로컬 적용됨"));
		}

		if (Node.bHasHardcodedTextControl)
		{
			Labels.Add(TEXT("하드코딩"));
		}
		if (bEffectiveCodeLocalized)
		{
			Labels.Add(TEXT("Culture invariant"));
		}
		if (Node.bHasCppTextControl)
		{
			Labels.Add(TEXT("C++ 텍스트"));
		}
		if (Node.bHasBlueprintTextControl)
		{
			Labels.Add(TEXT("BP 텍스트"));
		}

		return Labels.Num() > 0 ? FString::Join(Labels, TEXT(" / ")) : TEXT("텍스트");
	}

	FLinearColor GetLocalizationAccentColor(const FWidgetHierarchyNode& Node)
	{
		const ETextLocalizationStatus LocStatus = GetEffectiveLocalizationStatusForDisplay(Node);

		if (Node.bHasHardcodedTextControl || LocStatus == ETextLocalizationStatus::UnkeyedLiteral)
		{
			return FLinearColor(1.0f, 0.25f, 0.2f);
		}
		if (LocStatus == ETextLocalizationStatus::Empty)
		{
			return FLinearColor(1.0f, 0.55f, 0.2f);
		}
		if (IsLocalizationReviewNode(Node))
		{
			return FLinearColor(0.35f, 0.75f, 1.0f);
		}
		if (LocStatus == ETextLocalizationStatus::LocalizedIdentity)
		{
			return FLinearColor(0.3f, 0.85f, 0.45f);
		}

		return FLinearColor(0.7f, 0.7f, 0.72f);
	}

	FLinearColor GetLocalizationHighlightColor(const FWidgetHierarchyNode& Node)
	{
		if (!ShouldExposeLocalizationIssueInCurrentWidget(Node))
		{
			return FLinearColor::Transparent;
		}

		FLinearColor Color = GetLocalizationAccentColor(Node);
		if (IsLocalizationMustFixNode(Node))
		{
			Color.A = 0.20f;
			return Color;
		}
		if (IsLocalizationReviewNode(Node))
		{
			Color.A = 0.12f;
			return Color;
		}

		Color.A = 0.0f;
		return Color;
	}

	FWidgetReference GetWidgetReferenceForNode(const TSharedPtr<FWidgetBlueprintEditor>& Editor, UWidget* Widget)
	{
		if (!Editor.IsValid() || !Widget)
		{
			return FWidgetReference();
		}

		if (Widget->GetTypedOuter<UUserWidget>() != nullptr)
		{
			return Editor->GetReferenceFromPreview(Widget);
		}

		return Editor->GetReferenceFromTemplate(Widget);
	}

	TMap<FName, TWeakObjectPtr<UWidgetAnimation>> BuildAnimationLookupMap(UWidgetBlueprint* WidgetBP)
	{
		TMap<FName, TWeakObjectPtr<UWidgetAnimation>> Result;
		if (!WidgetBP)
		{
			return Result;
		}

		for (UWidgetBlueprint* CurrentBP = WidgetBP; CurrentBP; )
		{
			for (UWidgetAnimation* Animation : CurrentBP->Animations)
			{
				if (!Animation)
				{
					continue;
				}

				AddAnimationLookupEntry(Result, Animation->GetFName(), Animation);
				if (Animation->GetMovieScene())
				{
					AddAnimationLookupEntry(Result, Animation->GetMovieScene()->GetFName(), Animation);
				}
			}

			CurrentBP = CurrentBP->ParentClass
				? Cast<UWidgetBlueprint>(CurrentBP->ParentClass->ClassGeneratedBy)
				: nullptr;
		}

		for (UClass* CurrentClass = WidgetBP->GeneratedClass; CurrentClass; CurrentClass = CurrentClass->GetSuperClass())
		{
			UWidgetBlueprintGeneratedClass* WidgetGeneratedClass = Cast<UWidgetBlueprintGeneratedClass>(CurrentClass);
			if (!WidgetGeneratedClass)
			{
				continue;
			}

			for (UWidgetAnimation* Animation : WidgetGeneratedClass->Animations)
			{
				if (!Animation)
				{
					continue;
				}

				AddAnimationLookupEntry(Result, Animation->GetFName(), Animation);
				if (Animation->GetMovieScene())
				{
					AddAnimationLookupEntry(Result, Animation->GetMovieScene()->GetFName(), Animation);
				}
			}
		}

		return Result;
	}

	TArray<FDiscoveredAnimationInfo> BuildDiscoveredAnimations(UWidgetBlueprint* WidgetBP)
	{
		TArray<FDiscoveredAnimationInfo> Result;
		if (!WidgetBP)
		{
			return Result;
		}

		TSet<UWidgetAnimation*> SeenAnimations;
		for (UWidgetBlueprint* CurrentBP = WidgetBP; CurrentBP; )
		{
			const bool bIsInherited = ShouldMarkAsInherited(WidgetBP, CurrentBP);
			const FString InheritedSourceName = bIsInherited ? CurrentBP->GetName() : FString();

			for (UWidgetAnimation* Animation : CurrentBP->Animations)
			{
				if (!Animation || SeenAnimations.Contains(Animation))
				{
					continue;
				}

				SeenAnimations.Add(Animation);

				FDiscoveredAnimationInfo Info;
				Info.Name = Animation->GetFName();
				Info.Animation = Animation;
				Info.bIsInherited = bIsInherited;
				Info.InheritedSourceName = InheritedSourceName;
				Result.Add(MoveTemp(Info));
			}

			CurrentBP = CurrentBP->ParentClass
				? Cast<UWidgetBlueprint>(CurrentBP->ParentClass->ClassGeneratedBy)
				: nullptr;
		}

		return Result;
	}
}

const FWidgetAnalysisData& SBindWidgetPanel::CppData() const
{
	if (Analyzer.IsValid())
	{
		return Analyzer->GetAnalysisData();
	}
	return EmptyAnalysisData;
}

void SBindWidgetPanel::Construct(const FArguments& InArgs)
{
	WeakEditor = InArgs._WidgetBlueprintEditor;

	// 분리된 모듈 초기화
	TreeBuilder = MakeShared<FWidgetTreeBuilder>();
	Analyzer = GetCachedWidgetAnalyzer(GetWidgetBlueprint());
	TreeFilter = MakeShared<FWidgetTreeFilter>();
	ExportManager = MakeShared<FWidgetExportManager>();

	SearchText = FText::FromString(Settings().LastSearchText);
	SearchTextLower = Settings().LastSearchText.ToLower();

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	if (Editor.IsValid())
	{
		SelectedWidgetsChangedHandle = Editor->OnSelectedWidgetsChanged.AddSP(this, &SBindWidgetPanel::OnEditorSelectionChanged);
		WidgetPreviewUpdatedHandle = Editor->OnWidgetPreviewUpdated.AddSP(this, &SBindWidgetPanel::HandleWidgetPreviewUpdated);
		WidgetAnimationsUpdatedHandle = Editor->OnWidgetAnimationsUpdated.AddSP(this, &SBindWidgetPanel::HandleWidgetAnimationsUpdated);
		BlueprintRefreshHandle = Editor->OnRefresh().AddSP(this, &SBindWidgetPanel::HandleBlueprintEditorRefresh);
	}

	auto RequestBindFilterRefresh = [this]()
	{
		MarkUserInteraction();
		RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
		if (TreeView.IsValid())
		{
			TreeView->RequestTreeRefresh();
		}
	};

	auto MakeBindFilterToggle = [this, RequestBindFilterRefresh](
		const FText& Label,
		const FText& ToolTip,
		TFunction<bool()> Getter,
		TFunction<void(bool)> Setter,
		const FLinearColor& ActiveColor) -> TSharedRef<SWidget>
	{
		return SNew(SCheckBox)
			.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
			.ToolTipText(ToolTip)
			.IsChecked_Lambda([Getter]() { return Getter() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Setter, RequestBindFilterRefresh](ECheckBoxState State)
			{
				Setter(State == ECheckBoxState::Checked);
				RequestBindFilterRefresh();
			})
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity_Lambda([Getter, ActiveColor]()
				{
					return Getter()
						? FSlateColor(ActiveColor)
						: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
				})
			];
	};

	auto MakeLocalizationEditorRow = [](const FText& Label, const TSharedRef<SWidget>& ValueWidget) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SBox)
				.WidthOverride(92.f)
				[
					SNew(STextBlock)
					.Text(Label)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.65f, 0.65f, 0.65f)))
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				ValueWidget
			];
	};

	auto RequestBadgeRefresh = [this]()
	{
		MarkUserInteraction();
		RefreshWidgetTree();
	};

	auto MakeBadgeToggle = [RequestBadgeRefresh](
		const FText& Label,
		const FText& ToolTipText,
		TFunction<bool()> Getter,
		TFunction<void(bool)> Setter,
		const FLinearColor& ActiveColor) -> TSharedRef<SWidget>
	{
		return SNew(SCheckBox)
			.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
			.ToolTipText(ToolTipText)
			.IsChecked_Lambda([Getter]()
			{
				return Getter() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([Setter, RequestBadgeRefresh](ECheckBoxState State)
			{
				Setter(State == ECheckBoxState::Checked);
				RequestBadgeRefresh();
			})
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity_Lambda([Getter, ActiveColor]()
				{
					return Getter()
						? FSlateColor(ActiveColor)
						: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.65f));
				})
			];
	};

	ChildSlot
	[
		SNew(SVerticalBox)

		// 헤더 1줄: 툴 이름
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 4.f, 8.f, 2.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Header", "Widget Hierarchy (BindWidget Status)"))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
		]

		// 헤더 2줄: 컨트롤 바 (좌: Vis/Dev | 중: 네비게이션 | 우: Auto Refresh/Settings)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 2.f, 8.f, 4.f)
		[
			SNew(SHorizontalBox)

			// 좌측: BindWidget, Visibility, Developer 토글 버튼
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				// BindWidget 토글 버튼 (기본 ON)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 4, 0)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor_Lambda([this]()
					{
						return Settings().bBindWidgetModeEnabled
							? FLinearColor(0.2f, 0.8f, 0.4f, 0.3f)  // ON: 녹색 배경
							: FLinearColor(0.3f, 0.3f, 0.3f, 0.5f); // OFF: 어두운 배경
					})
					.Padding(FMargin(2))
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "FlatButton")
						.ContentPadding(FMargin(4, 2))
						.ToolTipText(LOCTEXT("BindWidgetToggleTip", "Show BindWidget status and filters\n(Bound, Missing, Optional, Name Lookup, Slot, Animation)"))
						.OnClicked_Lambda([this]()
						{
							Settings().bBindWidgetModeEnabled = !Settings().bBindWidgetModeEnabled;
							MarkUserInteraction();
							RefreshWidgetTree();
							return FReply::Handled();
						})
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0, 0, 4, 0)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("BindWidgetIcon", "🔗"))
								.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
								.ColorAndOpacity_Lambda([this]()
								{
									return Settings().bBindWidgetModeEnabled
										? FSlateColor(FLinearColor(0.2f, 0.8f, 0.4f))
										: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.6f));
								})
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("BindWidgetToggle", "BIND"))
								.ColorAndOpacity_Lambda([this]()
								{
									return Settings().bBindWidgetModeEnabled
										? FSlateColor(FLinearColor::White)
										: FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f));
								})
							]
						]
					]
				]
				// Visibility 토글 버튼
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 4, 0)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor_Lambda([this]()
					{
						return Settings().bShowVisibilityInfo
							? FLinearColor(0.3f, 0.8f, 0.9f, 0.3f)  // ON: 시안 배경
							: FLinearColor(0.3f, 0.3f, 0.3f, 0.5f); // OFF: 어두운 배경
					})
					.Padding(FMargin(2))
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "FlatButton")
						.ContentPadding(FMargin(4, 2))
						.ToolTipText(LOCTEXT("VisibilityToggleTip", "Show widget visibility status\n(Visible, Hidden, Collapsed, HitTestInvisible)\nHighlights widgets affected by parent visibility"))
						.OnClicked_Lambda([this]()
						{
							Settings().bShowVisibilityInfo = !Settings().bShowVisibilityInfo;
							MarkUserInteraction();
							RefreshWidgetTree();
							return FReply::Handled();
						})
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0, 0, 4, 0)
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush("Icons.Visible"))
								.DesiredSizeOverride(FVector2D(12, 12))
								.ColorAndOpacity_Lambda([this]()
								{
									return Settings().bShowVisibilityInfo
										? FSlateColor(FLinearColor(0.3f, 0.8f, 0.9f))
										: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.6f));
								})
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("VisibilityToggle", "VIS"))
								.ColorAndOpacity_Lambda([this]()
								{
									return Settings().bShowVisibilityInfo
										? FSlateColor(FLinearColor::White)
										: FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f));
								})
							]
						]
					]
				]
				// Standard FText audit mode toggle
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 4, 0)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor_Lambda([this]()
					{
						return Settings().bShowLocalizationInfo
							? FLinearColor(0.8f, 0.45f, 0.2f, 0.3f)
							: FLinearColor(0.3f, 0.3f, 0.3f, 0.5f);
					})
					.Padding(FMargin(2))
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "FlatButton")
						.ContentPadding(FMargin(4, 2))
						.ToolTipText(LOCTEXT("LocalizationToggleTip", "Audit standard Unreal TextBlock and RichTextBlock values\n(Empty, localized identity, culture invariant, unkeyed literal, and code-controlled text)"))
						.OnClicked_Lambda([this]()
						{
							Settings().bShowLocalizationInfo = !Settings().bShowLocalizationInfo;
							MarkUserInteraction();
							AnalyzeCppCode();
							RefreshWidgetTree();
							return FReply::Handled();
						})
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0, 0, 4, 0)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("LocalizationIcon", "TXT"))
								.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
								.ColorAndOpacity_Lambda([this]()
								{
									return Settings().bShowLocalizationInfo
										? FSlateColor(FLinearColor(0.95f, 0.65f, 0.25f))
										: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.6f));
								})
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("LocalizationToggle", "TEXT"))
								.ColorAndOpacity_Lambda([this]()
								{
									return Settings().bShowLocalizationInfo
										? FSlateColor(FLinearColor::White)
										: FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f));
								})
							]
						]
					]
				]
				// Developer 모드 토글 버튼
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor_Lambda([this]()
					{
						return Settings().bShowDeveloperMode
							? FLinearColor(0.9f, 0.7f, 0.2f, 0.3f)  // ON: 주황 배경
							: FLinearColor(0.3f, 0.3f, 0.3f, 0.5f); // OFF: 어두운 배경
					})
					.Padding(FMargin(2))
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "FlatButton")
						.ContentPadding(FMargin(4, 2))
						.ToolTipText(LOCTEXT("DeveloperToggleTip", "Show developer tools\n(Usage Panel, Export Buffer, Checkboxes)"))
						.OnClicked_Lambda([this]()
						{
							Settings().bShowDeveloperMode = !Settings().bShowDeveloperMode;
							Settings().bShowUsagePanel = Settings().bShowDeveloperMode;
							Settings().bLogBindWidgetOnClick = Settings().bShowDeveloperMode;
							MarkUserInteraction();
							RefreshWidgetTree();
							return FReply::Handled();
						})
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0, 0, 4, 0)
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush("Icons.Settings"))
								.DesiredSizeOverride(FVector2D(12, 12))
								.ColorAndOpacity_Lambda([this]()
								{
									return Settings().bShowDeveloperMode
										? FSlateColor(FLinearColor(0.9f, 0.7f, 0.2f))
										: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.6f));
								})
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("DeveloperToggle", "DEV"))
								.ColorAndOpacity_Lambda([this]()
								{
									return Settings().bShowDeveloperMode
										? FSlateColor(FLinearColor::White)
										: FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f));
								})
							]
						]
					]
				]
			]

			// 가운데: 스페이서 (좌우 균형)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNullWidget::NullWidget
			]

			// 우측: Auto Refresh + Refresh 버튼 + Settings
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				// Auto Refresh 체크박스
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.ToolTipText(LOCTEXT("AutoRefreshTip", "Automatically refresh widget tree every second"))
					.IsChecked_Lambda([this]()
					{
						return Settings().bAutoRefreshEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
					{
						Settings().bAutoRefreshEnabled = (NewState == ECheckBoxState::Checked);
					})
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 8, 0)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AutoRefresh", "Auto Refresh"))
				]
				// Current UMG asset references
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 4, 0)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor(FLinearColor(0.3f, 0.3f, 0.3f, 0.5f))
					.Padding(FMargin(2))
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "FlatButton")
						.ContentPadding(FMargin(6, 2))
						.ToolTipText(LOCTEXT("UsedByTip", "Show assets that directly reference the current Widget Blueprint"))
						.OnClicked_Lambda([this]()
						{
							OpenUsedByWindow();
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("UsedByButton", "Used By"))
							.ColorAndOpacity(FSlateColor(FLinearColor(0.85f, 0.85f, 0.85f)))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						]
					]
				]
				// Refresh 버튼 (아이콘만)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 4, 0)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "FlatButton")
					.ContentPadding(FMargin(4, 2))
					.ToolTipText(LOCTEXT("RefreshAllTip", "Refresh widget tree + Re-analyze C++ code\n(Detects added/deleted widgets, animations, and missing widgets)"))
					.OnClicked_Lambda([this]()
					{
						AnalyzeCppCode();
						RefreshWidgetTree(true);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("RefreshIcon", "🔄"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
					]
				]
				// Settings 버튼 (아이콘만)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "FlatButton")
					.ContentPadding(FMargin(4, 2))
					.ToolTipText(LOCTEXT("SettingsTip", "Configure colors and filters"))
					.OnClicked_Lambda([this]()
					{
						OpenSettingsWindow();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("SettingsIcon", "⚙"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
					]
				]
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 4.f, 8.f, 2.f)
		[
			SNew(SSeparator)
		]

		// Badge visibility row: 표시 배지만 숨기고, 항목/필터 결과는 유지한다.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("BadgeVisibilityLabel", "Badges:"))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f)))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SWrapBox)
				.UseAllottedSize(true)
				.InnerSlotPadding(FVector2D(2.f, 2.f))
				+ SWrapBox::Slot()
				[
					MakeBadgeToggle(
						LOCTEXT("BadgeToggleBP", "BP"),
						LOCTEXT("BadgeToggleBPTip", "Blueprint 사용 뱃지만 표시/숨김합니다. 항목 필터에는 영향을 주지 않습니다."),
						[this]() { return Settings().bShowBPBadge; },
						[this](bool bValue) { Settings().bShowBPBadge = bValue; },
						FLinearColor(0.3f, 0.6f, 1.0f))
				]
				+ SWrapBox::Slot()
				[
					MakeBadgeToggle(
						LOCTEXT("BadgeToggleBPRef", "BP REF"),
						LOCTEXT("BadgeToggleBPRefTip", "Blueprint 위젯 트리 참조 뱃지만 표시/숨김합니다. 항목 필터에는 영향을 주지 않습니다."),
						[this]() { return Settings().bShowBPRefBadge; },
						[this](bool bValue) { Settings().bShowBPRefBadge = bValue; },
						FLinearColor(0.45f, 0.8f, 1.0f))
				]
				+ SWrapBox::Slot()
				[
					MakeBadgeToggle(
						LOCTEXT("BadgeToggleParentCpp", "P.CPP"),
						LOCTEXT("BadgeToggleParentCppTip", "부모 C++ 사용 뱃지만 표시/숨김합니다. 항목 필터에는 영향을 주지 않습니다."),
						[this]() { return Settings().bShowParentCppBadge; },
						[this](bool bValue) { Settings().bShowParentCppBadge = bValue; },
						FLinearColor(0.9f, 0.7f, 0.2f))
				]
				+ SWrapBox::Slot()
				[
					MakeBadgeToggle(
						LOCTEXT("BadgeToggleLocalization", "LOC/TXT"),
						LOCTEXT("BadgeToggleLocalizationTip", "Localization/Text 관련 뱃지만 표시/숨김합니다. 항목 필터에는 영향을 주지 않습니다."),
						[this]() { return Settings().bShowLocalizationBadges; },
						[this](bool bValue) { Settings().bShowLocalizationBadges = bValue; },
						FLinearColor(1.0f, 0.68f, 0.25f))
				]
				+ SWrapBox::Slot()
				[
					MakeBadgeToggle(
						LOCTEXT("BadgeToggleVisibility", "VIS"),
						LOCTEXT("BadgeToggleVisibilityTip", "Visibility 관련 뱃지만 표시/숨김합니다. 항목 필터에는 영향을 주지 않습니다."),
						[this]() { return Settings().bShowVisibilityBadges; },
						[this](bool bValue) { Settings().bShowVisibilityBadges = bValue; },
						FLinearColor(0.7f, 0.5f, 1.0f))
				]
			]
		]

		// BindWidget 필터 행 (BINDWIDGET 버튼 활성화 시만 표시)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 2.f, 8.f, 2.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				return Settings().bBindWidgetModeEnabled ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 2.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("BWFilterLabel", "Show:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f)))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SWrapBox)
					.UseAllottedSize(true)
					.InnerSlotPadding(FVector2D(2.f, 2.f))
					+ SWrapBox::Slot()
					[
						MakeBindFilterToggle(
							LOCTEXT("BWFilterBound", "Bound"),
							LOCTEXT("BWFilterBoundTip", "Show bound widgets"),
							[this]() { return Settings().bFilterShowBound; },
							[this](bool bValue) { Settings().bFilterShowBound = bValue; },
							Settings().BoundColor)
					]
					+ SWrapBox::Slot()
					[
						MakeBindFilterToggle(
							LOCTEXT("BWFilterMissing", "Missing"),
							LOCTEXT("BWFilterMissingTip", "Show missing widgets"),
							[this]() { return Settings().bFilterShowMissing; },
							[this](bool bValue) { Settings().bFilterShowMissing = bValue; },
							Settings().MissingColor)
					]
					+ SWrapBox::Slot()
					[
						MakeBindFilterToggle(
							LOCTEXT("BWFilterOptional", "Optional"),
							LOCTEXT("BWFilterOptionalTip", "Show optional widgets"),
							[this]() { return Settings().bFilterShowOptional; },
							[this](bool bValue) { Settings().bFilterShowOptional = bValue; },
							Settings().OptionalColor)
					]
					+ SWrapBox::Slot()
					[
						MakeBindFilterToggle(
							LOCTEXT("BWFilterNameLookup", "Name Lookup"),
							LOCTEXT("BWFilterNameLookupTip", "Show Name Lookup widgets"),
							[this]() { return Settings().bFilterShowNameLookup; },
							[this](bool bValue) { Settings().bFilterShowNameLookup = bValue; },
							Settings().NameLookupColor)
					]
					+ SWrapBox::Slot()
					[
						MakeBindFilterToggle(
							LOCTEXT("BWFilterSlot", "Slot"),
							LOCTEXT("BWFilterSlotTip", "Show slot/container widgets"),
							[this]() { return Settings().bFilterShowSlot; },
							[this](bool bValue) { Settings().bFilterShowSlot = bValue; },
							FLinearColor(0.6f, 0.9f, 1.0f))
					]
					+ SWrapBox::Slot()
					[
						MakeBindFilterToggle(
							LOCTEXT("BWFilterAnimation", "Animation"),
							LOCTEXT("BWFilterAnimationTip", "Show animation entries"),
							[this]() { return Settings().bFilterShowAnimation; },
							[this](bool bValue) { Settings().bFilterShowAnimation = bValue; },
							FLinearColor(0.7f, 0.5f, 1.0f))
					]
					+ SWrapBox::Slot()
					[
						MakeBindFilterToggle(
							LOCTEXT("BWFilterInherited", "Inherited"),
							LOCTEXT("BWFilterInheritedTip", "Show widgets inherited from parent widget blueprints/classes"),
							[this]() { return Settings().bShowInheritedWidgets; },
							[this](bool bValue) { Settings().bShowInheritedWidgets = bValue; },
							FLinearColor(0.72f, 0.72f, 0.72f))
					]
					+ SWrapBox::Slot()
					[
						SNew(SCheckBox)
						.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
						.ToolTipText(LOCTEXT("BWFilterParentCppTip", "Analyze native parent C++ classes and include inherited Name Lookup usage"))
						.IsChecked_Lambda([this]() { return Settings().bIncludeParentCpp ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
						{
							Settings().bIncludeParentCpp = (State == ECheckBoxState::Checked);
							if (Analyzer.IsValid())
							{
								Analyzer->InvalidateCache();
							}
							MarkUserInteraction();
							AnalyzeCppCode();
							RefreshWidgetTree();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("BWFilterParentCpp", "Parent C++"))
							.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
							.ColorAndOpacity_Lambda([this]()
							{
								return Settings().bIncludeParentCpp
									? FSlateColor(Settings().NameLookupColor)
									: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
							})
						]
					]
					+ SWrapBox::Slot()
					[
						MakeBindFilterToggle(
							LOCTEXT("BWFilterNormal", "Normal"),
							LOCTEXT("BWFilterNormalTip", "Show non-BindWidget widgets"),
							[this]() { return Settings().bFilterShowNormal; },
							[this](bool bValue) { Settings().bFilterShowNormal = bValue; },
							FLinearColor(0.8f, 0.8f, 0.8f))
					]
				]
			]
		]

		// Visibility 필터 행 (VISIBILITY 버튼 활성화 시만 표시)
		// VISIBILITY 필터 행 - 위젯 상태 필터 (Visible, Hidden, Collapsed, HT, SHT)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 2.f, 8.f, 2.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				return Settings().bShowVisibilityInfo ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0, 0, 8, 0)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisFilterLabel", "State:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f)))
				]
				// Visible 필터
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked_Lambda([this]() { return Settings().bVisFilterVisible ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bVisFilterVisible = (State == ECheckBoxState::Checked);
						MarkUserInteraction();
						RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
						if (TreeView.IsValid()) TreeView->RequestTreeRefresh();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisFilterVisible", "Visible"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bVisFilterVisible
								? FSlateColor(FLinearColor(0.2f, 0.8f, 0.2f))
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
				// Hidden 필터
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked_Lambda([this]() { return Settings().bVisFilterHidden ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bVisFilterHidden = (State == ECheckBoxState::Checked);
						MarkUserInteraction();
						RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
						if (TreeView.IsValid()) TreeView->RequestTreeRefresh();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisFilterHidden", "Hidden"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bVisFilterHidden
								? FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f))
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
				// Collapsed 필터
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked_Lambda([this]() { return Settings().bVisFilterCollapsed ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bVisFilterCollapsed = (State == ECheckBoxState::Checked);
						MarkUserInteraction();
						RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
						if (TreeView.IsValid()) TreeView->RequestTreeRefresh();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisFilterCollapsed", "Collapsed"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bVisFilterCollapsed
								? FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f))
								: FSlateColor(FLinearColor(0.4f, 0.4f, 0.4f));
						})
					]
				]
				// HitTestInvisible 필터
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked_Lambda([this]() { return Settings().bVisFilterHitTestInvisible ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bVisFilterHitTestInvisible = (State == ECheckBoxState::Checked);
						MarkUserInteraction();
						RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
						if (TreeView.IsValid()) TreeView->RequestTreeRefresh();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisFilterHT", "HT"))
						.ToolTipText(LOCTEXT("VisFilterHTTip", "HitTestInvisible"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bVisFilterHitTestInvisible
								? FSlateColor(FLinearColor(0.3f, 0.8f, 0.9f))
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
				// SelfHitTestInvisible 필터
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 8, 0)
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked_Lambda([this]() { return Settings().bVisFilterSelfHitTestInvisible ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bVisFilterSelfHitTestInvisible = (State == ECheckBoxState::Checked);
						MarkUserInteraction();
						RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
						if (TreeView.IsValid()) TreeView->RequestTreeRefresh();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisFilterSHT", "SHT"))
						.ToolTipText(LOCTEXT("VisFilterSHTTip", "SelfHitTestInvisible"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bVisFilterSelfHitTestInvisible
								? FSlateColor(FLinearColor(0.3f, 0.7f, 0.8f))
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
				// 구분선
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0, 0, 8, 0)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisFilterSep", "|"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.4f, 0.4f, 0.4f)))
				]
				// Control 라벨
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0, 0, 8, 0)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisCtrlLabel", "Ctrl:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f)))
				]
				// Anim 필터
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked_Lambda([this]() { return Settings().bVisFilterAnim ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bVisFilterAnim = (State == ECheckBoxState::Checked);
						MarkUserInteraction();
						RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
						if (TreeView.IsValid()) TreeView->RequestTreeRefresh();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisFilterAnim", "🎬"))
						.ToolTipText(LOCTEXT("VisFilterAnimTip", "Animation visibility control"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bVisFilterAnim
								? FSlateColor(FLinearColor(0.7f, 0.5f, 1.0f))
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
				// C++ 필터
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked_Lambda([this]() { return Settings().bVisFilterCpp ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bVisFilterCpp = (State == ECheckBoxState::Checked);
						MarkUserInteraction();
						RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
						if (TreeView.IsValid()) TreeView->RequestTreeRefresh();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisFilterCpp", "💻"))
						.ToolTipText(LOCTEXT("VisFilterCppTip", "C++ visibility control"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bVisFilterCpp
								? FSlateColor(FLinearColor(0.9f, 0.7f, 0.2f))
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
				// BP 필터
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked_Lambda([this]() { return Settings().bVisFilterBP ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bVisFilterBP = (State == ECheckBoxState::Checked);
						MarkUserInteraction();
						RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
						if (TreeView.IsValid()) TreeView->RequestTreeRefresh();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisFilterBP", "📋"))
						.ToolTipText(LOCTEXT("VisFilterBPTip", "Blueprint visibility control"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bVisFilterBP
								? FSlateColor(FLinearColor(0.3f, 0.6f, 1.0f))
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
			]
		]

		// Localization 필터 행
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 2.f, 8.f, 2.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				return Settings().bShowLocalizationInfo ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0, 0, 8, 0)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("LocFilterLabel", "텍스트:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f)))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					MakeBindFilterToggle(
						LOCTEXT("LocFilterIssues", "이슈"),
						LOCTEXT("LocFilterIssuesTip", "Show the Text Audit Issues virtual root above the widget tree"),
						[this]() { return Settings().bTextShowIssueRoot; },
						[this](bool bValue) { Settings().bTextShowIssueRoot = bValue; },
						FLinearColor(1.0f, 0.55f, 0.2f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					MakeBindFilterToggle(
						LOCTEXT("LocFilterPlain", "Unkeyed"),
						LOCTEXT("LocFilterPlainTip", "Show non-empty text with no namespace/key identity"),
						[this]() { return Settings().bTextFilterUnkeyedLiteral; },
						[this](bool bValue) { Settings().bTextFilterUnkeyedLiteral = bValue; },
						FLinearColor(1.0f, 0.35f, 0.35f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					MakeBindFilterToggle(
						LOCTEXT("LocFilterTextEmpty", "Empty"),
						LOCTEXT("LocFilterTextEmptyTip", "Show empty TextBlock and RichTextBlock values"),
						[this]() { return Settings().bTextFilterEmpty; },
						[this](bool bValue) { Settings().bTextFilterEmpty = bValue; },
						FLinearColor(1.0f, 0.55f, 0.25f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					MakeBindFilterToggle(
						LOCTEXT("LocFilterCode", "코드"),
						LOCTEXT("LocFilterCodeTip", "C++ 또는 Blueprint로 텍스트가 제어되는 위젯을 표시합니다"),
						[this]() { return Settings().bTextFilterCodeControlled; },
						[this](bool bValue) { Settings().bTextFilterCodeControlled = bValue; },
						FLinearColor(0.35f, 0.75f, 1.0f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					MakeBindFilterToggle(
						LOCTEXT("LocFilterHardcoded", "하드코딩"),
						LOCTEXT("LocFilterHardcodedTip", "하드코딩 텍스트 리터럴로 보이는 텍스트 제어를 표시합니다"),
						[this]() { return Settings().bTextFilterHardcoded; },
						[this](bool bValue) { Settings().bTextFilterHardcoded = bValue; },
						FLinearColor(1.0f, 0.25f, 0.25f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					MakeBindFilterToggle(
						LOCTEXT("LocFilterLocalized", "Localized"),
						LOCTEXT("LocFilterLocalizedTip", "Show text with a namespace/key or String Table identity"),
						[this]() { return Settings().bTextFilterLocalized; },
						[this](bool bValue) { Settings().bTextFilterLocalized = bValue; },
						FLinearColor(0.3f, 0.85f, 0.45f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeBindFilterToggle(
						LOCTEXT("LocFilterOther", "기타"),
						LOCTEXT("LocFilterOtherTip", "Show culture-invariant, other text, and non-text rows"),
						[this]() { return Settings().bTextFilterOther; },
						[this](bool bValue) { Settings().bTextFilterOther = bValue; },
						FLinearColor(0.7f, 0.7f, 0.72f))
				]

			]
		]

		// Name Copy 행 (Localization 모드에서만 표시)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 2.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				return Settings().bShowLocalizationInfo ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 8.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("NameCopyRowLabel", "Name Copy:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.75f, 0.75f, 0.75f)))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(SCheckBox)
					.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.ToolTipText(LOCTEXT("NameCopyModeTip", "Localization 모드에서 여러 위젯 이름만 체크해 클립보드로 복사합니다"))
					.IsChecked_Lambda([this]()
					{
						return Settings().bNameCopyMode ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						Settings().bNameCopyMode = State == ECheckBoxState::Checked;
						MarkUserInteraction();
						RefreshWidgetTree();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("NameCopyModeLabel", "ON"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return Settings().bNameCopyMode
								? FSlateColor(FLinearColor(0.95f, 0.8f, 0.25f))
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 6.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Visibility_Lambda([this]()
					{
						return Settings().bNameCopyMode ? EVisibility::Visible : EVisibility::Collapsed;
					})
					.Text_Lambda([this]()
					{
						return FText::Format(LOCTEXT("NameCopySelectionCount", "선택 {0}"), FText::AsNumber(NameCopySelectedWidgetNames.Num()));
					})
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.75f, 0.75f, 0.75f)))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 3.f, 0.f)
				[
					SNew(SButton)
					.Visibility_Lambda([this]()
					{
						return Settings().bNameCopyMode ? EVisibility::Visible : EVisibility::Collapsed;
					})
					.IsEnabled_Lambda([this]() { return NameCopySelectedWidgetNames.Num() > 0; })
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(FMargin(4.f, 1.f))
					.ToolTipText(LOCTEXT("NameCopyCopyButtonTip", "체크한 위젯 이름을 줄 단위로 복사합니다"))
					.OnClicked_Lambda([this]()
					{
						CopyNameCopySelectionToClipboard();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("NameCopyCopyButton", "Copy"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Visibility_Lambda([this]()
					{
						return Settings().bNameCopyMode ? EVisibility::Visible : EVisibility::Collapsed;
					})
					.IsEnabled_Lambda([this]() { return NameCopySelectedWidgetNames.Num() > 0; })
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(FMargin(4.f, 1.f))
					.ToolTipText(LOCTEXT("NameCopyClearButtonTip", "Name Copy 선택 목록을 비웁니다"))
					.OnClicked_Lambda([this]()
					{
						ClearNameCopySelection();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("NameCopyClearButton", "Clear"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					]
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 4.f, 8.f, 6.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SAssignNew(SearchBox, SSearchBox)
				.HintText(LOCTEXT("SearchHint", "Search widgets, classes, slots, animations..."))
				.ToolTipText(LOCTEXT("SearchTip", "Filters and highlights matches. Auto-jumps to first match."))
				.SelectAllTextWhenFocused(false)
				.DelayChangeNotificationsWhileTyping(true)
				.DelayChangeNotificationsWhileTypingSeconds(0.1f)
				.OnTextChanged(this, &SBindWidgetPanel::OnSearchTextChanged)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ToolTipText(LOCTEXT("SearchPrevTip", "Previous match"))
				.OnClicked_Lambda([this]()
				{
					NavigateToPreviousSearchMatch();
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SearchPrev", "🔍⬆"))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f, 0.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ToolTipText(LOCTEXT("SearchNextTip", "Next match"))
				.OnClicked_Lambda([this]()
				{
					NavigateToNextSearchMatch();
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SearchNext", "🔍⬇"))
				]
			]
		]

		// CPP Analysis Status + ▲ 버튼
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SAssignNew(CppAnalysisStatusText, STextBlock)
				.Text(LOCTEXT("NoAnalysis", "Code Analysis: Not loaded"))
				.ColorAndOpacity(FSlateColor(FLinearColor::Gray))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
			]
			// ▲ 이전 BindWidget 버튼 (bBindWidgetModeEnabled가 true일 때만 표시)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8, 0, 0, 0)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility_Lambda([this]() { return Settings().bBindWidgetModeEnabled ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					SNew(SButton)
					.ToolTipText(LOCTEXT("PrevBindWidgetTip", "Navigate to previous BindWidget or Name Lookup widget"))
					.ButtonStyle(FAppStyle::Get(), "FlatButton.Success")
					.ContentPadding(FMargin(8, 1))
					.OnClicked_Lambda([this]()
					{
						NavigateToPreviousBindWidget();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("PrevBindWidget", "▲"))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
						.ColorAndOpacity(FLinearColor::White)
					]
				]
			]
		]

		// Localization summary (LOC 모드에서만 표시)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 2.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				return Settings().bShowLocalizationInfo ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("LocalizationSummaryLabel", "Localization:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.75f, 0.75f, 0.75f)))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor_Lambda([this]()
					{
						return LocalizationMustFixCount > 0
							? FLinearColor(1.0f, 0.25f, 0.18f, 0.28f)
							: FLinearColor(0.35f, 0.35f, 0.35f, 0.18f);
					})
					.Padding(FMargin(5.f, 1.f))
					[
						SNew(STextBlock)
						.Text_Lambda([this]()
						{
							return FText::Format(LOCTEXT("LocalizationSummaryMustFix", "FIX {0}"), FText::AsNumber(LocalizationMustFixCount));
						})
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return LocalizationMustFixCount > 0
								? FSlateColor(FLinearColor(1.0f, 0.38f, 0.28f))
								: FSlateColor(FLinearColor(0.65f, 0.65f, 0.65f));
						})
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor_Lambda([this]()
					{
						return LocalizationReviewCount > 0
							? FLinearColor(1.0f, 0.78f, 0.20f, 0.24f)
							: FLinearColor(0.35f, 0.35f, 0.35f, 0.18f);
					})
					.Padding(FMargin(5.f, 1.f))
					[
						SNew(STextBlock)
						.Text_Lambda([this]()
						{
							return FText::Format(LOCTEXT("LocalizationSummaryReview", "CHECK {0}"), FText::AsNumber(LocalizationReviewCount));
						})
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return LocalizationReviewCount > 0
								? FSlateColor(FLinearColor(1.0f, 0.78f, 0.25f))
								: FSlateColor(FLinearColor(0.65f, 0.65f, 0.65f));
						})
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.f, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return FText::Format(LOCTEXT("LocalizationSummaryTotal", "작업 대상 {0}"), FText::AsNumber(LocalizationMustFixCount + LocalizationReviewCount));
					})
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.7f, 0.7f, 0.72f)))
				]
			]
		]

		// BindWidget 범례 + ▼ 버튼 (bBindWidgetModeEnabled가 true일 때만 표시)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 2.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]() { return Settings().bBindWidgetModeEnabled ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				SNew(SHorizontalBox)
				// "BindWidget:" 라벨
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("BindWidgetLegendTitle", "BindWidget:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SColorBlock)
						.Color_Lambda([]() { return FBindWidgetPanelSettings::Get().BoundColor; })
						.Size(FVector2D(10, 10))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(LOCTEXT("Bound", "Bound"))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SColorBlock)
						.Color_Lambda([]() { return FBindWidgetPanelSettings::Get().MissingColor; })
						.Size(FVector2D(10, 10))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(LOCTEXT("Missing", "Missing"))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SColorBlock)
						.Color_Lambda([]() { return FBindWidgetPanelSettings::Get().OptionalColor; })
						.Size(FVector2D(10, 10))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(LOCTEXT("Optional", "Optional (Unbound)"))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SColorBlock)
						.Color_Lambda([]() { return FBindWidgetPanelSettings::Get().NameLookupColor; })
						.Size(FVector2D(10, 10))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(LOCTEXT("NameLookup", "Name Lookup"))
					]
				]
				// 스페이서
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNullWidget::NullWidget
				]
				// ▼ 다음 BindWidget 버튼
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(8, 0, 0, 0)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ToolTipText(LOCTEXT("NextBindWidgetTip", "Navigate to next BindWidget or Name Lookup widget"))
					.ButtonStyle(FAppStyle::Get(), "FlatButton.Success")
					.ContentPadding(FMargin(8, 1))
					.OnClicked_Lambda([this]()
					{
						NavigateToNextBindWidget();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("NextBindWidget", "▼"))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
						.ColorAndOpacity(FLinearColor::White)
					]
				]
			]
		]

		// Visibility 범례 (Settings().bShowVisibilityInfo가 true일 때만 표시) - 왼쪽 정렬
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 2.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]() { return Settings().bShowVisibilityInfo ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				SNew(SHorizontalBox)
				// "Visibility:" 라벨
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisibilityLegendTitle", "Visibility:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				]
				// Hidden (취소선 + Opacity)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisLegendHidden", "Hidden"))
						.ColorAndOpacity_Lambda([]() { return FSlateColor(FLinearColor(1.f, 1.f, 1.f, Settings().HiddenOpacity)); })
					]
					// 취소선 (가로선)
					+ SOverlay::Slot()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.HeightOverride(1.f)
						[
							SNew(SColorBlock)
							.Color_Lambda([]() { return FLinearColor(1.f, 1.f, 1.f, Settings().HiddenOpacity); })
						]
					]
				]
				// 구분점
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisLegendDot1", "·"))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.4f, 0.4f, 0.4f)))
				]
				// Collapsed (Opacity + Italic)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisLegendCollapsed", "Collapsed"))
					.Font_Lambda([]() { return Settings().bCollapsedItalic ? FCoreStyle::GetDefaultFontStyle("Italic", 9) : FCoreStyle::GetDefaultFontStyle("Regular", 9); })
					.ColorAndOpacity_Lambda([]() { return FSlateColor(FLinearColor(1.f, 1.f, 1.f, Settings().CollapsedOpacity)); })
				]
				// 구분점
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisLegendDot2", "·"))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.4f, 0.4f, 0.4f)))
				]
				// HT/SHT 태그
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(FMargin(3, 1))
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisLegendHT", "HT"))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						.ColorAndOpacity_Lambda([]() { return FSlateColor(Settings().HitTestInvisibleColor); })
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(FMargin(3, 1))
					[
						SNew(STextBlock)
						.Text(LOCTEXT("VisLegendSHT", "SHT"))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						.ColorAndOpacity_Lambda([]() { return FSlateColor(Settings().HitTestInvisibleColor); })
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisLegendHTLabel", "HitTest Off"))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.7f, 0.7f, 0.7f)))
				]
				// 세로 구분선
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisLegendSep", "|"))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.4f, 0.4f, 0.4f)))
				]
				// Parent Hidden 배경
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(SColorBlock)
					.Color_Lambda([]() { return Settings().ParentHiddenBgColor; })
					.Size(FVector2D(14, 14))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisLegendParentHidden", "Parent Hidden"))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.7f, 0.7f, 0.7f)))
				]
				// 구분점
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisLegendDot3", "·"))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.4f, 0.4f, 0.4f)))
				]
				// Parent HitTest Off 배경
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
				[
					SNew(SColorBlock)
					.Color_Lambda([]() { return Settings().ParentHitBlockedBgColor; })
					.Size(FVector2D(14, 14))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("VisLegendParentHitTest", "Parent HitTest Off"))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.7f, 0.7f, 0.7f)))
				]
			]
		]

		// 구분선
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 4.f)
		[
			SNew(SSeparator)
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		.Padding(4.f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Vertical)
			.PhysicalSplitterHandleSize(3.0f)
			+ SSplitter::Slot()
			.SizeRule(SSplitter::FractionOfParent)
			.Value(0.7f)
			[
				SAssignNew(TreeView, STreeView<TSharedPtr<FWidgetHierarchyNode>>)
				.TreeItemsSource(&RootNodes)
				.OnGenerateRow(this, &SBindWidgetPanel::GenerateRow)
				.OnGetChildren(this, &SBindWidgetPanel::GetChildrenForNode)
				.OnSelectionChanged(this, &SBindWidgetPanel::OnSelectionChanged)
				.OnExpansionChanged(this, &SBindWidgetPanel::OnExpansionChanged)
				.OnContextMenuOpening(this, &SBindWidgetPanel::OnTreeContextMenuOpening)
				.SelectionMode(ESelectionMode::Single)
			]
			+ SSplitter::Slot()
			.SizeRule(SSplitter::FractionOfParent)
			.Value(0.3f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.f, 2.f, 4.f, 2.f)
				[
					SNew(SBox)
					.Visibility_Lambda([this]() { return Settings().bShowLocalizationInfo ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
						.Padding(6.f)
						[
							SNew(SBox)
							.MaxDesiredHeight(260.f)
							[
								SNew(SScrollBox)
								+ SScrollBox::Slot()
								[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SAssignNew(LocalizationPanelTitle, STextBlock)
								.Text(LOCTEXT("LocalizationPanelNoSelection", "Standard FText Audit"))
								.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
								.ColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.65f, 0.25f)))
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 2.f, 0.f, 0.f)
							[
								SAssignNew(LocalizationPanelStatus, STextBlock)
								.Text(LOCTEXT("LocalizationPanelStatusEmpty", "텍스트 위젯을 선택하세요"))
								.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
								.ColorAndOpacity(FSlateColor(FLinearColor(0.65f, 0.65f, 0.65f)))
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 2.f, 0.f, 4.f)
							[
								SAssignNew(LocalizationPanelPreview, STextBlock)
								.Text(FText::GetEmpty())
								.AutoWrapText(true)
								.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
								.ColorAndOpacity(FSlateColor(FLinearColor(0.7f, 0.7f, 0.72f)))
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 2.f, 0.f, 4.f)
							[
								SNew(SSeparator)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 2.f)
							[
								MakeLocalizationEditorRow(
									LOCTEXT("LocalizationPanelCultureInvariant", "Culture invariant"),
									SAssignNew(LocalizationCodeLocalizedCheckBox, SCheckBox)
									.IsEnabled_Lambda([this]() { return CanEditSelectedLocalization(); })
									.ToolTipText(LOCTEXT("LocalizationPanelCultureInvariantTip", "Store this standard FText as culture invariant"))
									.OnCheckStateChanged_Lambda([this](ECheckBoxState)
									{
										if (!bUpdatingLocalizationPanel)
										{
											ApplySelectedLocalizationChanges();
										}
									})
								)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 2.f)
							[
								MakeLocalizationEditorRow(
									LOCTEXT("LocalizationPanelNamespace", "Namespace"),
									SAssignNew(LocalizationNamespaceTextBox, SEditableTextBox)
									.IsEnabled_Lambda([this]() { return CanEditSelectedLocalization(); })
									.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type)
									{
										if (!bUpdatingLocalizationPanel)
										{
											ApplySelectedLocalizationChanges();
										}
									})
								)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 2.f)
							[
								MakeLocalizationEditorRow(
									LOCTEXT("LocalizationPanelKey", "Key"),
									SAssignNew(LocalizationKeyTextBox, SEditableTextBox)
									.IsEnabled_Lambda([this]() { return CanEditSelectedLocalization(); })
									.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type)
									{
										if (!bUpdatingLocalizationPanel)
										{
											ApplySelectedLocalizationChanges();
										}
									})
								)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 2.f)
							[
								MakeLocalizationEditorRow(
									LOCTEXT("LocalizationPanelValue", "Source"),
									SAssignNew(LocalizationValueTextBox, SEditableTextBox)
									.IsEnabled_Lambda([this]() { return CanEditSelectedLocalization(); })
									.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type)
									{
										if (!bUpdatingLocalizationPanel)
										{
											ApplySelectedLocalizationChanges();
										}
									})
								)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 4.f, 0.f, 2.f)
							[
								SAssignNew(LocalizationPanelUsage, STextBlock)
								.Text(FText::GetEmpty())
								.AutoWrapText(true)
								.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
								.ColorAndOpacity(FSlateColor(FLinearColor(0.6f, 0.72f, 0.86f)))
							]
								]
							]
						]
					]
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SBox)
					.Visibility_Lambda([this]() { return Settings().bShowUsagePanel ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						SAssignNew(UsagePanel, SVerticalBox)
						+ SVerticalBox::Slot()
						.FillHeight(1.f)
						.Padding(4.f)
						[
							SNew(SBorder)
							.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
							.Padding(4.f)
							[
								SNew(SVerticalBox)
								+ SVerticalBox::Slot()
								.AutoHeight()
								[
									SAssignNew(UsagePanelWidgetName, STextBlock)
									.Text(LOCTEXT("UsagePanelNoSelection", "Select a widget to see usage"))
									.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
									.ColorAndOpacity(FSlateColor(FLinearColor::Gray))
								]
								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(0.f, 2.f, 0.f, 0.f)
								[
									SAssignNew(UsagePanelFilePath, STextBlock)
									.Text(FText::GetEmpty())
									.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
									.ColorAndOpacity(FSlateColor(FLinearColor::Gray))
								]
								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(0.f, 4.f, 0.f, 0.f)
								[
									SNew(SSeparator)
								]
								+ SVerticalBox::Slot()
								.FillHeight(1.f)
								[
									SNew(SScrollBox)
									+ SScrollBox::Slot()
									[
										SAssignNew(UsagePanelLinesBox, SVerticalBox)
									]
								]
							]
						]
					]
				]

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.Padding(4.f, 2.f, 4.f, 4.f)
			[
				SNew(SBox)
				.Visibility_Lambda([this]() { return Settings().bLogBindWidgetOnClick ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(4.f)
					[
						SNew(SVerticalBox)

				// Export Mode 선택 버튼들
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SCheckBox)
						.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
						.ToolTipText(LOCTEXT("ExportDeclsTip", "UPROPERTY BindWidget declarations\n\nExample:\nUPROPERTY(meta=(BindWidget))\nTObjectPtr<UButton> Btn_Confirm;"))
						.IsChecked_Lambda([this]() { return Settings().ExportMode == EExportMode::Declarations ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState)
						{
							Settings().ExportMode = EExportMode::Declarations;
							UpdateExportBufferText();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ExportDecls", "Decls"))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(2.f, 0.f, 0.f, 0.f)
					[
						SNew(SCheckBox)
						.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
						.ToolTipText(LOCTEXT("ExportForwardTip", "Forward declarations for header files\n\nExample:\nclass UButton;\nclass UTextBlock;"))
						.IsChecked_Lambda([this]() { return Settings().ExportMode == EExportMode::ForwardDecls ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState)
						{
							Settings().ExportMode = EExportMode::ForwardDecls;
							UpdateExportBufferText();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ExportForward", "Forward"))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(2.f, 0.f, 0.f, 0.f)
					[
						SNew(SCheckBox)
						.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
						.ToolTipText(LOCTEXT("ExportNullChecksTip",
							"Null-check validation code for NativeOnInitialized()\n\n"
							"• Dev builds: checkf() for crash with clear error\n"
							"• Shipping: Early return if widget missing\n\n"
							"Example:\n"
							"#if !UE_BUILD_SHIPPING\n"
							"    checkf(Btn, TEXT(\"Missing: Btn\"));\n"
							"#else\n"
							"    if (!Btn) { return; }\n"
							"#endif"))
						.IsChecked_Lambda([this]() { return Settings().ExportMode == EExportMode::NullChecks ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState)
						{
							Settings().ExportMode = EExportMode::NullChecks;
							UpdateExportBufferText();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ExportNullChecks", "Null Checks"))
						]
					]
				]

				// 액션 버튼들
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(FMargin(4.f, 2.f))
						.ToolTipText(LOCTEXT("SelectBoundTip", "Select all widgets with Bound status\n(excludes Optional, Missing, NameLookup)"))
						.OnClicked_Lambda([this]()
						{
							SelectBoundWidgets();
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("SelectBound", "Select Bound"))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(FMargin(4.f, 2.f))
						.ToolTipText(LOCTEXT("ExportClearTip", "Clear all selected items"))
						.OnClicked_Lambda([this]()
						{
							ClearExportSelection();
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ExportClear", "Clear"))
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNullWidget::NullWidget
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(FMargin(4.f, 2.f))
						.ToolTipText(LOCTEXT("ExportCopyTip", "Copy current buffer to clipboard"))
						.OnClicked_Lambda([this]()
						{
							CopyExportBufferToClipboard();
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ExportCopy", "Copy"))
						]
					]
				]

				// Export Buffer 텍스트
				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SAssignNew(ExportBufferTextBox, SMultiLineEditableTextBox)
					.Text(FText::GetEmpty())
					.AutoWrapText(true)
					.IsReadOnly(true)
					.ForegroundColor(FSlateColor(FLinearColor::White))
				]
						]
					]
				]
			]
		]
	];

	if (SearchBox.IsValid() && !Settings().LastSearchText.IsEmpty())
	{
		SearchBox->SetText(FText::FromString(Settings().LastSearchText));
	}

	AnalyzeCppCode();
	RefreshWidgetTree();
}

SBindWidgetPanel::~SBindWidgetPanel()
{
	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	if (Editor.IsValid())
	{
		if (SelectedWidgetsChangedHandle.IsValid())
		{
			Editor->OnSelectedWidgetsChanged.Remove(SelectedWidgetsChangedHandle);
		}
		if (WidgetPreviewUpdatedHandle.IsValid())
		{
			Editor->OnWidgetPreviewUpdated.Remove(WidgetPreviewUpdatedHandle);
		}
		if (WidgetAnimationsUpdatedHandle.IsValid())
		{
			Editor->OnWidgetAnimationsUpdated.Remove(WidgetAnimationsUpdatedHandle);
		}
		if (BlueprintRefreshHandle.IsValid())
		{
			Editor->OnRefresh().Remove(BlueprintRefreshHandle);
		}
	}
}

void SBindWidgetPanel::Tick(const FGeometry& AllottedGeometry,
	const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// 에디터가 유효하지 않으면 스킵
	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	if (!Editor.IsValid())
	{
		return;
	}

	// 지오메트리 크기가 0이면 탭이 보이지 않는 상태 (다른 탭에 가려짐)
	if (AllottedGeometry.GetLocalSize().IsNearlyZero())
	{
		return;
	}

	// 1초마다 자동 갱신 (widget tree + C++ re-analysis if file changed)
	if (Settings().bAutoRefreshEnabled)
	{
		WidgetTreeRefreshTimer += InDeltaTime;
		if (WidgetTreeRefreshTimer > Settings().AutoRefreshInterval)
		{
			WidgetTreeRefreshTimer = 0.f;

			UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
			if (WidgetBP && Analyzer.IsValid() && !Analyzer->IsCacheValid(WidgetBP, Settings().bIncludeParentCpp))
			{
				AnalyzeCppCode();
				RefreshWidgetTree();
			}
		}

		if (bPendingWidgetBlueprintRefresh)
		{
			const double Now = FPlatformTime::Seconds();
			const bool bDebounceElapsed = (Now - WidgetBlueprintRefreshRequestSeconds) >= 0.15;
			if (bDebounceElapsed)
			{
				if (ShouldDeferAutoRefresh())
				{
					if (!bPendingAutoRefresh)
					{
						bPendingAutoRefresh = true;
						AutoRefreshDeferredStartSeconds = Now;
					}
				}
				else
				{
					bPendingWidgetBlueprintRefresh = false;
					bPendingAutoRefresh = false;
					AutoRefreshDeferredStartSeconds = 0.0;
					WidgetBlueprintRefreshRequestSeconds = 0.0;
					if (HasWidgetBlueprintDataChanged(GetWidgetBlueprint()))
					{
						RefreshWidgetTree();
					}
				}
			}
		}

		if (bPendingAutoRefresh)
		{
			const double Now = FPlatformTime::Seconds();
			if ((Now - AutoRefreshDeferredStartSeconds) >= 1.0)
			{
				bPendingWidgetBlueprintRefresh = false;
				bPendingAutoRefresh = false;
				AutoRefreshDeferredStartSeconds = 0.0;
				WidgetBlueprintRefreshRequestSeconds = 0.0;
				if (HasWidgetBlueprintDataChanged(GetWidgetBlueprint()))
				{
					RefreshWidgetTree();
				}
			}
		}
	}
	else
	{
		bPendingWidgetBlueprintRefresh = false;
		bPendingAutoRefresh = false;
		AutoRefreshDeferredStartSeconds = 0.0;
		WidgetBlueprintRefreshRequestSeconds = 0.0;
	}
}

UWidgetBlueprint* SBindWidgetPanel::GetWidgetBlueprint() const
{
	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	if (!Editor.IsValid()) return nullptr;

	return Editor->GetWidgetBlueprintObj();
}

void SBindWidgetPanel::CollectBindWidgetProperties()
{
	BindWidgetMap.Empty();
	BindWidgetAnimMap.Empty();

	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	if (!WidgetBP) return;
	const TMap<FName, TWeakObjectPtr<UWidgetAnimation>> AnimationLookupMap = BuildAnimationLookupMap(WidgetBP);

	UClass* GenClass = WidgetBP->GeneratedClass;
	if (!GenClass) return;

	TSet<FName> ReflectionWidgetsOwnedByCurrentClass;
	TSet<FName> ReflectionAnimationsOwnedByCurrentClass;

	// 1단계: UClass 리플렉션으로 BindWidget 프로퍼티 수집 (핫 리로드 후 반영)
	for (TFieldIterator<FObjectProperty> It(GenClass, EFieldIteratorFlags::IncludeSuper); It; ++It)
	{
		FObjectProperty* Prop = *It;
		const bool bOwnedByCurrentClass = (Prop->GetOwnerClass() == GenClass);
		const UClass* OwnerClass = Prop->GetOwnerClass();
		const UWidgetBlueprint* OwnerWidgetBlueprint = OwnerClass
			? Cast<UWidgetBlueprint>(OwnerClass->ClassGeneratedBy)
			: nullptr;
		const bool bInheritedFromWidgetBlueprint =
			!bOwnedByCurrentClass &&
			OwnerWidgetBlueprint != nullptr &&
			ShouldMarkAsInherited(WidgetBP, OwnerWidgetBlueprint);

		FString InheritedSourceName;
		if (bInheritedFromWidgetBlueprint)
		{
			InheritedSourceName = OwnerWidgetBlueprint->GetName();
		}

		// UWidget 서브클래스인 경우 - BindWidget
		if (Prop->PropertyClass->IsChildOf(UWidget::StaticClass()))
		{
			bool bIsBindWidget = Prop->HasMetaData(TEXT("BindWidget"));
			bool bIsOptional = Prop->HasMetaData(TEXT("BindWidgetOptional"));

			if (!bIsBindWidget && !bIsOptional)
				continue;

			FName WidgetName = Prop->GetFName();

			auto BindInfo = MakeShared<FWidgetHierarchyNode>();
			BindInfo->WidgetName = WidgetName;
			BindInfo->WidgetClassName = Prop->PropertyClass->GetName();
			BindInfo->WidgetClass = Prop->PropertyClass;
			BindInfo->bIsBindWidget = bIsBindWidget;
			BindInfo->bIsBindWidgetOptional = bIsOptional;
			BindInfo->bIsBound = false;
			BindInfo->bIsInherited = bInheritedFromWidgetBlueprint;
			BindInfo->InheritedSourceName = InheritedSourceName;

			BindWidgetMap.Add(WidgetName, BindInfo);
			if (bOwnedByCurrentClass)
			{
				ReflectionWidgetsOwnedByCurrentClass.Add(WidgetName);
			}
		}
		// UWidgetAnimation인 경우 - BindWidgetAnim
		else if (Prop->PropertyClass->IsChildOf(UWidgetAnimation::StaticClass()))
		{
			const bool bIsBindWidgetAnim = Prop->HasMetaData(TEXT("BindWidgetAnim")) || Prop->HasMetaData(TEXT("BindWidgetAnimOptional"));
			const bool bIsOptionalAnim = Prop->HasMetaData(TEXT("BindWidgetAnimOptional"));

			if (!bIsBindWidgetAnim)
				continue;

			FName AnimName = Prop->GetFName();

			auto BindInfo = MakeShared<FWidgetHierarchyNode>();
			BindInfo->WidgetName = AnimName;
			BindInfo->WidgetClassName = TEXT("UWidgetAnimation");
			BindInfo->bIsAnimation = true;
			BindInfo->bIsBindWidget = true;  // BindWidgetAnim도 바인딩으로 취급
			BindInfo->bIsBindWidgetOptional = bIsOptionalAnim;
			BindInfo->bIsBound = false;
			BindInfo->bIsInherited = bInheritedFromWidgetBlueprint;
			BindInfo->InheritedSourceName = InheritedSourceName;
			if (const TWeakObjectPtr<UWidgetAnimation>* FoundAnimation = AnimationLookupMap.Find(AnimName))
			{
				BindInfo->Animation = *FoundAnimation;
			}

			BindWidgetAnimMap.Add(AnimName, BindInfo);
			if (bOwnedByCurrentClass)
			{
				ReflectionAnimationsOwnedByCurrentClass.Add(AnimName);
			}
		}
	}

	// 2단계: 헤더 파일 파싱 결과로 보충 (핫 리로드 전에도 디스크 .h 변경 반영)
	if (Analyzer.IsValid() && Analyzer->GetAnalysisData().bIsLoaded)
	{
		const auto& HeaderBindWidgets = Analyzer->GetHeaderBindWidgets();
		for (const auto& HdrInfo : HeaderBindWidgets)
		{
			FName VarName(*HdrInfo.VariableName);

			if (HdrInfo.bIsAnim)
			{
				// BindWidgetAnim: 리플렉션에 없으면 추가
				if (!BindWidgetAnimMap.Contains(VarName))
				{
					auto BindInfo = MakeShared<FWidgetHierarchyNode>();
					BindInfo->WidgetName = VarName;
					BindInfo->WidgetClassName = TEXT("UWidgetAnimation");
					BindInfo->bIsAnimation = true;
					BindInfo->bIsBindWidget = true;
					BindInfo->bIsBindWidgetOptional = HdrInfo.bIsOptional;
					BindInfo->bIsBound = false;
					if (const TWeakObjectPtr<UWidgetAnimation>* FoundAnimation = AnimationLookupMap.Find(VarName))
					{
						BindInfo->Animation = *FoundAnimation;
					}
					BindWidgetAnimMap.Add(VarName, BindInfo);
				}
			}
			else
			{
				// BindWidget/BindWidgetOptional: 리플렉션에 없으면 추가
				if (!BindWidgetMap.Contains(VarName))
				{
					auto BindInfo = MakeShared<FWidgetHierarchyNode>();
					BindInfo->WidgetName = VarName;
					BindInfo->WidgetClassName = HdrInfo.ClassName;
					BindInfo->bIsBindWidget = !HdrInfo.bIsOptional;
					BindInfo->bIsBindWidgetOptional = HdrInfo.bIsOptional;
					BindInfo->bIsBound = false;
					BindWidgetMap.Add(VarName, BindInfo);
				}
			}
		}

		// 3단계: 리플렉션에는 있지만 헤더에는 없는 항목 제거
		// (헤더에서 BindWidget을 삭제한 경우, 핫 리로드 전까지 리플렉션은 여전히 보유)
		if (HeaderBindWidgets.Num() > 0)
		{
			TSet<FName> HeaderWidgetNames;
			TSet<FName> HeaderAnimNames;
			for (const auto& HdrInfo : HeaderBindWidgets)
			{
				FName VarName(*HdrInfo.VariableName);
				if (HdrInfo.bIsAnim)
				{
					HeaderAnimNames.Add(VarName);
				}
				else
				{
					HeaderWidgetNames.Add(VarName);
				}
			}

			// 리플렉션에 있지만 헤더에 없는 위젯 제거
			TArray<FName> WidgetKeysToRemove;
			for (const auto& Pair : BindWidgetMap)
			{
				if (ReflectionWidgetsOwnedByCurrentClass.Contains(Pair.Key) &&
					!HeaderWidgetNames.Contains(Pair.Key))
				{
					WidgetKeysToRemove.Add(Pair.Key);
				}
			}
			for (const FName& Key : WidgetKeysToRemove)
			{
				BindWidgetMap.Remove(Key);
			}

			// 리플렉션에 있지만 헤더에 없는 애니메이션 제거
			TArray<FName> AnimKeysToRemove;
			for (const auto& Pair : BindWidgetAnimMap)
			{
				if (ReflectionAnimationsOwnedByCurrentClass.Contains(Pair.Key) &&
					!HeaderAnimNames.Contains(Pair.Key))
				{
					AnimKeysToRemove.Add(Pair.Key);
				}
			}
			for (const FName& Key : AnimKeysToRemove)
			{
				BindWidgetAnimMap.Remove(Key);
			}
		}
	}

	for (TPair<FName, TSharedPtr<FWidgetHierarchyNode>>& Pair : BindWidgetAnimMap)
	{
		if (!Pair.Value.IsValid() || Pair.Value->Animation.IsValid())
		{
			continue;
		}

		if (const TWeakObjectPtr<UWidgetAnimation>* FoundAnimation = AnimationLookupMap.Find(Pair.Key))
		{
			Pair.Value->Animation = *FoundAnimation;
		}
	}
}

void SBindWidgetPanel::RefreshWidgetTree()
{
	RefreshWidgetTree(false);
}

void SBindWidgetPanel::RefreshWidgetTree(bool bForceBlueprintUsageRefresh)
{
	TSet<FString> ExpandedNodeKeys;
	FString PreviouslySelectedKey;
	const bool bTreeHadFocus = TreeView.IsValid() && TreeView->HasKeyboardFocus();
	const bool bSearchHadFocus = SearchBox.IsValid() && SearchBox->HasKeyboardFocus();

	if (TreeView.IsValid())
	{
		SaveExpandedState(ExpandedNodeKeys);

		const TArray<TSharedPtr<FWidgetHierarchyNode>> SelectedItems = TreeView->GetSelectedItems();
		if (SelectedItems.Num() > 0 && SelectedItems[0].IsValid())
		{
			PreviouslySelectedKey = GetNodePersistentKey(SelectedItems[0]);
		}
	}

	RootNodes.Empty();
	LocalizationMustFixCount = 0;
	LocalizationReviewCount = 0;

	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	if (!WidgetBP)
	{
		return;
	}

	CollectBindWidgetProperties();

	// Build widget tree (temporarily stored, will be wrapped in section later)
	TArray<TSharedPtr<FWidgetHierarchyNode>> TempWidgetTreeNodes;
	UWidget* RootWidget = GetBestRootWidget(WidgetBP);
	if (RootWidget)
	{
		// Save original RootNodes, use temp array
		TArray<TSharedPtr<FWidgetHierarchyNode>> OriginalRootNodes = RootNodes;
		RootNodes.Empty();

		BuildTreeRecursive(RootWidget, nullptr);

		// Move built tree to temp
		TempWidgetTreeNodes = RootNodes;

		// Restore RootNodes for section building
		RootNodes = OriginalRootNodes;
	}

	// Analyze animation visibility (independent of C++ code existence)
	Analyzer->AnalyzeAnimationVisibilityOnly(WidgetBP, Settings().bShowLocalizationInfo, bForceBlueprintUsageRefresh);

	// Apply CPP analysis data to tree (on temp tree)
	TArray<TSharedPtr<FWidgetHierarchyNode>> SavedRootNodes = RootNodes;
	RootNodes = TempWidgetTreeNodes;
	ApplyCppAnalysisToTree();

	// Apply animation visibility data using FWidgetAnalyzer (works even without C++ code)
	Analyzer->ApplyAnalysisToTree(RootNodes);
	ApplyNestedTemplateTextControlForwarding();

	TempWidgetTreeNodes = RootNodes;
	RootNodes = SavedRootNodes;

	// Re-check Missing widgets: C++ 분석 후 트리에 없는 위젯 확인
	TSet<FName> WidgetsInTree;
	for (const auto& Root : TempWidgetTreeNodes)
	{
		TArray<TSharedPtr<FWidgetHierarchyNode>> Stack;
		Stack.Add(Root);
		while (Stack.Num() > 0)
		{
			auto Node = Stack.Pop();
			WidgetsInTree.Add(Node->WidgetName);
			Stack.Append(Node->Children);
		}
	}

	// Update MissingWidgets list: C++에서 사용되지만 트리에 없는 위젯
	MissingWidgets.Empty();
	for (const FString& UsedWidget : CppData().UsedWidgets)
	{
		FName UsedWidgetName(*UsedWidget);
		if (!WidgetsInTree.Contains(UsedWidgetName))
		{
			MissingWidgets.Add(UsedWidget);
		}
	}

	// Collect all Missing widgets (both Name Lookup and BindWidget)
	TArray<TSharedPtr<FWidgetHierarchyNode>> AllMissingNodes;
	TSet<FName> MissingWidgetNames; // Track names to remove from main tree

	// 1. Name Lookup Missing widgets (used in C++ but not in UMG)
	for (const FString& MissingWidget : MissingWidgets)
	{
		auto MissingNode = MakeShared<FWidgetHierarchyNode>();
		MissingNode->WidgetName = FName(*MissingWidget);
		MissingNode->WidgetClassName = TEXT("Name Lookup (Missing)");
		MissingNode->bMissingInUMG = true;
		MissingNode->bUsedInCpp = true;
		MissingNode->bHasParentNameLookupUsage = CppData().ParentNameLookupWidgets.Contains(MissingWidget);
		MissingNode->bIsBound = false;
		AllMissingNodes.Add(MissingNode);
		MissingWidgetNames.Add(MissingNode->WidgetName);
	}

	// 2. BindWidget Missing (declared but not found in UMG)
	for (auto& Pair : BindWidgetMap)
	{
		if (!Pair.Value->bIsBound)
		{
			auto MissingNode = MakeShared<FWidgetHierarchyNode>();
			MissingNode->WidgetName = Pair.Key;
			MissingNode->WidgetClassName = Pair.Value->WidgetClassName;
			MissingNode->WidgetClass = Pair.Value->WidgetClass;
			MissingNode->bIsBindWidget = Pair.Value->bIsBindWidget;
			MissingNode->bIsBindWidgetOptional = Pair.Value->bIsBindWidgetOptional;
			MissingNode->bIsInherited = Pair.Value->bIsInherited;
			MissingNode->InheritedSourceName = Pair.Value->InheritedSourceName;
			MissingNode->bIsBound = false;
			AllMissingNodes.Add(MissingNode);
			MissingWidgetNames.Add(Pair.Key);
		}
	}

	// Remove Missing widgets from temp tree to avoid duplicates
	TArray<TSharedPtr<FWidgetHierarchyNode>> FilteredWidgetTreeNodes;
	for (const auto& Root : TempWidgetTreeNodes)
	{
		if (!MissingWidgetNames.Contains(Root->WidgetName))
		{
			// Also remove from children recursively
			RemoveMissingFromChildren(Root, MissingWidgetNames);
			FilteredWidgetTreeNodes.Add(Root);
		}
	}

	// Build final RootNodes structure

	// 1. Add Localization Issues section (if any)
	if (Settings().bShowLocalizationInfo)
	{
		TArray<TSharedPtr<FWidgetHierarchyNode>> MustFixLocalizationNodes;
		TArray<TSharedPtr<FWidgetHierarchyNode>> ReviewLocalizationNodes;
		for (const TSharedPtr<FWidgetHierarchyNode>& Root : FilteredWidgetTreeNodes)
		{
			CollectLocalizationIssueNodes(Root, MustFixLocalizationNodes, ReviewLocalizationNodes);
		}

		LocalizationMustFixCount = MustFixLocalizationNodes.Num();
		LocalizationReviewCount = ReviewLocalizationNodes.Num();

		if (MustFixLocalizationNodes.Num() > 0 || ReviewLocalizationNodes.Num() > 0)
		{
			TSharedPtr<FWidgetHierarchyNode> LocalizationRoot = MakeShared<FWidgetHierarchyNode>();
			LocalizationRoot->WidgetName = FName(TEXT("Localization Issues"));
			LocalizationRoot->WidgetClassName = FString::Printf(
				TEXT("%d issue(s)"),
				MustFixLocalizationNodes.Num() + ReviewLocalizationNodes.Num());
			LocalizationRoot->bIsAnimationSeparator = true;
			LocalizationRoot->bIsLocalizationIssueRoot = true;

			AddLocalizationIssueGroup(
				FText::FromString(FString::Printf(TEXT("Must Fix (%d)"), MustFixLocalizationNodes.Num())),
				MustFixLocalizationNodes,
				LocalizationRoot);
			AddLocalizationIssueGroup(
				FText::FromString(FString::Printf(TEXT("Review (%d)"), ReviewLocalizationNodes.Num())),
				ReviewLocalizationNodes,
				LocalizationRoot);

			RootNodes.Add(LocalizationRoot);
		}
	}

	// 2. Add Missing Widgets section (if any)
	if (AllMissingNodes.Num() > 0)
	{
		TSharedPtr<FWidgetHierarchyNode> MissingRoot = MakeShared<FWidgetHierarchyNode>();
		MissingRoot->WidgetName = FName(TEXT("⚠️ Missing Widgets"));
		MissingRoot->WidgetClassName = FString::Printf(TEXT("%d widget(s)"), AllMissingNodes.Num());
		MissingRoot->bIsAnimationSeparator = true;

		for (const auto& MissingNode : AllMissingNodes)
		{
			MissingNode->Parent = MissingRoot;
			MissingRoot->Children.Add(MissingNode);
		}

		RootNodes.Add(MissingRoot);
	}

	// 3. Add Widget Tree section
	if (FilteredWidgetTreeNodes.Num() > 0)
	{
		TSharedPtr<FWidgetHierarchyNode> WidgetTreeRoot = MakeShared<FWidgetHierarchyNode>();
		WidgetTreeRoot->WidgetName = FName(TEXT("📦 Widget Tree"));
		WidgetTreeRoot->WidgetClassName = FString::Printf(TEXT("%d root widget(s)"), FilteredWidgetTreeNodes.Num());
		WidgetTreeRoot->bIsAnimationSeparator = true;

		for (const auto& WidgetNode : FilteredWidgetTreeNodes)
		{
			WidgetNode->Parent = WidgetTreeRoot;
			WidgetTreeRoot->Children.Add(WidgetNode);
		}

		RootNodes.Add(WidgetTreeRoot);
	}

	// Add Animations section at the bottom
	const TArray<FDiscoveredAnimationInfo> DiscoveredAnimations = BuildDiscoveredAnimations(WidgetBP);
	TArray<TSharedPtr<FWidgetHierarchyNode>> AnimationNodes;
	AnimationNodes.Reserve(DiscoveredAnimations.Num() + BindWidgetAnimMap.Num());
	TSet<FName> AddedAnimationNames;
	for (const FDiscoveredAnimationInfo& DiscoveredAnimation : DiscoveredAnimations)
	{
		const TSharedPtr<FWidgetHierarchyNode>* BindInfoPtr = BindWidgetAnimMap.Find(DiscoveredAnimation.Name);
		const TSharedPtr<FWidgetHierarchyNode> BindInfo = BindInfoPtr ? *BindInfoPtr : nullptr;

		TSharedPtr<FWidgetHierarchyNode> AnimNode = MakeShared<FWidgetHierarchyNode>();
		AnimNode->WidgetName = DiscoveredAnimation.Name;
		AnimNode->WidgetClassName = TEXT("WidgetAnimation");
		AnimNode->bIsAnimation = true;
		AnimNode->Animation = DiscoveredAnimation.Animation.Get();
		AnimNode->bIsBindWidget = BindInfo.IsValid();
		AnimNode->bIsBound = BindInfo.IsValid();
		AnimNode->bIsInherited = DiscoveredAnimation.bIsInherited;
		AnimNode->InheritedSourceName = DiscoveredAnimation.InheritedSourceName;
		if (BindInfo.IsValid())
		{
			AnimNode->bIsInherited = AnimNode->bIsInherited || BindInfo->bIsInherited;
			if (AnimNode->InheritedSourceName.IsEmpty())
			{
				AnimNode->InheritedSourceName = BindInfo->InheritedSourceName;
			}
			BindInfo->bIsBound = true;
		}

		AnimNode->bUsedInCppAnimation = CppData().UsedAnimations.Contains(DiscoveredAnimation.Name.ToString());
		AnimNode->bUsedInBlueprint = CppData().BlueprintUsedAnimations.Contains(DiscoveredAnimation.Name.ToString());
		AnimationNodes.Add(AnimNode);
		AddedAnimationNames.Add(DiscoveredAnimation.Name);
	}

	for (const TPair<FName, TSharedPtr<FWidgetHierarchyNode>>& Pair : BindWidgetAnimMap)
	{
		if (AddedAnimationNames.Contains(Pair.Key))
		{
			continue;
		}

		const TSharedPtr<FWidgetHierarchyNode>& BindInfo = Pair.Value;
		if (!BindInfo.IsValid())
		{
			continue;
		}

		TSharedPtr<FWidgetHierarchyNode> AnimNode = MakeShared<FWidgetHierarchyNode>();
		AnimNode->WidgetName = Pair.Key;
		AnimNode->WidgetClassName = TEXT("WidgetAnimation");
		AnimNode->bIsAnimation = true;
		AnimNode->Animation = BindInfo->Animation.Get();
		AnimNode->bIsBindWidget = true;
		AnimNode->bIsBindWidgetOptional = BindInfo->bIsBindWidgetOptional;
		AnimNode->bIsBound = BindInfo->Animation.IsValid();
		AnimNode->bIsInherited = BindInfo->bIsInherited;
		AnimNode->InheritedSourceName = BindInfo->InheritedSourceName;
		AnimNode->bUsedInCppAnimation = CppData().UsedAnimations.Contains(Pair.Key.ToString());
		AnimNode->bUsedInBlueprint = CppData().BlueprintUsedAnimations.Contains(Pair.Key.ToString());
		AnimationNodes.Add(AnimNode);
		BindInfo->bIsBound = true;
	}

	AnimationNodes.Sort([](const TSharedPtr<FWidgetHierarchyNode>& A, const TSharedPtr<FWidgetHierarchyNode>& B)
	{
		return A.IsValid() && B.IsValid() ? A->WidgetName.LexicalLess(B->WidgetName) : A.IsValid();
	});

	if (AnimationNodes.Num() > 0)
	{
		TSharedPtr<FWidgetHierarchyNode> AnimationsRoot = MakeShared<FWidgetHierarchyNode>();
		AnimationsRoot->WidgetName = FName(TEXT("🎬 Animations"));
		AnimationsRoot->WidgetClassName = FString::Printf(TEXT("%d animation(s)"), AnimationNodes.Num());
		AnimationsRoot->bIsAnimationSeparator = true;

		for (const TSharedPtr<FWidgetHierarchyNode>& AnimNode : AnimationNodes)
		{
			AnimNode->Parent = AnimationsRoot;
			AnimationsRoot->Children.Add(AnimNode);
		}

		RootNodes.Add(AnimationsRoot);
	}
	if (TreeView.IsValid())
	{
		RebuildSearchMatchesAndVisibility(false);
		TreeView->RequestTreeRefresh();

		if (!SearchTextLower.IsEmpty())
		{
			for (const TSharedPtr<FWidgetHierarchyNode>& Match : SearchMatches)
			{
				ExpandParentsForNode(Match);
			}
		}
		else if (ExpandedNodeKeys.Num() > 0)
		{
			RestoreExpandedState(ExpandedNodeKeys);
		}
		else
		{
			for (const TSharedPtr<FWidgetHierarchyNode>& Root : RootNodes)
			{
				ExpandAllNodes(Root);
			}
		}

		TSharedPtr<FWidgetHierarchyNode> NodeToSelect = !PreviouslySelectedKey.IsEmpty() ? FindNodeByKey(PreviouslySelectedKey) : nullptr;
		if (!SearchTextLower.IsEmpty() && SearchMatches.Num() > 0)
		{
			if (!NodeToSelect.IsValid() || !NodeToSelect->bIsVisibleByFilters)
			{
				NodeToSelect = SearchMatches[0];
				CurrentSearchMatchIndex = 0;
			}
		}

		if (NodeToSelect.IsValid() && NodeToSelect->bIsVisibleByFilters)
		{
			ExpandParentsForNode(NodeToSelect);
			TreeView->SetSelection(NodeToSelect, ESelectInfo::Direct);
			if (!bSuppressScrollIntoViewOnNextRefresh)
			{
				TreeView->RequestScrollIntoView(NodeToSelect);
			}
			LastSyncedSelectedKey = GetNodePersistentKey(NodeToSelect);
		}
		else
		{
			TreeView->ClearSelection();
			LastSyncedSelectedKey.Reset();
		}

		if (bSearchHadFocus && SearchBox.IsValid())
		{
			FSlateApplication::Get().SetKeyboardFocus(SearchBox.ToSharedRef(), EFocusCause::SetDirectly);
		}
		else if (bTreeHadFocus && TreeView.IsValid())
		{
			FSlateApplication::Get().SetKeyboardFocus(TreeView.ToSharedRef(), EFocusCause::SetDirectly);
		}
	}

	bSuppressScrollIntoViewOnNextRefresh = false;

	UpdateExportBufferText();

	LastDataSignature = ComputeDataSignature(WidgetBP);
	bHasLastDataSignature = true;
}

void SBindWidgetPanel::RemoveMissingFromChildren(TSharedPtr<FWidgetHierarchyNode> Node,
                                                 const TSet<FName>& MissingWidgetNames)
{
	if (!Node.IsValid()) return;

	// Filter out missing widgets from children
	TArray<TSharedPtr<FWidgetHierarchyNode>> FilteredChildren;
	for (const auto& Child : Node->Children)
	{
		if (!MissingWidgetNames.Contains(Child->WidgetName))
		{
			// Recursively clean children
			RemoveMissingFromChildren(Child, MissingWidgetNames);
			FilteredChildren.Add(Child);
		}
	}
	Node->Children = FilteredChildren;
}

void SBindWidgetPanel::BuildTreeRecursive(UWidget* Widget, TSharedPtr<FWidgetHierarchyNode> ParentNode)
{
	TSet<const UWidgetTree*> ActiveWidgetTrees;
	if (Widget)
	{
		if (UWidgetTree* OwnerWidgetTree = Widget->GetTypedOuter<UWidgetTree>())
		{
			ActiveWidgetTrees.Add(OwnerWidgetTree);
		}
	}

	BuildTreeRecursive(Widget, ParentNode, 0, ActiveWidgetTrees, FString(), NAME_None);
}

void SBindWidgetPanel::BuildTreeRecursive(
	UWidget* Widget,
	TSharedPtr<FWidgetHierarchyNode> ParentNode,
	int32 NestedTemplateDepth,
	const TSet<const UWidgetTree*>& ActiveWidgetTrees,
	const FString& NestedTemplateSourceName,
	FName NestedTemplateOwnerName)
{
	if (!Widget) return;

	auto Node = MakeShared<FWidgetHierarchyNode>();
	Node->WidgetName = Widget->GetFName();
	Node->WidgetClass = Widget->GetClass();
	Node->WidgetClassName = Widget->GetClass()->GetName();
	Node->Widget = Widget;
	Node->Parent = ParentNode;
	Node->bIsNestedWidgetTemplateChild = !NestedTemplateSourceName.IsEmpty();
	Node->bIsNestedWidgetTemplateRoot =
		Node->bIsNestedWidgetTemplateChild &&
		ParentNode.IsValid() &&
		ParentNode->WidgetName == NestedTemplateOwnerName &&
		!ParentNode->bIsNestedWidgetTemplateChild;
	Node->NestedTemplateOwnerName = NestedTemplateOwnerName;
	Node->NestedTemplateSourceName = NestedTemplateSourceName;
	PopulateTextLocalizationInfo(Widget, *Node);

	if (UWidgetBlueprint* WidgetBP = GetWidgetBlueprint())
	{
		const UClass* CurrentGeneratedClass = WidgetBP->GeneratedClass;

#if UE_HAS_WIDGET_GENERATED_BY_CLASS
		if (const UClass* GeneratedByClass = Widget->WidgetGeneratedByClass.Get())
		{
			if (const UWidgetBlueprint* SourceBlueprint = Cast<UWidgetBlueprint>(GeneratedByClass->ClassGeneratedBy))
			{
				Node->bIsInherited = ShouldMarkAsInherited(WidgetBP, SourceBlueprint);
				if (Node->bIsInherited)
				{
					Node->InheritedSourceName = SourceBlueprint->GetName();
				}
			}
		}
#endif

#if WITH_EDITORONLY_DATA
		if (Node->InheritedSourceName.IsEmpty())
		{
			if (UWidgetBlueprint* GeneratedByAsset = Cast<UWidgetBlueprint>(Widget->WidgetGeneratedBy.Get()))
			{
				Node->bIsInherited = ShouldMarkAsInherited(WidgetBP, GeneratedByAsset);
				if (Node->bIsInherited)
				{
					Node->InheritedSourceName = GeneratedByAsset->GetName();
				}
			}
		}
#endif
	}

	// BindWidget 상태 체크
	if (TSharedPtr<FWidgetHierarchyNode>* BindInfo = BindWidgetMap.Find(Node->WidgetName))
	{
		Node->bIsBindWidget = (*BindInfo)->bIsBindWidget;
		Node->bIsBindWidgetOptional = (*BindInfo)->bIsBindWidgetOptional;
		Node->ExpectedBindClass = (*BindInfo)->WidgetClass;
		Node->ExpectedBindClassName = (*BindInfo)->WidgetClassName;
		Node->bIsInherited = Node->bIsInherited || (*BindInfo)->bIsInherited;
		if (Node->InheritedSourceName.IsEmpty())
		{
			Node->InheritedSourceName = (*BindInfo)->InheritedSourceName;
		}

		bool bIsClassCompatible = true;
		if (UClass* ExpectedBindClass = Node->ExpectedBindClass.Get())
		{
			if (UClass* ActualWidgetClass = Node->WidgetClass.Get())
			{
				bIsClassCompatible = ActualWidgetClass->IsChildOf(ExpectedBindClass);
			}
		}

		Node->bHasClassMismatch = !bIsClassCompatible;
		Node->bIsBound = bIsClassCompatible;
		(*BindInfo)->bIsBound = true;
	}

	// Visibility 정보 계산
	Node->SelfVisibility = Widget->GetVisibility();

	// 자신의 visibility로 초기값 설정
	Node->bIsEffectivelyVisible = (Node->SelfVisibility != ESlateVisibility::Hidden &&
								   Node->SelfVisibility != ESlateVisibility::Collapsed);
	Node->bIsEffectivelyHitTestable = (Node->SelfVisibility == ESlateVisibility::Visible ||
									   Node->SelfVisibility == ESlateVisibility::SelfHitTestInvisible);
	Node->bHiddenByParent = false;
	Node->bHitTestBlockedByParent = false;

	// 부모 체인 순회하여 effective visibility 계산
	UWidget* ParentWidget = Widget->GetParent();
	while (ParentWidget)
	{
		ESlateVisibility ParentVis = ParentWidget->GetVisibility();

		// 부모가 Hidden/Collapsed → 자식 안보임
		if (ParentVis == ESlateVisibility::Hidden || ParentVis == ESlateVisibility::Collapsed)
		{
			Node->bIsEffectivelyVisible = false;
			Node->bIsEffectivelyHitTestable = false;
			Node->bHiddenByParent = true;
			break;
		}

		// 부모가 HitTestInvisible → 자식 터치 불가 (SelfHitTestInvisible은 자식에 영향 안 줌)
		if (ParentVis == ESlateVisibility::HitTestInvisible)
		{
			Node->bIsEffectivelyHitTestable = false;
			Node->bHitTestBlockedByParent = true;
			// 계속 순회 (더 위에 Hidden 부모가 있을 수 있음)
		}

		ParentWidget = ParentWidget->GetParent();
	}

	if (ParentNode.IsValid())
	{
		ParentNode->Children.Add(Node);
	}
	else
	{
		RootNodes.Add(Node);
	}

	// 자식 위젯 처리
	if (UPanelWidget* PanelWidget = Cast<UPanelWidget>(Widget))
	{
		for (int32 i = 0; i < PanelWidget->GetChildrenCount(); ++i)
		{
			if (UWidget* Child = PanelWidget->GetChildAt(i))
			{
				BuildTreeRecursive(
					Child,
					Node,
					NestedTemplateDepth,
					ActiveWidgetTrees,
					NestedTemplateSourceName,
					NestedTemplateOwnerName);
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
				BuildTreeRecursive(
					SlotContent,
					Node,
					NestedTemplateDepth,
					ActiveWidgetTrees,
					NestedTemplateSourceName,
					NestedTemplateOwnerName);
			}
		}
	}

	// Entry Widget Class 정보 저장 (ListView/TileView/GridView)
	if (UListView* ListView = Cast<UListView>(Widget))
	{
		if (ListView->GetEntryWidgetClass().Get())
		{
			TSubclassOf<UUserWidget> EntryClass = ListView->GetEntryWidgetClass();
			if (EntryClass.Get())
			{
				Node->bIsEntryWidgetClass = true;
				FString _ClassName = EntryClass.Get()->GetName();
				UClass* Class = EntryClass.Get();

				if (UBlueprint* Blueprint = Cast<UBlueprint>(Class->ClassGeneratedBy))
				{
					_ClassName = Blueprint->GetName();
				}
				else
				{
					// Fallback: use class name (native C++ classes)
					_ClassName = Class->GetName();
				}
				Node->EntryWidgetClassName = _ClassName;
			}
		}
	}

	BuildNestedWidgetTemplateChildren(Widget, Node, NestedTemplateDepth, ActiveWidgetTrees);
}

void SBindWidgetPanel::BuildNestedWidgetTemplateChildren(
	UWidget* Widget,
	TSharedPtr<FWidgetHierarchyNode> ParentNode,
	int32 NestedTemplateDepth,
	const TSet<const UWidgetTree*>& ActiveWidgetTrees)
{
	if (!Settings().bShowLocalizationInfo ||
		!Widget ||
		!ParentNode.IsValid() ||
		NestedTemplateDepth >= MaxLocalizationNestedTemplateDepth ||
		!CanExpandNestedWidgetTemplate(Widget))
	{
		return;
	}

	UWidgetTree* NestedWidgetTree = GetNestedWidgetTree(Widget);
	if (!NestedWidgetTree || !NestedWidgetTree->RootWidget)
	{
		return;
	}

	if (ActiveWidgetTrees.Contains(NestedWidgetTree))
	{
		return;
	}

	if (UWidgetTree* OwnerWidgetTree = Widget->GetTypedOuter<UWidgetTree>())
	{
		if (OwnerWidgetTree == NestedWidgetTree)
		{
			return;
		}
	}

	TSet<const UWidgetTree*> NestedActiveWidgetTrees = ActiveWidgetTrees;
	NestedActiveWidgetTrees.Add(NestedWidgetTree);

	BuildTreeRecursive(
		NestedWidgetTree->RootWidget,
		ParentNode,
		NestedTemplateDepth + 1,
		NestedActiveWidgetTrees,
		GetNestedWidgetTemplateSourceName(Widget),
		Widget->GetFName());
}

void SBindWidgetPanel::AnalyzeCppCode()
{
	CollectBindWidgetProperties();
	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	if (!WidgetBP)
	{
		if (CppAnalysisStatusText.IsValid())
		{
			CppAnalysisStatusText->SetText(LOCTEXT("NoBlueprint", "Code Analysis: No Blueprint"));
			CppAnalysisStatusText->SetColorAndOpacity(FSlateColor(FLinearColor::Red));
		}
		return;
	}

	Analyzer = GetCachedWidgetAnalyzer(WidgetBP);

	// 디버그 로그 설정 동기화
	Analyzer->SetDebugLogsEnabled(Settings().bEnableDebugLogs);

	const bool bAnalyzeLocalizationTextControls = Settings().bShowLocalizationInfo;

	// FWidgetAnalyzer로 분석 실행
	if (!Analyzer->AnalyzeCppCode(WidgetBP, Settings().bIncludeParentCpp, false, bAnalyzeLocalizationTextControls))
	{
		// 분석 실패 - C++ 파일 없음
		if (CppAnalysisStatusText.IsValid())
		{
			CppAnalysisStatusText->SetText(LOCTEXT("NoCppFile", "Code Analysis: CPP file not found"));
			CppAnalysisStatusText->SetColorAndOpacity(FSlateColor(FLinearColor::Yellow));
		}
		return;
	}

	// UMG에 있는 모든 위젯 이름 수집
	TSet<FString> UMGWidgets;
	if (UWidget* RootWidget = GetBestRootWidget(WidgetBP))
	{
		if (UWidgetTree* WidgetTree = RootWidget->GetTypedOuter<UWidgetTree>())
		{
			TArray<UWidget*> AllWidgets;
			WidgetTree->GetAllWidgets(AllWidgets);
			for (UWidget* Widget : AllWidgets)
			{
				if (Widget)
				{
					UMGWidgets.Add(Widget->GetName());
				}
			}
		}
	}

	// C++ 코드에서 사용하지만 UMG에 없는 위젯 찾기 (Name Lookup Missing)
	MissingWidgets.Empty();
	MissingWidgetLines.Empty();
	for (const FString& WidgetKey : CppData().NameLookupWidgets)
	{
		if (!UMGWidgets.Contains(WidgetKey))
		{
			MissingWidgets.Add(WidgetKey);

			// 라인 정보 저장
			if (CppData().WidgetUsageLinesMap.Contains(WidgetKey))
			{
				MissingWidgetLines.Add(WidgetKey, CppData().WidgetUsageLinesMap.FindRef(WidgetKey));
			}

			if (Settings().bEnableDebugLogs)
			{
				UE_LOG(LogTemp, Warning, TEXT("[BindWidget] Missing Widget: '%s' used in C++ but NOT found in UMG"),
				       *WidgetKey);
			}
		}
	}

	// Update status text
	if (CppAnalysisStatusText.IsValid())
	{
		FString FileName = FPaths::GetCleanFilename(CppData().CppFilePath);
		if (CppData().AnalyzedCppFilePaths.Num() > 1)
		{
			FileName = FString::Printf(TEXT("%s +%d"), *FileName, CppData().AnalyzedCppFilePaths.Num() - 1);
		}
		const int32 BPUsedCount = CppData().BlueprintUsedWidgets.Num() + CppData().BlueprintUsedAnimations.Num();
		const int32 BPRefCount = CppData().BlueprintWidgetTreeReferencedWidgets.Num();
		const FString BPStatusText = BPRefCount > 0
			? FString::Printf(TEXT("%d BP (%d Ref)"), BPUsedCount, BPRefCount)
			: FString::Printf(TEXT("%d BP"), BPUsedCount);
		const FString TextControlStatus = bAnalyzeLocalizationTextControls
			? FString::Printf(TEXT(" • %d Text"), CppData().TextControlMap.Num())
			: TEXT(" • Text skipped");
		FString StatusMsg = FString::Printf(
			TEXT("Code Analysis: ✓ Loaded (%s) • %d Name Lookup • %d Anims • %d Missing • %s%s"),
			*FileName,
			CppData().NameLookupWidgets.Num(),
			CppData().UsedAnimations.Num(),
			MissingWidgets.Num(),
			*BPStatusText,
			*TextControlStatus
		);
		CppAnalysisStatusText->SetText(FText::FromString(StatusMsg));
		CppAnalysisStatusText->SetColorAndOpacity(MissingWidgets.Num() > 0
			                                          ? FSlateColor(FLinearColor::Red)
			                                          : FSlateColor(FLinearColor::Green));
	}
}

void SBindWidgetPanel::ApplyCppAnalysisToTree()
{
	if (!CppData().bIsLoaded)
	{
		return;
	}

	// Reset all C++ analysis flags first (important for refresh!)
	for (const auto& Root : RootNodes)
	{
		TArray<TSharedPtr<FWidgetHierarchyNode>> Stack;
		Stack.Add(Root);
		while (Stack.Num() > 0)
		{
			auto Node = Stack.Pop();

			// Reset flags
			Node->bUsedInCpp = false;
			Node->bHasParentNameLookupUsage = false;
			Node->bIsContainer = false;
			Node->SlotSimpleName.Empty();
			Node->SlotFullClassName.Empty();

			Stack.Append(Node->Children);
		}
	}

	// Note: Missing nodes are now added in RefreshWidgetTree() as root-level nodes
	// No need to manipulate tree structure here

	// Apply standard name-lookup usage to nodes
	for (const auto& Root : RootNodes)
	{
		TArray<TSharedPtr<FWidgetHierarchyNode>> Stack;
		Stack.Add(Root);
		while (Stack.Num() > 0)
		{
			auto Node = Stack.Pop();
			FString WidgetNameStr = Node->WidgetName.ToString();

			// Check if referenced by a standard name-lookup API
			if (CppData().NameLookupWidgets.Contains(WidgetNameStr))
			{
				Node->bUsedInCpp = true;
			}
			if (CppData().ParentNameLookupWidgets.Contains(WidgetNameStr))
			{
				Node->bHasParentNameLookupUsage = true;
			}

			Stack.Append(Node->Children);
		}
	}

	// Missing nodes are now added in RefreshWidgetTree() as root-level nodes
	// This function only sets flags on existing widgets
}

void SBindWidgetPanel::ApplyNestedTemplateTextControlForwarding()
{
	auto IsForwardableTextControl = [](const FTextControlUsageInfo& TextControl) -> bool
	{
		return TextControl.MethodName.StartsWith(TEXT("Set"))
			&& TextControl.MethodName.Contains(TEXT("Text"))
			&& !TextControl.MethodName.Contains(TEXT("Color"))
			&& !TextControl.MethodName.Contains(TEXT("Font"))
			&& !TextControl.MethodName.Contains(TEXT("Style"));
	};

	auto StripLeadingInnerWidgetArgument = [](const FTextControlUsageInfo& TextControl) -> FString
	{
		FString ArgumentText = TextControl.ArgumentText.TrimStartAndEnd();
		if (TextControl.MethodName != TEXT("SetText")
			&& TextControl.MethodName != TEXT("SetRichText")
			&& TextControl.MethodName != TEXT("SetEditableText")
			&& TextControl.MethodName != TEXT("SetTextAsNumber"))
		{
			return ArgumentText;
		}

		if (!ArgumentText.StartsWith(TEXT("TEXT(\"")))
		{
			return ArgumentText;
		}

		const int32 ClosingQuoteIndex = ArgumentText.Find(TEXT("\")"));
		if (ClosingQuoteIndex == INDEX_NONE)
		{
			return ArgumentText;
		}

		const int32 CommaIndex = ArgumentText.Find(TEXT(","), ESearchCase::IgnoreCase, ESearchDir::FromStart, ClosingQuoteIndex);
		if (CommaIndex == INDEX_NONE)
		{
			return ArgumentText;
		}

		return ArgumentText.Mid(CommaIndex + 1).TrimStartAndEnd();
	};

	auto ReclassifyForwardedTextControl = [&StripLeadingInnerWidgetArgument](const FTextControlUsageInfo& SourceTextControl) -> FTextControlUsageInfo
	{
		FTextControlUsageInfo ForwardedTextControl = SourceTextControl;
		const bool bOriginalInjectedArgument = ForwardedTextControl.bInjectedArgument;
		ForwardedTextControl.ArgumentText = StripLeadingInnerWidgetArgument(SourceTextControl);
		ForwardedTextControl.bLocalizedArgument = false;
		ForwardedTextControl.bEmptyArgument = false;
		ForwardedTextControl.bNumericArgument = false;
		ForwardedTextControl.bHardcodedLiteral = false;
		ForwardedTextControl.bInjectedArgument = false;
		ForwardedTextControl.bDataDrivenArgument = false;
		ClassifyTextControlUsageArgument(ForwardedTextControl);
		ForwardedTextControl.bInjectedArgument = ForwardedTextControl.bInjectedArgument || bOriginalInjectedArgument;
		return ForwardedTextControl;
	};

	TFunction<void(const TSharedPtr<FWidgetHierarchyNode>&, TArray<TSharedPtr<FWidgetHierarchyNode>>&)> CollectNestedTextNodes;
	CollectNestedTextNodes = [&CollectNestedTextNodes](const TSharedPtr<FWidgetHierarchyNode>& Node, TArray<TSharedPtr<FWidgetHierarchyNode>>& OutTextNodes)
	{
		if (!Node.IsValid() || !Node->bIsNestedWidgetTemplateChild)
		{
			return;
		}

		if (Node->bIsTextWidget)
		{
			OutTextNodes.Add(Node);
		}

		for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
		{
			CollectNestedTextNodes(Child, OutTextNodes);
		}
	};

	TFunction<void(const TSharedPtr<FWidgetHierarchyNode>&)> ApplyForwarding;
	ApplyForwarding = [&](const TSharedPtr<FWidgetHierarchyNode>& Node)
	{
		if (!Node.IsValid())
		{
			return;
		}

		if (!Node->bIsNestedWidgetTemplateChild && Node->TextControlUsages.Num() > 0)
		{
			TArray<TSharedPtr<FWidgetHierarchyNode>> NestedTextNodes;
			for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
			{
				if (Child.IsValid() && Child->NestedTemplateOwnerName == Node->WidgetName)
				{
					CollectNestedTextNodes(Child, NestedTextNodes);
				}
			}

			if (NestedTextNodes.Num() == 1)
			{
				TSharedPtr<FWidgetHierarchyNode> TargetTextNode = NestedTextNodes[0];
				for (const FTextControlUsageInfo& SourceTextControl : Node->TextControlUsages)
				{
					if (!IsForwardableTextControl(SourceTextControl))
					{
						continue;
					}

					FTextControlUsageInfo ForwardedTextControl = ReclassifyForwardedTextControl(SourceTextControl);
					ForwardedTextControl.WidgetKey = TargetTextNode->WidgetName.ToString();
					ForwardedTextControl.MethodName = FString::Printf(
						TEXT("%s -> %s"),
						*SourceTextControl.MethodName,
						*TargetTextNode->WidgetName.ToString());

					TargetTextNode->TextControlUsages.AddUnique(ForwardedTextControl);
					TargetTextNode->bHasCppTextControl |= ForwardedTextControl.Source == ETextControlSource::Cpp;
					TargetTextNode->bHasBlueprintTextControl |= ForwardedTextControl.Source == ETextControlSource::Blueprint;
					TargetTextNode->bHasHardcodedTextControl |= ForwardedTextControl.bHardcodedLiteral;
				}
			}
		}

		for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
		{
			ApplyForwarding(Child);
		}
	};

	for (const TSharedPtr<FWidgetHierarchyNode>& Root : RootNodes)
	{
		ApplyForwarding(Root);
	}
}

void SBindWidgetPanel::SearchSlotInContentBrowser(const FString& SlotSimpleName, const FString& SlotFullClassName)
{
	// Search for assets by class name and simplified name
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<
		FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	// Create search filter
	FARFilter Filter;
	Filter.ClassPaths.Add(UWidgetBlueprint::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;

	TArray<FAssetData> FoundAssets;
	AssetRegistry.GetAssets(Filter, FoundAssets);

	// Filter by name (contains either simplified name or full class name)
	TArray<FAssetData> MatchingAssets;
	for (const FAssetData& Asset : FoundAssets)
	{
		FString AssetName = Asset.AssetName.ToString();
		if (AssetName.Contains(SlotSimpleName) || AssetName.Contains(SlotFullClassName))
		{
			MatchingAssets.Add(Asset);
		}
	}

	// Open Content Browser and sync to assets
	if (MatchingAssets.Num() > 0)
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(
			"ContentBrowser");
		IContentBrowserSingleton& ContentBrowser = ContentBrowserModule.Get();

		ContentBrowser.SyncBrowserToAssets(MatchingAssets);
		ContentBrowser.FocusPrimaryContentBrowser(false);
	}
	else
	{
		// No assets found, just open Content Browser
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(
			"ContentBrowser");
		ContentBrowserModule.Get().FocusPrimaryContentBrowser(false);

		// Log to output
		UE_LOG(LogTemp, Warning, TEXT("No assets found matching '%s' or '%s'"), *SlotSimpleName, *SlotFullClassName);
	}
}

void SBindWidgetPanel::SearchDerivedWidgetBlueprintsInContentBrowser(const FString& ClassName, const FString& FallbackAssetName)
{
	FString NormalizedClassName = ClassName.TrimStartAndEnd();
	NormalizedClassName.RemoveFromEnd(TEXT("*"));
	NormalizedClassName.RemoveFromEnd(TEXT("_C"));
	NormalizedClassName.RemoveFromStart(TEXT("class "));
	NormalizedClassName.RemoveFromStart(TEXT("struct "));

	UClass* TargetClass = nullptr;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* CandidateClass = *It;
		if (CandidateClass && CandidateClass->GetName() == NormalizedClassName)
		{
			TargetClass = CandidateClass;
			break;
		}
	}

	if (!TargetClass)
	{
		SearchSlotInContentBrowser(FallbackAssetName, ClassName);
		return;
	}

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	const FTopLevelAssetPath TargetClassPath = TargetClass->GetClassPathName();
	TSet<FTopLevelAssetPath> DerivedClassPaths;
	AssetRegistry.GetDerivedClassNames({ TargetClassPath }, TSet<FTopLevelAssetPath>(), DerivedClassPaths);
	DerivedClassPaths.Add(TargetClassPath);

	FARFilter Filter;
	Filter.ClassPaths.Add(UWidgetBlueprint::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;

	TArray<FAssetData> FoundAssets;
	AssetRegistry.GetAssets(Filter, FoundAssets);

	TArray<FAssetData> MatchingAssets;
	for (const FAssetData& Asset : FoundAssets)
	{
		const FString GeneratedClassTag = Asset.GetTagValueRef<FString>(FBlueprintTags::GeneratedClassPath);
		const FString ParentClassTag = Asset.GetTagValueRef<FString>(FBlueprintTags::ParentClassPath);
		const FString NativeParentClassTag = Asset.GetTagValueRef<FString>(FBlueprintTags::NativeParentClassPath);

		const FTopLevelAssetPath GeneratedClassPath(FPackageName::ExportTextPathToObjectPath(GeneratedClassTag));
		const FTopLevelAssetPath ParentClassPath(FPackageName::ExportTextPathToObjectPath(ParentClassTag));
		const FTopLevelAssetPath NativeParentClassPath(FPackageName::ExportTextPathToObjectPath(NativeParentClassTag));

		if (DerivedClassPaths.Contains(GeneratedClassPath)
			|| DerivedClassPaths.Contains(ParentClassPath)
			|| DerivedClassPaths.Contains(NativeParentClassPath))
		{
			MatchingAssets.Add(Asset);
		}
	}

	if (MatchingAssets.Num() > 0)
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
		IContentBrowserSingleton& ContentBrowser = ContentBrowserModule.Get();
		ContentBrowser.SyncBrowserToAssets(MatchingAssets);
		ContentBrowser.FocusPrimaryContentBrowser(false);
		return;
	}

	SearchSlotInContentBrowser(FallbackAssetName, ClassName);
}

void SBindWidgetPanel::OpenAnimationInEditor(UWidgetAnimation* Animation) const
{
	if (!Animation)
	{
		return;
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	if (!Editor.IsValid())
	{
		return;
	}

	// Set the animation as the current one in the editor
	// This will open the animation timeline and select the animation
	Editor->ChangeViewedAnimation(*Animation);
}

void SBindWidgetPanel::ExpandAllNodes(TSharedPtr<FWidgetHierarchyNode> Node)
{
	if (!Node.IsValid() || !TreeView.IsValid()) return;

	TreeView->SetItemExpansion(Node, true);
	for (const auto& Child : Node->Children)
	{
		ExpandAllNodes(Child);
	}
}

TSharedRef<ITableRow> SBindWidgetPanel::GenerateRow(
	TSharedPtr<FWidgetHierarchyNode> Node,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	// Section header (collapsible): Missing Widgets, Widget Tree, Animations
	if (Node->bIsAnimationSeparator)
	{
		if (!Node->bIsVisibleByFilters)
		{
			return SNew(STableRow<TSharedPtr<FWidgetHierarchyNode>>, OwnerTable)
				.Visibility(EVisibility::Collapsed);
		}
		// Determine color based on section type
		FLinearColor HeaderColor = FLinearColor(0.7f, 0.7f, 0.7f);
		const FString SectionName = Node->WidgetName.ToString();
		if (Node->bIsLocalizationIssueRoot)
		{
			HeaderColor = FLinearColor(1.0f, 0.55f, 0.2f);
		}
		else if (Node->bIsLocalizationIssueGroup && SectionName.Contains(TEXT("Must Fix")))
		{
			HeaderColor = FLinearColor(1.0f, 0.3f, 0.25f);
		}
		else if (Node->bIsLocalizationIssueGroup && SectionName.Contains(TEXT("Review")))
		{
			HeaderColor = FLinearColor(0.35f, 0.75f, 1.0f);
		}
		else if (SectionName.Contains(TEXT("Missing")))
		{
			HeaderColor = FLinearColor(1.0f, 0.3f, 0.3f); // Red for Missing
		}
		else if (SectionName.Contains(TEXT("Animation")))
		{
			HeaderColor = FLinearColor(0.5f, 0.8f, 1.0f); // Blue for Animations
		}

		return SNew(STableRow<TSharedPtr<FWidgetHierarchyNode>>, OwnerTable)
			.Padding(FMargin(0, 4, 0, 2))
			[
				SNew(SInvalidationPanel)
				[
				SNew(SHorizontalBox)

				// Section name (bold)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f, 8.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromName(Node->WidgetName))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
					.ColorAndOpacity(HeaderColor)
				]

				// Count (className)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Node->WidgetClassName))
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
					.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				]
				]
			];
	}

	const float InheritedOpacity = Settings().InheritedOpacity;
	const bool bUseInheritedItalicStyle = Settings().bInheritedItalic;
	const FSlateBrush* CompactBadgeBorder = FAppStyle::GetBrush("ToolPanel.GroupBorder");
	const FMargin CompactBadgePadding(4.f, 1.f);
	const float CompactBadgeMinHeight = 18.f;

	auto ApplyInheritedTint = [InheritedOpacity](FLinearColor Color, bool bIsInherited)
	{
		if (bIsInherited)
		{
			Color.A *= InheritedOpacity;
		}
		return Color;
	};

	auto MakeCompactBadgeContent = [CompactBadgeBorder, CompactBadgePadding, CompactBadgeMinHeight](
		const FText& Text,
		const FSlateColor& Color) -> TSharedRef<SWidget>
	{
		return SNew(SBox)
			.MinDesiredHeight(CompactBadgeMinHeight)
			[
				SNew(SBorder)
				.BorderImage(CompactBadgeBorder)
				.Padding(CompactBadgePadding)
				[
					SNew(STextBlock)
					.Text(Text)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
					.ColorAndOpacity(Color)
				]
			];
	};

	auto MakeReadOnlyInheritedMarker = [](EVisibility Visibility, const FText& ToolTipText) -> TSharedRef<SWidget>
	{
		return SNew(SBox)
			.WidthOverride(16.f)
			.HeightOverride(16.f)
			.Visibility(Visibility)
			[
				SNew(SCheckBox)
				.IsEnabled(false)
				.IsChecked(ECheckBoxState::Checked)
				.ToolTipText(ToolTipText)
			];
	};

	auto BuildUsageLineLabel = [](const TArray<FSourceUsageLocation>& Locations, const FString& Prefix) -> FText
	{
		if (Locations.Num() == 0)
		{
			return FText::FromString(Prefix);
		}

		TArray<int32> UniqueLines;
		for (const FSourceUsageLocation& Location : Locations)
		{
			if (Location.LineNumber > 0)
			{
				UniqueLines.Add(Location.LineNumber);
			}
		}

		UniqueLines.Sort();
		UniqueLines.SetNum(Algo::Unique(UniqueLines));
		if (UniqueLines.Num() == 0)
		{
			return FText::FromString(Prefix);
		}

		if (UniqueLines.Num() == 1)
		{
			return FText::FromString(FString::Printf(TEXT("%s %d"), *Prefix, UniqueLines[0]));
		}

		return FText::FromString(FString::Printf(TEXT("%s %d+%d"), *Prefix, UniqueLines[0], UniqueLines.Num() - 1));
	};

	auto MakeUsageLineWidget = [this, &BuildUsageLineLabel](
		const TArray<FSourceUsageLocation>& Locations,
		const FString& Prefix,
		const FLinearColor& Color) -> TSharedRef<SWidget>
	{
		if (Locations.Num() == 0)
		{
			return SNew(SBox);
		}

		if (Locations.Num() == 1)
		{
			const FSourceUsageLocation Location = Locations[0];
			return SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(4.f, 1.f))
				.ToolTipText(GetSourceUsageTooltipText(Location))
				.OnClicked_Lambda([this, Location]()
				{
					OpenSourceLocation(Location);
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(BuildUsageLineLabel(Locations, Prefix))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.ColorAndOpacity(FSlateColor(Color))
				];
		}

		return SNew(SComboButton)
			.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(FMargin(4.f, 1.f))
			.ToolTipText(LOCTEXT("OpenUsageLineMenuTooltip", "감지된 C++ 사용 위치 중 하나를 엽니다"))
			.OnGetMenuContent_Lambda([this, Locations]()
			{
				return BuildSourceUsageMenuWidget(Locations).ToSharedRef();
			})
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text(BuildUsageLineLabel(Locations, Prefix))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FSlateColor(Color))
			];
	};

	if (Node->bIsLocalizationIssueProxy)
	{
		const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveSourceNode(Node);
		if (!SourceNode.IsValid() || !Node->bIsVisibleByFilters)
		{
			return SNew(STableRow<TSharedPtr<FWidgetHierarchyNode>>, OwnerTable)
				.Visibility(EVisibility::Collapsed);
		}

		const FLinearColor AccentColor = GetLocalizationAccentColor(*SourceNode);
		FLinearColor BackgroundColor = AccentColor;
		BackgroundColor.A = IsLocalizationMustFixNode(*SourceNode) ? 0.20f : 0.12f;
		const FString CurrentText = SourceNode->TextPreview.IsEmpty() ? TEXT("<비어있음>") : SourceNode->TextPreview;
		const FString DisplayWidgetName = BuildLocalizationIssueWidgetNameText(*SourceNode);
		const FString DisplayClassName = BuildLocalizationIssueClassText(*SourceNode);
		const FString IssueReason = BuildLocalizationIssueReason(*SourceNode);
		const TArray<FSourceUsageLocation> TextControlLocations = GetTextControlSourceLocations(*SourceNode);
		const EVisibility CodeJumpVisibility = TextControlLocations.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
		bool bHasCppTextControlEvidence = SourceNode->bHasCppTextControl;
		bool bHasBlueprintTextControlEvidence = SourceNode->bHasBlueprintTextControl;
		for (const FTextControlUsageInfo& TextControl : SourceNode->TextControlUsages)
		{
			if (TextControl.Source == ETextControlSource::Cpp)
			{
				bHasCppTextControlEvidence = true;
			}
			else
			{
				bHasBlueprintTextControlEvidence = true;
			}
		}
		const bool bHasTextControlEvidence = bHasCppTextControlEvidence || bHasBlueprintTextControlEvidence;
		const FText CodeControlBadgeText = bHasCppTextControlEvidence && bHasBlueprintTextControlEvidence
			? LOCTEXT("LocIssueCodeControlCppBpBadge", "CPP+BP")
			: (bHasCppTextControlEvidence
				? LOCTEXT("LocIssueCodeControlCppBadge", "CPP")
				: LOCTEXT("LocIssueCodeControlBpBadge", "BP"));
		const FText CodeControlBadgeTooltip = bHasCppTextControlEvidence && bHasBlueprintTextControlEvidence
			? LOCTEXT("LocIssueCodeControlCppBpBadgeTip", "C++/Blueprint 텍스트 제어가 감지되었습니다")
			: (bHasCppTextControlEvidence
				? LOCTEXT("LocIssueCodeControlCppBadgeTip", "C++ 텍스트 제어가 감지되었습니다")
				: LOCTEXT("LocIssueCodeControlBpBadgeTip", "Blueprint 텍스트 제어가 감지되었습니다"));
		const FSlateColor CodeControlBadgeColor = bHasCppTextControlEvidence && bHasBlueprintTextControlEvidence
			? FSlateColor(FLinearColor(0.45f, 0.8f, 1.0f))
			: (bHasCppTextControlEvidence
				? FSlateColor(FLinearColor(0.35f, 0.75f, 1.0f))
				: FSlateColor(FLinearColor(0.25f, 0.6f, 1.0f)));
		FString TooltipNamespace = SourceNode->TextNamespace;
		FString TooltipKey = SourceNode->TextKey;
		FString TooltipLocTextField;
		FWidgetLocTextInfo OwnerLocTextInfo;
		if (TryGetNestedTemplateOwnerLocTextInfo(*SourceNode, OwnerLocTextInfo))
		{
			TooltipNamespace = OwnerLocTextInfo.Namespace;
			TooltipKey = OwnerLocTextInfo.Key;
			TooltipLocTextField = GetLocTextPropertyLabel(OwnerLocTextInfo.Property);
		}
		FString TooltipText = FString::Printf(
			TEXT("%s\n근거: %s\nNamespace: %s\nKey: %s\n현재 텍스트: %s"),
			*Node->LocalizationIssueLabel,
			*IssueReason,
			TooltipNamespace.IsEmpty() ? TEXT("<비어있음>") : *TooltipNamespace,
			TooltipKey.IsEmpty() ? TEXT("<비어있음>") : *TooltipKey,
			*CurrentText);
		if (SourceNode->bIsNestedWidgetTemplateChild)
		{
			TooltipText += FString::Printf(
				TEXT("\n상위 위젯: %s (%s)\n로컬 필드: %s\n템플릿: %s"),
				*GetNestedTemplateOwnerNameText(*SourceNode),
				*GetNestedTemplateOwnerClassText(*SourceNode),
				TooltipLocTextField.IsEmpty() ? TEXT("<없음>") : *TooltipLocTextField,
				SourceNode->NestedTemplateSourceName.IsEmpty() ? TEXT("<알 수 없음>") : *SourceNode->NestedTemplateSourceName);
		}
		const FText IssueTooltip = FText::FromString(TooltipText);

		TSharedRef<SWidget> CodeJumpWidget = SNew(SBox);
		if (TextControlLocations.Num() == 1)
		{
			const FSourceUsageLocation Location = TextControlLocations[0];
			CodeJumpWidget = SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(5.f, 1.f))
				.ToolTipText(GetSourceUsageTooltipText(Location))
				.OnClicked_Lambda([this, Location]()
				{
					OpenSourceLocation(Location);
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(BuildUsageLineLabel(TextControlLocations, TEXT("코드")))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.85f, 0.92f, 1.0f)))
				];
		}
		else if (TextControlLocations.Num() > 1)
		{
			CodeJumpWidget = SNew(SComboButton)
				.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(5.f, 1.f))
				.ToolTipText(LOCTEXT("LocIssueOpenTextControlUsageMenuTooltip", "감지된 C++ 텍스트 제어 소스 중 하나를 엽니다"))
				.OnGetMenuContent_Lambda([this, TextControlLocations]()
				{
					return BuildSourceUsageMenuWidget(TextControlLocations).ToSharedRef();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text(BuildUsageLineLabel(TextControlLocations, TEXT("코드")))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.85f, 0.92f, 1.0f)))
				];
		}

		return SNew(STableRow<TSharedPtr<FWidgetHierarchyNode>>, OwnerTable)
			.ToolTipText(IssueTooltip)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor(BackgroundColor)
				.Padding(0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SBox)
						.WidthOverride(4.f)
						[
							SNew(SBorder)
							.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
							.BorderBackgroundColor(AccentColor)
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.f, 0.f, 2.f, 0.f)
					.VAlign(VAlign_Center)
					[
						SNew(SCheckBox)
						.Visibility_Lambda([this, Node]()
						{
							return Settings().bShowLocalizationInfo && Settings().bNameCopyMode && CanUseNameCopyNode(Node)
								? EVisibility::Visible
								: EVisibility::Collapsed;
						})
						.ToolTipText(LOCTEXT("NameCopyIssueRowTooltip", "이 위젯 이름을 Name Copy 목록에 포함합니다"))
						.IsChecked_Lambda([this, Node]()
						{
							return GetNameCopyCheckState(Node);
						})
						.OnCheckStateChanged_Lambda([this, Node](ECheckBoxState NewState)
						{
							SetNameCopyCheckState(NewState, Node);
						})
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(6.f, 2.f, 4.f, 2.f)
					.VAlign(VAlign_Center)
					[
						MakeCompactBadgeContent(
							IsLocalizationMustFixNode(*SourceNode)
								? LOCTEXT("LocIssueMustFixBadge", "FIX")
								: LOCTEXT("LocIssueReviewBadge", "CHECK"),
							FSlateColor(AccentColor))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 2.f, 4.f, 2.f)
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.Visibility(bHasTextControlEvidence && Settings().bShowLocalizationBadges ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(CodeControlBadgeTooltip)
						[
							MakeCompactBadgeContent(CodeControlBadgeText, CodeControlBadgeColor)
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 4.f, 0.f)
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.Visibility(CodeJumpVisibility)
						[
							CodeJumpWidget
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.f, 0.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(DisplayWidgetName))
						.HighlightText(this, &SBindWidgetPanel::GetSearchText)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
						.ColorAndOpacity(FSlateColor(FLinearColor::White))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.f, 0.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(FString::Printf(TEXT("(%s)"), *DisplayClassName)))
						.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.65f, 0.65f, 0.65f)))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(8.f, 0.f, 6.f, 0.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Node->LocalizationIssueLabel))
						.HighlightText(this, &SBindWidgetPanel::GetSearchText)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(FSlateColor(AccentColor))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(4.f, 0.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(FString::Printf(TEXT("근거: %s  |  텍스트: %s"), *IssueReason, *CurrentText)))
						.HighlightText(this, &SBindWidgetPanel::GetSearchText)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.78f, 0.78f, 0.8f)))
					]
				]
			];
	}

	// Animation node: 애니메이션 표시
	if (Node->bIsAnimation)
	{
		const bool bExistsInWidget = Node->Animation.IsValid();
		const bool bHasBindProperty = Node->bIsBindWidget || Node->bIsBindWidgetOptional;
		const bool bHasRequiredBind = Node->bIsBindWidget && !Node->bIsBindWidgetOptional;
		const bool bHasOptionalBind = Node->bIsBindWidgetOptional;
		const bool bUsedInCpp = Node->bUsedInCppAnimation;
		const bool bUsedInBlueprint = Node->bUsedInBlueprint;
		const bool bMissingBoundAnimation = bHasBindProperty && !bExistsInWidget;
		const bool bOptionalWithoutAsset = bHasOptionalBind && !bExistsInWidget;
		const bool bRequiredMissingAsset = bHasRequiredBind && !bExistsInWidget;
		const bool bAnimUsed = bUsedInCpp || bUsedInBlueprint;
		const TArray<FSourceUsageLocation> AnimationUsageLocations = GetUsageLocationsForNode(Node);
		const EVisibility AnimationCodeLineVisibility = Settings().bShowDeveloperMode && AnimationUsageLocations.Num() > 0
			? EVisibility::Visible
			: EVisibility::Collapsed;
		TSharedRef<SWidget> AnimationCodeLineWidget = MakeUsageLineWidget(
			AnimationUsageLocations,
			TEXT("L"),
			FLinearColor(0.85f, 0.92f, 1.0f));
		const FText SummaryBadgeText = bRequiredMissingAsset
			? LOCTEXT("AnimSummaryMissing", "MISSING")
			: (bOptionalWithoutAsset
				? LOCTEXT("AnimSummaryOptional", "OPTIONAL")
				: (bAnimUsed ? LOCTEXT("AnimSummaryUsed", "USED") : LOCTEXT("AnimSummaryUnused", "UNUSED")));
		const FSlateColor SummaryBadgeColor = bRequiredMissingAsset
			? FSlateColor(FLinearColor(1.0f, 0.35f, 0.35f))
			: (bOptionalWithoutAsset
				? FSlateColor(FLinearColor(1.0f, 0.85f, 0.2f))
				: (bAnimUsed
					? FSlateColor(FLinearColor(0.3f, 0.85f, 0.45f))
					: FSlateColor(FLinearColor(0.7f, 0.7f, 0.72f))));
		const FText SummaryBadgeTooltip = bRequiredMissingAsset
			? LOCTEXT("AnimSummaryMissingTip", "This animation has a required binding, but the asset was not found in the widget blueprint")
			: (bOptionalWithoutAsset
				? LOCTEXT("AnimSummaryOptionalTip", "This animation has an optional binding and is currently not present in the widget blueprint")
				: (bAnimUsed
					? LOCTEXT("AnimSummaryUsedTip", "This animation is used in C++ or Blueprint")
					: LOCTEXT("AnimSummaryUnusedTip", "This animation exists, but is not used in C++ or Blueprint")));
		FLinearColor AnimColor = bRequiredMissingAsset
			                         ? FLinearColor(1.0f, 0.35f, 0.35f)
			                         : (bOptionalWithoutAsset
				                         ? FLinearColor(0.9f, 0.82f, 0.45f)
			                         : (bAnimUsed
				                         ? FLinearColor(0.74f, 0.9f, 0.78f)
				                         : (bExistsInWidget
				                         ? FLinearColor(0.84f, 0.86f, 0.9f)
				                         : FLinearColor(0.55f, 0.55f, 0.58f))));
		AnimColor = ApplyInheritedTint(AnimColor, Node->bIsInherited);
		const FText InheritedMarkerTooltip = Node->bIsInherited
			? FText::FromString(FString::Printf(TEXT("Inherited from %s"),
				Node->InheritedSourceName.IsEmpty() ? TEXT("Parent Class") : *Node->InheritedSourceName))
			: FText::GetEmpty();

		return SNew(STableRow<TSharedPtr<FWidgetHierarchyNode>>, OwnerTable)
			[
				SNew(SInvalidationPanel)
				[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f, 4.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.Visibility(Settings().bLogBindWidgetOnClick ? EVisibility::Visible : EVisibility::Collapsed)
					.IsChecked_Lambda([this, Node]()
					{
						return GetExportCheckState(Node);
					})
					.OnCheckStateChanged_Lambda([this, Node](ECheckBoxState NewState)
					{
						SetExportCheckState(NewState, Node);
					})
				]


				// 애니메이션 아이콘
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.f, 0.f, 2.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("🎬")))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 14))
				]

				// 상태 표시
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(SColorBlock)
					.Color(AnimColor)
					.Size(FVector2D(8, 8))
				]

				// 애니메이션 이름
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.Padding(4.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromName(Node->WidgetName))
					.HighlightText(this, &SBindWidgetPanel::GetSearchText)
					.ColorAndOpacity(FSlateColor(AnimColor))
					.Font(Node->bIsInherited && Settings().bInheritedItalic
						? FCoreStyle::GetDefaultFontStyle("Italic", 10)
						: FCoreStyle::GetDefaultFontStyle("Regular", 10))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f, 0.f, 0.f)
				.VAlign(VAlign_Center)
				[
					MakeReadOnlyInheritedMarker(
						Node->bIsInherited ? EVisibility::Visible : EVisibility::Collapsed,
						InheritedMarkerTooltip)
				]

				// 타입
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("(WidgetAnimation)")))
					.ColorAndOpacity(FSlateColor(FLinearColor::Gray))
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
				]

				// 상태 배지
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(8.f, 0.f, 0.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(SBox)
						.ToolTipText(SummaryBadgeTooltip)
						[
							MakeCompactBadgeContent(SummaryBadgeText, SummaryBadgeColor)
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 2.f, 0.f)
					[
						SNew(SBox)
						.Visibility(bExistsInWidget ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(LOCTEXT("AnimAssetBadgeTip", "This animation asset exists in the widget blueprint"))
						[
							MakeCompactBadgeContent(
								LOCTEXT("AnimAssetBadge", "ASSET"),
								FSlateColor(FLinearColor(0.7f, 0.7f, 0.7f)))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 2.f, 0.f)
					[
						SNew(SBox)
						.Visibility(bHasRequiredBind ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(LOCTEXT("AnimBindBadgeTip", "This animation has a required BindWidgetAnim property"))
						[
							MakeCompactBadgeContent(
								LOCTEXT("AnimBindBadge", "BIND"),
								FSlateColor(FLinearColor(0.3f, 0.85f, 0.45f)))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 2.f, 0.f)
					[
						SNew(SBox)
						.Visibility(bHasOptionalBind ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(LOCTEXT("AnimOptionalBadgeTip", "This animation has an optional BindWidgetAnim property"))
						[
							MakeCompactBadgeContent(
								LOCTEXT("AnimOptionalBadge", "OPT"),
								FSlateColor(FLinearColor(1.0f, 0.85f, 0.2f)))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 2.f, 0.f)
					[
						SNew(SBox)
						.Visibility(bUsedInCpp ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(LOCTEXT("AnimCppBadgeTip", "This animation is used in C++"))
						[
							MakeCompactBadgeContent(
								LOCTEXT("AnimCppBadge", "CPP"),
								FSlateColor(FLinearColor(0.35f, 0.8f, 1.0f)))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 2.f, 0.f)
					[
						SNew(SBox)
						.Visibility(bUsedInBlueprint ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(LOCTEXT("AnimBpBadgeTip", "This animation is referenced in Blueprint graphs"))
						[
							MakeCompactBadgeContent(
								LOCTEXT("AnimBpBadge", "BP"),
								FSlateColor(FLinearColor(0.2f, 0.6f, 1.0f)))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SBox)
						.Visibility(bRequiredMissingAsset ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(LOCTEXT("AnimMissingBadgeTip", "A binding property exists, but the animation asset was not found in the widget blueprint"))
						[
							MakeCompactBadgeContent(
								LOCTEXT("AnimMissingBadge", "NO ASSET"),
							FSlateColor(FLinearColor(1.0f, 0.35f, 0.35f)))
						]
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNullWidget::NullWidget
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(6.f, 0.f, 0.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.Visibility(AnimationCodeLineVisibility)
					[
						AnimationCodeLineWidget
					]
				]
				]
			];
	}

	// Check if node should be visible based on filter settings
	if (!ShouldShowNode(Node))
	{
		// Return a collapsed row for filtered nodes
		return SNew(STableRow<TSharedPtr<FWidgetHierarchyNode>>, OwnerTable)
			.Visibility(EVisibility::Collapsed);
	}

	// Get bind status using new enum
	EWidgetBindStatus BindStatus = Node->GetBindStatus();

	FLinearColor StatusColor = FLinearColor::White;
	FString StatusText;
	bool bShowStatus = false;

	// BINDWIDGET 모드가 ON일 때만 상태 색상/텍스트 표시
	if (Settings().bBindWidgetModeEnabled)
	{
		switch (BindStatus)
		{
		case EWidgetBindStatus::Bound:
			StatusColor = Settings().BoundColor;
			StatusText = TEXT("[Bound]");
			bShowStatus = true;
			break;
		case EWidgetBindStatus::Missing:
			StatusColor = Settings().MissingColor;
			StatusText = TEXT("[MISSING]");
			bShowStatus = true;
			break;
		case EWidgetBindStatus::ClassMismatch:
			StatusColor = Settings().MissingColor;
			StatusText = TEXT("[TYPE MISMATCH]");
			bShowStatus = true;
			break;
		case EWidgetBindStatus::Optional:
			StatusColor = Settings().OptionalColor;
			StatusText = TEXT("[Optional]");
			bShowStatus = true;
			break;
		case EWidgetBindStatus::NameLookup:
			StatusColor = Settings().NameLookupColor;
			StatusText = TEXT("[Name Lookup]");
			bShowStatus = true;
			break;
		default:
			bShowStatus = false;
			break;
		}
	}

	UClass* WidgetClass = Node->WidgetClass.Get();

	// 클래스 아이콘 자동 탐색 (없으면 Widget 기본 아이콘으로 fallback)
	const FSlateBrush* IconBrush = nullptr;
	if (WidgetClass)
	{
		const FSlateIcon Icon = FSlateIconFinder::FindIconForClass(WidgetClass);
		IconBrush = Icon.GetSmallIcon();
	}

	// Missing 노드는 특별한 아이콘 사용
	const bool bIsMissing = Node->bMissingInUMG
		|| BindStatus == EWidgetBindStatus::Missing
		|| BindStatus == EWidgetBindStatus::ClassMismatch;
	if (!IconBrush || bIsMissing)
	{
		if (bIsMissing)
		{
			// Missing 노드는 경고 아이콘 (BindWidget Missing 또는 Name Lookup Missing)
			IconBrush = FAppStyle::GetBrush(TEXT("Icons.Warning"));
		}
		else
		{
			IconBrush = FAppStyle::GetBrush(TEXT("ClassIcon.Widget"));
		}
	}

	const EVisibility ExportCheckboxVisibility = Settings().bLogBindWidgetOnClick
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility NameCopyCheckboxVisibility = Settings().bShowLocalizationInfo && Settings().bNameCopyMode && CanUseNameCopyNode(Node)
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility InheritedMarkerVisibility = Node->bIsInherited
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const FText InheritedMarkerTooltip = Node->bIsInherited
		? FText::FromString(FString::Printf(TEXT("Inherited from %s"),
			Node->InheritedSourceName.IsEmpty() ? TEXT("Parent Class") : *Node->InheritedSourceName))
		: FText::GetEmpty();
	const TArray<FSourceUsageLocation> ParentCodeUsageLocations = CppData().ParentNameLookupUsageLocationsMap.FindRef(Node->WidgetName.ToString());
	const EVisibility ParentCppBadgeVisibility = Settings().bShowParentCppBadge && Node->bHasParentNameLookupUsage
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const FText ParentCppTooltipText = GetParentNameLookupTooltipText(Node);
	const bool bShowVisibilityInfo = Settings().bShowVisibilityInfo;
	const bool bShowVisibilityBadges = Settings().bShowVisibilityBadges;
	const EVisibility VisibilityInfoVisibility = bShowVisibilityInfo && bShowVisibilityBadges ? EVisibility::Visible : EVisibility::Collapsed;
	const EWidgetVisibilityStatus VisibilityStatus = Node->GetVisibilityStatus();
	const bool bIsLocallyHidden = bShowVisibilityInfo && VisibilityStatus == EWidgetVisibilityStatus::SelfHidden;
	const bool bIsEffectivelyHidden = bShowVisibilityInfo && (VisibilityStatus == EWidgetVisibilityStatus::SelfHidden
		|| VisibilityStatus == EWidgetVisibilityStatus::ParentHidden);
	const bool bIsCollapsedByVisibility = bShowVisibilityInfo && VisibilityStatus == EWidgetVisibilityStatus::SelfCollapsed;
	const bool bShowHitTestBadge = bShowVisibilityInfo && bShowVisibilityBadges && Settings().bShowHitTestTag
		&& (VisibilityStatus == EWidgetVisibilityStatus::SelfHitTestInvisible
			|| VisibilityStatus == EWidgetVisibilityStatus::SelfHitTestInvisibleSelf);
	const bool bIsSelfHitTestInvisible = VisibilityStatus == EWidgetVisibilityStatus::SelfHitTestInvisible;
	const bool bUseItalicName = (bIsCollapsedByVisibility && Settings().bCollapsedItalic)
		|| (Node->bIsInherited && bUseInheritedItalicStyle);
	const FLinearColor BaseNameColor = bShowStatus ? StatusColor : FLinearColor::White;
	FLinearColor NameColor = BaseNameColor;
	if (bIsEffectivelyHidden)
	{
		NameColor.A = Settings().HiddenOpacity;
	}
	else if (bIsCollapsedByVisibility)
	{
		NameColor.A = Settings().CollapsedOpacity;
	}
	NameColor = ApplyInheritedTint(NameColor, Node->bIsInherited);
	FLinearColor TypeColor = Node->bMissingInUMG ? FLinearColor::Red : FLinearColor::Gray;
	TypeColor = ApplyInheritedTint(TypeColor, Node->bIsInherited);
	FLinearColor StatusTextColor = ApplyInheritedTint(StatusColor, Node->bIsInherited);
	FLinearColor StrikeThroughColor = bShowStatus
		? FLinearColor(StatusColor.R, StatusColor.G, StatusColor.B, Settings().HiddenOpacity)
		: FLinearColor(1.f, 1.f, 1.f, Settings().HiddenOpacity);
	StrikeThroughColor = ApplyInheritedTint(StrikeThroughColor, Node->bIsInherited);
	const FSlateFontInfo NameFont = bShowStatus
		? (bUseItalicName
			? FCoreStyle::GetDefaultFontStyle("BoldItalic", 10)
			: FCoreStyle::GetDefaultFontStyle("Bold", 10))
		: (bUseItalicName
			? FCoreStyle::GetDefaultFontStyle("Italic", 10)
			: FCoreStyle::GetDefaultFontStyle("Regular", 10));
	const FSlateFontInfo TypeFont = FCoreStyle::GetDefaultFontStyle("Italic", 9);
	const FSlateFontInfo StatusFont = Node->bIsInherited && bUseInheritedItalicStyle
		? FCoreStyle::GetDefaultFontStyle("BoldItalic", 9)
		: FCoreStyle::GetDefaultFontStyle("Bold", 9);
	FText NameTooltipText = FText::GetEmpty();
	switch (VisibilityStatus)
	{
	case EWidgetVisibilityStatus::SelfHidden:
		NameTooltipText = LOCTEXT("VisTipLocal", "Local: Hidden");
		break;
	case EWidgetVisibilityStatus::SelfCollapsed:
		NameTooltipText = LOCTEXT("VisTipLocalCollapsed", "Local: Collapsed");
		break;
	case EWidgetVisibilityStatus::SelfHitTestInvisible:
		NameTooltipText = LOCTEXT("VisTipLocalHT", "Local: Visible (HitTestInvisible)");
		break;
	case EWidgetVisibilityStatus::SelfHitTestInvisibleSelf:
		NameTooltipText = LOCTEXT("VisTipLocalSHT", "Local: Visible (SelfHitTestInvisible)");
		break;
	case EWidgetVisibilityStatus::ParentHidden:
		NameTooltipText = LOCTEXT("VisTipEffectiveHidden", "Local: Visible | Effective: Hidden (Parent)");
		break;
	case EWidgetVisibilityStatus::ParentHitTestInvisible:
		NameTooltipText = LOCTEXT("VisTipEffectiveNoHit", "Local: Visible | Effective: NoHit (Parent)");
		break;
	default:
		break;
	}
	const EVisibility StrikeThroughVisibility = bIsLocallyHidden ? EVisibility::Visible : EVisibility::Collapsed;
	const EVisibility HitTestBadgeVisibility = bShowHitTestBadge ? EVisibility::Visible : EVisibility::Collapsed;
	const FText HitTestBadgeText = bIsSelfHitTestInvisible
		? LOCTEXT("HTTag", "HT")
		: LOCTEXT("SHTTag", "SHT");
	const FText HitTestBadgeTooltip = bIsSelfHitTestInvisible
		? LOCTEXT("HTTagTip", "HitTestInvisible - This widget and children cannot receive input")
		: LOCTEXT("SHTTagTip", "SelfHitTestInvisible - Only this widget cannot receive input");
	const EVisibility AnimVisibilityBadgeVisibility = bShowVisibilityInfo && bShowVisibilityBadges && Node->AnimVisibilityData.HasAnyVisibilityControl()
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility CppVisibilityBadgeVisibility = bShowVisibilityInfo && bShowVisibilityBadges && Node->bHasCppVisibilityControl
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility BlueprintVisibilityBadgeVisibility = bShowVisibilityInfo && bShowVisibilityBadges && Node->bHasBlueprintVisibilityControl
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const FSlateColor AnimVisibilityBadgeColor = Settings().bVisFilterAnim
		? FSlateColor(FLinearColor(0.7f, 0.5f, 1.0f))
		: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.5f));
	const FSlateColor CppVisibilityBadgeColor = Settings().bVisFilterCpp
		? FSlateColor(FLinearColor(0.9f, 0.7f, 0.2f))
		: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.5f));
	const FSlateColor BlueprintVisibilityBadgeColor = Settings().bVisFilterBP
		? FSlateColor(FLinearColor(0.3f, 0.6f, 1.0f))
		: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.5f));
	FText AnimVisibilityTooltip = FText::GetEmpty();
	if (Node->AnimVisibilityData.HasAnyVisibilityControl())
	{
		FString Tooltip = TEXT("Animation visibility control:\n");
		for (const FAnimVisibilityInfo& Info : Node->AnimVisibilityData.AffectingAnimations)
		{
			Tooltip += FString::Printf(TEXT("  %s (%s)\n"), *Info.AnimationName, *Info.GetTypeString());
		}
		AnimVisibilityTooltip = FText::FromString(Tooltip);
	}
	FText CppVisibilityTooltip = FText::GetEmpty();
	if (Node->bHasCppVisibilityControl)
	{
		FString Tooltip = TEXT("C++ visibility control at lines: ");
		for (int32 Index = 0; Index < Node->CppVisibilityControlLines.Num(); ++Index)
		{
			if (Index > 0)
			{
				Tooltip += TEXT(", ");
			}
			Tooltip += FString::Printf(TEXT("%d"), Node->CppVisibilityControlLines[Index]);
		}
		CppVisibilityTooltip = FText::FromString(Tooltip);
	}
	const FText WidgetTypeText = FText::FromString(FString::Printf(TEXT("(%s)"),
		Node->WidgetClassName.IsEmpty() ? TEXT("Unknown Type") : *Node->WidgetClassName));
	const FText StatusTextValue = FText::FromString(StatusText);
	const bool bBlueprintWidgetTreeRef = Node->bUsedInBlueprintWidgetTreeReference;
	const EVisibility BPBadgeVisibility = Settings().bShowBPBadge && Node->bUsedInBlueprint && !bBlueprintWidgetTreeRef ? EVisibility::Visible : EVisibility::Collapsed;
	const EVisibility BPRefBadgeVisibility = Settings().bShowBPRefBadge && bBlueprintWidgetTreeRef ? EVisibility::Visible : EVisibility::Collapsed;
	const EVisibility WidgetTypeVisibility = Settings().bShowWidgetType ? EVisibility::Visible : EVisibility::Collapsed;
	const EVisibility NestedTemplateBadgeVisibility = Node->bIsNestedWidgetTemplateChild
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const FText NestedTemplateBadgeTooltip = FText::FromString(FString::Printf(
		TEXT("%s 내부 템플릿 노드입니다.\n부모 UMG에서는 읽기 전용으로 표시되며, 실제 수정은 해당 WidgetBlueprint를 열어서 진행하세요."),
		Node->NestedTemplateSourceName.IsEmpty() ? TEXT("Embedded WidgetBlueprint") : *Node->NestedTemplateSourceName));
	const TArray<FSourceUsageLocation> DeveloperUsageLocations = GetUsageLocationsForNode(Node);
	const EVisibility DeveloperCodeLineVisibility = Settings().bShowDeveloperMode && DeveloperUsageLocations.Num() > 0
		? EVisibility::Visible
		: EVisibility::Collapsed;
	TSharedRef<SWidget> DeveloperCodeLineWidget = MakeUsageLineWidget(
		DeveloperUsageLocations,
		TEXT("L"),
		FLinearColor(0.85f, 0.92f, 1.0f));
	const FWidgetHierarchyNode* LocalizationDisplaySourceNode = GetRowLocalizationSourceNode(*Node);
	const FWidgetHierarchyNode* LocalizationHighlightSourceNode = GetRowLocalizationHighlightSourceNode(*Node);
	FWidgetLocTextInfo LocalizationDisplayLocTextInfo;
	const bool bHasLocalizationDisplayLocTextInfo = LocalizationDisplaySourceNode
		&& TryGetEffectiveLocalizationLocTextInfo(*LocalizationDisplaySourceNode, LocalizationDisplayLocTextInfo);
	const bool bShowLocalizationInfo = Settings().bShowLocalizationInfo && LocalizationDisplaySourceNode != nullptr;
	const bool bShowLocalizationBadges = bShowLocalizationInfo && Settings().bShowLocalizationBadges;
	const ETextLocalizationStatus LocStatus = LocalizationDisplaySourceNode
		? GetEffectiveLocalizationStatusForDisplay(*LocalizationDisplaySourceNode)
		: ETextLocalizationStatus::NotText;
	const bool bLocalizationHasCppTextControl = LocalizationDisplaySourceNode && LocalizationDisplaySourceNode->bHasCppTextControl;
	const bool bLocalizationHasBlueprintTextControl = LocalizationDisplaySourceNode && LocalizationDisplaySourceNode->bHasBlueprintTextControl;
	const bool bLocalizationHasHardcodedTextControl = LocalizationDisplaySourceNode && LocalizationDisplaySourceNode->bHasHardcodedTextControl;
	const bool bLocalizationCodeLocalized = bHasLocalizationDisplayLocTextInfo
		? LocalizationDisplayLocTextInfo.bCultureInvariant
		: (LocalizationDisplaySourceNode && LocalizationDisplaySourceNode->bTextCultureInvariant);
	const EVisibility UnkeyedLiteralBadgeVisibility = bShowLocalizationBadges && LocStatus == ETextLocalizationStatus::UnkeyedLiteral
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility TextEmptyBadgeVisibility = bShowLocalizationBadges && LocStatus == ETextLocalizationStatus::Empty
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility TextLocalizedBadgeVisibility = bShowLocalizationBadges && LocStatus == ETextLocalizationStatus::LocalizedIdentity
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility CppTextBadgeVisibility = bShowLocalizationBadges && bLocalizationHasCppTextControl
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility BlueprintTextBadgeVisibility = bShowLocalizationBadges && bLocalizationHasBlueprintTextControl
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility CodeFlagBadgeVisibility = bShowLocalizationBadges && bLocalizationCodeLocalized
		? EVisibility::Visible
		: EVisibility::Collapsed;
	const EVisibility HardcodedTextBadgeVisibility = bShowLocalizationBadges && bLocalizationHasHardcodedTextControl
		? EVisibility::Visible
		: EVisibility::Collapsed;
	FString TextControlTooltip;
	if (LocalizationDisplaySourceNode)
	{
		for (const FTextControlUsageInfo& TextControl : LocalizationDisplaySourceNode->TextControlUsages)
		{
			if (!TextControlTooltip.IsEmpty())
			{
				TextControlTooltip += TEXT("\n");
			}

			if (TextControl.Source == ETextControlSource::Cpp)
			{
				TextControlTooltip += FString::Printf(
					TEXT("%s %s:%d"),
					*TextControl.MethodName,
					*FPaths::GetCleanFilename(TextControl.FilePath),
					TextControl.LineNumber);
			}
			else
			{
				TextControlTooltip += FString::Printf(
					TEXT("%s %s"),
					*TextControl.MethodName,
					TextControl.Context.IsEmpty() ? TEXT("Blueprint 그래프") : *TextControl.Context);
			}

			if (TextControl.bHardcodedLiteral)
			{
				TextControlTooltip += TEXT(" [하드코딩]");
			}
			else if (TextControl.bDataDrivenArgument)
			{
				TextControlTooltip += TEXT(" [데이터/로컬 헬퍼]");
			}
			else if (TextControl.bInjectedArgument)
			{
				TextControlTooltip += TEXT(" [주입 파라미터]");
			}
		}
	}
	FString TooltipNamespace = LocalizationDisplaySourceNode ? LocalizationDisplaySourceNode->TextNamespace : FString();
	FString TooltipKey = LocalizationDisplaySourceNode ? LocalizationDisplaySourceNode->TextKey : FString();
	FString TooltipValue = LocalizationDisplaySourceNode ? LocalizationDisplaySourceNode->TextSourceValue : FString();
	FString TooltipLocTextField;
	if (bHasLocalizationDisplayLocTextInfo)
	{
		TooltipNamespace = LocalizationDisplayLocTextInfo.Namespace;
		TooltipKey = LocalizationDisplayLocTextInfo.Key;
		TooltipValue = LocalizationDisplayLocTextInfo.Value;
		TooltipLocTextField = GetLocTextPropertyLabel(LocalizationDisplayLocTextInfo.Property);
	}
	FString LocInfoTooltipString = FString::Printf(
		TEXT("Namespace: %s\nKey: %s\nValue: %s\n미리보기: %s"),
		TooltipNamespace.IsEmpty() ? TEXT("<비어있음>") : *TooltipNamespace,
		TooltipKey.IsEmpty() ? TEXT("<비어있음>") : *TooltipKey,
		TooltipValue.IsEmpty() ? TEXT("<비어있음>") : *TooltipValue,
		LocalizationDisplaySourceNode && !LocalizationDisplaySourceNode->TextPreview.IsEmpty()
			? *LocalizationDisplaySourceNode->TextPreview
			: TEXT("<비어있음>"));
	if (LocalizationDisplaySourceNode && LocalizationDisplaySourceNode->bIsNestedWidgetTemplateChild)
	{
		LocInfoTooltipString += FString::Printf(
			TEXT("\n상위 위젯: %s (%s)\n로컬 필드: %s\n내부 텍스트: %s (%s)\n템플릿: %s"),
			*GetNestedTemplateOwnerNameText(*LocalizationDisplaySourceNode),
			*GetNestedTemplateOwnerClassText(*LocalizationDisplaySourceNode),
			TooltipLocTextField.IsEmpty() ? TEXT("<없음>") : *TooltipLocTextField,
			*LocalizationDisplaySourceNode->WidgetName.ToString(),
			LocalizationDisplaySourceNode->WidgetClassName.IsEmpty() ? TEXT("알 수 없음") : *LocalizationDisplaySourceNode->WidgetClassName,
			LocalizationDisplaySourceNode->NestedTemplateSourceName.IsEmpty()
				? TEXT("<알 수 없음>")
				: *LocalizationDisplaySourceNode->NestedTemplateSourceName);
	}
	const FText LocInfoTooltip = FText::FromString(LocInfoTooltipString);
	const FText TextControlTooltipText = TextControlTooltip.IsEmpty()
		? LOCTEXT("NoTextControlTooltip", "C++/Blueprint 텍스트 제어가 감지되지 않았습니다")
		: FText::FromString(TextControlTooltip);

	// Main row content
	TSharedRef<SVerticalBox> RowContent = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f, 2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.Visibility(NameCopyCheckboxVisibility)
				.ToolTipText(LOCTEXT("NameCopyRowTooltip", "이 위젯 이름을 Name Copy 목록에 포함합니다"))
				.IsChecked_Lambda([this, Node]()
				{
					return GetNameCopyCheckState(Node);
				})
				.OnCheckStateChanged_Lambda([this, Node](ECheckBoxState NewState)
				{
					SetNameCopyCheckState(NewState, Node);
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f, 4.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.Visibility(ExportCheckboxVisibility)
				.IsChecked_Lambda([this, Node]()
				{
					return GetExportCheckState(Node);
				})
				.OnCheckStateChanged_Lambda([this, Node](ECheckBoxState NewState)
				{
					SetExportCheckState(NewState, Node);
				})
			]

			// 위젯 아이콘
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(IconBrush)
				.DesiredSizeOverride(FVector2D(16, 16))
			]

			// 상태 표시
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SColorBlock)
				.Color(StatusColor)
				.Size(FVector2D(8, 8))
				.Visibility(bShowStatus ? EVisibility::Visible : EVisibility::Collapsed)
			]

			// 위젯 이름 (Visibility 타이포그래피 적용)
			// Local Visibility에 따라: Visible=1.0, Hidden=취소선+Opacity, Collapsed=Opacity+Italic
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SOverlay)
				// 텍스트
				+ SOverlay::Slot()
				[
					SNew(STextBlock)
					.Text(FText::FromName(Node->WidgetName))
					.HighlightText(this, &SBindWidgetPanel::GetSearchText)
					.ColorAndOpacity(FSlateColor(NameColor))
					.Font(NameFont)
					.ToolTipText(NameTooltipText)
				]
				// 취소선 (Hidden일 때만 표시)
				+ SOverlay::Slot()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.HeightOverride(1.f)
					.Visibility(StrikeThroughVisibility)
					[
						SNew(SColorBlock)
						.Color(StrikeThroughColor)
					]
				]
			]

			// Inherited marker
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f, 0.f, 0.f)
			.VAlign(VAlign_Center)
			[
				MakeReadOnlyInheritedMarker(InheritedMarkerVisibility, InheritedMarkerTooltip)
			]

			// Nested WidgetBlueprint template marker
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(3.f, 0.f, 0.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(NestedTemplateBadgeVisibility)
				.ToolTipText(NestedTemplateBadgeTooltip)
				[
					MakeCompactBadgeContent(
						LOCTEXT("NestedTemplateBadge", "TPL"),
						FSlateColor(FLinearColor(0.55f, 0.75f, 1.0f)))
				]
			]

			// HT/SHT 태그 (HitTestInvisible일 때만 표시, 설정에 따라)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBorder)
				.BorderImage(CompactBadgeBorder)
				.Padding(FMargin(3, 1))
				.Visibility(HitTestBadgeVisibility)
				[
					SNew(STextBlock)
					.Text(HitTestBadgeText)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
					.ColorAndOpacity(FSlateColor(FBindWidgetPanelSettings::Get().HitTestInvisibleColor))
					.ToolTipText(HitTestBadgeTooltip)
				]
			]

			// 가시성 제어 배지 (VISIBILITY 모드 활성화 시만 표시)
			// 🎬 Animation, 💻 C++, 📋 Blueprint
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				.Visibility(VisibilityInfoVisibility)
				// 🎬 Animation 배지
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AnimBadge", "🎬"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(AnimVisibilityBadgeColor)
					.Visibility(AnimVisibilityBadgeVisibility)
					.ToolTipText(AnimVisibilityTooltip)
				]
				// 💻 C++ 배지
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 2, 0)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("CppBadge", "💻"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(CppVisibilityBadgeColor)
					.Visibility(CppVisibilityBadgeVisibility)
					.ToolTipText(CppVisibilityTooltip)
				]
				// 📋 Blueprint 배지
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("BpVisBadge", "📋"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.ColorAndOpacity(BlueprintVisibilityBadgeColor)
					.Visibility(BlueprintVisibilityBadgeVisibility)
					.ToolTipText(LOCTEXT("BpVisBadgeTip", "Blueprint visibility control (SetVisibility, SetRenderOpacity, etc.)"))
				]
			]

			// 위젯 타입
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(WidgetTypeText)
				.Visibility(WidgetTypeVisibility)
				.ColorAndOpacity(FSlateColor(TypeColor))
				.Font(TypeFont)
			]

			// 상태 텍스트
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(StatusTextValue)
				.ColorAndOpacity(FSlateColor(StatusTextColor))
				.Font(StatusFont)
				.Visibility(bShowStatus ? EVisibility::Visible : EVisibility::Collapsed)
			]

			// BP 사용 뱃지 (블루프린트에서 사용 시 표시)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(0))
				.Visibility(BPBadgeVisibility)
				.ToolTipText(LOCTEXT("BPBadgeTip", "This widget is referenced in Blueprint graphs. Click to open the first Blueprint usage."))
				.OnClicked_Lambda([this, Node]()
				{
					OpenFirstBlueprintUsageForNode(Node);
					return FReply::Handled();
				})
				[
					MakeCompactBadgeContent(
						LOCTEXT("BPBadge", "BP"),
						FSlateColor(FLinearColor(0.2f, 0.6f, 1.0f)))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(0))
				.Visibility(BPRefBadgeVisibility)
				.ToolTipText(LOCTEXT("BPRefBadgeTip", "Blueprint graph references this UMG widget-tree name, but it is not a BindWidget property. Click to open the first Blueprint usage."))
				.OnClicked_Lambda([this, Node]()
				{
					OpenFirstBlueprintUsageForNode(Node);
					return FReply::Handled();
				})
				[
					MakeCompactBadgeContent(
						LOCTEXT("BPRefBadge", "BP REF"),
						FSlateColor(FLinearColor(0.25f, 0.75f, 1.0f)))
				]
			]

			// Localization audit badges
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(UnkeyedLiteralBadgeVisibility)
				.ToolTipText(LOCTEXT("UnkeyedLiteralBadgeTip", "This standard FText contains literal text without a namespace/key or String Table identity."))
				[
					MakeCompactBadgeContent(
						LOCTEXT("UnkeyedLiteralBadge", "UNKEYED"),
						FSlateColor(FLinearColor(1.0f, 0.35f, 0.35f)))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(TextEmptyBadgeVisibility)
				.ToolTipText(LocInfoTooltip)
				[
					MakeCompactBadgeContent(
						LOCTEXT("TextEmptyBadge", "TXT EMPTY"),
						FSlateColor(FLinearColor(1.0f, 0.55f, 0.25f)))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(TextLocalizedBadgeVisibility)
				.ToolTipText(LocInfoTooltip)
				[
					MakeCompactBadgeContent(
						LOCTEXT("TextLocalizedBadge", "LOC"),
						FSlateColor(FLinearColor(0.3f, 0.85f, 0.45f)))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(CppTextBadgeVisibility)
				.ToolTipText(TextControlTooltipText)
				[
					MakeCompactBadgeContent(
						LOCTEXT("CppTextBadge", "TXT CPP"),
						FSlateColor(FLinearColor(0.35f, 0.75f, 1.0f)))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(BlueprintTextBadgeVisibility)
				.ToolTipText(TextControlTooltipText)
				[
					MakeCompactBadgeContent(
						LOCTEXT("BlueprintTextBadge", "TXT BP"),
						FSlateColor(FLinearColor(0.25f, 0.6f, 1.0f)))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(CodeFlagBadgeVisibility)
				.ToolTipText(LOCTEXT("CultureInvariantBadgeTip", "This FText is culture invariant and will not be gathered for localization"))
				[
					MakeCompactBadgeContent(
						LOCTEXT("CultureInvariantBadge", "INVARIANT"),
						FSlateColor(FLinearColor(0.8f, 0.65f, 0.25f)))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(HardcodedTextBadgeVisibility)
				.ToolTipText(TextControlTooltipText)
				[
					MakeCompactBadgeContent(
						LOCTEXT("HardcodedTextBadge", "HARD"),
						FSlateColor(FLinearColor(1.0f, 0.25f, 0.25f)))
				]
			]

			// Parent C++ 사용 배지
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SComboButton)
				.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(0.f))
				.HasDownArrow(false)
				.Visibility(ParentCppBadgeVisibility)
				.ToolTipText(ParentCppTooltipText)
				.OnGetMenuContent_Lambda([this, ParentCodeUsageLocations]()
				{
					TSharedPtr<SWidget> MenuContent = BuildSourceUsageMenuWidget(ParentCodeUsageLocations);
					return MenuContent.IsValid() ? MenuContent.ToSharedRef() : SNullWidget::NullWidget;
				})
				.ButtonContent()
				[
					MakeCompactBadgeContent(
						LOCTEXT("ParentCppBadge", "P.CPP"),
						FSlateColor(FLinearColor(0.4f, 0.8f, 1.0f)))
				]
			]

			// 우측 정렬 스페이서
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNullWidget::NullWidget
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f, 0.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(DeveloperCodeLineVisibility)
				[
					DeveloperCodeLineWidget
				]
			]

			// 디자이너 가시성 토글
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(6.f, 0.f, 4.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ContentPadding(FMargin(3.f, 1.f))
				.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
				.ForegroundColor(FCoreStyle::Get().GetSlateColor("Foreground"))
				.Visibility(ShouldShowDesignerVisibilityControl(Node) ? EVisibility::Visible : EVisibility::Collapsed)
				.IsEnabled(CanToggleDesignerVisibility(Node))
				.ToolTipText_Lambda([this, Node]()
				{
					return GetDesignerVisibilityToggleTooltip(Node);
				})
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.OnClicked_Lambda([this, Node]()
				{
					return ToggleDesignerVisibility(Node);
				})
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("FontAwesome.10"))
					.Text_Lambda([this, Node]()
					{
						return IsDesignerVisibleForNode(Node) ? FEditorFontGlyphs::Eye : FEditorFontGlyphs::Eye_Slash;
					})
				]
			]
		];

	// Add slot information if this is a container
	if (Node->bIsContainer && !Node->SlotSimpleName.IsEmpty())
	{
		RowContent->AddSlot()
		          .AutoHeight()
		          .Padding(20.f, 2.f, 0.f, 4.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("📦")))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("Uses: ")))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.4f, 0.7f, 1.0f)))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Node->SlotSimpleName))
				.HighlightText(this, &SBindWidgetPanel::GetSearchText)
				.ToolTipText(FText::FromString(Node->SlotFullClassName))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.6f, 0.9f, 1.0f)))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
			]
		];
	}

	// Add Entry Widget Class information if this is a ListView/TileView/GridView
	if (Node->bIsEntryWidgetClass && !Node->EntryWidgetClassName.IsEmpty())
	{
		RowContent->AddSlot()
		          .AutoHeight()
		          .Padding(20.f, 2.f, 0.f, 4.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("📦")))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("Entry: ")))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.4f, 0.7f, 1.0f)))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(2, 0))
				.ToolTipText(FText::FromString(FString::Printf(
					TEXT("Double-click to search in Content Browser\nEntry Widget Class: %s"),
					*Node->EntryWidgetClassName)))
				.OnClicked_Lambda([this, EntryWidgetClassName = Node->EntryWidgetClassName]()
				{
					SearchSlotInContentBrowser(EntryWidgetClassName, EntryWidgetClassName);
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
						.Text(FText::FromString(Node->EntryWidgetClassName))
						.HighlightText(this, &SBindWidgetPanel::GetSearchText)
						.ColorAndOpacity(FSlateColor(FLinearColor(0.6f, 0.9f, 1.0f)))

					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
				]
			]
		];
	}

	// Add animation visibility control info (only when Visibility mode is ON)
	if (Settings().bShowVisibilityInfo && Node->AnimVisibilityData.HasAnyVisibilityControl())
	{
		for (const FAnimVisibilityInfo& AnimInfo : Node->AnimVisibilityData.AffectingAnimations)
		{
			RowContent->AddSlot()
			          .AutoHeight()
			          .Padding(20.f, 2.f, 0.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("🎬")))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("Anim: ")))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.7f, 0.5f, 1.0f)))
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(FMargin(2, 0))
					.ToolTipText(FText::FromString(FString::Printf(
						TEXT("Click to open animation in editor\nAnimation: %s\nControls: %s"),
						*AnimInfo.AnimationName, *AnimInfo.GetTypeString())))
					.OnClicked_Lambda([this, AnimInfo]()
					{
						OpenAnimationInEditor(AnimInfo.Animation.Get());
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(FText::FromString(FString::Printf(TEXT("%s (%s)"),
							*AnimInfo.AnimationName, *AnimInfo.GetTypeString())))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.8f, 0.6f, 1.0f)))
						.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
					]
				]
			];
		}
	}

	// Add missing explanation if applicable
	if (BindStatus == EWidgetBindStatus::Missing || BindStatus == EWidgetBindStatus::ClassMismatch)
	{
		FText MissingExplanation;
		if (Node->bMissingInUMG)
		{
			// Name Lookup Missing: C++ 코드에서 사용하지만 UMG에 없음
			MissingExplanation = LOCTEXT("MissingNameLookup",
			                             "⚠️ Used in C++ code but NOT found in UMG!");
		}
		else if (BindStatus == EWidgetBindStatus::ClassMismatch)
		{
			const FString ExpectedClassName = Node->ExpectedBindClassName.IsEmpty()
				? TEXT("Unknown")
				: Node->ExpectedBindClassName;
			const FString ActualClassName = Node->WidgetClassName.IsEmpty()
				? TEXT("Unknown")
				: Node->WidgetClassName;
			MissingExplanation = FText::FromString(FString::Printf(
				TEXT("⚠️ BindWidget type mismatch: expected %s, found %s"),
				*ExpectedClassName,
				*ActualClassName));
		}
		else
		{
			// BindWidget Missing: BindWidget으로 선언했지만 UMG에 없음
			MissingExplanation = LOCTEXT("MissingBindWidget", "⚠️ Required BindWidget not found in UMG!");
		}

		RowContent->AddSlot()
		          .AutoHeight()
		          .Padding(20.f, 2.f, 0.f, 4.f)
		[
			SNew(STextBlock)
			                .Text(MissingExplanation)
			                .ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.4f, 0.4f))) // 밝은 빨강
			                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
		];
	}

	// Visibility 모드일 때 배경색 결정
	TSharedPtr<SWidget> FinalRowWidget;
	const FLinearColor LocalizationHighlightColor = Settings().bShowLocalizationInfo && LocalizationHighlightSourceNode
		? GetLocalizationHighlightColor(*LocalizationHighlightSourceNode)
		: FLinearColor::Transparent;
	if (LocalizationHighlightColor.A > 0.f)
	{
		FLinearColor AccentColor = GetLocalizationAccentColor(*LocalizationHighlightSourceNode);
		FinalRowWidget = SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor(LocalizationHighlightColor)
			.Padding(0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.WidthOverride(3.f)
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
						.BorderBackgroundColor(AccentColor)
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					RowContent
				]
			];
	}
	else if (Settings().bShowVisibilityInfo && (Node->bHiddenByParent || Node->bHitTestBlockedByParent))
	{
		FLinearColor BgColor = Node->bHiddenByParent
			? Settings().ParentHiddenBgColor
			: Settings().ParentHitBlockedBgColor;

		FinalRowWidget = SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor(BgColor)
			.Padding(0)
			[
				RowContent
			];
	}
	else
	{
		FinalRowWidget = RowContent;
	}

	const FLinearColor RowSeparatorColor(1.f, 1.f, 1.f, 0.06f);
	TSharedRef<SWidget> FinalRowWithSeparator =
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			FinalRowWidget.ToSharedRef()
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(SBox)
			.HeightOverride(1.f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor(RowSeparatorColor)
				.Padding(0.f)
			]
		];

	return SNew(STableRow<TSharedPtr<FWidgetHierarchyNode>>, OwnerTable)
		[
			SNew(SInvalidationPanel)
			[
				FinalRowWithSeparator
			]
		];
}

void SBindWidgetPanel::GetChildrenForNode(
	TSharedPtr<FWidgetHierarchyNode> Node,
	TArray<TSharedPtr<FWidgetHierarchyNode>>& OutChildren)
{
	OutChildren.Reset();
	if (!Node.IsValid())
	{
		return;
	}

	for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
	{
		if (Child.IsValid() && Child->bIsVisibleByFilters)
		{
			OutChildren.Add(Child);
		}
	}
}

void SBindWidgetPanel::OnSelectionChanged(
	TSharedPtr<FWidgetHierarchyNode> SelectedItem,
	ESelectInfo::Type SelectInfo)
{
	if (!SelectedItem.IsValid())
	{
		UpdateLocalizationPanel(nullptr);
		return;
	}

	UpdateLocalizationPanel(SelectedItem);

	if (UsagePanelWidgetName.IsValid())
	{
		const TSharedPtr<FWidgetHierarchyNode> DisplayItem = ResolveSourceNode(SelectedItem);
		FString WidgetName = DisplayItem.IsValid() ? DisplayItem->WidgetName.ToString() : SelectedItem->WidgetName.ToString();
		EWidgetBindStatus Status = DisplayItem.IsValid() ? DisplayItem->GetBindStatus() : SelectedItem->GetBindStatus();

		FString StatusText;
		FLinearColor StatusColor = FLinearColor::White;

		if (DisplayItem.IsValid() && DisplayItem->bIsAnimation)
		{
			const bool bExistsInWidget = DisplayItem->Animation.IsValid();
			const bool bHasBindProperty = DisplayItem->bIsBindWidget || DisplayItem->bIsBindWidgetOptional;
			const bool bHasRequiredBind = DisplayItem->bIsBindWidget && !DisplayItem->bIsBindWidgetOptional;
			const bool bHasOptionalBind = DisplayItem->bIsBindWidgetOptional;
			const bool bMissingBoundAnimation = bHasRequiredBind && !bExistsInWidget;
			const bool bOptionalWithoutAsset = bHasOptionalBind && !bExistsInWidget;
			const bool bAnimUsed = DisplayItem->bUsedInCppAnimation || DisplayItem->bUsedInBlueprint;

			if (bMissingBoundAnimation)
			{
				StatusText = TEXT("[MISSING]");
				StatusColor = FLinearColor(1.0f, 0.35f, 0.35f);
			}
			else if (bOptionalWithoutAsset)
			{
				StatusText = TEXT("[OPTIONAL]");
				StatusColor = FLinearColor(1.0f, 0.85f, 0.2f);
			}
			else if (bAnimUsed)
			{
				StatusText = TEXT("[USED]");
				StatusColor = FLinearColor(0.3f, 0.85f, 0.45f);
			}
			else
			{
				StatusText = TEXT("[UNUSED]");
				StatusColor = FLinearColor(0.75f, 0.75f, 0.78f);
			}
		}
		// BindWidget 모드가 활성화된 경우에만 상태 색상/텍스트 표시
		else if (Settings().bBindWidgetModeEnabled)
		{
			switch (Status)
			{
			case EWidgetBindStatus::Bound:
				StatusText = TEXT("[Bound]");
				StatusColor = Settings().BoundColor;
				break;
			case EWidgetBindStatus::Missing:
				StatusText = TEXT("[MISSING]");
				StatusColor = Settings().MissingColor;
				break;
			case EWidgetBindStatus::ClassMismatch:
				StatusText = TEXT("[TYPE MISMATCH]");
				StatusColor = Settings().MissingColor;
				break;
			case EWidgetBindStatus::Optional:
				StatusText = TEXT("[Optional]");
				StatusColor = Settings().OptionalColor;
				break;
			case EWidgetBindStatus::NameLookup:
				StatusText = TEXT("[Name Lookup]");
				StatusColor = Settings().NameLookupColor;
				break;
			default:
				StatusText = TEXT("");
				break;
			}
		}

		// BP 사용 표시 추가
		const TSharedPtr<FWidgetHierarchyNode> TagItem = DisplayItem.IsValid() ? DisplayItem : SelectedItem;
		FString BPTag = TagItem->bUsedInBlueprintWidgetTreeReference
			? TEXT(" [BP REF]")
			: (TagItem->bUsedInBlueprint ? TEXT(" [BP]") : TEXT(""));
		FString InheritedTag = TagItem->bIsInherited ? TEXT(" [Inherited]") : TEXT("");
		FString ParentCppTag = TagItem->bHasParentNameLookupUsage ? TEXT(" [Parent C++]") : TEXT("");
		FString DisplayText = StatusText.IsEmpty()
			? FString::Printf(TEXT("%s%s%s%s"), *WidgetName, *BPTag, *InheritedTag, *ParentCppTag)
			: FString::Printf(TEXT("%s %s%s%s%s"), *WidgetName, *StatusText, *BPTag, *InheritedTag, *ParentCppTag);
		UsagePanelWidgetName->SetText(FText::FromString(DisplayText));
		UsagePanelWidgetName->SetColorAndOpacity(FSlateColor(StatusColor));
	}

	const TArray<FSourceUsageLocation> UsageLocations = GetUsageLocationsForNode(SelectedItem);
	const TArray<FString> BlueprintUsageContexts = GetBlueprintUsageContextsForNode(SelectedItem);
	TSet<FString> UsageFiles;
	for (const FSourceUsageLocation& Location : UsageLocations)
	{
		if (!Location.FilePath.IsEmpty())
		{
			UsageFiles.Add(FPaths::GetCleanFilename(Location.FilePath));
		}
	}

	if (UsagePanelFilePath.IsValid())
	{
		if (UsageFiles.Num() > 0 && BlueprintUsageContexts.Num() > 0)
		{
			UsagePanelFilePath->SetText(FText::FromString(FString::Printf(
				TEXT("C++ %d / BP %d"),
				UsageLocations.Num(),
				BlueprintUsageContexts.Num())));
		}
		else if (UsageFiles.Num() == 1)
		{
			UsagePanelFilePath->SetText(FText::FromString(UsageFiles.Array()[0]));
		}
		else if (UsageFiles.Num() > 1)
		{
			UsagePanelFilePath->SetText(FText::FromString(FString::Printf(TEXT("%d files"), UsageFiles.Num())));
		}
		else if (BlueprintUsageContexts.Num() > 0)
		{
			UsagePanelFilePath->SetText(FText::FromString(FString::Printf(TEXT("BP %d refs"), BlueprintUsageContexts.Num())));
		}
		else
		{
			UsagePanelFilePath->SetText(FText::GetEmpty());
		}
	}

	if (UsagePanelLinesBox.IsValid())
	{
		UsagePanelLinesBox->ClearChildren();

		if (UsageLocations.Num() == 0 && BlueprintUsageContexts.Num() == 0)
		{
			UsagePanelLinesBox->AddSlot()
				.AutoHeight()
				.Padding(4.f, 2.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("UsagePanelNoLines", "No usage lines found"))
				.ColorAndOpacity(FSlateColor(FLinearColor::Gray))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
			];
		}
		else
		{
			auto AddUsageSectionHeader = [this](const FText& HeaderText, const FLinearColor& HeaderColor)
			{
				UsagePanelLinesBox->AddSlot()
					.AutoHeight()
					.Padding(4.f, 4.f, 4.f, 2.f)
				[
					SNew(STextBlock)
					.Text(HeaderText)
					.ColorAndOpacity(FSlateColor(HeaderColor))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				];
			};

			const TArray<FSourceUsageLocation> ParentCodeLocations = CppData().ParentNameLookupUsageLocationsMap.FindRef(SelectedItem->WidgetName.ToString());
			if (UsageLocations.Num() > 0)
			{
				AddUsageSectionHeader(LOCTEXT("CppUsageSection", "C++ Usage"), FLinearColor(0.5f, 0.7f, 1.0f));
				for (const FSourceUsageLocation& Location : UsageLocations)
				{
					const bool bIsParentLocation = ParentCodeLocations.Contains(Location);
					const bool bShowFileName = UsageFiles.Num() > 1;
					const FString BaseLineText = bShowFileName
						? FString::Printf(TEXT("%s:%d"), *FPaths::GetCleanFilename(Location.FilePath), Location.LineNumber)
						: FString::Printf(TEXT("Line %d"), Location.LineNumber);
					const FString LineText = bIsParentLocation
						? FString::Printf(TEXT("[Parent] %s"), *BaseLineText)
						: FString::Printf(TEXT("[Local] %s"), *BaseLineText);
					const FLinearColor UsageColor = bIsParentLocation
						? FLinearColor(0.35f, 0.9f, 1.0f)
						: FLinearColor(0.5f, 0.7f, 1.0f);
					UsagePanelLinesBox->AddSlot()
						.AutoHeight()
						.Padding(4.f, 1.f, 4.f, 1.f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(FMargin(2, 0))
						.ToolTipText(FText::FromString(FString::Printf(TEXT("클릭하면 해당 위치로 이동 (%s:%d)"),
							*FPaths::GetCleanFilename(Location.FilePath), Location.LineNumber)))
						.OnClicked_Lambda([this, Location]()
						{
							OpenSourceLocation(Location);
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(FText::FromString(LineText))
							.ColorAndOpacity(FSlateColor(UsageColor))
							.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						]
					];
				}
			}

			if (BlueprintUsageContexts.Num() > 0)
			{
				AddUsageSectionHeader(LOCTEXT("BlueprintUsageSection", "Blueprint Usage"), FLinearColor(0.2f, 0.6f, 1.0f));
				const TSharedPtr<FWidgetHierarchyNode> BlueprintUsageSourceNode = ResolveSourceNode(SelectedItem);
				const FString BlueprintUsagePrefix = BlueprintUsageSourceNode.IsValid() && BlueprintUsageSourceNode->bUsedInBlueprintWidgetTreeReference
					? TEXT("[BP REF]")
					: TEXT("[BP]");
				for (const FString& Context : BlueprintUsageContexts)
				{
					UsagePanelLinesBox->AddSlot()
						.AutoHeight()
						.Padding(4.f, 1.f, 4.f, 1.f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(FMargin(2, 0))
						.ToolTipText(FText::FromString(FString::Printf(
							TEXT("클릭하면 블루프린트 그래프에서 해당 참조를 찾습니다 (%s)"),
							*Context)))
						.OnClicked_Lambda([this, Context]()
						{
							OpenBlueprintUsageContext(Context);
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(FText::FromString(FString::Printf(TEXT("%s %s"), *BlueprintUsagePrefix, *Context)))
							.ColorAndOpacity(FSlateColor(FLinearColor(0.2f, 0.6f, 1.0f)))
							.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						]
					];
				}
			}
		}
	}

	// Only sync to editor if selection was made by user (not programmatic)
	if (SelectInfo == ESelectInfo::Direct)
	{
		return; // Programmatic selection, don't sync to editor
	}

	MarkUserInteraction();

	// Missing 노드 클릭 시 상세 정보 로그 출력
		if (SelectedItem->bMissingInUMG)
		{
			FString WidgetName = SelectedItem->WidgetName.ToString();
			const TArray<FSourceUsageLocation> MissingLocations = CppData().WidgetUsageLocationsMap.FindRef(WidgetName);
			if (MissingLocations.Num() > 0)
			{
				UE_LOG(LogTemp, Error, TEXT(""));
				UE_LOG(LogTemp, Error, TEXT("========================================"));
				UE_LOG(LogTemp, Error, TEXT("⚠️ Missing Widget: '%s'"), *WidgetName);
				UE_LOG(LogTemp, Error, TEXT("This widget is used in C++ code but NOT found in UMG!"));
				UE_LOG(LogTemp, Error, TEXT(""));
				for (const FSourceUsageLocation& Location : MissingLocations)
				{
					UE_LOG(LogTemp, Error, TEXT("📍 %s:%d"),
						*Location.FilePath,
						Location.LineNumber);
				}
				UE_LOG(LogTemp, Error, TEXT(""));
				UE_LOG(LogTemp, Error, TEXT("💡 Tip: Use the usage panel entry to jump directly"));
				UE_LOG(LogTemp, Error, TEXT("========================================"));
				UE_LOG(LogTemp, Error, TEXT(""));
			}
		return; // Missing 노드는 에디터 동기화 안함
	}

	if (!WeakEditor.Pin().IsValid()) return;

	SyncNodeSelectionToEditor(SelectedItem);
}

void SBindWidgetPanel::OnEditorSelectionChanged()
{
	if (!bSyncSelectionFromEditor)
	{
		return;
	}

	if (!TreeView.IsValid())
	{
		return;
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	if (!Editor.IsValid())
	{
		return;
	}

	const TSet<FWidgetReference>& SelectedWidgets = Editor->GetSelectedWidgets();
	if (SelectedWidgets.Num() == 0)
	{
		TreeView->ClearSelection();
		LastSyncedSelectedKey.Reset();
		UpdateLocalizationPanel(nullptr);
		return;
	}

	const FWidgetReference* FirstRef = nullptr;
	for (const FWidgetReference& Ref : SelectedWidgets)
	{
		FirstRef = &Ref;
		break;
	}

	if (!FirstRef)
	{
		return;
	}

	UWidget* TemplateWidget = FirstRef->GetTemplate();
	if (!TemplateWidget)
	{
		return;
	}

	const FString NodeKey = FString::Printf(TEXT("W:%s"), *TemplateWidget->GetName());
	if (NodeKey == LastSyncedSelectedKey)
	{
		return;
	}

	TSharedPtr<FWidgetHierarchyNode> Node = FindNodeByKey(NodeKey);
	if (!Node.IsValid() || !Node->bIsVisibleByFilters)
	{
		return;
	}

	LastSyncedSelectedKey = NodeKey;
	ExpandParentsForNode(Node);
	TreeView->SetSelection(Node, ESelectInfo::Direct);
	TreeView->RequestScrollIntoView(Node);
}

void SBindWidgetPanel::OnExpansionChanged(
	TSharedPtr<FWidgetHierarchyNode> Node,
	bool bExpanded)
{
}

TArray<TSharedPtr<FWidgetHierarchyNode>> SBindWidgetPanel::GetAllBindWidgetNodes() const
{
	TArray<TSharedPtr<FWidgetHierarchyNode>> BindWidgets;

	// Helper lambda for recursive depth-first traversal
	TFunction<void(const TSharedPtr<FWidgetHierarchyNode>&)> CollectRecursive;
	CollectRecursive = [&](const TSharedPtr<FWidgetHierarchyNode>& Node)
	{
		if (!Node.IsValid())
		{
			return;
		}

		// Check if this is a BindWidget (bound or missing) OR Name Lookup AND visible in current filter
		if ((Node->bIsBindWidget || Node->bIsBindWidgetOptional || Node->bUsedInCpp) && ShouldShowNode(Node))
		{
			BindWidgets.Add(Node);
		}

		// Recursively process children in order
		for (const auto& Child : Node->Children)
		{
			CollectRecursive(Child);
		}
	};

	// Start from root nodes in order
	for (const auto& Root : RootNodes)
	{
		CollectRecursive(Root);
	}

	return BindWidgets;
}

void SBindWidgetPanel::NavigateToNextBindWidget()
{
	MarkUserInteraction();

	TArray<TSharedPtr<FWidgetHierarchyNode>> BindWidgets = GetAllBindWidgetNodes();

	if (BindWidgets.Num() == 0)
	{
		return; // No BindWidgets
	}

	// 현재 선택된 노드 찾기
	TArray<TSharedPtr<FWidgetHierarchyNode>> SelectedItems;
	if (TreeView.IsValid())
	{
		SelectedItems = TreeView->GetSelectedItems();
	}

	// 현재 선택된 노드의 인덱스 찾기
	int32 CurrentIndex = INDEX_NONE;
	if (SelectedItems.Num() > 0)
	{
		FString SelectedKey = GetNodePersistentKey(SelectedItems[0]);
		for (int32 i = 0; i < BindWidgets.Num(); ++i)
		{
			if (GetNodePersistentKey(BindWidgets[i]) == SelectedKey)
			{
				CurrentIndex = i;
				break;
			}
		}
	}

	// Move to next BindWidget (현재 선택이 없거나 BindWidget이 아니면 첫 번째로)
	CurrentBindWidgetIndex = (CurrentIndex + 1) % BindWidgets.Num();

	if (BindWidgets.IsValidIndex(CurrentBindWidgetIndex))
	{
		TSharedPtr<FWidgetHierarchyNode> TargetNode = BindWidgets[CurrentBindWidgetIndex];

		// Expand parent nodes to make it visible
		TSharedPtr<FWidgetHierarchyNode> Parent = TargetNode->Parent.Pin();
		while (Parent.IsValid())
		{
			if (TreeView.IsValid())
			{
				TreeView->SetItemExpansion(Parent, true);
			}
			Parent = Parent->Parent.Pin();
		}

		// Select the node
		if (TreeView.IsValid())
		{
			TreeView->SetSelection(TargetNode, ESelectInfo::Direct);
			TreeView->RequestScrollIntoView(TargetNode);

			// Restore keyboard focus to TreeView to enable continued navigation
			FSlateApplication::Get().SetKeyboardFocus(TreeView.ToSharedRef(), EFocusCause::SetDirectly);
		}

		// Sync to editor
		SyncNodeSelectionToEditor(TargetNode);
	}
}

TSharedPtr<SWidget> SBindWidgetPanel::OnTreeContextMenuOpening()
{
	const TSharedPtr<FWidgetHierarchyNode> SelectedNode = GetSingleSelectedNode();
	if (!SelectedNode.IsValid())
	{
		return TSharedPtr<SWidget>();
	}

	const bool bCanCopyName = CanCopySelectedItemName();
	const bool bCanOpenAnimation = CanOpenSelectedAnimation();
	const bool bCanUseNameCopy = Settings().bShowLocalizationInfo && CanUseNameCopyNode(SelectedNode);
	const bool bHasNameCopySelection = Settings().bShowLocalizationInfo && NameCopySelectedWidgetNames.Num() > 0;
	const TArray<FSourceUsageLocation> UsageLocations = GetUsageLocationsForNode(SelectedNode);
	const TArray<FString> BlueprintUsageContexts = GetBlueprintUsageContextsForNode(SelectedNode);
	if (!bCanCopyName && !bCanOpenAnimation && !bCanUseNameCopy && !bHasNameCopySelection && UsageLocations.Num() == 0 && BlueprintUsageContexts.Num() == 0)
	{
		return TSharedPtr<SWidget>();
	}

	FMenuBuilder MenuBuilder(true, nullptr);
	if (bCanUseNameCopy || bHasNameCopySelection)
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("NameCopyContextSection", "Name Copy"));
		{
			if (bCanUseNameCopy)
			{
				MenuBuilder.AddMenuEntry(
					LOCTEXT("CopyThisWidgetName", "Copy This Widget Name"),
					FText::Format(
						LOCTEXT("CopyThisWidgetNameTooltip", "Copy '{0}' to the clipboard"),
						FText::FromString(GetNameCopyWidgetName(SelectedNode))),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
					FUIAction(FExecuteAction::CreateLambda([this, SelectedNode]()
					{
						CopyNodeNameToClipboard(SelectedNode);
					})));

				if (Settings().bNameCopyMode)
				{
					const FString SelectedWidgetName = GetNameCopyWidgetName(SelectedNode);
					const bool bAlreadySelectedForNameCopy = NameCopySelectedWidgetNames.Contains(SelectedWidgetName);
					MenuBuilder.AddMenuEntry(
						bAlreadySelectedForNameCopy
							? LOCTEXT("RemoveFromNameCopy", "Remove From Name Copy")
							: LOCTEXT("AddToNameCopy", "Add To Name Copy"),
						LOCTEXT("ToggleNameCopySelectionTooltip", "Toggle this widget in the Name Copy checklist"),
						FSlateIcon(),
						FUIAction(FExecuteAction::CreateLambda([this, SelectedNode, bAlreadySelectedForNameCopy]()
						{
							SetNameCopyCheckState(
								bAlreadySelectedForNameCopy ? ECheckBoxState::Unchecked : ECheckBoxState::Checked,
								SelectedNode);
						})));
				}
			}

			if (bHasNameCopySelection)
			{
				MenuBuilder.AddMenuEntry(
					FText::Format(LOCTEXT("CopyCheckedWidgetNames", "Copy Checked Widget Names ({0})"), FText::AsNumber(NameCopySelectedWidgetNames.Num())),
					LOCTEXT("CopyCheckedWidgetNamesTooltip", "Copy all checked widget names, one name per line"),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
					FUIAction(FExecuteAction::CreateSP(this, &SBindWidgetPanel::CopyNameCopySelectionToClipboard)));

				MenuBuilder.AddMenuEntry(
					LOCTEXT("ClearCheckedWidgetNames", "Clear Checked Widget Names"),
					LOCTEXT("ClearCheckedWidgetNamesTooltip", "Clear the Name Copy checklist"),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
					FUIAction(FExecuteAction::CreateSP(this, &SBindWidgetPanel::ClearNameCopySelection)));
			}
		}
		MenuBuilder.EndSection();
	}

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("CopyWidgetSection", "Widget"));
	{
		if (bCanCopyName)
		{
			const FText CopyLabel = SelectedNode->bIsAnimation
				? LOCTEXT("CopyAnimationName", "Copy Animation Name")
				: LOCTEXT("CopyWidgetName", "Copy Widget Name");
			MenuBuilder.AddMenuEntry(
				CopyLabel,
				FText::Format(
					LOCTEXT("CopyItemNameTooltip", "Copy '{0}' to the clipboard"),
					FText::FromName(SelectedNode->WidgetName)),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
				FUIAction(
					FExecuteAction::CreateSP(this, &SBindWidgetPanel::CopySelectedItemName),
					FCanExecuteAction::CreateSP(this, &SBindWidgetPanel::CanCopySelectedItemName)));
		}

		if (bCanOpenAnimation)
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("OpenAnimationInEditor", "Open Animation"),
				LOCTEXT("OpenAnimationInEditorTooltip", "Open the selected animation in the widget animation editor"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
				FUIAction(
					FExecuteAction::CreateSP(this, &SBindWidgetPanel::OpenSelectedAnimation),
					FCanExecuteAction::CreateSP(this, &SBindWidgetPanel::CanOpenSelectedAnimation)));
		}

		if (UsageLocations.Num() == 1)
		{
			const FSourceUsageLocation& Location = UsageLocations[0];
			MenuBuilder.AddMenuEntry(
				FText::Format(
					LOCTEXT("OpenSingleUsage", "Open C++ Usage ({0}:{1})"),
					FText::FromString(FPaths::GetCleanFilename(Location.FilePath)),
					FText::AsNumber(Location.LineNumber)),
				GetSourceUsageTooltipText(Location),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search"),
				FUIAction(FExecuteAction::CreateLambda([this, Location]()
				{
					OpenSourceLocation(Location);
				})));
		}
		else if (UsageLocations.Num() > 1)
		{
			MenuBuilder.AddSubMenu(
				LOCTEXT("OpenUsageSubMenu", "Open C++ Usage"),
				LOCTEXT("OpenUsageSubMenuTooltip", "Open one of the recorded C++ usage locations"),
				FNewMenuDelegate::CreateLambda([this, UsageLocations](FMenuBuilder& SubMenuBuilder)
				{
					for (const FSourceUsageLocation& Location : UsageLocations)
					{
						SubMenuBuilder.AddMenuEntry(
							FText::Format(
								LOCTEXT("OpenUsageLocationEntry", "{0}:{1}"),
								FText::FromString(FPaths::GetCleanFilename(Location.FilePath)),
								FText::AsNumber(Location.LineNumber)),
							GetSourceUsageTooltipText(Location),
							FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([this, Location]()
							{
								OpenSourceLocation(Location);
							})));
					}
				}));
		}

		if (BlueprintUsageContexts.Num() == 1)
		{
			const FString Context = BlueprintUsageContexts[0];
			MenuBuilder.AddMenuEntry(
				SelectedNode->bUsedInBlueprintWidgetTreeReference
					? LOCTEXT("OpenSingleBlueprintRefUsage", "Open BP REF Usage")
					: LOCTEXT("OpenSingleBlueprintUsage", "Open Blueprint Usage"),
				FText::FromString(FString::Printf(TEXT("Open Blueprint graph node: %s"), *Context)),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search"),
				FUIAction(FExecuteAction::CreateLambda([this, Context]()
				{
					OpenBlueprintUsageContext(Context);
				})));
		}
		else if (BlueprintUsageContexts.Num() > 1)
		{
			MenuBuilder.AddSubMenu(
				SelectedNode->bUsedInBlueprintWidgetTreeReference
					? LOCTEXT("OpenBlueprintRefUsageSubMenu", "Open BP REF Usage")
					: LOCTEXT("OpenBlueprintUsageSubMenu", "Open Blueprint Usage"),
				LOCTEXT("OpenBlueprintUsageSubMenuTooltip", "Open one of the recorded Blueprint usage locations"),
				FNewMenuDelegate::CreateLambda([this, BlueprintUsageContexts](FMenuBuilder& SubMenuBuilder)
				{
					for (const FString& Context : BlueprintUsageContexts)
					{
						SubMenuBuilder.AddMenuEntry(
							FText::FromString(Context),
							FText::FromString(FString::Printf(TEXT("Open Blueprint graph node: %s"), *Context)),
							FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([this, Context]()
							{
								OpenBlueprintUsageContext(Context);
							})));
					}
				}));
		}
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

FText SBindWidgetPanel::GetSourceUsageTooltipText(const FSourceUsageLocation& Location) const
{
	if (Location.FilePath.IsEmpty() || Location.LineNumber <= 0)
	{
		return LOCTEXT("SourceUsageTooltipNoLocation", "Source location is not available");
	}

	const FDateTime Timestamp = IFileManager::Get().GetTimeStamp(*Location.FilePath);
	const FString CacheKey = FString::Printf(TEXT("%s:%d:%lld"), *Location.FilePath, Location.LineNumber, Timestamp.GetTicks());
	if (const FText* CachedTooltip = SourceUsageTooltipCache.Find(CacheKey))
	{
		return *CachedTooltip;
	}

	FString Tooltip = FString::Printf(
		TEXT("%s:%d"),
		*FPaths::GetCleanFilename(Location.FilePath),
		Location.LineNumber);

	TArray<FString> SourceLines;
	if (!FFileHelper::LoadFileToStringArray(SourceLines, *Location.FilePath))
	{
		Tooltip += FString::Printf(TEXT("\n%s"), *Location.FilePath);
		Tooltip += TEXT("\nSource line preview is not available.");

		const FText TooltipText = FText::FromString(Tooltip);
		SourceUsageTooltipCache.Add(CacheKey, TooltipText);
		return TooltipText;
	}

	const int32 TargetIndex = Location.LineNumber - 1;
	if (!SourceLines.IsValidIndex(TargetIndex))
	{
		Tooltip += TEXT("\nSource line preview is out of range.");

		const FText TooltipText = FText::FromString(Tooltip);
		SourceUsageTooltipCache.Add(CacheKey, TooltipText);
		return TooltipText;
	}

	const int32 StartIndex = FMath::Max(0, TargetIndex - 1);
	const int32 EndIndex = FMath::Min(SourceLines.Num() - 1, TargetIndex + 1);
	for (int32 Index = StartIndex; Index <= EndIndex; ++Index)
	{
		const TCHAR* Marker = Index == TargetIndex ? TEXT(">") : TEXT(" ");
		Tooltip += FString::Printf(
			TEXT("\n%s %d: %s"),
			Marker,
			Index + 1,
			*MakeCompactLocalizationText(SourceLines[Index], 220));
	}

	const FText TooltipText = FText::FromString(Tooltip);
	SourceUsageTooltipCache.Add(CacheKey, TooltipText);
	return TooltipText;
}

TSharedPtr<SWidget> SBindWidgetPanel::BuildSourceUsageMenuWidget(const TArray<FSourceUsageLocation>& Locations) const
{
	if (Locations.Num() == 0)
	{
		return TSharedPtr<SWidget>();
	}

	FMenuBuilder MenuBuilder(true, nullptr);
	for (const FSourceUsageLocation& Location : Locations)
	{
		MenuBuilder.AddMenuEntry(
			FText::Format(
				LOCTEXT("UsageMenuEntry", "{0}:{1}"),
				FText::FromString(FPaths::GetCleanFilename(Location.FilePath)),
				FText::AsNumber(Location.LineNumber)),
			GetSourceUsageTooltipText(Location),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([this, Location]()
			{
				OpenSourceLocation(Location);
			})));
	}

	return MenuBuilder.MakeWidget();
}

UWidget* SBindWidgetPanel::GetBestRootWidget(UWidgetBlueprint* WidgetBP) const
{
	if (!WidgetBP)
	{
		return nullptr;
	}

	if (TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin())
	{
		if (UUserWidget* PreviewWidget = Editor->GetPreview())
		{
			if (PreviewWidget->GetClass() == WidgetBP->GeneratedClass &&
				PreviewWidget->WidgetTree &&
				PreviewWidget->WidgetTree->RootWidget)
			{
				return PreviewWidget->WidgetTree->RootWidget;
			}
		}
	}

	if (WidgetBP->WidgetTree && WidgetBP->WidgetTree->RootWidget)
	{
		return WidgetBP->WidgetTree->RootWidget;
	}

	if (UWidgetBlueprintGeneratedClass* GeneratedClass = Cast<UWidgetBlueprintGeneratedClass>(WidgetBP->GeneratedClass))
	{
		if (UWidgetBlueprintGeneratedClass* WidgetTreeOwnerClass = GeneratedClass->FindWidgetTreeOwningClass())
		{
			if (UWidgetTree* WidgetTree = WidgetTreeOwnerClass->GetWidgetTreeArchetype())
			{
				return WidgetTree->RootWidget;
			}
		}
	}

	return nullptr;
}

TSharedPtr<FWidgetHierarchyNode> SBindWidgetPanel::ResolveSourceNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid())
	{
		return nullptr;
	}

	if (Node->bIsLocalizationIssueProxy && Node->SourceNode.IsValid())
	{
		return Node->SourceNode.Pin();
	}

	return Node;
}

TSharedPtr<FWidgetHierarchyNode> SBindWidgetPanel::ResolveEditorSelectableNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveSourceNode(Node);
	if (!SourceNode.IsValid())
	{
		return nullptr;
	}

	if (SourceNode->bIsNestedWidgetTemplateChild)
	{
		if (const TSharedPtr<FWidgetHierarchyNode> OwnerNode = FindNestedTemplateOwnerNode(*SourceNode))
		{
			return OwnerNode;
		}
	}

	return SourceNode;
}

void SBindWidgetPanel::CollectLocalizationIssueNodes(
	const TSharedPtr<FWidgetHierarchyNode>& Node,
	TArray<TSharedPtr<FWidgetHierarchyNode>>& OutMustFixNodes,
	TArray<TSharedPtr<FWidgetHierarchyNode>>& OutReviewNodes) const
{
	if (!Node.IsValid())
	{
		return;
	}

	if (!Node->bIsAnimationSeparator
		&& !Node->bIsAnimation
		&& Node->bIsTextWidget
		&& ShouldExposeLocalizationIssueInCurrentWidget(*Node))
	{
		if (IsLocalizationMustFixNode(*Node))
		{
			OutMustFixNodes.Add(Node);
		}
		else if (IsLocalizationReviewNode(*Node))
		{
			OutReviewNodes.Add(Node);
		}
	}

	for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
	{
		CollectLocalizationIssueNodes(Child, OutMustFixNodes, OutReviewNodes);
	}
}

TSharedPtr<FWidgetHierarchyNode> SBindWidgetPanel::MakeLocalizationIssueProxy(
	const TSharedPtr<FWidgetHierarchyNode>& SourceNode,
	const FString& IssueLabel) const
{
	if (!SourceNode.IsValid())
	{
		return nullptr;
	}

	TSharedPtr<FWidgetHierarchyNode> ProxyNode = MakeShared<FWidgetHierarchyNode>();
	ProxyNode->WidgetName = SourceNode->WidgetName;
	ProxyNode->WidgetClassName = SourceNode->WidgetClassName;
	ProxyNode->Widget = SourceNode->Widget;
	ProxyNode->WidgetClass = SourceNode->WidgetClass;
	ProxyNode->bIsLocalizationIssueProxy = true;
	ProxyNode->LocalizationIssueLabel = IssueLabel;
	ProxyNode->SourceNode = SourceNode;
	return ProxyNode;
}

void SBindWidgetPanel::AddLocalizationIssueGroup(
	const FText& GroupName,
	const TArray<TSharedPtr<FWidgetHierarchyNode>>& SourceNodes,
	TSharedPtr<FWidgetHierarchyNode> IssueRoot) const
{
	if (!IssueRoot.IsValid() || SourceNodes.Num() == 0)
	{
		return;
	}

	TArray<TSharedPtr<FWidgetHierarchyNode>> SortedSourceNodes = SourceNodes;
	SortedSourceNodes.Sort([](const TSharedPtr<FWidgetHierarchyNode>& A, const TSharedPtr<FWidgetHierarchyNode>& B)
	{
		return A.IsValid() && B.IsValid()
			? BuildLocalizationIssueWidgetNameText(*A) < BuildLocalizationIssueWidgetNameText(*B)
			: A.IsValid();
	});

	TSharedPtr<FWidgetHierarchyNode> GroupNode = MakeShared<FWidgetHierarchyNode>();
	GroupNode->WidgetName = FName(*GroupName.ToString());
	GroupNode->WidgetClassName = FString::Printf(TEXT("%d widget(s)"), SortedSourceNodes.Num());
	GroupNode->bIsAnimationSeparator = true;
	GroupNode->bIsLocalizationIssueGroup = true;
	GroupNode->Parent = IssueRoot;

	for (const TSharedPtr<FWidgetHierarchyNode>& SourceNode : SortedSourceNodes)
	{
		const FString IssueLabel = SourceNode.IsValid()
			? BuildLocalizationIssueLabel(*SourceNode)
			: FString();
		TSharedPtr<FWidgetHierarchyNode> ProxyNode = MakeLocalizationIssueProxy(SourceNode, IssueLabel);
		if (!ProxyNode.IsValid())
		{
			continue;
		}

		ProxyNode->Parent = GroupNode;
		GroupNode->Children.Add(ProxyNode);
	}

	if (GroupNode->Children.Num() > 0)
	{
		IssueRoot->Children.Add(GroupNode);
	}
}

void SBindWidgetPanel::UpdateLocalizationPanel(const TSharedPtr<FWidgetHierarchyNode>& SelectedItem)
{
	SelectedLocalizationNode = SelectedItem;
	const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveSourceNode(SelectedItem);

	auto SetEditableValues = [this](
		bool bCultureInvariant,
		const FString& Namespace,
		const FString& Key,
		const FString& Value)
	{
		bUpdatingLocalizationPanel = true;
		if (LocalizationCodeLocalizedCheckBox.IsValid())
		{
			LocalizationCodeLocalizedCheckBox->SetIsChecked(bCultureInvariant ? ECheckBoxState::Checked : ECheckBoxState::Unchecked);
		}
		if (LocalizationNamespaceTextBox.IsValid())
		{
			LocalizationNamespaceTextBox->SetText(FText::FromString(Namespace));
		}
		if (LocalizationKeyTextBox.IsValid())
		{
			LocalizationKeyTextBox->SetText(FText::FromString(Key));
		}
		if (LocalizationValueTextBox.IsValid())
		{
			LocalizationValueTextBox->SetText(FText::FromString(Value));
		}
		bUpdatingLocalizationPanel = false;
	};

	const FWidgetHierarchyNode* PanelDisplaySourceNode = SourceNode.IsValid()
		? GetRowLocalizationSourceNode(*SourceNode)
		: nullptr;
	FWidgetLocTextInfo SourceLocTextInfo;
	const bool bSourceHasLocTextInfo = SourceNode.IsValid()
		&& SourceNode->Widget.IsValid()
		&& TryReadBestWidgetLocTextInfo(SourceNode->Widget.Get(), SourceLocTextInfo);

	if (!SourceNode.IsValid() || (!SourceNode->bIsTextWidget && !bSourceHasLocTextInfo && !PanelDisplaySourceNode))
	{
		if (LocalizationPanelTitle.IsValid())
		{
			LocalizationPanelTitle->SetText(LOCTEXT("LocalizationPanelNoTextTitle", "Standard FText Audit"));
			LocalizationPanelTitle->SetColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.65f, 0.25f)));
		}
		if (LocalizationPanelStatus.IsValid())
		{
			LocalizationPanelStatus->SetText(LOCTEXT("LocalizationPanelNoTextStatus", "텍스트 위젯을 선택하세요"));
			LocalizationPanelStatus->SetColorAndOpacity(FSlateColor(FLinearColor(0.65f, 0.65f, 0.65f)));
		}
		if (LocalizationPanelPreview.IsValid())
		{
			LocalizationPanelPreview->SetText(FText::GetEmpty());
		}
		if (LocalizationPanelUsage.IsValid())
		{
			LocalizationPanelUsage->SetText(FText::GetEmpty());
		}
		SetEditableValues(false, FString(), FString(), FString());
		return;
	}

	const FWidgetHierarchyNode& DisplaySourceNode = PanelDisplaySourceNode ? *PanelDisplaySourceNode : *SourceNode;
	const FString WidgetName = DisplaySourceNode.WidgetName.ToString();
	const FString ClassName = DisplaySourceNode.WidgetClassName.IsEmpty() ? TEXT("알 수 없음") : DisplaySourceNode.WidgetClassName;
	const FString DisplayWidgetName = BuildLocalizationIssueWidgetNameText(DisplaySourceNode);
	const FString DisplayClassName = BuildLocalizationIssueClassText(DisplaySourceNode);
	const FString StatusLabel = BuildLocalizationIssueLabel(DisplaySourceNode);
	const FString IssueReason = BuildLocalizationIssueReason(DisplaySourceNode);
	const FLinearColor AccentColor = GetLocalizationAccentColor(DisplaySourceNode);

	if (LocalizationPanelTitle.IsValid())
	{
		LocalizationPanelTitle->SetText(FText::FromString(FString::Printf(TEXT("%s (%s)"), *DisplayWidgetName, *DisplayClassName)));
		LocalizationPanelTitle->SetColorAndOpacity(FSlateColor(AccentColor));
	}
	if (LocalizationPanelStatus.IsValid())
	{
		const FString EditState = CanEditSelectedLocalization()
			? (DisplaySourceNode.bIsNestedWidgetTemplateChild ? TEXT("상위 위젯의 표준 FText 수정 가능") : TEXT("표준 FText 수정 가능"))
			: (SourceNode->bIsLocalizedText || bSourceHasLocTextInfo
				? (DisplaySourceNode.bIsNestedWidgetTemplateChild ? TEXT("템플릿 내부 읽기 전용") : TEXT("읽기 전용"))
				: TEXT("TextBlock/RichTextBlock 아님"));
		const bool bHasLocalizationIssue = ShouldExposeLocalizationIssueInCurrentWidget(DisplaySourceNode)
			&& (IsLocalizationMustFixNode(DisplaySourceNode) || IsLocalizationReviewNode(DisplaySourceNode));
		FString StatusText = bHasLocalizationIssue
			? FString::Printf(TEXT("%s  |  %s  |  %s"), *StatusLabel, *IssueReason, *EditState)
			: FString::Printf(TEXT("%s  |  %s"), *StatusLabel, *EditState);
		if (DisplaySourceNode.bIsNestedWidgetTemplateChild)
		{
			StatusText += FString::Printf(
				TEXT("  |  상위 위젯: %s (%s)"),
				*GetNestedTemplateOwnerNameText(DisplaySourceNode),
				*GetNestedTemplateOwnerClassText(DisplaySourceNode));
		}
		LocalizationPanelStatus->SetText(FText::FromString(StatusText));
		LocalizationPanelStatus->SetColorAndOpacity(FSlateColor(AccentColor));
	}
	if (LocalizationPanelPreview.IsValid())
	{
		LocalizationPanelPreview->SetText(FText::FromString(FString::Printf(
			TEXT("현재 텍스트: %s"),
			DisplaySourceNode.TextPreview.IsEmpty() ? TEXT("<비어있음>") : *DisplaySourceNode.TextPreview)));
	}

	FString UsageText;
	if (DisplaySourceNode.bIsNestedWidgetTemplateChild)
	{
		UsageText = FString::Printf(
			TEXT("상위 위젯: %s (%s)\n템플릿: %s\n내부 텍스트: %s (%s)"),
			*GetNestedTemplateOwnerNameText(DisplaySourceNode),
			*GetNestedTemplateOwnerClassText(DisplaySourceNode),
			DisplaySourceNode.NestedTemplateSourceName.IsEmpty() ? TEXT("<알 수 없음>") : *DisplaySourceNode.NestedTemplateSourceName,
			*WidgetName,
			*ClassName);
	}
	for (const FTextControlUsageInfo& TextControl : DisplaySourceNode.TextControlUsages)
	{
		if (!UsageText.IsEmpty())
		{
			UsageText += TEXT("\n");
		}

		if (TextControl.Source == ETextControlSource::Cpp)
		{
			UsageText += FString::Printf(
				TEXT("%s  %s:%d"),
				*TextControl.MethodName,
				*FPaths::GetCleanFilename(TextControl.FilePath),
				TextControl.LineNumber);
		}
		else
		{
			UsageText += FString::Printf(
				TEXT("%s  %s"),
				*TextControl.MethodName,
				TextControl.Context.IsEmpty() ? TEXT("Blueprint 그래프") : *TextControl.Context);
		}

		if (TextControl.bHardcodedLiteral)
		{
			UsageText += TEXT("  [하드코딩]");
		}
		else if (TextControl.bLocalizedArgument)
		{
			UsageText += TEXT("  [로컬라이징]");
		}
		else if (TextControl.bEmptyArgument)
		{
			UsageText += TEXT("  [빈 값]");
		}
		else if (TextControl.bNumericArgument)
		{
			UsageText += TEXT("  [숫자/포맷]");
		}
		else if (TextControl.bDataDrivenArgument)
		{
			UsageText += TEXT("  [데이터/로컬 헬퍼]");
		}
		else if (TextControl.bInjectedArgument)
		{
			UsageText += TEXT("  [주입 파라미터]");
		}
		else
		{
			UsageText += TEXT("  [동적 값 확인]");
		}

		if (!TextControl.ArgumentText.IsEmpty())
		{
			UsageText += FString::Printf(TEXT("\n  인자: %s"), *MakeCompactLocalizationText(TextControl.ArgumentText, 140));
		}
	}

	if (LocalizationPanelUsage.IsValid())
	{
		LocalizationPanelUsage->SetText(UsageText.IsEmpty()
			? LOCTEXT("LocalizationPanelNoTextControl", "텍스트 제어: 감지되지 않음")
		: FText::FromString(UsageText));
	}

	bool bDisplayCultureInvariant = DisplaySourceNode.bTextCultureInvariant;
	FString DisplayNamespace = DisplaySourceNode.TextNamespace;
	FString DisplayKey = DisplaySourceNode.TextKey;
	FString DisplayValue = DisplaySourceNode.TextSourceValue;

	FWidgetReference EditableWidgetReference;
	if (TryGetEditableLocalizationReference(SelectedItem, EditableWidgetReference))
	{
		if (UWidget* EditableTemplateWidget = EditableWidgetReference.GetTemplate())
		{
			FWidgetLocTextInfo EditableLocTextInfo;
			if (TryReadBestWidgetLocTextInfo(EditableTemplateWidget, EditableLocTextInfo))
			{
				bDisplayCultureInvariant = EditableLocTextInfo.bCultureInvariant;
				DisplayNamespace = EditableLocTextInfo.Namespace;
				DisplayKey = EditableLocTextInfo.Key;
				DisplayValue = EditableLocTextInfo.Value;
			}
		}
	}

	SetEditableValues(
		bDisplayCultureInvariant,
		DisplayNamespace,
		DisplayKey,
		DisplayValue);
}

bool SBindWidgetPanel::TryGetEditableLocalizationReference(
	const TSharedPtr<FWidgetHierarchyNode>& Node,
	FWidgetReference& OutReference) const
{
	OutReference = FWidgetReference();

	const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveSourceNode(Node);
	if (!SourceNode.IsValid() || SourceNode->bIsAnimation || SourceNode->bIsAnimationSeparator || SourceNode->bMissingInUMG)
	{
		return false;
	}

	TSharedPtr<FWidgetHierarchyNode> EditableNode = SourceNode;
	if (SourceNode->bIsNestedWidgetTemplateChild)
	{
		const TSharedPtr<FWidgetHierarchyNode> OwnerNode = FindNestedTemplateOwnerNode(*SourceNode);
		if (OwnerNode.IsValid() && OwnerNode->Widget.IsValid())
		{
			FWidgetLocTextInfo OwnerLocTextInfo;
			if (TryReadBestWidgetLocTextInfo(OwnerNode->Widget.Get(), OwnerLocTextInfo))
			{
				EditableNode = OwnerNode;
			}
		}
	}

	if (EditableNode == SourceNode)
	{
		FWidgetLocTextInfo EditableNodeLocTextInfo;
		if (!EditableNode->Widget.IsValid()
			|| !TryReadBestWidgetLocTextInfo(EditableNode->Widget.Get(), EditableNodeLocTextInfo))
		{
			return false;
		}
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	UWidget* Widget = EditableNode->Widget.Get();
	if (!Editor.IsValid() || !WidgetBP || !WidgetBP->WidgetTree || !Widget)
	{
		return false;
	}

	const FWidgetReference WidgetReference = GetWidgetReferenceForNode(Editor, Widget);
	UWidget* TemplateWidget = WidgetReference.GetTemplate();
	if (!TemplateWidget)
	{
		return false;
	}

	if (TemplateWidget->GetTypedOuter<UWidgetTree>() != WidgetBP->WidgetTree)
	{
		return false;
	}

	FWidgetLocTextInfo LocTextInfo;
	if (!TryReadBestWidgetLocTextInfo(TemplateWidget, LocTextInfo) || !LocTextInfo.HasProperty())
	{
		return false;
	}

	OutReference = WidgetReference;
	return true;
}

bool SBindWidgetPanel::CanEditSelectedLocalization() const
{
	FWidgetReference WidgetReference;
	return TryGetEditableLocalizationReference(SelectedLocalizationNode.Pin(), WidgetReference);
}

bool SBindWidgetPanel::ApplySelectedLocalizationChanges()
{
	if (bUpdatingLocalizationPanel)
	{
		return false;
	}

	FWidgetReference WidgetReference;
	if (!TryGetEditableLocalizationReference(SelectedLocalizationNode.Pin(), WidgetReference))
	{
		return false;
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	UWidget* TemplateWidget = WidgetReference.GetTemplate();
	if (!Editor.IsValid() || !WidgetBP || !TemplateWidget)
	{
		return false;
	}

	FWidgetLocTextInfo LocTextInfo;
	if (!TryReadBestWidgetLocTextInfo(TemplateWidget, LocTextInfo))
	{
		return false;
	}

	const bool bCultureInvariant = LocalizationCodeLocalizedCheckBox.IsValid()
		&& LocalizationCodeLocalizedCheckBox->IsChecked();
	const FString Namespace = LocalizationNamespaceTextBox.IsValid()
		? LocalizationNamespaceTextBox->GetText().ToString()
		: FString();
	const FString Key = LocalizationKeyTextBox.IsValid()
		? LocalizationKeyTextBox->GetText().ToString()
		: FString();
	const FString Value = LocalizationValueTextBox.IsValid()
		? LocalizationValueTextBox->GetText().ToString()
		: FString();

	if (LocTextInfo.bCultureInvariant == bCultureInvariant
		&& LocTextInfo.Namespace == Namespace
		&& LocTextInfo.Key == Key
		&& LocTextInfo.Value == Value)
	{
		return false;
	}

	FText UpdatedText = FText::FromString(Value);
	if (bCultureInvariant)
	{
		UpdatedText = FText::AsCultureInvariant(Value);
	}
	else if (!Namespace.IsEmpty() && !Key.IsEmpty())
	{
		UpdatedText = FText::ChangeKey(FTextKey(Namespace), FTextKey(Key), UpdatedText);
	}

	const FScopedTransaction Transaction(LOCTEXT("EditStandardTextTransaction", "Edit Standard Widget Text"));
	WidgetBP->Modify();
	if (WidgetBP->WidgetTree)
	{
		WidgetBP->WidgetTree->Modify();
	}
	TemplateWidget->Modify();
	TemplateWidget->PreEditChange(const_cast<FTextProperty*>(LocTextInfo.Property));
	if (UTextBlock* TextBlock = Cast<UTextBlock>(TemplateWidget))
	{
		TextBlock->SetText(UpdatedText);
	}
	else if (URichTextBlock* RichTextBlock = Cast<URichTextBlock>(TemplateWidget))
	{
		RichTextBlock->SetText(UpdatedText);
	}
	else
	{
		return false;
	}

	FPropertyChangedEvent PropertyChangedEvent(const_cast<FTextProperty*>(LocTextInfo.Property), EPropertyChangeType::ValueSet);
	TemplateWidget->PostEditChangeProperty(PropertyChangedEvent);
	FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBP);

	Editor->RefreshPreview();
	bSuppressScrollIntoViewOnNextRefresh = true;
	RefreshWidgetTree();
	return true;
}

bool SBindWidgetPanel::CanToggleDesignerVisibility(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	FWidgetReference WidgetReference;
	return TryGetEditableDesignerVisibilityReference(Node, WidgetReference);
}

bool SBindWidgetPanel::ShouldShowDesignerVisibilityControl(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid() || Node->bIsAnimation || Node->bIsAnimationSeparator || Node->bMissingInUMG)
	{
		return false;
	}

	return Node->Widget.IsValid();
}

bool SBindWidgetPanel::TryGetEditableDesignerVisibilityReference(
	const TSharedPtr<FWidgetHierarchyNode>& Node,
	FWidgetReference& OutReference) const
{
	OutReference = FWidgetReference();

	if (!ShouldShowDesignerVisibilityControl(Node))
	{
		return false;
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	UWidget* Widget = Node->Widget.Get();
	if (!Editor.IsValid() || !WidgetBP || !WidgetBP->WidgetTree || !Widget)
	{
		return false;
	}

	const FWidgetReference WidgetReference = GetWidgetReferenceForNode(Editor, Widget);
	UWidget* TemplateWidget = WidgetReference.GetTemplate();
	if (!TemplateWidget)
	{
		return false;
	}

	if (TemplateWidget->GetTypedOuter<UWidgetTree>() != WidgetBP->WidgetTree)
	{
		return false;
	}

	OutReference = WidgetReference;
	return true;
}

bool SBindWidgetPanel::IsDesignerVisibleForNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid())
	{
		return true;
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	UWidget* Widget = Node->Widget.Get();
	if (!Editor.IsValid() || !Widget)
	{
		return true;
	}

	const FWidgetReference WidgetReference = GetWidgetReferenceForNode(Editor, Widget);
	if (UWidget* TemplateWidget = WidgetReference.GetTemplate())
	{
		return !TemplateWidget->bHiddenInDesigner;
	}

	return !Widget->bHiddenInDesigner;
}

FText SBindWidgetPanel::GetDesignerVisibilityToggleTooltip(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!ShouldShowDesignerVisibilityControl(Node))
	{
		return FText::GetEmpty();
	}

	if (CanToggleDesignerVisibility(Node))
	{
		return LOCTEXT("WidgetVisibilityButtonToolTip", "Toggle Widget's Editor Visibility");
	}

	return LOCTEXT(
		"WidgetVisibilityButtonDisabledToolTip",
		"Designer visibility can only be edited for widgets owned by the current widget blueprint. Open the parent widget blueprint to change this widget's visibility.");
}

FReply SBindWidgetPanel::ToggleDesignerVisibility(const TSharedPtr<FWidgetHierarchyNode>& Node)
{
	MarkUserInteraction();

	FWidgetReference WidgetReference;
	if (!TryGetEditableDesignerVisibilityReference(Node, WidgetReference))
	{
		return FReply::Handled();
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	UWidget* Widget = Node.IsValid() ? Node->Widget.Get() : nullptr;
	if (!Editor.IsValid() || !WidgetBP || !Widget)
	{
		return FReply::Handled();
	}

	UWidget* TemplateWidget = WidgetReference.GetTemplate();
	if (!TemplateWidget)
	{
		return FReply::Handled();
	}

	UWidget* PreviewWidget = WidgetReference.GetPreview();
	const bool bNewVisible = !IsDesignerVisibleForNode(Node);

	const FScopedTransaction Transaction(LOCTEXT("ToggleDesignerVisibilityTransaction", "Toggle Widget Designer Visibility"));
	WidgetBP->Modify();
	TemplateWidget->Modify();
	TemplateWidget->bHiddenInDesigner = !bNewVisible;

	if (PreviewWidget)
	{
		PreviewWidget->bHiddenInDesigner = !bNewVisible;
	}

	WidgetBP->MarkPackageDirty();
	if (Settings().bAutoRefreshEnabled)
	{
		bSuppressScrollIntoViewOnNextRefresh = true;
	}
	Editor->InvalidatePreview(true);

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}

	return FReply::Handled();
}

bool SBindWidgetPanel::SyncNodeSelectionToEditor(const TSharedPtr<FWidgetHierarchyNode>& TargetNode)
{
	const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveEditorSelectableNode(TargetNode);
	if (!SourceNode.IsValid())
	{
		return false;
	}
	if (SourceNode->bIsNestedWidgetTemplateChild)
	{
		return false;
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	if (!Editor.IsValid())
	{
		return false;
	}

	UWidget* Widget = SourceNode->Widget.Get();
	if (!Widget)
	{
		return false;
	}

	TSet<FWidgetReference> Selection;
	if (Widget->GetTypedOuter<UUserWidget>() != nullptr)
	{
		Selection.Add(Editor->GetReferenceFromPreview(Widget));
	}
	else
	{
		Selection.Add(Editor->GetReferenceFromTemplate(Widget));
	}

	const bool bPrevSync = bSyncSelectionFromEditor;
	bSyncSelectionFromEditor = false;
	Editor->SelectWidgets(Selection, false);
	bSyncSelectionFromEditor = bPrevSync;
	LastSyncedSelectedKey = GetNodePersistentKey(SourceNode);
	return true;
}

void SBindWidgetPanel::NavigateToPreviousBindWidget()
{
	MarkUserInteraction();

	TArray<TSharedPtr<FWidgetHierarchyNode>> BindWidgets = GetAllBindWidgetNodes();

	if (BindWidgets.Num() == 0)
	{
		return; // No BindWidgets
	}

	// 현재 선택된 노드 찾기
	TArray<TSharedPtr<FWidgetHierarchyNode>> SelectedItems;
	if (TreeView.IsValid())
	{
		SelectedItems = TreeView->GetSelectedItems();
	}

	// 현재 선택된 노드의 인덱스 찾기
	int32 CurrentIndex = 0; // 기본값: 첫 번째 (이전으로 가면 마지막)
	if (SelectedItems.Num() > 0)
	{
		FString SelectedKey = GetNodePersistentKey(SelectedItems[0]);
		for (int32 i = 0; i < BindWidgets.Num(); ++i)
		{
			if (GetNodePersistentKey(BindWidgets[i]) == SelectedKey)
			{
				CurrentIndex = i;
				break;
			}
		}
	}

	// Move to previous BindWidget
	CurrentBindWidgetIndex = CurrentIndex - 1;
	if (CurrentBindWidgetIndex < 0)
	{
		CurrentBindWidgetIndex = BindWidgets.Num() - 1;
	}

	if (BindWidgets.IsValidIndex(CurrentBindWidgetIndex))
	{
		TSharedPtr<FWidgetHierarchyNode> TargetNode = BindWidgets[CurrentBindWidgetIndex];

		// Expand parent nodes to make it visible
		TSharedPtr<FWidgetHierarchyNode> Parent = TargetNode->Parent.Pin();
		while (Parent.IsValid())
		{
			if (TreeView.IsValid())
			{
				TreeView->SetItemExpansion(Parent, true);
			}
			Parent = Parent->Parent.Pin();
		}

		// Select the node
		if (TreeView.IsValid())
		{
			TreeView->SetSelection(TargetNode, ESelectInfo::Direct);
			TreeView->RequestScrollIntoView(TargetNode);

			// Restore keyboard focus to TreeView to enable continued navigation
			FSlateApplication::Get().SetKeyboardFocus(TreeView.ToSharedRef(), EFocusCause::SetDirectly);
		}

		// Sync to editor
		SyncNodeSelectionToEditor(TargetNode);
	}
}

void SBindWidgetPanel::MarkUserInteraction()
{
	LastUserInteractionSeconds = FPlatformTime::Seconds();
}

bool SBindWidgetPanel::HasWidgetBlueprintDataChanged(UWidgetBlueprint* WidgetBP)
{
	if (!WidgetBP)
	{
		return false;
	}

	CollectBindWidgetProperties();
	const uint32 CurrentSignature = ComputeDataSignature(WidgetBP);
	return !bHasLastDataSignature || CurrentSignature != LastDataSignature;
}

void SBindWidgetPanel::QueueWidgetBlueprintRefresh()
{
	if (!Settings().bAutoRefreshEnabled)
	{
		return;
	}

	bPendingWidgetBlueprintRefresh = true;
	WidgetBlueprintRefreshRequestSeconds = FPlatformTime::Seconds();
}

void SBindWidgetPanel::HandleWidgetPreviewUpdated()
{
	QueueWidgetBlueprintRefresh();
}

void SBindWidgetPanel::HandleWidgetAnimationsUpdated()
{
	QueueWidgetBlueprintRefresh();
}

void SBindWidgetPanel::HandleBlueprintEditorRefresh()
{
	// UMG editor broadcasts this for tab/view changes too. Widget preview and animation
	// delegates handle actual tree refresh; graph usage can be refreshed manually.
}

bool SBindWidgetPanel::ShouldDeferAutoRefresh() const
{
	const bool bHasRelevantFocus =
		(TreeView.IsValid() && (TreeView->HasKeyboardFocus() || TreeView->IsHovered())) ||
		(SearchBox.IsValid() && (SearchBox->HasKeyboardFocus() || SearchBox->IsHovered()));
	if (!bHasRelevantFocus)
	{
		return false;
	}

	const double Now = FPlatformTime::Seconds();
	return (Now - LastUserInteractionSeconds) < 1.0;
}

FText SBindWidgetPanel::GetSearchText() const
{
	return SearchText;
}

bool SBindWidgetPanel::DoesNodePassStatusFilterSelf(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (TreeFilter.IsValid())
	{
		return TreeFilter->DoesNodePassStatusFilter(Node);
	}
	return false;
}

bool SBindWidgetPanel::DoesNodeMatchSearchText(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (TreeFilter.IsValid())
	{
		return TreeFilter->DoesNodeMatchSearch(Node);
	}
	return false;
}

bool SBindWidgetPanel::UpdateNodeFilterStateRecursive(const TSharedPtr<FWidgetHierarchyNode>& Node)
{
	if (TreeFilter.IsValid())
	{
		return TreeFilter->UpdateFilterStateRecursive(Node);
	}
	return false;
}

FString SBindWidgetPanel::GetNodePersistentKey(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid())
	{
		return FString();
	}

	const FString Name = Node->WidgetName.ToString();
	if (Node->bIsLocalizationIssueProxy)
	{
		if (const TSharedPtr<FWidgetHierarchyNode> SourceNode = Node->SourceNode.Pin())
		{
			return FString::Printf(TEXT("L:%s:%s"), *GetNodePersistentKey(SourceNode), *Node->LocalizationIssueLabel);
		}

		return FString::Printf(TEXT("L:%s:%s"), *Name, *Node->LocalizationIssueLabel);
	}

	if (Node->bIsLocalizationIssueRoot)
	{
		return TEXT("S:LocalizationIssues");
	}

	if (Node->bIsLocalizationIssueGroup)
	{
		if (Name.Contains(TEXT("Must Fix")))
		{
			return TEXT("S:LocalizationIssues:MustFix");
		}
		if (Name.Contains(TEXT("Review")))
		{
			return TEXT("S:LocalizationIssues:Review");
		}

		return FString::Printf(TEXT("S:LocalizationIssues:%s"), *Name);
	}

	if (Node->bIsAnimationSeparator)
	{
		return FString::Printf(TEXT("S:%s"), *Name);
	}

	if (Node->bIsAnimation)
	{
		return FString::Printf(TEXT("A:%s"), *Name);
	}

	if (Node->bMissingInUMG)
	{
		return FString::Printf(TEXT("M:%s"), *Name);
	}

	if (Node->bIsNestedWidgetTemplateChild)
	{
		FString NestedPath = Name;
		TSharedPtr<FWidgetHierarchyNode> ParentNode = Node->Parent.Pin();
		while (ParentNode.IsValid() && ParentNode->bIsNestedWidgetTemplateChild)
		{
			NestedPath = FString::Printf(TEXT("%s/%s"), *ParentNode->WidgetName.ToString(), *NestedPath);
			ParentNode = ParentNode->Parent.Pin();
		}

		return FString::Printf(
			TEXT("N:%s:%s:%s"),
			*Node->NestedTemplateOwnerName.ToString(),
			*Node->NestedTemplateSourceName,
			*NestedPath);
	}

	return FString::Printf(TEXT("W:%s"), *Name);
}

TSharedPtr<FWidgetHierarchyNode> SBindWidgetPanel::FindNodeByKey(const FString& Key) const
{
	if (Key.IsEmpty())
	{
		return nullptr;
	}

	TArray<TSharedPtr<FWidgetHierarchyNode>> Stack;
	Stack.Append(RootNodes);

	while (Stack.Num() > 0)
	{
		const TSharedPtr<FWidgetHierarchyNode> Node = Stack.Pop();
		if (!Node.IsValid())
		{
			continue;
		}

		if (GetNodePersistentKey(Node) == Key)
		{
			return Node;
		}

		Stack.Append(Node->Children);
	}

	return nullptr;
}

void SBindWidgetPanel::ExpandParentsForNode(const TSharedPtr<FWidgetHierarchyNode>& Node)
{
	if (!Node.IsValid() || !TreeView.IsValid())
	{
		return;
	}

	TSharedPtr<FWidgetHierarchyNode> Parent = Node->Parent.Pin();
	while (Parent.IsValid())
	{
		TreeView->SetItemExpansion(Parent, true);
		Parent = Parent->Parent.Pin();
	}
}

void SBindWidgetPanel::SaveExpandedState(TSet<FString>& OutExpandedKeys) const
{
	OutExpandedKeys.Reset();
	if (!TreeView.IsValid())
	{
		return;
	}

	TArray<TSharedPtr<FWidgetHierarchyNode>> Stack;
	Stack.Append(RootNodes);

	while (Stack.Num() > 0)
	{
		const TSharedPtr<FWidgetHierarchyNode> Node = Stack.Pop();
		if (!Node.IsValid())
		{
			continue;
		}

		if (TreeView->IsItemExpanded(Node))
		{
			OutExpandedKeys.Add(GetNodePersistentKey(Node));
		}

		Stack.Append(Node->Children);
	}
}

void SBindWidgetPanel::RestoreExpandedState(const TSet<FString>& ExpandedKeys)
{
	if (!TreeView.IsValid() || ExpandedKeys.Num() == 0)
	{
		return;
	}

	TArray<TSharedPtr<FWidgetHierarchyNode>> Stack;
	Stack.Append(RootNodes);

	while (Stack.Num() > 0)
	{
		const TSharedPtr<FWidgetHierarchyNode> Node = Stack.Pop();
		if (!Node.IsValid())
		{
			continue;
		}

		if (ExpandedKeys.Contains(GetNodePersistentKey(Node)))
		{
			TreeView->SetItemExpansion(Node, true);
		}

		Stack.Append(Node->Children);
	}
}

void SBindWidgetPanel::RebuildSearchMatchesAndVisibility(bool bAutoSelectFirstMatch)
{
	const bool bSearchActiveNow = !SearchTextLower.IsEmpty();
	if (!bSearchWasActive && bSearchActiveNow)
	{
		SaveExpandedState(ExpandedNodeKeysBeforeSearch);
	}
	else if (bSearchWasActive && !bSearchActiveNow)
	{
		RestoreExpandedState(ExpandedNodeKeysBeforeSearch);
		ExpandedNodeKeysBeforeSearch.Reset();
		CurrentSearchMatchIndex = INDEX_NONE;
	}

	bSearchWasActive = bSearchActiveNow;

	// FWidgetTreeFilter 상태 동기화 및 필터 적용
	if (TreeFilter.IsValid())
	{
		FTreeFilterState FilterState;
		FilterState.SearchText = SearchText.ToString();
		FilterState.bShowInheritedWidgets = Settings().bShowInheritedWidgets;

		// BINDWIDGET 모드가 OFF면 모든 필터를 true로 (모든 위젯 표시)
		if (Settings().bBindWidgetModeEnabled)
		{
			FilterState.bFilterShowBound = Settings().bFilterShowBound;
			FilterState.bFilterShowMissing = Settings().bFilterShowMissing;
			FilterState.bFilterShowOptional = Settings().bFilterShowOptional;
			FilterState.bFilterShowNameLookup = Settings().bFilterShowNameLookup;
			FilterState.bFilterShowNormal = Settings().bFilterShowNormal;
			FilterState.bFilterShowSlot = Settings().bFilterShowSlot;
			FilterState.bFilterShowAnimation = Settings().bFilterShowAnimation;
		}
		else
		{
			// BINDWIDGET OFF: 모든 BindWidget 관련 필터 무시 (전부 표시)
			FilterState.bFilterShowBound = true;
			FilterState.bFilterShowMissing = true;
			FilterState.bFilterShowOptional = true;
			FilterState.bFilterShowNameLookup = true;
			FilterState.bFilterShowNormal = true;
			FilterState.bFilterShowSlot = true;
			FilterState.bFilterShowAnimation = true;
		}

		// VISIBILITY 모드 상태 전달
		FilterState.bVisibilityModeEnabled = Settings().bShowVisibilityInfo;
		if (Settings().bShowVisibilityInfo)
		{
			// Visibility 상태 필터
			FilterState.bVisFilterVisible = Settings().bVisFilterVisible;
			FilterState.bVisFilterHidden = Settings().bVisFilterHidden;
			FilterState.bVisFilterCollapsed = Settings().bVisFilterCollapsed;
			FilterState.bVisFilterHitTestInvisible = Settings().bVisFilterHitTestInvisible;
			FilterState.bVisFilterSelfHitTestInvisible = Settings().bVisFilterSelfHitTestInvisible;

			// Visibility Control 필터 (Ctrl 필터)
			FilterState.bVisFilterAnim = Settings().bVisFilterAnim;
			FilterState.bVisFilterCpp = Settings().bVisFilterCpp;
			FilterState.bVisFilterBP = Settings().bVisFilterBP;
		}
		else
		{
			// VISIBILITY OFF: 모든 visibility 필터 무시 (전부 표시)
			FilterState.bVisFilterVisible = true;
			FilterState.bVisFilterHidden = true;
			FilterState.bVisFilterCollapsed = true;
			FilterState.bVisFilterHitTestInvisible = true;
			FilterState.bVisFilterSelfHitTestInvisible = true;
			FilterState.bVisFilterAnim = true;
			FilterState.bVisFilterCpp = true;
			FilterState.bVisFilterBP = true;
		}

		// LOCALIZATION 모드 상태 전달
		FilterState.bLocalizationModeEnabled = Settings().bShowLocalizationInfo;
		if (Settings().bShowLocalizationInfo)
		{
			FilterState.bTextShowIssueRoot = Settings().bTextShowIssueRoot;
			FilterState.bTextFilterUnkeyedLiteral = Settings().bTextFilterUnkeyedLiteral;
			FilterState.bTextFilterEmpty = Settings().bTextFilterEmpty;
			FilterState.bTextFilterCodeControlled = Settings().bTextFilterCodeControlled;
			FilterState.bTextFilterHardcoded = Settings().bTextFilterHardcoded;
			FilterState.bTextFilterLocalized = Settings().bTextFilterLocalized;
			FilterState.bTextFilterOther = Settings().bTextFilterOther;
		}
		else
		{
			FilterState.bTextShowIssueRoot = true;
			FilterState.bTextFilterUnkeyedLiteral = true;
			FilterState.bTextFilterEmpty = true;
			FilterState.bTextFilterCodeControlled = true;
			FilterState.bTextFilterHardcoded = true;
			FilterState.bTextFilterLocalized = true;
			FilterState.bTextFilterOther = true;
		}

		TreeFilter->SetFilterState(FilterState);
	}

	for (const TSharedPtr<FWidgetHierarchyNode>& Root : RootNodes)
	{
		UpdateNodeFilterStateRecursive(Root);
	}

	SearchMatches.Reset();
	if (bSearchActiveNow && TreeFilter.IsValid())
	{
		TreeFilter->CollectSearchMatches(RootNodes, SearchMatches);

		for (const TSharedPtr<FWidgetHierarchyNode>& Match : SearchMatches)
		{
			ExpandParentsForNode(Match);
		}

		if (bAutoSelectFirstMatch && TreeView.IsValid())
		{
			if (SearchMatches.Num() > 0)
			{
				CurrentSearchMatchIndex = 0;
				const TSharedPtr<FWidgetHierarchyNode> Target = SearchMatches[0];
				ExpandParentsForNode(Target);
				TreeView->SetSelection(Target, ESelectInfo::Direct);
				TreeView->RequestScrollIntoView(Target);

				SyncNodeSelectionToEditor(Target);
			}
			else
			{
				CurrentSearchMatchIndex = INDEX_NONE;
				TreeView->ClearSelection();
			}
		}
	}

}

void SBindWidgetPanel::OnSearchTextChanged(const FText& InSearchText)
{
	const FString Trimmed = InSearchText.ToString().TrimStartAndEnd();
	SearchText = FText::FromString(Trimmed);
	SearchTextLower = Trimmed.ToLower();
	Settings().LastSearchText = Trimmed;
	CurrentSearchMatchIndex = INDEX_NONE;

	// FWidgetTreeFilter 상태 동기화
	if (TreeFilter.IsValid())
	{
		TreeFilter->SetSearchText(Trimmed);
	}

	MarkUserInteraction();
	RebuildSearchMatchesAndVisibility(true);

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

void SBindWidgetPanel::NavigateToNextSearchMatch()
{
	MarkUserInteraction();
	if (SearchTextLower.IsEmpty())
	{
		return;
	}

	RebuildSearchMatchesAndVisibility(false);
	if (SearchMatches.Num() == 0 || !TreeView.IsValid())
	{
		return;
	}

	if (CurrentSearchMatchIndex == INDEX_NONE)
	{
		CurrentSearchMatchIndex = 0;
	}
	else
	{
		CurrentSearchMatchIndex = (CurrentSearchMatchIndex + 1) % SearchMatches.Num();
	}

	const TSharedPtr<FWidgetHierarchyNode> Target = SearchMatches[CurrentSearchMatchIndex];
	ExpandParentsForNode(Target);
	TreeView->SetSelection(Target, ESelectInfo::Direct);
	TreeView->RequestScrollIntoView(Target);

	SyncNodeSelectionToEditor(Target);
}

void SBindWidgetPanel::NavigateToPreviousSearchMatch()
{
	MarkUserInteraction();
	if (SearchTextLower.IsEmpty())
	{
		return;
	}

	RebuildSearchMatchesAndVisibility(false);
	if (SearchMatches.Num() == 0 || !TreeView.IsValid())
	{
		return;
	}

	if (CurrentSearchMatchIndex == INDEX_NONE)
	{
		CurrentSearchMatchIndex = 0;
	}
	else
	{
		CurrentSearchMatchIndex = (CurrentSearchMatchIndex - 1 + SearchMatches.Num()) % SearchMatches.Num();
	}

	const TSharedPtr<FWidgetHierarchyNode> Target = SearchMatches[CurrentSearchMatchIndex];
	ExpandParentsForNode(Target);
	TreeView->SetSelection(Target, ESelectInfo::Direct);
	TreeView->RequestScrollIntoView(Target);

	SyncNodeSelectionToEditor(Target);
}

uint32 SBindWidgetPanel::ComputeDataSignature(UWidgetBlueprint* WidgetBP) const
{
	uint32 Hash = 0;
	if (!WidgetBP)
	{
		return Hash;
	}

	Hash = HashCombine(Hash, GetTypeHash(WidgetBP->GetPathName()));

	TArray<FString> WidgetTokens;
	if (UWidget* RootWidget = GetBestRootWidget(WidgetBP))
	{
		if (UWidgetTree* WidgetTree = RootWidget->GetTypedOuter<UWidgetTree>())
		{
			TArray<UWidget*> AllWidgets;
			WidgetTree->GetAllWidgets(AllWidgets);
			WidgetTokens.Reserve(AllWidgets.Num());
			for (const UWidget* Widget : AllWidgets)
			{
				if (!Widget)
				{
					continue;
				}

				const FString Token = FString::Printf(TEXT("%s|%s"), *Widget->GetName(), *Widget->GetClass()->GetName());
				WidgetTokens.Add(Token);
			}
		}
	}

	Algo::Sort(WidgetTokens);
	for (const FString& Token : WidgetTokens)
	{
		Hash = HashCombine(Hash, GetTypeHash(Token));
	}

	TArray<FString> AnimationTokens;
	AnimationTokens.Reserve(BindWidgetAnimMap.Num());
	for (const auto& Pair : BindWidgetAnimMap)
	{
		if (!Pair.Value.IsValid())
		{
			continue;
		}

		const FString Name = Pair.Key.ToString();
		const bool bUsed = CppData().UsedAnimations.Contains(Name);
		AnimationTokens.Add(FString::Printf(TEXT("%s|%d|%d"), *Name, bUsed ? 1 : 0, Pair.Value->bIsInherited ? 1 : 0));
	}

	Algo::Sort(AnimationTokens);
	for (const FString& Token : AnimationTokens)
	{
		Hash = HashCombine(Hash, GetTypeHash(Token));
	}

	Hash = HashCombine(Hash, GetTypeHash(CppData().CppFilePath));
	Hash = HashCombine(Hash, GetTypeHash(CppData().CppFileLastModified.ToUnixTimestamp()));
	Hash = HashCombine(Hash, GetTypeHash(CppData().HeaderFilePath));
	Hash = HashCombine(Hash, GetTypeHash(CppData().HeaderFileLastModified.ToUnixTimestamp()));
	Hash = HashCombine(Hash, GetTypeHash(Settings().bIncludeParentCpp ? 1 : 0));

	// BindWidget 프로퍼티 목록을 시그니처에 포함 (핫 리로드 후 변경 감지)
	{
		TArray<FString> BindWidgetTokens;
		BindWidgetTokens.Reserve(BindWidgetMap.Num() + BindWidgetAnimMap.Num());
		for (const auto& Pair : BindWidgetMap)
		{
			BindWidgetTokens.Add(FString::Printf(TEXT("W|%s|%d|%d"),
				*Pair.Key.ToString(),
				Pair.Value->bIsBindWidget ? 1 : 0,
				Pair.Value->bIsBindWidgetOptional ? 1 : 0));
		}
		for (const auto& Pair : BindWidgetAnimMap)
		{
			BindWidgetTokens.Add(FString::Printf(TEXT("A|%s"), *Pair.Key.ToString()));
		}
		Algo::Sort(BindWidgetTokens);
		for (const FString& Token : BindWidgetTokens)
		{
			Hash = HashCombine(Hash, GetTypeHash(Token));
		}
	}

	TArray<FString> UsedWidgetTokens;
	UsedWidgetTokens.Reserve(CppData().UsedWidgets.Num());
	for (const FString& Token : CppData().UsedWidgets)
	{
		UsedWidgetTokens.Add(Token);
	}
	Algo::Sort(UsedWidgetTokens);
	for (const FString& Token : UsedWidgetTokens)
	{
		Hash = HashCombine(Hash, GetTypeHash(Token));
	}

	TArray<FString> SlotKeys;
	CppData().SlotUsageMap.GetKeys(SlotKeys);
	Algo::Sort(SlotKeys);
	for (const FString& Container : SlotKeys)
	{
		Hash = HashCombine(Hash, GetTypeHash(Container));
		Hash = HashCombine(Hash, GetTypeHash(CppData().SlotUsageMap.FindRef(Container)));
		Hash = HashCombine(Hash, GetTypeHash(CppData().SlotFullClassMap.FindRef(Container)));
	}

	return Hash;
}

TArray<int32> SBindWidgetPanel::GetUsageLinesForNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	TArray<int32> Lines;
	const TArray<FSourceUsageLocation> Locations = GetUsageLocationsForNode(Node);
	for (const FSourceUsageLocation& Location : Locations)
	{
		Lines.Add(Location.LineNumber);
	}

	Lines.Sort();
	Lines.SetNum(Algo::Unique(Lines));
	return Lines;
}

TArray<FSourceUsageLocation> SBindWidgetPanel::GetUsageLocationsForNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	TArray<FSourceUsageLocation> Locations;
	const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveSourceNode(Node);
	if (!SourceNode.IsValid())
	{
		return Locations;
	}

	const FString Key = SourceNode->WidgetName.ToString();
	if (SourceNode->bIsAnimation)
	{
		Locations = CppData().AnimationUsageLocationsMap.FindRef(Key);
	}
	else
	{
		Locations = CppData().WidgetUsageLocationsMap.FindRef(Key);
		if (SourceNode->bIsContainer)
		{
			Locations.Append(CppData().SlotUsageLocationsMap.FindRef(Key));
		}

		if (Settings().bShowLocalizationInfo)
		{
			Locations.Append(GetTextControlSourceLocations(*SourceNode));
		}
	}

	Locations.Sort([](const FSourceUsageLocation& A, const FSourceUsageLocation& B)
	{
		return A.FilePath == B.FilePath ? A.LineNumber < B.LineNumber : A.FilePath < B.FilePath;
	});
	Locations.SetNum(Algo::Unique(Locations));
	return Locations;
}

TArray<FString> SBindWidgetPanel::GetBlueprintUsageContextsForNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	TArray<FString> Contexts;
	const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveSourceNode(Node);
	if (!SourceNode.IsValid())
	{
		return Contexts;
	}

	const FString Key = SourceNode->WidgetName.ToString();
	if (SourceNode->bIsAnimation)
	{
		Contexts = CppData().BlueprintAnimationUsageContextsMap.FindRef(Key);
	}
	else
	{
		Contexts = CppData().BlueprintWidgetUsageContextsMap.FindRef(Key);
	}

	Contexts.Sort();
	Contexts.SetNum(Algo::Unique(Contexts));
	return Contexts;
}

bool SBindWidgetPanel::OpenFirstBlueprintUsageForNode(const TSharedPtr<FWidgetHierarchyNode>& Node)
{
	const TArray<FString> Contexts = GetBlueprintUsageContextsForNode(Node);
	if (Contexts.Num() == 0)
	{
		return false;
	}

	const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveSourceNode(Node);
	if (SourceNode.IsValid())
	{
		if (TreeView.IsValid() && SourceNode->bIsVisibleByFilters)
		{
			ExpandParentsForNode(SourceNode);
			TreeView->SetSelection(SourceNode, ESelectInfo::Direct);
			TreeView->RequestScrollIntoView(SourceNode);
		}

		SyncNodeSelectionToEditor(SourceNode);
	}

	return OpenBlueprintUsageContext(Contexts[0]);
}

bool SBindWidgetPanel::OpenBlueprintUsageContext(const FString& Context) const
{
	if (Context.IsEmpty())
	{
		return false;
	}

	TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin();
	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	if (!Editor.IsValid() || !WidgetBP)
	{
		return false;
	}

	FString TargetGraphName;
	FString TargetNodeTitle = Context;
	int32 SeparatorIndex = INDEX_NONE;
	if (Context.FindChar(TEXT('-'), SeparatorIndex))
	{
		const FString LeftPart = Context.Left(SeparatorIndex).TrimEnd();
		const FString RightPart = Context.Mid(SeparatorIndex + 1).TrimStart();
		if (!LeftPart.IsEmpty() && !RightPart.IsEmpty() && LeftPart != TEXT("Find in Blueprints"))
		{
			TargetGraphName = LeftPart;
			TargetNodeTitle = RightPart;
		}
		else if (LeftPart == TEXT("Find in Blueprints") && !RightPart.IsEmpty())
		{
			TargetNodeTitle = RightPart;
		}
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

	UEdGraphNode* ExactMatchNode = nullptr;
	UEdGraphNode* PartialMatchNode = nullptr;

	for (int32 GraphIndex = 0; GraphIndex < PendingGraphs.Num(); ++GraphIndex)
	{
		UEdGraph* Graph = PendingGraphs[GraphIndex];
		if (!Graph)
		{
			continue;
		}

		TArray<UEdGraph*> ChildGraphs;
		Graph->GetAllChildrenGraphs(ChildGraphs);
		for (UEdGraph* ChildGraph : ChildGraphs)
		{
			EnqueueGraph(ChildGraph);
		}

		const bool bGraphMatches = TargetGraphName.IsEmpty() || Graph->GetName() == TargetGraphName;
		if (!bGraphMatches)
		{
			continue;
		}

		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (!Node)
			{
				continue;
			}

			const FString NodeTitle = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
			if (NodeTitle == TargetNodeTitle)
			{
				ExactMatchNode = Node;
				break;
			}

			if (!PartialMatchNode && !TargetNodeTitle.IsEmpty() && NodeTitle.Contains(TargetNodeTitle))
			{
				PartialMatchNode = Node;
			}
		}

		if (ExactMatchNode)
		{
			break;
		}
	}

	if (UEdGraphNode* TargetNode = ExactMatchNode ? ExactMatchNode : PartialMatchNode)
	{
		Editor->FocusWindow();
		Editor->JumpToNode(TargetNode, false);
		return true;
	}

	return false;
}

void SBindWidgetPanel::OpenSourceAtLine(int32 LineNumber) const
{
	FSourceUsageLocation Location;
	Location.FilePath = CppData().CppFilePath;
	Location.LineNumber = LineNumber;
	OpenSourceLocation(Location);
}

void SBindWidgetPanel::OpenSourceLocation(const FSourceUsageLocation& Location) const
{
	if (Location.LineNumber <= 0 || Location.FilePath.IsEmpty())
	{
		return;
	}

	FString AbsoluteSourcePath = IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*Location.FilePath);
	FPaths::NormalizeFilename(AbsoluteSourcePath);
	FSourceCodeNavigation::OpenSourceFile(AbsoluteSourcePath, Location.LineNumber, 1);
}

void SBindWidgetPanel::OpenUsedByWindow()
{
	UWidgetBlueprint* WidgetBP = GetWidgetBlueprint();
	if (!WidgetBP)
	{
		return;
	}

	TSharedPtr<SWindow> ExistingWindow = UsedByWindow.Pin();
	if (ExistingWindow.IsValid())
	{
		ExistingWindow->BringToFront();
		return;
	}

	const FWidgetUsedByAnalysisContext AnalysisContext = FWidgetUsedByAnalyzer::BuildContext(WidgetBP);
	static TMap<FName, FWidgetUsedByResult> UsedByDeepScanCache;
	static TMap<FName, FWidgetUsedByResult> UsedByFullScanCache;
	FWidgetUsedByAnalyzeOptions DirectOnlyOptions;
	DirectOnlyOptions.bIncludeCodeScan = false;
	DirectOnlyOptions.bIncludeTableScan = false;
	const FWidgetUsedByResult DirectOnlyResult = FWidgetUsedByAnalyzer::Analyze(AnalysisContext, DirectOnlyOptions);

	TSharedRef<SVerticalBox> ListBox = SNew(SVerticalBox);
	TSharedPtr<STextBlock> HeaderText;
	TSharedPtr<SHorizontalBox> SummaryBox;
	TSharedPtr<STextBlock> StatusText;
	TSharedPtr<SButton> DeepScanButton;
	TSharedPtr<SCheckBox> FullScanCheckBox;
	TSharedRef<bool, ESPMode::ThreadSafe> bScanRunning = MakeShared<bool, ESPMode::ThreadSafe>(false);

	auto SetLoadingContent = [ListBox](const FText& Message)
	{
		ListBox->ClearChildren();
		ListBox->AddSlot()
			.AutoHeight()
			.Padding(4.f, 8.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SThrobber)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Message)
				.ColorAndOpacity(FSlateColor(FLinearColor(0.78f, 0.78f, 0.78f)))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
			]
		];
	};

	auto AddSummaryBadge = [](
		const TSharedRef<SHorizontalBox>& TargetBox,
		const FString& Label,
		int32 Count,
		const FLinearColor& AccentColor)
	{
		TargetBox->AddSlot()
			.AutoWidth()
			.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SBorder)
			.Padding(FMargin(7.f, 3.f))
			.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
			.BorderBackgroundColor(FSlateColor(FLinearColor(AccentColor.R * 0.28f, AccentColor.G * 0.28f, AccentColor.B * 0.28f, 0.95f)))
			[
				SNew(STextBlock)
				.Text(FText::FromString(FString::Printf(TEXT("%s %d"), *Label, Count)))
				.ColorAndOpacity(FSlateColor(FLinearColor::White))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
			]
		];
	};

	auto AddEmptySectionText = [](const TSharedRef<SVerticalBox>& TargetBox, const FText& EmptyText)
	{
		TargetBox->AddSlot()
			.AutoHeight()
			.Padding(10.f, 0.f, 4.f, 8.f)
		[
			SNew(STextBlock)
			.Text(EmptyText)
			.ColorAndOpacity(FSlateColor(FLinearColor::Gray))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
		];
	};

	auto MakeUsedByActionButton = [](
		const FText& Label,
		const FText& ToolTip,
		const FLinearColor& ButtonColor,
		TFunction<FReply()> OnClicked) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.ContentPadding(FMargin(8.f, 3.f))
			.ButtonColorAndOpacity(FSlateColor(ButtonColor))
			.ToolTipText(ToolTip)
			.OnClicked_Lambda([OnClicked]()
			{
				return OnClicked ? OnClicked() : FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(Label)
				.ColorAndOpacity(FSlateColor(FLinearColor::White))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
			];
	};

	auto ExtractCppOwnerClassNameFromRow = [](const FWidgetUsedByEvidenceRow& Row) -> FString
	{
		FString OwnerClassName = FPaths::GetBaseFilename(Row.SourceLocation.FilePath);
		if (OwnerClassName.IsEmpty())
		{
			const int32 ExtensionIndex = Row.Title.Find(TEXT(".cpp:"), ESearchCase::IgnoreCase);
			if (ExtensionIndex != INDEX_NONE)
			{
				OwnerClassName = Row.Title.Left(ExtensionIndex);
			}
			else
			{
				const int32 HeaderExtensionIndex = Row.Title.Find(TEXT(".h:"), ESearchCase::IgnoreCase);
				if (HeaderExtensionIndex != INDEX_NONE)
				{
					OwnerClassName = Row.Title.Left(HeaderExtensionIndex);
				}
			}
		}

		OwnerClassName.TrimStartAndEndInline();
		if (!OwnerClassName.IsEmpty() && !OwnerClassName.StartsWith(TEXT("U")))
		{
			OwnerClassName = FString::Printf(TEXT("U%s"), *OwnerClassName);
		}
		return OwnerClassName;
	};

	auto MakeSimpleWidgetAssetName = [](FString ClassName) -> FString
	{
		ClassName.RemoveFromStart(TEXT("U"));
		ClassName.RemoveFromEnd(TEXT("_C"));
		ClassName.RemoveFromEnd(TEXT("Base"));
		return ClassName;
	};

	auto AddSection = [
		this,
		AddEmptySectionText,
		MakeUsedByActionButton,
		ExtractCppOwnerClassNameFromRow,
		MakeSimpleWidgetAssetName](
		const TSharedRef<SVerticalBox>& TargetBox,
		const FText& SectionTitle,
		const TArray<FWidgetUsedByEvidenceRow>& Rows,
		const FText& EmptyText,
		const bool bAllowCppClassAction)
	{
		TargetBox->AddSlot()
			.AutoHeight()
			.Padding(0.f, 10.f, 0.f, 4.f)
		[
			SNew(SSeparator)
			.Thickness(1.f)
			.ColorAndOpacity(FSlateColor(FLinearColor(0.22f, 0.22f, 0.22f)))
		];

		TargetBox->AddSlot()
			.AutoHeight()
			.Padding(0.f, 2.f, 0.f, 5.f)
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("UsedBySectionTitleFormat", "{0} ({1})"), SectionTitle, FText::AsNumber(Rows.Num())))
			.ColorAndOpacity(FSlateColor(FLinearColor::White))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
		];

		if (Rows.Num() == 0)
		{
			AddEmptySectionText(TargetBox, EmptyText);
			return;
		}

		for (const FWidgetUsedByEvidenceRow& Row : Rows)
		{
			const bool bCanFindCppClass = bAllowCppClassAction && Row.bHasSourceLocation && !ExtractCppOwnerClassNameFromRow(Row).IsEmpty();

			TargetBox->AddSlot()
				.AutoHeight()
				.Padding(2.f, 1.f)
			[
				SNew(SBorder)
				.Padding(FMargin(8.f, 5.f))
				.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
				.BorderBackgroundColor(FSlateColor(FLinearColor(0.075f, 0.075f, 0.075f, 1.f)))
				.ToolTipText(FText::FromString(Row.Detail))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(0.f, 0.f, 6.f, 0.f)
						[
							SNew(STextBlock)
							.Text(FText::FromString(Row.Category))
							.ColorAndOpacity(FSlateColor(Row.AccentColor))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						[
							SNew(STextBlock)
							.Text(FText::FromString(Row.Title))
							.ColorAndOpacity(FSlateColor(FLinearColor::White))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(8.f, 0.f, 0.f, 0.f)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(0.f, 0.f, bCanFindCppClass ? 5.f : 0.f, 0.f)
							[
								Row.bHasSourceLocation
									? MakeUsedByActionButton(
										LOCTEXT("UsedByOpenSourceAction", "Open"),
										LOCTEXT("UsedByOpenSourceTooltip", "Open the detected C++ source line."),
										FLinearColor(0.34f, 0.34f, 0.34f, 1.f),
										[Row]()
										{
											if (Row.SourceLocation.LineNumber > 0 && !Row.SourceLocation.FilePath.IsEmpty())
											{
												FString AbsoluteSourcePath = IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*Row.SourceLocation.FilePath);
												FPaths::NormalizeFilename(AbsoluteSourcePath);
												FSourceCodeNavigation::OpenSourceFile(AbsoluteSourcePath, Row.SourceLocation.LineNumber, 1);
											}
											return FReply::Handled();
										})
									: MakeUsedByActionButton(
										LOCTEXT("UsedByFindWidgetAction", "Find Widget"),
										LOCTEXT("UsedByFindWidgetTooltip", "Find this widget asset in the Content Browser."),
										FLinearColor(0.30f, 0.30f, 0.30f, 1.f),
										[Row]()
										{
											if (Row.bHasAsset)
											{
												FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
												TArray<FAssetData> AssetsToSync;
												AssetsToSync.Add(Row.AssetData);
												ContentBrowserModule.Get().SyncBrowserToAssets(AssetsToSync, false, true);
											}
											return FReply::Handled();
										})
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								bCanFindCppClass
									? MakeUsedByActionButton(
										LOCTEXT("UsedByFindDerivedWidgetAction", "Find Widget"),
										LOCTEXT("UsedByFindDerivedWidgetTooltip", "Find widget assets derived from the C++ owner class of this source file."),
										FLinearColor(0.30f, 0.30f, 0.30f, 1.f),
										[this, Row, ExtractCppOwnerClassNameFromRow, MakeSimpleWidgetAssetName]()
										{
											const FString OwnerClassName = ExtractCppOwnerClassNameFromRow(Row);
											SearchDerivedWidgetBlueprintsInContentBrowser(OwnerClassName, MakeSimpleWidgetAssetName(OwnerClassName));
											return FReply::Handled();
										})
									: SNullWidget::NullWidget
							]
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 2.f, 0.f, 0.f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Row.Detail))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.62f, 0.62f, 0.62f)))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.AutoWrapText(true)
					]
				]
			];
		}
	};

	auto RenderResult = [
		ListBox,
		AddSummaryBadge,
		AddSection,
		WidgetPath = WidgetBP->GetPathName()](
			const FWidgetUsedByResult& Result,
			TWeakPtr<STextBlock> WeakHeaderText,
			TWeakPtr<SHorizontalBox> InWeakSummaryBox,
			TWeakPtr<STextBlock> WeakStatusText,
			const FText& StatusMessage,
			const FLinearColor& StatusColor)
	{
		ListBox->ClearChildren();
		AddSection(ListBox, LOCTEXT("UsedByDirectAssetSection", "Direct Asset References"), Result.DirectAssetRows, LOCTEXT("UsedByNoDirectReferences", "No direct asset references were found."), false);
		AddSection(ListBox, LOCTEXT("UsedByCppSection", "C++ Dynamic / Path References"), Result.CodeRows, LOCTEXT("UsedByNoCppReferences", "No C++ path or dynamic creation evidence was found."), true);
		AddSection(ListBox, LOCTEXT("UsedByTableSection", "Table / Text Path References"), Result.TableRows, LOCTEXT("UsedByNoTableReferences", "No table or text path evidence was found."), false);
		AddSection(ListBox, LOCTEXT("UsedByInferredSection", "Inferred Name Matches"), Result.InferredRows, LOCTEXT("UsedByNoInferredReferences", "No inferred name matches were found."), false);

		if (TSharedPtr<STextBlock> PinnedHeaderText = WeakHeaderText.Pin())
		{
			PinnedHeaderText->SetText(FText::FromString(WidgetPath));
		}

		if (TSharedPtr<SHorizontalBox> PinnedSummaryBox = InWeakSummaryBox.Pin())
		{
			PinnedSummaryBox->ClearChildren();
			AddSummaryBadge(PinnedSummaryBox.ToSharedRef(), TEXT("Asset"), Result.DirectAssetRows.Num(), FLinearColor(0.45f, 0.75f, 1.0f));
			AddSummaryBadge(PinnedSummaryBox.ToSharedRef(), TEXT("C++"), Result.CodeRows.Num(), FLinearColor(0.95f, 0.62f, 0.25f));
			AddSummaryBadge(PinnedSummaryBox.ToSharedRef(), TEXT("Table"), Result.TableRows.Num(), FLinearColor(0.55f, 0.9f, 0.55f));
			AddSummaryBadge(PinnedSummaryBox.ToSharedRef(), TEXT("Inferred"), Result.InferredRows.Num(), FLinearColor(0.65f, 0.65f, 0.65f));
		}

		if (TSharedPtr<STextBlock> PinnedStatusText = WeakStatusText.Pin())
		{
			PinnedStatusText->SetText(StatusMessage);
			PinnedStatusText->SetColorAndOpacity(FSlateColor(StatusColor));
		}
	};

	TSharedRef<SWindow> NewWindow = SNew(SWindow)
		.Title(FText::Format(
			LOCTEXT("UsedByWindowTitle", "Used By - {0}"),
			FText::FromString(WidgetBP->GetName())))
		.ClientSize(FVector2D(760.f, 560.f))
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		[
			SNew(SBorder)
			.Padding(10.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 6.f)
				[
					SAssignNew(HeaderText, STextBlock)
					.Text(FText::FromString(WidgetBP->GetPathName()))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 8.f)
				[
					SAssignNew(SummaryBox, SHorizontalBox)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 8.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SAssignNew(StatusText, STextBlock)
						.Text(LOCTEXT("UsedByDirectOnlyStatus", "Direct references loaded. Use Deep Scan for C++/table evidence."))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.72f, 0.72f, 0.72f)))
						.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(8.f, 0.f, 0.f, 0.f)
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
						.BorderBackgroundColor(FLinearColor(0.3f, 0.3f, 0.3f, 0.5f))
						.Padding(FMargin(2))
						[
							SAssignNew(DeepScanButton, SButton)
							.ButtonStyle(FAppStyle::Get(), "FlatButton")
							.ContentPadding(FMargin(8.f, 3.f))
							.ToolTipText(LOCTEXT("UsedByDeepScanTooltip", "Scan C++ and text evidence. Enable Full to include project plugins and Content text files."))
							[
								SNew(STextBlock)
								.Text(LOCTEXT("UsedByDeepScanButton", "Run Scan"))
								.ColorAndOpacity(FSlateColor(FLinearColor(0.85f, 0.85f, 0.85f)))
								.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
							]
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(6.f, 0.f, 0.f, 0.f)
					[
						SNew(SHorizontalBox)
						.ToolTipText(LOCTEXT("UsedByFullScanTooltip", "When enabled, Deep Scan includes project Source, Plugins, Config, and Content text files."))
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SAssignNew(FullScanCheckBox, SCheckBox)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(4.f, 0.f, 0.f, 0.f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("UsedByFullScanCheckLabel", "Full range"))
							.ColorAndOpacity(FSlateColor(FLinearColor(0.72f, 0.72f, 0.72f)))
							.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						]
					]
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						ListBox
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 8.f, 0.f, 0.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 0.f, 0.f, 5.f)
					[
						SNew(SSeparator)
						.Thickness(1.f)
						.ColorAndOpacity(FSlateColor(FLinearColor(0.22f, 0.22f, 0.22f)))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Text(LOCTEXT("UsedByStaticReferenceNote", "Direct asset refs come from Asset Registry. C++/table sections are static text evidence only; injected class arguments, runtime data, and non-text assets can still be missed. Use row action buttons to jump, sync, or search related widget classes."))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.62f, 0.62f, 0.62f)))
						.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
						.AutoWrapText(true)
					]
				]
			]
		];

	UsedByWindow = NewWindow;
	FSlateApplication::Get().AddWindow(NewWindow);

	TWeakPtr<SWindow> WeakWindow = NewWindow;
	TWeakPtr<STextBlock> WeakHeaderText = HeaderText;
	TWeakPtr<SHorizontalBox> WeakSummaryBox = SummaryBox;
	TWeakPtr<STextBlock> WeakStatusText = StatusText;
	TWeakPtr<SButton> WeakDeepScanButton = DeepScanButton;
	TWeakPtr<SCheckBox> WeakFullScanCheckBox = FullScanCheckBox;
	RenderResult(
		DirectOnlyResult,
		WeakHeaderText,
		WeakSummaryBox,
		WeakStatusText,
		LOCTEXT("UsedByDirectOnlyStatusRendered", "Direct references loaded. Click Deep Scan for C++/table evidence."),
		FLinearColor(0.72f, 0.72f, 0.72f));

	auto StartUsedByScan = [
		AnalysisContext,
		WeakWindow,
		WeakHeaderText,
		WeakSummaryBox,
		WeakStatusText,
		WeakDeepScanButton,
		WeakFullScanCheckBox,
		bScanRunning,
		RenderResult,
		SetLoadingContent](bool bFullScan) -> FReply
	{
		if (*bScanRunning)
		{
			return FReply::Handled();
		}

		TMap<FName, FWidgetUsedByResult>& TargetCache = bFullScan ? UsedByFullScanCache : UsedByDeepScanCache;
		if (const FWidgetUsedByResult* CachedResult = TargetCache.Find(AnalysisContext.CurrentPackageName))
		{
			RenderResult(
				*CachedResult,
				WeakHeaderText,
				WeakSummaryBox,
				WeakStatusText,
				bFullScan ? LOCTEXT("UsedByFullScanCached", "Full Scan result loaded from cache.") : LOCTEXT("UsedByDeepScanCached", "Deep Scan result loaded from cache."),
				FLinearColor(0.55f, 0.9f, 0.55f));
			return FReply::Handled();
		}

		*bScanRunning = true;
		if (TSharedPtr<SButton> PinnedButton = WeakDeepScanButton.Pin())
		{
			PinnedButton->SetEnabled(false);
		}
		if (TSharedPtr<SCheckBox> PinnedCheckBox = WeakFullScanCheckBox.Pin())
		{
			PinnedCheckBox->SetEnabled(false);
		}
		if (TSharedPtr<STextBlock> PinnedStatusText = WeakStatusText.Pin())
		{
			PinnedStatusText->SetText(bFullScan ? LOCTEXT("UsedByFullScanStarting", "Full Scan starting...") : LOCTEXT("UsedByDeepScanStarting", "Deep Scan starting..."));
			PinnedStatusText->SetColorAndOpacity(FSlateColor(FLinearColor(0.72f, 0.72f, 0.72f)));
		}
		SetLoadingContent(bFullScan ? LOCTEXT("UsedByFullScanAnalyzing", "Full Scan is scanning all C++ and table/text references...") : LOCTEXT("UsedByDeepScanAnalyzing", "Deep Scan is scanning likely C++ and table/text references..."));

		Async(EAsyncExecution::ThreadPool, [
			AnalysisContext,
			WeakWindow,
			WeakHeaderText,
			WeakSummaryBox,
			WeakStatusText,
			WeakDeepScanButton,
			WeakFullScanCheckBox,
			bScanRunning,
			RenderResult,
			bFullScan]()
		{
			FWidgetUsedByAnalyzeOptions ScanOptions;
			ScanOptions.bFullScan = bFullScan;
			FWidgetUsedByResult Result = FWidgetUsedByAnalyzer::Analyze(
				AnalysisContext,
				ScanOptions,
				[WeakStatusText](const FString& Message)
				{
					AsyncTask(ENamedThreads::GameThread, [WeakStatusText, Message]()
					{
						if (TSharedPtr<STextBlock> PinnedStatusText = WeakStatusText.Pin())
						{
							PinnedStatusText->SetText(FText::FromString(Message));
						}
					});
				});

			AsyncTask(ENamedThreads::GameThread, [
				AnalysisContext,
				WeakWindow,
				WeakHeaderText,
				WeakSummaryBox,
				WeakStatusText,
				WeakDeepScanButton,
				WeakFullScanCheckBox,
				bScanRunning,
				RenderResult,
				bFullScan,
				Result]()
			{
				*bScanRunning = false;
				if (TSharedPtr<SButton> PinnedButton = WeakDeepScanButton.Pin())
				{
					PinnedButton->SetEnabled(true);
				}
				if (TSharedPtr<SCheckBox> PinnedCheckBox = WeakFullScanCheckBox.Pin())
				{
					PinnedCheckBox->SetEnabled(true);
				}
				if (bFullScan)
				{
					UsedByFullScanCache.Add(AnalysisContext.CurrentPackageName, Result);
				}
				else
				{
					UsedByDeepScanCache.Add(AnalysisContext.CurrentPackageName, Result);
				}
				if (WeakWindow.IsValid())
				{
					RenderResult(
						Result,
						WeakHeaderText,
						WeakSummaryBox,
						WeakStatusText,
						bFullScan ? LOCTEXT("UsedByFullScanComplete", "Full Scan complete.") : LOCTEXT("UsedByDeepScanComplete", "Deep Scan complete."),
						FLinearColor(0.55f, 0.9f, 0.55f));
				}
			});
		});

		return FReply::Handled();
	};

	DeepScanButton->SetOnClicked(FOnClicked::CreateLambda([StartUsedByScan, WeakFullScanCheckBox]()
	{
		const bool bUseFullScan = WeakFullScanCheckBox.IsValid()
			&& WeakFullScanCheckBox.Pin()->IsChecked();
		return StartUsedByScan(bUseFullScan);
	}));
}

FString SBindWidgetPanel::BuildBindWidgetExportLine(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	// 분리된 모듈 위임
	if (ExportManager.IsValid())
	{
		return ExportManager->BuildBindWidgetExportLine(Node);
	}
	return FString();
}

void SBindWidgetPanel::UpdateExportBufferText()
{
	if (!ExportBufferTextBox.IsValid() || !ExportManager.IsValid())
	{
		return;
	}

	FString Buffer;
	auto GetNodeKey = [this](const TSharedPtr<FWidgetHierarchyNode>& Node) -> FString
	{
		return GetNodePersistentKey(Node);
	};

	// 현재 Export 모드에 따라 다른 텍스트 생성
	switch (Settings().ExportMode)
	{
	case EExportMode::Declarations:
		Buffer = ExportManager->GenerateExportText(RootNodes, GetNodeKey);
		break;

	case EExportMode::ForwardDecls:
		Buffer = ExportManager->GenerateForwardDeclarations(RootNodes, GetNodeKey);
		break;

	case EExportMode::NullChecks:
		{
			FString ClassName;
			if (UWidgetBlueprint* WidgetBP = GetWidgetBlueprint())
			{
				ClassName = WidgetBP->GetName();
			}
			Buffer = ExportManager->GenerateNullChecks(RootNodes, GetNodeKey, ClassName);
		}
		break;
	}

	ExportBufferTextBox->SetText(FText::FromString(Buffer));
}

void SBindWidgetPanel::CopyExportBufferToClipboard() const
{
	if (!ExportBufferTextBox.IsValid() || !ExportManager.IsValid())
	{
		return;
	}

	const FString Buffer = ExportBufferTextBox->GetText().ToString();
	ExportManager->CopyToClipboard(Buffer);
}

void SBindWidgetPanel::CopySelectedItemName() const
{
	const TSharedPtr<FWidgetHierarchyNode> SelectedNode = GetSingleSelectedNode();
	if (!SelectedNode.IsValid() || !CanCopySelectedItemName())
	{
		return;
	}

	const FString WidgetName = SelectedNode->WidgetName.ToString();
	if (WidgetName.IsEmpty())
	{
		return;
	}

	if (ExportManager.IsValid())
	{
		ExportManager->CopyToClipboard(WidgetName);
	}
	else
	{
		FPlatformApplicationMisc::ClipboardCopy(*WidgetName);
	}
}

void SBindWidgetPanel::CopyNodeNameToClipboard(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	const FString WidgetName = GetNameCopyWidgetName(Node);
	if (WidgetName.IsEmpty())
	{
		return;
	}

	if (ExportManager.IsValid())
	{
		ExportManager->CopyToClipboard(WidgetName);
	}
	else
	{
		FPlatformApplicationMisc::ClipboardCopy(*WidgetName);
	}
}

void SBindWidgetPanel::CopyNameCopySelectionToClipboard() const
{
	if (NameCopySelectedWidgetNames.Num() == 0)
	{
		return;
	}

	TArray<FString> SortedNames = NameCopySelectedWidgetNames.Array();
	SortedNames.Sort();
	const FString Buffer = FString::Join(SortedNames, LINE_TERMINATOR);
	if (ExportManager.IsValid())
	{
		ExportManager->CopyToClipboard(Buffer);
	}
	else
	{
		FPlatformApplicationMisc::ClipboardCopy(*Buffer);
	}
}


void SBindWidgetPanel::OpenSelectedAnimation() const
{
	const TSharedPtr<FWidgetHierarchyNode> SelectedNode = GetSingleSelectedNode();
	if (!SelectedNode.IsValid() || !CanOpenSelectedAnimation())
	{
		return;
	}

	OpenAnimationInEditor(SelectedNode->Animation.Get());
}

TSharedPtr<FWidgetHierarchyNode> SBindWidgetPanel::GetSingleSelectedNode() const
{
	if (!TreeView.IsValid())
	{
		return nullptr;
	}

	TArray<TSharedPtr<FWidgetHierarchyNode>> SelectedItems;
	TreeView->GetSelectedItems(SelectedItems);
	if (SelectedItems.Num() != 1)
	{
		return nullptr;
	}

	return SelectedItems[0];
}

bool SBindWidgetPanel::CanCopySelectedItemName() const
{
	const TSharedPtr<FWidgetHierarchyNode> SelectedNode = GetSingleSelectedNode();
	if (!SelectedNode.IsValid() || SelectedNode->bIsAnimationSeparator || SelectedNode->WidgetName.IsNone())
	{
		return false;
	}

	if (SelectedNode->bIsAnimation)
	{
		return true;
	}

	const EWidgetBindStatus BindStatus = SelectedNode->GetBindStatus();
	return BindStatus == EWidgetBindStatus::Missing
		|| BindStatus == EWidgetBindStatus::ClassMismatch
		|| BindStatus == EWidgetBindStatus::Optional;
}

bool SBindWidgetPanel::CanOpenSelectedAnimation() const
{
	const TSharedPtr<FWidgetHierarchyNode> SelectedNode = GetSingleSelectedNode();
	return SelectedNode.IsValid() && SelectedNode->bIsAnimation && SelectedNode->Animation.IsValid();
}

FText SBindWidgetPanel::GetParentNameLookupTooltipText(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid() || !Node->bHasParentNameLookupUsage)
	{
		return FText::GetEmpty();
	}

	const TArray<FSourceUsageLocation> Locations = CppData().ParentNameLookupUsageLocationsMap.FindRef(Node->WidgetName.ToString());
	if (Locations.Num() == 0)
	{
		return LOCTEXT("ParentCppBadgeTip", "This widget has Name Lookup usage from a parent native C++ class");
	}

	TSet<FString> FileNames;
	for (const FSourceUsageLocation& Location : Locations)
	{
		if (!Location.FilePath.IsEmpty())
		{
			FileNames.Add(FPaths::GetCleanFilename(Location.FilePath));
		}
	}

	TArray<FString> SortedFiles = FileNames.Array();
	SortedFiles.Sort();

	FString Tooltip = TEXT("Parent native C++ usage:");
	for (const FString& FileName : SortedFiles)
	{
		Tooltip += FString::Printf(TEXT("\n- %s"), *FileName);
	}
	return FText::FromString(Tooltip);
}

void SBindWidgetPanel::ClearExportSelection()
{
	if (ExportManager.IsValid())
	{
		ExportManager->ClearSelection();
	}
	UpdateExportBufferText();
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

void SBindWidgetPanel::ClearNameCopySelection()
{
	NameCopySelectedWidgetNames.Empty();
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}


void SBindWidgetPanel::SelectBoundWidgets()
{
	if (!ExportManager.IsValid())
	{
		return;
	}

	// 기존 선택 초기화
	ExportManager->ClearSelection();

	// Bound 상태인 위젯만 선택하는 재귀 함수
	TFunction<void(const TSharedPtr<FWidgetHierarchyNode>&)> SelectBoundRecursive;
	SelectBoundRecursive = [&](const TSharedPtr<FWidgetHierarchyNode>& Node)
	{
		if (!Node.IsValid())
		{
			return;
		}

		// Separator가 아닌 경우에만 선택 대상으로 고려
		if (!Node->bIsAnimationSeparator)
		{
			// Bound 상태만 선택 (Optional, Missing, NameLookup 제외)
			if (Node->GetBindStatus() == EWidgetBindStatus::Bound)
			{
				const FString Key = GetNodePersistentKey(Node);
				if (!Key.IsEmpty())
				{
					ExportManager->SetNodeSelected(Key, true);
				}
			}
		}

		// Children은 항상 처리 (separator의 children도 포함)
		for (const TSharedPtr<FWidgetHierarchyNode>& Child : Node->Children)
		{
			SelectBoundRecursive(Child);
		}
	};

	for (const TSharedPtr<FWidgetHierarchyNode>& Root : RootNodes)
	{
		SelectBoundRecursive(Root);
	}

	UpdateExportBufferText();
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

ECheckBoxState SBindWidgetPanel::GetExportCheckState(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	if (!Node.IsValid() || Node->bIsAnimationSeparator || !ExportManager.IsValid())
	{
		return ECheckBoxState::Unchecked;
	}

	const FString Key = GetNodePersistentKey(Node);
	return ExportManager->IsNodeSelected(Key) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SBindWidgetPanel::SetExportCheckState(ECheckBoxState NewState, const TSharedPtr<FWidgetHierarchyNode>& Node)
{
	if (!Node.IsValid() || Node->bIsAnimationSeparator || !ExportManager.IsValid())
	{
		return;
	}

	const FString Key = GetNodePersistentKey(Node);
	if (Key.IsEmpty())
	{
		return;
	}

	ExportManager->SetNodeSelected(Key, NewState == ECheckBoxState::Checked);
	UpdateExportBufferText();
}

FString SBindWidgetPanel::GetNameCopyWidgetName(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	const TSharedPtr<FWidgetHierarchyNode> SourceNode = ResolveSourceNode(Node);
	if (!SourceNode.IsValid()
		|| SourceNode->bIsAnimationSeparator
		|| SourceNode->bIsAnimation
		|| SourceNode->bIsLocalizationIssueRoot
		|| SourceNode->bIsLocalizationIssueGroup
		|| SourceNode->bMissingInUMG
		|| SourceNode->WidgetName.IsNone())
	{
		return FString();
	}

	if (SourceNode->bIsNestedWidgetTemplateChild)
	{
		return GetNestedTemplateOwnerNameText(*SourceNode);
	}

	return SourceNode->WidgetName.ToString();
}

bool SBindWidgetPanel::CanUseNameCopyNode(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	return !GetNameCopyWidgetName(Node).IsEmpty();
}

ECheckBoxState SBindWidgetPanel::GetNameCopyCheckState(const TSharedPtr<FWidgetHierarchyNode>& Node) const
{
	const FString WidgetName = GetNameCopyWidgetName(Node);
	return !WidgetName.IsEmpty() && NameCopySelectedWidgetNames.Contains(WidgetName)
		? ECheckBoxState::Checked
		: ECheckBoxState::Unchecked;
}

void SBindWidgetPanel::SetNameCopyCheckState(ECheckBoxState NewState, const TSharedPtr<FWidgetHierarchyNode>& Node)
{
	const FString WidgetName = GetNameCopyWidgetName(Node);
	if (WidgetName.IsEmpty())
	{
		return;
	}

	if (NewState == ECheckBoxState::Checked)
	{
		NameCopySelectedWidgetNames.Add(WidgetName);
	}
	else
	{
		NameCopySelectedWidgetNames.Remove(WidgetName);
	}

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}


bool SBindWidgetPanel::ShouldShowNode(TSharedPtr<FWidgetHierarchyNode> Node) const
{
	if (TreeFilter.IsValid())
	{
		return TreeFilter->ShouldShowNode(Node);
	}
	return false;
}

void SBindWidgetPanel::OpenSettingsWindow()
{
	// Check if window exists (TWeakPtr auto-clears when window is destroyed)
	TSharedPtr<SWindow> PinnedWindow = SettingsWindow.Pin();
	if (PinnedWindow.IsValid())
	{
		PinnedWindow->BringToFront();
		return;
	}

	// Create new window
	TSharedRef<SWindow> NewWindow = SNew(SWindow)
		.Title(LOCTEXT("SettingsWindowTitle", "BindWidget Visualizer Settings"))
		.ClientSize(FVector2D(450, 900))
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		[
			CreateSettingsContent()
		];

	SettingsWindow = NewWindow;
	FSlateApplication::Get().AddWindow(NewWindow);
}

TSharedRef<SWidget> SBindWidgetPanel::CreateColorRow(const FText& Label, FLinearColor& ColorRef)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 3.f, 0.f)
		.VAlign(VAlign_Center)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([&ColorRef]() { return ColorRef; })
			.Padding(0.f)
			[
				SNew(SBox)
				.WidthOverride(15.f)
				.HeightOverride(15.f)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 12.f, 0.f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(Label)
			.MinDesiredWidth(100.f)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 12.f, 0.f)
		.VAlign(VAlign_Center)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([&ColorRef]() { return ColorRef; })
			.Padding(0.f)
			[
				SNew(SBox)
				.WidthOverride(40.f)
				.HeightOverride(20.f)
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.Padding(0.f)
		[
			SNew(SHorizontalBox)
			// R
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(2.f, 0.f)
			[
				SNew(SNumericEntryBox<float>)
				.Value_Lambda([&ColorRef]() { return ColorRef.R; })
				.OnValueChanged_Lambda([&ColorRef](float NewValue)
				{
					ColorRef.R = FMath::Clamp(NewValue, 0.0f, 1.0f);
				})
				.Label()
				[
					SNew(STextBlock).Text(LOCTEXT("R", "R"))
				]
				.AllowSpin(true)
				.MinValue(0.0f)
				.MaxValue(1.0f)
				.MinSliderValue(0.0f)
				.MaxSliderValue(1.0f)
				.Delta(0.01f)
			]
			// G
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(2.f, 0.f)
			[
				SNew(SNumericEntryBox<float>)
				.Value_Lambda([&ColorRef]() { return ColorRef.G; })
				.OnValueChanged_Lambda([&ColorRef](float NewValue)
				{
					ColorRef.G = FMath::Clamp(NewValue, 0.0f, 1.0f);
				})
				.Label()
				[
					SNew(STextBlock).Text(LOCTEXT("G", "G"))
				]
				.AllowSpin(true)
				.MinValue(0.0f)
				.MaxValue(1.0f)
				.MinSliderValue(0.0f)
				.MaxSliderValue(1.0f)
				.Delta(0.01f)
			]
			// B
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(2.f, 0.f)
			[
				SNew(SNumericEntryBox<float>)
				.Value_Lambda([&ColorRef]() { return ColorRef.B; })
				.OnValueChanged_Lambda([&ColorRef](float NewValue)
				{
					ColorRef.B = FMath::Clamp(NewValue, 0.0f, 1.0f);
				})
				.Label()
				[
					SNew(STextBlock).Text(LOCTEXT("B", "B"))
				]
				.AllowSpin(true)
				.MinValue(0.0f)
				.MaxValue(1.0f)
				.MinSliderValue(0.0f)
				.MaxSliderValue(1.0f)
				.Delta(0.01f)
			]
		];
}

TSharedRef<SWidget> SBindWidgetPanel::CreateSettingsContent()
{
	return SNew(SVerticalBox)

			// Header
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 16.f, 16.f, 8.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SettingsHeader", "Colors & Filters"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
			]

			// Color Settings
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 8.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ColorSettings", "Status Colors (RGB: 0.0 - 1.0):"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
			]

			// Bound Color
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				CreateColorRow(LOCTEXT("BoundColorLabel", "Bound"), Settings().BoundColor)
			]

			// Missing Color
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				CreateColorRow(LOCTEXT("MissingColorLabel", "Missing"), Settings().MissingColor)
			]

			// Optional Color
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				CreateColorRow(LOCTEXT("OptionalColorLabel", "Optional"), Settings().OptionalColor)
			]

			// NameLookup Color
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				CreateColorRow(LOCTEXT("NameLookupColorLabel", "Name Lookup"), Settings().NameLookupColor)
			]

			// Separator - Visibility Settings
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 16.f, 16.f, 8.f)
			[
				SNew(SSeparator)
			]

			// Visibility Typography Settings
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 8.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("VisTypoSettings", "Visibility Typography:"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
			]

			// Hidden Opacity
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 12.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Settings().HiddenOpacityLabel", "Hidden Opacity"))
					.MinDesiredWidth(120.f)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(SNumericEntryBox<float>)
					.Value_Lambda([]() { return Settings().HiddenOpacity; })
					.OnValueChanged_Lambda([](float NewValue) { Settings().HiddenOpacity = FMath::Clamp(NewValue, 0.1f, 1.0f); })
					.AllowSpin(true)
					.MinValue(0.1f)
					.MaxValue(1.0f)
					.MinSliderValue(0.1f)
					.MaxSliderValue(1.0f)
					.Delta(0.05f)
				]
			]

			// Collapsed Opacity
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 12.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Settings().CollapsedOpacityLabel", "Collapsed Opacity"))
					.MinDesiredWidth(120.f)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(SNumericEntryBox<float>)
					.Value_Lambda([]() { return Settings().CollapsedOpacity; })
					.OnValueChanged_Lambda([](float NewValue) { Settings().CollapsedOpacity = FMath::Clamp(NewValue, 0.1f, 1.0f); })
					.AllowSpin(true)
					.MinValue(0.1f)
					.MaxValue(1.0f)
					.MinSliderValue(0.1f)
					.MaxSliderValue(1.0f)
					.Delta(0.05f)
				]
			]

			// Collapsed Italic
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([]() { return Settings().bCollapsedItalic ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([](ECheckBoxState NewState) { Settings().bCollapsedItalic = (NewState == ECheckBoxState::Checked); })
				[
					SNew(STextBlock)
					.Text(LOCTEXT("CollapsedItalicLabel", "Collapsed uses Italic font"))
				]
			]

			// Show HitTest Tag
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([]() { return Settings().bShowHitTestTag ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([](ECheckBoxState NewState) { Settings().bShowHitTestTag = (NewState == ECheckBoxState::Checked); })
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ShowHitTestTagLabel", "Show HT/SHT tags"))
				]
			]

			// HitTest Tag Color
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				CreateColorRow(LOCTEXT("HitTestTagColorLabel", "HT/SHT Tag Color"), Settings().HitTestInvisibleColor)
			]

			// Background Colors Section
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 12.f, 16.f, 4.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("VisBgColorSettings", "Parent Influence Background:"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
			]

			// Parent Hidden Background Color
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				CreateColorRow(LOCTEXT("ParentHiddenBgColorLabel", "Parent Hidden"), Settings().ParentHiddenBgColor)
			]

			// Parent Hit Blocked Background Color
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				CreateColorRow(LOCTEXT("ParentHitBlockedBgColorLabel", "Parent HitTest Off"), Settings().ParentHitBlockedBgColor)
			]

			// Separator
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 16.f, 16.f, 8.f)
			[
				SNew(SSeparator)
			]

			// Filter Settings
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 8.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FilterSettings", "Visibility Filters:"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
			]

			// Show Bound
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bFilterShowBound ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bFilterShowBound = (NewState == ECheckBoxState::Checked);
					MarkUserInteraction();
					RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
					if (TreeView.IsValid())
					{
						TreeView->RequestTreeRefresh();
					}
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FilterBound", "Show Bound widgets"))
				]
			]

			// Show Missing
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bFilterShowMissing ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bFilterShowMissing = (NewState == ECheckBoxState::Checked);
					MarkUserInteraction();
					RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
					if (TreeView.IsValid())
					{
						TreeView->RequestTreeRefresh();
					}
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FilterMissing", "Show Missing widgets"))
				]
			]

			// Show Optional
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bFilterShowOptional ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bFilterShowOptional = (NewState == ECheckBoxState::Checked);
					MarkUserInteraction();
					RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
					if (TreeView.IsValid())
					{
						TreeView->RequestTreeRefresh();
					}
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FilterOptional", "Show Optional widgets"))
				]
			]

			// Show Name Lookup
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bFilterShowNameLookup ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bFilterShowNameLookup = (NewState == ECheckBoxState::Checked);
					MarkUserInteraction();
					RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
					if (TreeView.IsValid())
					{
						TreeView->RequestTreeRefresh();
					}
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FilterNameLookup", "Show Name Lookup widgets"))
				]
			]

			// Show Normal
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bFilterShowNormal ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bFilterShowNormal = (NewState == ECheckBoxState::Checked);
					MarkUserInteraction();
					RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
					if (TreeView.IsValid())
					{
						TreeView->RequestTreeRefresh();
					}
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FilterNormal", "Show Normal widgets"))
				]
			]

			// Show Inherited
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bShowInheritedWidgets ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bShowInheritedWidgets = (NewState == ECheckBoxState::Checked);
					MarkUserInteraction();
					RebuildSearchMatchesAndVisibility(!SearchTextLower.IsEmpty());
					if (TreeView.IsValid())
					{
						TreeView->RequestTreeRefresh();
					}
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FilterInherited", "Show inherited widgets"))
				]
			]

			// Include Parent C++
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bIncludeParentCpp ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bIncludeParentCpp = (NewState == ECheckBoxState::Checked);
					if (Analyzer.IsValid())
					{
						Analyzer->InvalidateCache();
					}
					MarkUserInteraction();
					AnalyzeCppCode();
					RefreshWidgetTree();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FilterParentCpp", "Include parent C++ analysis"))
				]
			]

			// Show Widget Type
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bShowWidgetType ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bShowWidgetType = (NewState == ECheckBoxState::Checked);
					MarkUserInteraction();
					RefreshWidgetTree();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ShowWidgetType", "Show widget type in tree rows"))
				]
			]

			// Separator
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 16.f, 16.f, 8.f)
			[
				SNew(SSeparator)
			]

			// Log Settings
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f, 8.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("LogSettings", "Log Settings:"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
			]

			// Enable Debug Logs
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(24.f, 4.f, 16.f, 4.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return Settings().bEnableDebugLogs ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Settings().bEnableDebugLogs = (NewState == ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("EnableDebugLogs", "Enable Debug Logs (Variable Mappings, Slot Patterns, etc.)"))
				]
			]

			// Spacer
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SSpacer)
			]

			// Close button
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(16.f)
			.HAlign(HAlign_Right)
			[
				SNew(SButton)
				.Text(LOCTEXT("CloseSettings", "Close"))
				.OnClicked_Lambda([this]()
				{
					TSharedPtr<SWindow> PinnedWindow = SettingsWindow.Pin();
					if (PinnedWindow.IsValid())
					{
						PinnedWindow->RequestDestroyWindow();
					}
					return FReply::Handled();
				})
			];
}

#undef LOCTEXT_NAMESPACE
