#if WITH_DEV_AUTOMATION_TESTS

#include "Analysis/CompositeCppPatternDetector.h"
#include "Analysis/UEDefaultPatternDetector.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Misc/AutomationTest.h"
#include "SBindWidgetPanel.h"
#include "Tree/WidgetTreeBuilder.h"
#include "Utils/CppParserUtils.h"

namespace
{
	const FWidgetUsageInfo* FindUsage(
		const FCppAnalysisResult& Result,
		const FString& WidgetName,
		EWidgetUsageType UsageType)
	{
		return Result.WidgetUsages.FindByPredicate(
			[&](const FWidgetUsageInfo& Usage)
			{
				return Usage.WidgetKey == WidgetName && Usage.UsageType == UsageType;
			});
	}

	const FDynamicWidgetUsageInfo* FindDynamicUsage(
		const FCppAnalysisResult& Result,
		const FString& ContainerName,
		const FString& WidgetTypeName)
	{
		return Result.DynamicWidgetUsages.FindByPredicate(
			[&](const FDynamicWidgetUsageInfo& Usage)
			{
				return Usage.ContainerName == ContainerName
					&& Usage.WidgetTypeName == WidgetTypeName;
			});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGenericBindWidgetVisualizerStandardLookupTest,
	"GenericEditorTools.BindWidgetVisualizer.Patterns.StandardNameLookups",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGenericBindWidgetVisualizerStandardLookupTest::RunTest(const FString& Parameters)
{
	const FString Source =
		TEXT("const FName ConfirmName(TEXT(\"ConfirmButton\"));\r\n")
		TEXT("static const FName CancelName = TEXT(\"CancelButton\");\r\n")
		TEXT("static const FName TypedName = FName(TEXT(\"TypedButton\"));\r\n")
		TEXT("\r\n")
		TEXT("GetWidgetFromName(TEXT(\"DirectButton\"));\r\n")
		TEXT("GetWidgetFromName(FName(TEXT(\"InlineButton\")));\r\n")
		TEXT("GetWidgetFromName(ConfirmName);\r\n")
		TEXT("WidgetTree->FindWidget(TEXT(\"TreeButton\"));\r\n")
		TEXT("WidgetTree->FindWidget<UButton>(TypedName);\r\n")
		TEXT("WidgetTree->FindWidget(CancelName);\r\n")
		TEXT("InventoryGridContainer = Cast<USizeBox>(GetWidgetFromName(FName(\"InventoryGridContainer\")));\r\n");

	FUEDefaultPatternDetector Detector;
	const TSet<FString> NoBindWidgetNames;
	const FCppAnalysisResult Result = Detector.Analyze(Source, &NoBindWidgetNames);

	TestEqual(TEXT("All seven supported lookup forms are detected"), Result.WidgetUsages.Num(), 7);
	const FWidgetUsageInfo* Direct = FindUsage(Result, TEXT("DirectButton"), EWidgetUsageType::NameLookup);
	TestNotNull(TEXT("TEXT literal lookup"), Direct);
	if (Direct)
	{
		TestEqual(TEXT("CRLF line number remains one-based"), Direct->LineNumber, 5);
		TestEqual(TEXT("GetWidgetFromName kind"), Direct->LookupFunction, FString(TEXT("GetWidgetFromName")));
	}

	TestNotNull(TEXT("Inline FName lookup"), FindUsage(Result, TEXT("InlineButton"), EWidgetUsageType::NameLookup));
	TestNotNull(TEXT("Constructor-style const FName lookup"), FindUsage(Result, TEXT("ConfirmButton"), EWidgetUsageType::NameLookup));
	TestNotNull(TEXT("Assignment-style const FName lookup"), FindUsage(Result, TEXT("CancelButton"), EWidgetUsageType::NameLookup));

	const FWidgetUsageInfo* Typed = FindUsage(Result, TEXT("TypedButton"), EWidgetUsageType::NameLookup);
	TestNotNull(TEXT("Typed WidgetTree lookup"), Typed);
	if (Typed)
	{
		TestEqual(TEXT("Typed lookup expected class"), Typed->ExplicitType, FString(TEXT("UButton")));
	}

	const FWidgetUsageInfo* CastLookup = FindUsage(Result, TEXT("InventoryGridContainer"), EWidgetUsageType::NameLookup);
	TestNotNull(TEXT("FName ANSI literal inside Cast lookup"), CastLookup);
	if (CastLookup)
	{
		TestEqual(TEXT("Enclosing Cast supplies the expected class"), CastLookup->ExplicitType, FString(TEXT("USizeBox")));
		TestEqual(TEXT("Cast lookup line remains one-based"), CastLookup->LineNumber, 11);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGenericBindWidgetVisualizerPatternBoundaryTest,
	"GenericEditorTools.BindWidgetVisualizer.Patterns.GenericBoundaries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGenericBindWidgetVisualizerPatternBoundaryTest::RunTest(const FString& Parameters)
{
	const FString Source =
		TEXT("const FName ValidName(TEXT(\"ConstWidget\"));\n")
		TEXT("// GetWidgetFromName(TEXT(\"LineCommentWidget\"));\n")
		TEXT("/* WidgetTree->FindWidget(TEXT(\"BlockCommentWidget\")); */\n")
		TEXT("FName DynamicName = BuildWidgetName();\n")
		TEXT("GetWidgetFromName(DynamicName);\n")
		TEXT("OtherWidget->GetWidgetFromName(TEXT(\"OtherReceiver\"));\n")
		TEXT("OtherWidget->WidgetTree->FindWidget(TEXT(\"NestedOtherReceiver\"));\n")
		TEXT("GetObj<UWidget>(TEXT(\"LegacyGetObj\"));\n")
		TEXT("GET_OBJ(LegacyMacro, UWidget, TEXT(\"LegacyMacroWidget\"));\n")
		TEXT("CreateUI(TEXT(\"LegacySlot\"));\n")
		TEXT("return GetWidgetFromName(TEXT(\"ReturnWidget\"));\n")
		TEXT("return WidgetTree->FindWidget<UButton>(TEXT(\"ReturnTreeWidget\"));\n")
		TEXT("this->GetWidgetFromName(FName(TEXT(\"ThisWidget\")));\n")
		TEXT("this->WidgetTree->FindWidget(TEXT(\"ThisTreeWidget\"));\n")
		TEXT("GetWidgetFromName(ValidName);\n")
		TEXT("const FName AmbiguousName(TEXT(\"FirstWidget\"));\n")
		TEXT("const FName AmbiguousName(TEXT(\"SecondWidget\"));\n")
		TEXT("GetWidgetFromName(AmbiguousName);\n");

	FUEDefaultPatternDetector Detector;
	const FCppAnalysisResult Result = Detector.Analyze(Source);
	const TArray<FString> AcceptedNames =
	{
		TEXT("ReturnWidget"), TEXT("ReturnTreeWidget"), TEXT("ThisWidget"), TEXT("ThisTreeWidget"), TEXT("ConstWidget")
	};
	for (const FString& AcceptedName : AcceptedNames)
	{
		TestNotNull(
			*FString::Printf(TEXT("Accepted standard lookup: %s"), *AcceptedName),
			FindUsage(Result, AcceptedName, EWidgetUsageType::NameLookup));
	}

	const TArray<FString> RejectedNames =
	{
		TEXT("LineCommentWidget"), TEXT("BlockCommentWidget"), TEXT("OtherReceiver"),
		TEXT("NestedOtherReceiver"), TEXT("LegacyGetObj"), TEXT("LegacyMacroWidget"), TEXT("LegacySlot"),
		TEXT("FirstWidget"), TEXT("SecondWidget")
	};
	for (const FString& RejectedName : RejectedNames)
	{
		TestNull(
			*FString::Printf(TEXT("Rejected comment, foreign receiver, dynamic, or ambiguous lookup: %s"), *RejectedName),
			FindUsage(Result, RejectedName, EWidgetUsageType::NameLookup));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGenericBindWidgetVisualizerDynamicUsageTest,
	"GenericEditorTools.BindWidgetVisualizer.Patterns.StandardDynamicWidgetUsages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGenericBindWidgetVisualizerDynamicUsageTest::RunTest(const FString& Parameters)
{
	const FString Source =
		TEXT("UInventoryEntry* Entry = CreateWidget<UInventoryEntry>(GetWorld());\n")
		TEXT("InventoryList->AddChildToVerticalBox(Entry);\n")
		TEXT("InventoryList->AddChild(CreateWidget<UInlineEntry>(GetWorld()));\n")
		TEXT("auto* Constructed = WidgetTree->ConstructWidget<UConstructedEntry>();\n")
		TEXT("this->InventoryList.Get()->AddChild(Constructed);\n")
		TEXT("TObjectPtr<UDetailsPanel> Details = NewObject<UDetailsPanel>(this);\n")
		TEXT("DetailsBorder->SetContent(Details);\n")
		TEXT("OtherObject->InventoryList->AddChild(CreateWidget<UForeignEntry>(GetWorld()));\n")
		TEXT("UnknownContainer->AddChild(CreateWidget<UUnknownEntry>(GetWorld()));\n")
		TEXT("InventoryList->AddChild(RuntimeWidget);\n")
		TEXT("UFirstEntry* Ambiguous = CreateWidget<UFirstEntry>(GetWorld());\n")
		TEXT("Ambiguous = CreateWidget<USecondEntry>(GetWorld());\n")
		TEXT("InventoryList->AddChild(Ambiguous);\n")
		TEXT("// InventoryList->AddChild(CreateWidget<UCommentEntry>(GetWorld()));\n")
		TEXT("CreateUI<ULegacyEntry>(this, InventoryList);\n");

	const TSet<FString> BindWidgetNames = { TEXT("InventoryList"), TEXT("DetailsBorder") };
	const FCppAnalysisResult Result = FUEDefaultPatternDetector().Analyze(Source, &BindWidgetNames);

	TestEqual(TEXT("Only statically identifiable standard additions are reported"), Result.DynamicWidgetUsages.Num(), 4);
	const FDynamicWidgetUsageInfo* Local = FindDynamicUsage(Result, TEXT("InventoryList"), TEXT("UInventoryEntry"));
	TestNotNull(TEXT("Typed local passed to AddChildTo*"), Local);
	if (Local)
	{
		TestEqual(TEXT("Dynamic usage line is one-based"), Local->LineNumber, 2);
		TestEqual(TEXT("Specific AddChildTo method is retained"), Local->MethodName, FString(TEXT("AddChildToVerticalBox")));
	}
	TestNotNull(TEXT("Direct CreateWidget argument"), FindDynamicUsage(Result, TEXT("InventoryList"), TEXT("UInlineEntry")));
	TestNotNull(TEXT("WidgetTree ConstructWidget variable"), FindDynamicUsage(Result, TEXT("InventoryList"), TEXT("UConstructedEntry")));
	TestNotNull(TEXT("TObjectPtr passed to SetContent"), FindDynamicUsage(Result, TEXT("DetailsBorder"), TEXT("UDetailsPanel")));
	TestNull(TEXT("Foreign receiver is rejected"), FindDynamicUsage(Result, TEXT("InventoryList"), TEXT("UForeignEntry")));
	TestNull(TEXT("Unknown container is rejected"), FindDynamicUsage(Result, TEXT("UnknownContainer"), TEXT("UUnknownEntry")));
	TestNull(TEXT("Untyped runtime expression is not guessed"), FindDynamicUsage(Result, TEXT("InventoryList"), TEXT("UWidget")));
	TestNull(TEXT("Ambiguous variable type is not guessed"), FindDynamicUsage(Result, TEXT("InventoryList"), TEXT("UFirstEntry")));
	TestNull(TEXT("Commented addition is rejected"), FindDynamicUsage(Result, TEXT("InventoryList"), TEXT("UCommentEntry")));
	TestNull(TEXT("Legacy CreateUI remains unsupported"), FindDynamicUsage(Result, TEXT("InventoryList"), TEXT("ULegacyEntry")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGenericBindWidgetVisualizerOwnerRangeTest,
	"GenericEditorTools.BindWidgetVisualizer.Source.OwnerRanges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGenericBindWidgetVisualizerOwnerRangeTest::RunTest(const FString& Parameters)
{
	const FString Source =
		TEXT("void UCurrentWidget::Refresh()\n")
		TEXT("{\n    GetWidgetFromName(TEXT(\"Mine\"));\n}\n")
		TEXT("void UOtherWidget::Refresh()\n")
		TEXT("{\n    GetWidgetFromName(TEXT(\"Other\"));\n}\n")
		TEXT("void UOtherWidget::Conditional()\n")
		TEXT("{\n    if (UCurrentWidget::CanUse())\n    {\n        GetWidgetFromName(TEXT(\"StaticCallLeak\"));\n    }\n}\n");

	const FString OwnedSource = FCppParserUtils::ExtractCodeForOwner(Source, TEXT("UCurrentWidget"), false);
	const FCppAnalysisResult Result = FUEDefaultPatternDetector().Analyze(OwnedSource);
	TestNotNull(TEXT("The requested class method is analyzed"), FindUsage(Result, TEXT("Mine"), EWidgetUsageType::NameLookup));
	TestNull(TEXT("A second class in the same cpp is excluded"), FindUsage(Result, TEXT("Other"), EWidgetUsageType::NameLookup));
	TestNull(TEXT("A static call inside another class method is excluded"), FindUsage(Result, TEXT("StaticCallLeak"), EWidgetUsageType::NameLookup));

	const FString Header =
		TEXT("class SAMPLE_API UCurrentWidget : public UUserWidget\n")
		TEXT("{ void Inline() { GetWidgetFromName(TEXT(\"HeaderMine\")); } };\n")
		TEXT("class UOtherWidget { void Inline() { GetWidgetFromName(TEXT(\"HeaderOther\")); } };\n");
	const FString OwnedHeader = FCppParserUtils::ExtractCodeForOwner(Header, TEXT("UCurrentWidget"), true);
	const FCppAnalysisResult HeaderResult = FUEDefaultPatternDetector().Analyze(OwnedHeader);
	TestNotNull(TEXT("The requested header class body is analyzed"), FindUsage(HeaderResult, TEXT("HeaderMine"), EWidgetUsageType::NameLookup));
	TestNull(TEXT("A second header class is excluded"), FindUsage(HeaderResult, TEXT("HeaderOther"), EWidgetUsageType::NameLookup));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGenericBindWidgetVisualizerCompositionTest,
	"GenericEditorTools.BindWidgetVisualizer.Patterns.GenericComposition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGenericBindWidgetVisualizerCompositionTest::RunTest(const FString& Parameters)
{
	FCompositeCppPatternDetector Composite;
	TestEqual(TEXT("Only the standard UE detector is registered"), Composite.GetDetectorCount(), 1);
	const TArray<FString> Names = Composite.GetActiveDetectorNames();
	TestEqual(TEXT("The detector is UE Default"), Names.Num() == 1 ? Names[0] : FString(), FString(TEXT("UE Default")));

	TestEqual(
		TEXT("UButton resolves by its exact C++ name"),
		FWidgetTreeBuilder::ResolveNativeWidgetClassFromCppName(TEXT("UButton")),
		UButton::StaticClass());
	TestNull(
		TEXT("A non-widget type is rejected"),
		FWidgetTreeBuilder::ResolveNativeWidgetClassFromCppName(TEXT("UObject")));

	const TSharedRef<SBindWidgetPanel> Panel = SNew(SBindWidgetPanel);
	TestEqual(TEXT("The restored panel constructs one root child"), Panel->GetChildren()->Num(), 1);
	return true;
}

#endif
