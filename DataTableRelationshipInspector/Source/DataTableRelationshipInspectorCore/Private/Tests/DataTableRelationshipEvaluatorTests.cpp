#if WITH_DEV_AUTOMATION_TESTS

#include "DataTableRelationshipEvaluator.h"
#include "DataTableRelationshipProfile.h"
#include "Engine/DataTable.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "Tests/DataTableRelationshipTestTypes.h"

namespace
{
	UDataTable* MakeTestTable()
	{
		UDataTable* Table = NewObject<UDataTable>(GetTransientPackage());
		Table->RowStruct = FDataTableRelationshipTestRow::StaticStruct();
		return Table;
	}

	UDataTableRelationshipProfile* MakeProfile(UDataTable* Source, UDataTable* Target)
	{
		UDataTableRelationshipProfile* Profile = NewObject<UDataTableRelationshipProfile>(GetTransientPackage());

		FDataTableRelationshipTable SourceDefinition;
		SourceDefinition.Alias = TEXT("Source");
		SourceDefinition.Table = Source;
		Profile->Tables.Add(SourceDefinition);

		FDataTableRelationshipTable TargetDefinition;
		TargetDefinition.Alias = TEXT("Target");
		TargetDefinition.Table = Target;
		TargetDefinition.DefaultPreviewPaths.Add(TEXT("NameKey"));
		Profile->Tables.Add(TargetDefinition);
		return Profile;
	}

	FDataTableRelationshipDefinition MakeRelationship(
		FName Id,
		const TArray<FString>& SourcePaths,
		const TArray<FString>& TargetPaths,
		EDataTableRelationshipCardinality Cardinality = EDataTableRelationshipCardinality::ManyToOne)
	{
		FDataTableRelationshipDefinition Relationship;
		Relationship.Id = Id;
		Relationship.SourceTableAlias = TEXT("Source");
		Relationship.TargetTableAlias = TEXT("Target");
		Relationship.Cardinality = Cardinality;
		for (const FString& Path : SourcePaths)
		{
			FDataTableRelationshipKeyComponent Component;
			Component.Path = Path;
			Relationship.SourceKey.Add(Component);
		}
		for (const FString& Path : TargetPaths)
		{
			FDataTableRelationshipKeyComponent Component;
			Component.Path = Path;
			Relationship.TargetKey.Add(Component);
		}
		return Relationship;
	}

