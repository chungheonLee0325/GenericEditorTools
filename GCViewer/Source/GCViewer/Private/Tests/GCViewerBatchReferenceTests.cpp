#include "GCViewerBatchReferenceAnalyzer.h"
#include "GCViewerReferenceService.h"
#include "Tests/GCViewerTestObjects.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Curves/CurveFloat.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

namespace
{
	FGCViewerBatchReferenceTarget MakeTarget(UObject* Object, const TCHAR* Name)
	{
		FGCViewerBatchReferenceTarget Target;
		Target.Key = FObjectKey(Object);
		Target.Object = Object;
		Target.ObjectName = Name;
		Target.ObjectPath = FString(TEXT("/Engine/Transient.")) + Name;
		Target.ClassName = TEXT("TestTargetClass");
		Target.DeltaState = EGCViewerObjectState::Added;
		return Target;
	}

	FGCViewerRetainerMembership MakeMembership(const FGCViewerBatchReferenceTarget& Target,
		const TCHAR* RetainerClass, const TCHAR* Property, const TCHAR* RootPath, int32 ChainIndex)
	{
		FGCViewerRetainerMembership Membership;
		Membership.TargetKey = Target.Key;
		Membership.TargetName = Target.ObjectName;
		Membership.TargetPath = Target.ObjectPath;
		Membership.TargetClassName = Target.ClassName;
		Membership.GroupKey.RetainerClassPath = RetainerClass;
		Membership.GroupKey.ReferenceSignature = Property;
		Membership.RetainerClassName = RetainerClass;
		Membership.RetainerClassPath = RetainerClass;
		Membership.RetainerObjectName = TEXT("Retainer_0");
		Membership.RetainerObjectPath = FString(TEXT("/Engine/Transient.")) + RetainerClass;
		Membership.RootObjectPath = RootPath;
		Membership.RootObjectName = FPaths::GetCleanFilename(RootPath);
		Membership.ChainIndex = ChainIndex;
		Membership.ChainLength = 4;
		Membership.bPrimaryChain = ChainIndex == 0;
		return Membership;
	}
}

// 배열 인덱스만 정규화하고 서로 다른 필드명은 합쳐지지 않는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerReferenceSignatureNormalizationTest,
	"GCViewer.Batch.ReferenceSignatureNormalization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerReferenceSignatureNormalizationTest::RunTest(const FString& Parameters)
{
	const FGCViewerReferenceService Service;
	TestEqual(TEXT("Numeric array indices are normalized"),
		Service.NormalizeReferenceSignature(TEXT("Widgets.Entries[3]"), FString()), TEXT("Widgets.Entries[]"));
	TestEqual(TEXT("A second numeric index maps to the same signature"),
		Service.NormalizeReferenceSignature(TEXT("Widgets.Entries[7]"), FString()), TEXT("Widgets.Entries[]"));
	TestEqual(TEXT("String map keys are preserved"),
		Service.NormalizeReferenceSignature(TEXT("Widgets[Inventory]"), FString()), TEXT("Widgets[Inventory]"));
	TestEqual(TEXT("Different properties stay distinct"),
		Service.NormalizeReferenceSignature(TEXT("ForceUpdateWidgets"), FString()), TEXT("ForceUpdateWidgets"));

	FGCViewerReferenceNode SelfWrapper;
	SelfWrapper.ClassName = TEXT("GCObjectReferencer");
	SelfWrapper.ReferencePropertyName = TEXT("SObjectWidget(Target_0)");
	SelfWrapper.ReferenceInfo = TEXT("AddReferencedObjects");
	TestEqual(TEXT("Exact Slate self wrapper receives a stable diagnostic label"),
		Service.NormalizeRetainerSignature(SelfWrapper, TEXT("Target_0")), TEXT("Slate Wrapper (Self)"));
	TestEqual(TEXT("A wrapper for another widget keeps its raw engine reference"),
		Service.NormalizeRetainerSignature(SelfWrapper, TEXT("OtherTarget")), TEXT("SObjectWidget(Target_0)"));
	return true;
}

