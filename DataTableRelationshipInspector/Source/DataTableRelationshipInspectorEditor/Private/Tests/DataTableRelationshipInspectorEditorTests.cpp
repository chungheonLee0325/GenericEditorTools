#if WITH_DEV_AUTOMATION_TESTS

#include "DataTableRelationshipInspectorEditorModule.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/AutomationTest.h"
#include "SDataTableRelationshipInspector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipInspectorTabRegistrationTest,
	"DataTableRelationshipInspector.Editor.TabRegistration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipInspectorTabRegistrationTest::RunTest(const FString& Parameters)
{
	TestTrue(
		TEXT("The relationship inspector tab spawner is registered"),
		FGlobalTabmanager::Get()->HasTabSpawner(FDataTableRelationshipInspectorEditorModule::TabName));
	const TSharedRef<SDataTableRelationshipInspector> Panel = SNew(SDataTableRelationshipInspector);
	TestEqual(TEXT("The restored table browser constructs one root child"), Panel->GetChildren()->Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipInspectorItemModelTest,
	"DataTableRelationshipInspector.Editor.ItemModel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipInspectorItemModelTest::RunTest(const FString& Parameters)
{
	FDataTableRelationshipEvaluationResult Result;
	FDataTableRelationshipMatch Resolved;
	Resolved.RelationshipId = TEXT("ManyTargets");
	Resolved.Status = EDataTableRelationshipMatchStatus::Resolved;
	Resolved.Source.TablePath = FSoftObjectPath(TEXT("/Game/Source.Source"));
	Resolved.Source.RowName = TEXT("SourceRow");
	FDataTableRelationshipRowReference TargetA;
	TargetA.TablePath = FSoftObjectPath(TEXT("/Game/Target.Target"));
	TargetA.RowName = TEXT("TargetA");
	Resolved.Targets.Add(TargetA);
	FDataTableRelationshipRowReference TargetB = TargetA;
	TargetB.RowName = TEXT("TargetB");
	Resolved.Targets.Add(TargetB);
	Result.Matches.Add(Resolved);

	FDataTableRelationshipMatch Missing;
	Missing.RelationshipId = TEXT("Missing");
	Missing.Status = EDataTableRelationshipMatchStatus::MissingTarget;
	Missing.Source = Resolved.Source;
	Missing.Source.RowName = TEXT("MissingSource");
	Result.Matches.Add(Missing);
	FDataTableRelationshipDiagnostic DuplicateMissingDiagnostic;
	DuplicateMissingDiagnostic.Code = EDataTableRelationshipDiagnosticCode::MissingTarget;
	DuplicateMissingDiagnostic.RelationshipId = Missing.RelationshipId;
	DuplicateMissingDiagnostic.Source = Missing.Source;
	DuplicateMissingDiagnostic.Message = TEXT("Duplicate UI diagnostic");
	Result.Diagnostics.Add(DuplicateMissingDiagnostic);

	const TArray<TSharedPtr<FDataTableRelationshipInspectorItem>> Items =
		SDataTableRelationshipInspector::BuildItems(Result);
	TestEqual(TEXT("Two targets become two rows and missing appears once"), Items.Num(), 3);
	if (Items.Num() == 3)
	{
		TestEqual(TEXT("First target row navigates to TargetA"), Items[0]->Navigation.RowName, FName(TEXT("TargetA")));
		TestEqual(TEXT("Second target row navigates to TargetB"), Items[1]->Navigation.RowName, FName(TEXT("TargetB")));
		TestEqual(TEXT("Missing row navigates to its source"), Items[2]->Navigation.RowName, FName(TEXT("MissingSource")));
	}
	return true;
}

#endif
