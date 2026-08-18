#include "GCViewerReferenceService.h"
#include "GCViewerSnapshotService.h"
#include "Tests/GCViewerTestObjects.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Curves/CurveFloat.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

// 자동 비교 주기 제한과 진행률 계산의 경계값을 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerAutoComparePolicyTest,
	"GCViewer.Snapshot.AutoCompareIntervalPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerAutoComparePolicyTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Default interval is ten seconds"), FGCViewerAutoComparePolicy::DefaultIntervalSeconds, 10.0f);
	TestEqual(TEXT("Intervals below five seconds are clamped"), FGCViewerAutoComparePolicy::ClampInterval(1.0f), 5.0f);
	TestEqual(TEXT("Intervals above five minutes are clamped"), FGCViewerAutoComparePolicy::ClampInterval(600.0f), 300.0f);
	TestEqual(TEXT("Valid intervals are preserved"), FGCViewerAutoComparePolicy::ClampInterval(30.0f), 30.0f);
	TestEqual(TEXT("Disabled progress is empty"), FGCViewerAutoComparePolicy::CalculateProgress(100.0, 110.0, 10.0f, false, false), 0.0f);
	TestEqual(TEXT("A reset countdown starts empty"), FGCViewerAutoComparePolicy::CalculateProgress(100.0, 110.0, 10.0f, true, false), 0.0f);
	TestEqual(TEXT("Half elapsed countdown is half full"), FGCViewerAutoComparePolicy::CalculateProgress(105.0, 110.0, 10.0f, true, false), 0.5f);
	TestEqual(TEXT("Expired countdown is full"), FGCViewerAutoComparePolicy::CalculateProgress(111.0, 110.0, 10.0f, true, false), 1.0f);
	TestEqual(TEXT("Running progress stays full"), FGCViewerAutoComparePolicy::CalculateProgress(100.0, 110.0, 10.0f, true, true), 1.0f);
	return true;
}

// 정확한 클래스 해석과 선택적 U 접두사 제거가 부분 검색으로 변질되지 않는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerClassFilterResolutionTest,
	"GCViewer.Snapshot.ClassFilterResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerClassFilterResolutionTest::RunTest(const FString& Parameters)
{
	FGCViewerSnapshotService Service;
	FString Error;
	UClass* ExactClass = Service.ResolveFilterClass(TEXT("UserWidget"), Error);
	TestNotNull(TEXT("UserWidget is resolved without removing its first letter"), ExactClass);
	if (ExactClass)
	{
		TestEqual(TEXT("Exact class name remains UserWidget"), ExactClass->GetName(), TEXT("UserWidget"));
	}

	Error.Reset();
	UClass* NativeStyleClass = Service.ResolveFilterClass(TEXT("UUserWidget"), Error);
	TestEqual(TEXT("Optional native U prefix resolves to the same class"), NativeStyleClass, ExactClass);
	return true;
}

// 에디터/Preview 객체가 아닌 PIE World 객체만 캡처 대상이 되는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerPIEWorldFilterTest,
	"GCViewer.Snapshot.PIEWorldFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerPIEWorldFilterTest::RunTest(const FString& Parameters)
{
	FGCViewerSnapshotService Service;
	UObject* EditorTransientObject = NewObject<UCurveFloat>(GetTransientPackage());
	TestFalse(TEXT("Editor transient objects are excluded"), Service.IsObjectInPIEWorld(EditorTransientObject));

	UWorld* PIEWorld = UWorld::CreateWorld(EWorldType::PIE, false, TEXT("GCViewerPIEWorldFilterTest"));
	TestNotNull(TEXT("PIE test world is created"), PIEWorld);
	if (PIEWorld)
	{
		UObject* PIEOwnedObject = NewObject<UCurveFloat>(PIEWorld);
		TestTrue(TEXT("Objects owned by a PIE world are included"), Service.IsObjectInPIEWorld(PIEOwnedObject));
		PIEWorld->DestroyWorld(false);
	}
	return true;
}