// Root -> Holder -> Target 경로에서 Target 직전 객체를 직접 보유자로 선택하는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerDirectRetainerExtractionTest,
	"GCViewer.Batch.DirectRetainerExtraction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerDirectRetainerExtractionTest::RunTest(const FString& Parameters)
{
	UObject* TargetObject = NewObject<UCurveFloat>(GetTransientPackage());
	FGCViewerPerTargetReferenceResult Result;
	Result.Target = MakeTarget(TargetObject, TEXT("Target_0"));
	FGCViewerReferenceChain& Chain = Result.SearchResult.Chains.AddDefaulted_GetRef();
	Chain.ChainIndex = 0;
	Chain.PathLength = 4;
	for (const TCHAR* Name : {TEXT("Root"), TEXT("ObjectRegistry"), TEXT("ProjectLayout"), TEXT("Target_0")})
	{
		FGCViewerReferenceNode& Node = Chain.Nodes.AddDefaulted_GetRef();
		Node.ObjectName = Name;
		Node.ObjectPath = FString(TEXT("/Engine/Transient.")) + Name;
		Node.ClassName = Name;
		Node.ClassPath = Name;
	}
	Chain.Nodes[0].bIsRoot = true;
	Chain.Nodes[2].ReferencePropertyName = TEXT("Widgets.Entries[3]");
	Chain.Nodes[3].bIsTarget = true;
	TArray<FGCViewerRetainerMembership> Memberships;
	FGCViewerReferenceService().ExtractRetainerMemberships(Result, Memberships);
	TestEqual(TEXT("One membership is extracted"), Memberships.Num(), 1);
	if (Memberships.Num() == 1)
	{
		TestEqual(TEXT("Target-adjacent object is the direct retainer"), Memberships[0].RetainerObjectName, TEXT("ProjectLayout"));
		TestEqual(TEXT("Numeric array index is normalized"), Memberships[0].NormalizedReferenceSignature, TEXT("Widgets.Entries[]"));
		TestEqual(TEXT("Chain length is preserved"), Memberships[0].ChainLength, 4);
	}
	return true;
}

// 다중 보유자와 동일 그룹의 복수 Root 경로가 통계에서 구분되는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerBatchGroupingTest,
	"GCViewer.Batch.MultiRetainerGroupingAndDeduplication",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerBatchGroupingTest::RunTest(const FString& Parameters)
{
	UObject* TargetObject = NewObject<UCurveFloat>(GetTransientPackage());
	const FGCViewerBatchReferenceTarget Target = MakeTarget(TargetObject, TEXT("Target_0"));
	FGCViewerBatchReferenceAnalyzer Analyzer;
	Analyzer.Start({Target}, 1);
	FGCViewerPerTargetReferenceResult& Result = Analyzer.GetMutableSession().TargetResults.FindChecked(Target.Key);
	Result.Status = EGCViewerBatchTargetStatus::Analyzed;
	Result.DistinctRetainerCount = 2;
	Result.SearchResult.Chains.SetNum(3);
	Result.Memberships.Add(MakeMembership(Target, TEXT("UProjectLayout"), TEXT("Widgets.Entries[]"), TEXT("RootA"), 0));
	Result.Memberships.Add(MakeMembership(Target, TEXT("UProjectLayout"), TEXT("Widgets.Entries[]"), TEXT("RootB"), 1));
	Result.Memberships.Add(MakeMembership(Target, TEXT("APlayerController"), TEXT("ActivePopup"), TEXT("RootB"), 2));
	Analyzer.RebuildGroupsAndStatistics();

	const FGCViewerBatchReferenceSession& Session = Analyzer.GetSession();
	TestEqual(TEXT("Two distinct retainer groups"), Session.DistinctGroupCount, 2);
	TestEqual(TEXT("Target belongs to both groups only once each"), Session.TotalMembershipCount, 2);
	TestEqual(TEXT("Multi-retainer target is counted"), Session.MultiRetainerTargetCount, 1);
	const FGCViewerRetainerGroup* WidgetsGroup = Session.Groups.FindByPredicate([](const FGCViewerRetainerGroup& Group)
	{
		return Group.Key.ReferenceSignature == TEXT("Widgets.Entries[]");
	});
	TestNotNull(TEXT("Widgets group exists"), WidgetsGroup);
	if (WidgetsGroup)
	{
		TestEqual(TEXT("Duplicate target membership is removed"), WidgetsGroup->Memberships.Num(), 1);
		TestEqual(TEXT("Both root chains remain counted"), WidgetsGroup->ChainCount, 2);
		TestEqual(TEXT("Distinct roots remain counted"), WidgetsGroup->RootCount, 2);
	}
	TestTrue(TEXT("Groups sort by target count then name"), Session.Groups.Num() == 2 && Session.Groups[0].DisplayName < Session.Groups[1].DisplayName);
	TestEqual(TEXT("CSV emits one row per chain membership plus header"), Analyzer.BuildCsvLines().Num(), 4);
	return true;
}