	bool HasDiagnostic(
		const FDataTableRelationshipEvaluationResult& Result,
		EDataTableRelationshipDiagnosticCode Code)
	{
		return Result.Diagnostics.ContainsByPredicate([Code](const FDataTableRelationshipDiagnostic& Diagnostic)
		{
			return Diagnostic.Code == Code;
		});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipDirectAndReverseTest,
	"DataTableRelationshipInspector.Evaluator.DirectAndReverse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipDirectAndReverseTest::RunTest(const FString& Parameters)
{
	UDataTable* Source = MakeTestTable();
	UDataTable* Target = MakeTestTable();

	FDataTableRelationshipTestRow TargetA;
	TargetA.Id = 10;
	TargetA.NameKey = TEXT("Ten");
	Target->AddRow(TEXT("TargetA"), TargetA);
	FDataTableRelationshipTestRow TargetB;
	TargetB.Id = 20;
	TargetB.NameKey = TEXT("Twenty");
	Target->AddRow(TEXT("TargetB"), TargetB);

	FDataTableRelationshipTestRow SourceA;
	SourceA.Id = 10;
	Source->AddRow(TEXT("SourceA"), SourceA);
	FDataTableRelationshipTestRow SourceB;
	SourceB.Id = 20;
	Source->AddRow(TEXT("SourceB"), SourceB);

	UDataTableRelationshipProfile* Profile = MakeProfile(Source, Target);
	Profile->Relationships.Add(MakeRelationship(TEXT("Direct"), { TEXT("Id") }, { TEXT("Id") }));

	const FDataTableRelationshipEvaluationResult Result = FDataTableRelationshipEvaluator::Evaluate(*Profile);
	TestFalse(TEXT("Direct relationship has no errors"), Result.HasErrors());
	TestEqual(TEXT("Two source keys resolve"), Result.NumResolved, 2);
	TestEqual(TEXT("Two match rows are collected"), Result.Matches.Num(), 2);
	TestEqual(TEXT("Two target rows have reverse references"), Result.ReverseReferences.Num(), 2);
	for (const TPair<FDataTableRelationshipRowReference, TArray<FDataTableRelationshipReverseReference>>& Pair : Result.ReverseReferences)
	{
		TestEqual(TEXT("Each direct reverse edge retains its relationship ID"), Pair.Value[0].RelationshipId, FName(TEXT("Direct")));
	}
	TestTrue(TEXT("Default target preview is evaluated"), Result.Matches[0].PreviewValues.Num() == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipArrayGrammarTest,
	"DataTableRelationshipInspector.Validation.ArrayGrammar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipArrayGrammarTest::RunTest(const FString& Parameters)
{
	UDataTable* Source = MakeTestTable();
	UDataTable* Target = MakeTestTable();

	FDataTableRelationshipTestRow TargetOne;
	TargetOne.Id = 1;
	Target->AddRow(TEXT("One"), TargetOne);
	FDataTableRelationshipTestRow TargetTwo;
	TargetTwo.Id = 2;
	Target->AddRow(TEXT("Two"), TargetTwo);

	FDataTableRelationshipTestRow SourceRow;
	FDataTableRelationshipTestGroup FirstGroup;
	FDataTableRelationshipTestNested FirstEntry;
	FirstEntry.Id = 1;
	FirstGroup.Entries.Add(FirstEntry);
	SourceRow.Groups.Add(FirstGroup);
	FDataTableRelationshipTestGroup SecondGroup;
	FDataTableRelationshipTestNested SecondEntry;
	SecondEntry.Id = 2;
	SecondGroup.Entries.Add(SecondEntry);
	SourceRow.Groups.Add(SecondGroup);
	Source->AddRow(TEXT("Source"), SourceRow);

	UDataTableRelationshipProfile* NestedWildcardProfile = MakeProfile(Source, Target);
	NestedWildcardProfile->Relationships.Add(MakeRelationship(
		TEXT("NestedWildcard"),
		{ TEXT("Groups[].Entries[].Id") },
		{ TEXT("Id") },
		EDataTableRelationshipCardinality::ManyToMany));
	const FDataTableRelationshipEvaluationResult NestedWildcardResult =
		FDataTableRelationshipEvaluator::Evaluate(*NestedWildcardProfile);
	TestTrue(
		TEXT("Two wildcard tokens in one path are rejected"),
		HasDiagnostic(NestedWildcardResult, EDataTableRelationshipDiagnosticCode::MultipleSourceArrayExpansions));

	UDataTableRelationshipProfile* OuterWildcardProfile = MakeProfile(Source, Target);
	OuterWildcardProfile->Relationships.Add(MakeRelationship(
		TEXT("OuterWildcard"),
		{ TEXT("Groups[].Entries[0].Id") },
		{ TEXT("Id") },
		EDataTableRelationshipCardinality::ManyToMany));
	const FDataTableRelationshipEvaluationResult OuterWildcardResult =
		FDataTableRelationshipEvaluator::Evaluate(*OuterWildcardProfile);
	TestFalse(TEXT("One outer wildcard plus a fixed inner index is valid"), OuterWildcardResult.HasErrors());
	TestEqual(TEXT("Both outer elements resolve"), OuterWildcardResult.Matches.Num(), 2);
	if (OuterWildcardResult.Matches.Num() == 2)
	{
		TestEqual(TEXT("First outer index is retained"), OuterWildcardResult.Matches[0].Source.ArrayIndex, 0);
		TestEqual(TEXT("Second outer index is retained"), OuterWildcardResult.Matches[1].Source.ArrayIndex, 1);
	}

	UDataTableRelationshipProfile* StaticArrayProfile = MakeProfile(Source, Target);
	StaticArrayProfile->Relationships.Add(MakeRelationship(
		TEXT("StaticArray"),
		{ TEXT("FixedIds") },
		{ TEXT("Id") }));
	const FDataTableRelationshipEvaluationResult StaticArrayResult =
		FDataTableRelationshipEvaluator::Evaluate(*StaticArrayProfile);
	TestTrue(
		TEXT("Native fixed arrays are rejected instead of silently reading element zero"),
		HasDiagnostic(StaticArrayResult, EDataTableRelationshipDiagnosticCode::InvalidPropertyPath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipNullLiteralTest,
	"DataTableRelationshipInspector.Validation.TypedNullLiterals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipNullLiteralTest::RunTest(const FString& Parameters)
{
	UDataTable* Source = MakeTestTable();
	UDataTable* Target = MakeTestTable();
	FDataTableRelationshipTestRow SourceRow;
	SourceRow.SmallSigned = 1;
	SourceRow.SmallUnsigned = 1;
	SourceRow.EnumKey = EDataTableRelationshipTestEnum::Invalid;
	Source->AddRow(TEXT("Source"), SourceRow);
	FDataTableRelationshipTestRow TargetRow = SourceRow;
	Target->AddRow(TEXT("Target"), TargetRow);

	auto EvaluateWithSourceNullLiteral = [&](const FString& Path, const FString& Literal)
	{
		UDataTableRelationshipProfile* Profile = MakeProfile(Source, Target);
		FDataTableRelationshipDefinition Relationship = MakeRelationship(
			TEXT("TypedNull"),
			{ Path },
			{ Path });
		Relationship.SourceKey[0].NullLiterals.Add(Literal);
		Relationship.bRequired = false;
		Profile->Relationships.Add(MoveTemp(Relationship));
		return FDataTableRelationshipEvaluator::Evaluate(*Profile);
	};

	const FDataTableRelationshipEvaluationResult SignedOverflow =
		EvaluateWithSourceNullLiteral(TEXT("SmallSigned"), TEXT("999"));
	TestTrue(TEXT("An int8 overflow literal is rejected"), HasDiagnostic(SignedOverflow, EDataTableRelationshipDiagnosticCode::InvalidNullLiteral));

	const FDataTableRelationshipEvaluationResult UnsignedOverflow =
		EvaluateWithSourceNullLiteral(TEXT("SmallUnsigned"), TEXT("-1"));
	TestTrue(TEXT("A negative uint8 literal is rejected"), HasDiagnostic(UnsignedOverflow, EDataTableRelationshipDiagnosticCode::InvalidNullLiteral));

	const FDataTableRelationshipEvaluationResult NegativeEnum =
		EvaluateWithSourceNullLiteral(TEXT("EnumKey"), TEXT("Invalid"));
	TestFalse(TEXT("A named enum whose value is -1 remains valid"), HasDiagnostic(NegativeEnum, EDataTableRelationshipDiagnosticCode::InvalidNullLiteral));

	const FDataTableRelationshipEvaluationResult InvalidSoftPath =
		EvaluateWithSourceNullLiteral(TEXT("SoftKey"), TEXT("not a soft object path"));
	TestTrue(TEXT("An invalid soft object path literal is rejected"), HasDiagnostic(InvalidSoftPath, EDataTableRelationshipDiagnosticCode::InvalidNullLiteral));

	const FDataTableRelationshipEvaluationResult EmptySoftPath =
		EvaluateWithSourceNullLiteral(TEXT("SoftKey"), FString());
	TestFalse(TEXT("An empty soft object path remains a valid null literal"), HasDiagnostic(EmptySoftPath, EDataTableRelationshipDiagnosticCode::InvalidNullLiteral));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipReverseIdentityTest,
	"DataTableRelationshipInspector.Evaluator.ReverseRelationshipIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipReverseIdentityTest::RunTest(const FString& Parameters)
{
	UDataTable* Source = MakeTestTable();
	UDataTable* Target = MakeTestTable();
	FDataTableRelationshipTestRow Row;
	Row.Id = 7;
	Source->AddRow(TEXT("Source"), Row);
	Target->AddRow(TEXT("Target"), Row);

	UDataTableRelationshipProfile* Profile = MakeProfile(Source, Target);
	Profile->Relationships.Add(MakeRelationship(TEXT("FirstRelation"), { TEXT("Id") }, { TEXT("Id") }));
	Profile->Relationships.Add(MakeRelationship(TEXT("SecondRelation"), { TEXT("Id") }, { TEXT("Id") }));
	const FDataTableRelationshipEvaluationResult Result = FDataTableRelationshipEvaluator::Evaluate(*Profile);
	TestEqual(TEXT("One target row has reverse edges"), Result.ReverseReferences.Num(), 1);
	if (!Result.ReverseReferences.IsEmpty())
	{
		const TArray<FDataTableRelationshipReverseReference>& Edges = Result.ReverseReferences.CreateConstIterator().Value();
		TestEqual(TEXT("Both relationships retain separate reverse edges"), Edges.Num(), 2);
		TestTrue(TEXT("First relationship ID is retained"), Edges.ContainsByPredicate([](const FDataTableRelationshipReverseReference& Edge) { return Edge.RelationshipId == TEXT("FirstRelation"); }));
		TestTrue(TEXT("Second relationship ID is retained"), Edges.ContainsByPredicate([](const FDataTableRelationshipReverseReference& Edge) { return Edge.RelationshipId == TEXT("SecondRelation"); }));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipDiagnosticIsolationTest,
	"DataTableRelationshipInspector.Validation.InvalidPathDiagnosticIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipDiagnosticIsolationTest::RunTest(const FString& Parameters)
{
	UDataTable* Source = MakeTestTable();
	UDataTable* Target = MakeTestTable();
	UDataTableRelationshipProfile* Profile = MakeProfile(Source, Target);
	Profile->Relationships.Add(MakeRelationship(TEXT("InvalidSource"), { TEXT("DoesNotExist") }, { TEXT("Id") }));
	const FDataTableRelationshipEvaluationResult Result = FDataTableRelationshipEvaluator::Evaluate(*Profile);
	TestTrue(TEXT("The invalid source path is reported"), HasDiagnostic(Result, EDataTableRelationshipDiagnosticCode::InvalidPropertyPath));
	TestFalse(TEXT("A failed source compile does not add a misleading type mismatch"), HasDiagnostic(Result, EDataTableRelationshipDiagnosticCode::KeyTypeMismatch));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipCompositeTupleTest,
	"DataTableRelationshipInspector.Key.CompositeTupleIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipCompositeTupleTest::RunTest(const FString& Parameters)
{
	UDataTable* Source = MakeTestTable();
	UDataTable* Target = MakeTestTable();

	FDataTableRelationshipTestRow First;
	First.StringKey = TEXT("1");
	First.NameKey = TEXT("23");
	Target->AddRow(TEXT("First"), First);
	Source->AddRow(TEXT("SourceFirst"), First);

	FDataTableRelationshipTestRow Second;
	Second.StringKey = TEXT("12");
	Second.NameKey = TEXT("3");
	Target->AddRow(TEXT("Second"), Second);
	Source->AddRow(TEXT("SourceSecond"), Second);

	UDataTableRelationshipProfile* Profile = MakeProfile(Source, Target);
	Profile->Relationships.Add(MakeRelationship(
		TEXT("Composite"),
		{ TEXT("StringKey"), TEXT("NameKey") },
		{ TEXT("StringKey"), TEXT("NameKey") }));

	const FDataTableRelationshipEvaluationResult Result = FDataTableRelationshipEvaluator::Evaluate(*Profile);
	TestFalse(TEXT("Composite tuple relation is valid"), Result.HasErrors());
	TestEqual(TEXT("Delimiter-like tuples remain distinct"), Result.NumResolved, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipWildcardTest,
	"DataTableRelationshipInspector.Evaluator.SourceWildcard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipWildcardTest::RunTest(const FString& Parameters)
{
	UDataTable* Source = MakeTestTable();
	UDataTable* Target = MakeTestTable();

	FDataTableRelationshipTestRow TargetOne;
	TargetOne.Id = 1;
	Target->AddRow(TEXT("One"), TargetOne);
	FDataTableRelationshipTestRow TargetTwo;
	TargetTwo.Id = 2;
	Target->AddRow(TEXT("Two"), TargetTwo);

	FDataTableRelationshipTestRow SourceRow;
	FDataTableRelationshipTestNested EntryOne;
	EntryOne.Id = 1;
	SourceRow.Entries.Add(EntryOne);
	FDataTableRelationshipTestNested EntryTwo;
	EntryTwo.Id = 2;
	SourceRow.Entries.Add(EntryTwo);
	Source->AddRow(TEXT("Source"), SourceRow);

	UDataTableRelationshipProfile* Profile = MakeProfile(Source, Target);
	Profile->Relationships.Add(MakeRelationship(
		TEXT("Wildcard"),
		{ TEXT("Entries[].Id") },
		{ TEXT("Id") },
		EDataTableRelationshipCardinality::ManyToMany));

	const FDataTableRelationshipEvaluationResult Result = FDataTableRelationshipEvaluator::Evaluate(*Profile);
	TestFalse(TEXT("Single source wildcard is valid"), Result.HasErrors());
	TestEqual(TEXT("Each array element creates a typed edge"), Result.NumResolved, 2);
	TestEqual(TEXT("Each target gets a reverse edge"), Result.ReverseReferences.Num(), 2);
	TestEqual(TEXT("First source element index is retained"), Result.Matches[0].Source.ArrayIndex, 0);
	TestEqual(TEXT("Second source element index is retained"), Result.Matches[1].Source.ArrayIndex, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDataTableRelationshipValidationBoundariesTest,
	"DataTableRelationshipInspector.Validation.Boundaries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDataTableRelationshipValidationBoundariesTest::RunTest(const FString& Parameters)
{
	UDataTable* Source = MakeTestTable();
	UDataTable* Target = MakeTestTable();
	FDataTableRelationshipTestRow SourceRow;
	SourceRow.Id = 99;
	Source->AddRow(TEXT("MissingSource"), SourceRow);
	FDataTableRelationshipTestRow TargetRow;
	TargetRow.Id = 1;
	Target->AddRow(TEXT("Target"), TargetRow);

	UDataTableRelationshipProfile* MissingProfile = MakeProfile(Source, Target);
	MissingProfile->Relationships.Add(MakeRelationship(TEXT("Missing"), { TEXT("Id") }, { TEXT("Id") }));
	const FDataTableRelationshipEvaluationResult MissingResult =
		FDataTableRelationshipEvaluator::Evaluate(*MissingProfile);
	TestTrue(TEXT("Non-null unmatched key is always an error"), HasDiagnostic(MissingResult, EDataTableRelationshipDiagnosticCode::MissingTarget));

	FDataValidationContext ValidationContext;
	TestEqual(
		TEXT("Profile IsDataValid reports evaluator errors"),
		MissingProfile->IsDataValid(ValidationContext),
		EDataValidationResult::Invalid);
	TestTrue(TEXT("Validation context receives errors"), ValidationContext.GetNumErrors() > 0);

	UDataTableRelationshipProfile* WildcardProfile = MakeProfile(Source, Target);
	WildcardProfile->Relationships.Add(MakeRelationship(
		TEXT("TargetWildcard"),
		{ TEXT("Id") },
		{ TEXT("Entries[].Id") }));
	const FDataTableRelationshipEvaluationResult WildcardResult =
		FDataTableRelationshipEvaluator::Evaluate(*WildcardProfile);
	TestTrue(TEXT("Target wildcard is rejected"), HasDiagnostic(WildcardResult, EDataTableRelationshipDiagnosticCode::TargetArrayExpansion));

	UDataTableRelationshipProfile* MultiWildcardProfile = MakeProfile(Source, Target);
	MultiWildcardProfile->Relationships.Add(MakeRelationship(
		TEXT("MultiWildcard"),
		{ TEXT("Entries[].Id"), TEXT("Entries[].Name") },
		{ TEXT("Id"), TEXT("NameKey") },
		EDataTableRelationshipCardinality::ManyToMany));
	const FDataTableRelationshipEvaluationResult MultiWildcardResult =
		FDataTableRelationshipEvaluator::Evaluate(*MultiWildcardProfile);
	TestTrue(
		TEXT("Multiple source wildcards are rejected"),
		HasDiagnostic(MultiWildcardResult, EDataTableRelationshipDiagnosticCode::MultipleSourceArrayExpansions));
	return true;
}

#endif