// Baseline과 Current의 Added/Removed/Existing 분류를 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerSnapshotCompareTest,
	"GCViewer.Snapshot.CompareStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerSnapshotCompareTest::RunTest(const FString& Parameters)
{
	UObject* ExistingObject = NewObject<UCurveFloat>(GetTransientPackage());
	UObject* RemovedObject = NewObject<UCurveFloat>(GetTransientPackage());
	UObject* AddedObject = NewObject<UCurveFloat>(GetTransientPackage());

	FGCViewerObjectInfo ExistingInfo;
	ExistingInfo.Key = FObjectKey(ExistingObject);
	ExistingInfo.Object = ExistingObject;
	ExistingInfo.Path = ExistingObject->GetPathName();
	FGCViewerObjectInfo RemovedInfo;
	RemovedInfo.Key = FObjectKey(RemovedObject);
	RemovedInfo.Object = RemovedObject;
	RemovedInfo.Path = RemovedObject->GetPathName();
	FGCViewerObjectInfo AddedInfo;
	AddedInfo.Key = FObjectKey(AddedObject);
	AddedInfo.Object = AddedObject;
	AddedInfo.Path = AddedObject->GetPathName();

	TMap<FObjectKey, FGCViewerObjectInfo> Baseline;
	Baseline.Add(ExistingInfo.Key, ExistingInfo);
	Baseline.Add(RemovedInfo.Key, RemovedInfo);
	TMap<FObjectKey, FGCViewerObjectInfo> Current;
	Current.Add(ExistingInfo.Key, ExistingInfo);
	Current.Add(AddedInfo.Key, AddedInfo);

	TArray<TSharedPtr<FGCViewerObjectInfo>> Rows;
	int32 AddedCount = 0;
	int32 RemovedCount = 0;
	int32 ExistingCount = 0;
	FGCViewerSnapshotService().Compare(Baseline, Current, Rows, AddedCount, RemovedCount, ExistingCount);

	TestEqual(TEXT("Added count"), AddedCount, 1);
	TestEqual(TEXT("Removed count"), RemovedCount, 1);
	TestEqual(TEXT("Existing count"), ExistingCount, 1);
	TestEqual(TEXT("Total rows"), Rows.Num(), 3);
	return true;
}

// 실제 Rooted Holder의 강참조가 Target까지 검색되는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerRootReferenceChainTest,
	"GCViewer.Reference.RootedObjectChain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerRootReferenceChainTest::RunTest(const FString& Parameters)
{
	UObject* Target = NewObject<UCurveFloat>(GetTransientPackage());
	UGCViewerReferenceTestHolder* RootReferencer = NewObject<UGCViewerReferenceTestHolder>(GetTransientPackage());
	RootReferencer->Reference = Target;
	RootReferencer->AddToRoot();
	const FGCViewerReferenceSearchResult Result = FGCViewerReferenceService().Search(Target, 5);
	RootReferencer->Reference = nullptr;
	RootReferencer->RemoveFromRoot();

	TestTrue(TEXT("Search succeeds"), Result.bSucceeded);
	TestTrue(TEXT("At least one root path is returned"), Result.TotalChainsFound >= 1);
	if (Result.Chains.Num() > 0 && Result.Chains[0].Nodes.Num() > 0)
	{
		TestTrue(TEXT("First normalized node is root"), Result.Chains[0].Nodes[0].bIsRoot);
		TestTrue(TEXT("Last normalized node is target"), Result.Chains[0].Nodes.Last().bIsTarget);
	}
	return true;
}

// 복사 가능한 경로 텍스트에 Root/Target/참조 필드가 포함되는지 검증한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGCViewerReferenceTextTest,
	"GCViewer.Reference.BuildCopyText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGCViewerReferenceTextTest::RunTest(const FString& Parameters)
{
	FGCViewerReferenceSearchResult Result;
	Result.bSucceeded = true;
	Result.TargetPath = TEXT("/Engine/Transient.TestTarget");
	Result.TotalChainsFound = 1;
	Result.DisplayedChainCount = 1;
	FGCViewerReferenceChain& Chain = Result.Chains.AddDefaulted_GetRef();
	Chain.ChainIndex = 0;
	Chain.PathLength = 2;
	Chain.RootLabel = TEXT("RootSet");
	FGCViewerReferenceNode& Root = Chain.Nodes.AddDefaulted_GetRef();
	Root.ObjectName = TEXT("TestRoot");
	Root.ClassName = TEXT("Object");
	Root.bIsRoot = true;
	Root.ReferencePropertyName = TEXT("HeldObject");
	FGCViewerReferenceNode& Target = Chain.Nodes.AddDefaulted_GetRef();
	Target.ObjectName = TEXT("TestTarget");
	Target.ClassName = TEXT("Object");
	Target.bIsTarget = true;

	const FString Text = FGCViewerReferenceService().BuildChainText(Result);
	TestTrue(TEXT("Text contains root"), Text.Contains(TEXT("TestRoot")));
	TestTrue(TEXT("Text contains target"), Text.Contains(TEXT("TestTarget")));
	TestTrue(TEXT("Text contains real property label"), Text.Contains(TEXT("HeldObject")));
	return true;
}

#endif