// 분석 전 소멸한 Target과 비교 세대가 바뀐 Batch를 안전하게 종료하는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerBatchInvalidAndStaleTest,
	"GCViewer.Batch.InvalidAndStale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerBatchInvalidAndStaleTest::RunTest(const FString& Parameters)
{
	FGCViewerBatchReferenceTarget InvalidTarget;
	InvalidTarget.Key = FObjectKey();
	InvalidTarget.ObjectName = TEXT("InvalidTarget");
	FGCViewerBatchReferenceAnalyzer InvalidAnalyzer;
	InvalidAnalyzer.Start({InvalidTarget}, 10);
	InvalidAnalyzer.ProcessNextTarget(10);
	TestEqual(TEXT("Invalid weak target is skipped"), InvalidAnalyzer.GetSession().InvalidTargetCount, 1);

	UObject* LiveObject = NewObject<UCurveFloat>(GetTransientPackage());
	FGCViewerBatchReferenceAnalyzer StaleAnalyzer;
	StaleAnalyzer.Start({MakeTarget(LiveObject, TEXT("LiveTarget"))}, 20);
	StaleAnalyzer.ProcessNextTarget(21);
	TestTrue(TEXT("Generation mismatch marks session stale"), StaleAnalyzer.GetSession().bStale);
	TestEqual(TEXT("Pending target becomes stale"),
		StaleAnalyzer.GetSession().TargetResults.CreateConstIterator().Value().Status, EGCViewerBatchTargetStatus::Stale);
	return true;
}

// reflected 강참조 필드 경로를 복구하고 Weak 참조와 컨테이너 값 덤프를 제외하는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerStrongPropertyRecoveryTest,
	"GCViewer.Reference.StrongPropertyRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerStrongPropertyRecoveryTest::RunTest(const FString& Parameters)
{
	UGCViewerReferenceTestHolder* Holder = NewObject<UGCViewerReferenceTestHolder>(GetTransientPackage());
	UObject* Target = NewObject<UCurveFloat>(GetTransientPackage());
	Holder->Reference = Target;
	Holder->References.Add(Target);
	Holder->WeakReference = Target;
	Holder->Stores.FindOrAdd(7).Entries.Add(Target);

	const TArray<FString> Paths = FGCViewerReferenceService().FindStrongReferencePropertyPaths(Holder, Target);
	TestTrue(TEXT("Direct strong object field is recovered"), Paths.ContainsByPredicate([](const FString& Path)
	{
		return Path.Contains(TEXT("Reference")) && !Path.Contains(TEXT("References"));
	}));
	TestTrue(TEXT("Strong array element is normalized structurally"), Paths.Contains(TEXT("References[]")));
	TestTrue(TEXT("Nested map, struct, and array path is normalized without exporting container contents"),
		Paths.Contains(TEXT("Stores[].Entries[]")));
	TestFalse(TEXT("Structural paths do not serialize map values or target object paths"), Paths.ContainsByPredicate([](const FString& Path)
	{
		return Path.Contains(TEXT("Entries=(")) || Path.Contains(TEXT("/Engine/Transient"));
	}));
	TestFalse(TEXT("Weak object field is not reported as a strong field"), Paths.ContainsByPredicate([](const FString& Path)
	{
		return Path.Contains(TEXT("WeakReference"));
	}));
	return true;
}

// 엔진 노이즈보다 프로젝트에서 수정 가능한 첫 보유 경계를 우선하는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerActionableBoundaryTest,
	"GCViewer.Reference.ActionableProjectBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerActionableBoundaryTest::RunTest(const FString& Parameters)
{
	FGCViewerReferenceChain Chain;
	Chain.Nodes.SetNum(4);
	Chain.Nodes[0].ObjectName = TEXT("GCObjectReferencer_0");
	Chain.Nodes[0].ClassOrigin = EGCViewerClassOrigin::Engine;
	Chain.Nodes[1].ObjectName = TEXT("ProjectRootWidget_C_0");
	Chain.Nodes[1].ClassName = TEXT("ProjectRootWidget_C");
	Chain.Nodes[1].ClassOrigin = EGCViewerClassOrigin::ProjectBlueprint;
	Chain.Nodes[1].bIsWidget = true;
	Chain.Nodes[1].ReferencePropertyName = TEXT("Slot");
	Chain.Nodes[1].StrongReferencePropertyPaths = {TEXT("Widgets[4]"), TEXT("Slot")};
	Chain.Nodes[2].ObjectName = TEXT("FeatureScreen_C_0");
	Chain.Nodes[2].ClassName = TEXT("FeatureScreen_C");
	Chain.Nodes[2].ClassOrigin = EGCViewerClassOrigin::ProjectBlueprint;
	Chain.Nodes[2].bIsWidget = true;
	Chain.Nodes[2].ReferencePropertyName = TEXT("WidgetTree");
	Chain.Nodes[3].ObjectName = TEXT("FeatureListSlot_0");
	Chain.Nodes[3].ClassOrigin = EGCViewerClassOrigin::ProjectBlueprint;
	Chain.Nodes[3].bIsWidget = true;

	const FGCViewerActionableBoundary Boundary = FGCViewerReferenceService().FindActionableBoundary(Chain);
	TestTrue(TEXT("A project boundary is found"), Boundary.IsValid());
	TestEqual(TEXT("The root-side project Widget edge is selected"), Boundary.HolderNodeIndex, 1);
	TestEqual(TEXT("All recovered strong fields remain visible"), Boundary.StrongReferencePropertyPaths.Num(), 2);
	TestTrue(TEXT("Widget-to-Widget boundary is labeled"), Boundary.bWidgetToWidgetBoundary);
	TestEqual(TEXT("Raw engine reference remains unchanged"), Chain.Nodes[1].ReferencePropertyName, TEXT("Slot"));

	FGCViewerReferenceChain GeneralObjectChain;
	GeneralObjectChain.Nodes.SetNum(3);
	GeneralObjectChain.Nodes[0].ClassOrigin = EGCViewerClassOrigin::Engine;
	GeneralObjectChain.Nodes[1].ObjectName = TEXT("ProjectManager_0");
	GeneralObjectChain.Nodes[1].ClassOrigin = EGCViewerClassOrigin::ProjectNative;
	GeneralObjectChain.Nodes[1].ReferencePropertyName = TEXT("LiveObjects");
	GeneralObjectChain.Nodes[2].ObjectName = TEXT("Target_0");
	const FGCViewerActionableBoundary GeneralBoundary = FGCViewerReferenceService().FindActionableBoundary(GeneralObjectChain);
	TestEqual(TEXT("Non-Widget UObject chains keep a useful project boundary"), GeneralBoundary.HolderNodeIndex, 1);
	return true;
}

// 로드되지 않은 모듈 이름도 assert 없이 Unknown으로 분류되는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerUnknownModuleOriginTest,
	"GCViewer.Reference.UnknownModuleOriginIsSafe",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerUnknownModuleOriginTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("An unregistered native module is classified without a checked lookup"),
		FGCViewerReferenceService::ClassifyNativeModuleOrigin(TEXT("GCViewer_Unregistered_Module_For_Test")),
		EGCViewerClassOrigin::Unknown);
	TestEqual(TEXT("The main project module remains project native"),
		FGCViewerReferenceService::ClassifyNativeModuleOrigin(FApp::GetProjectName()),
		EGCViewerClassOrigin::ProjectNative);
	return true;
}

#endif
