#pragma once

#include "CoreMinimal.h"
#include "DataTableRelationshipProfile.h"
#include "UObject/SoftObjectPath.h"

enum class EDataTableRelationshipDiagnosticSeverity : uint8
{
	// 화면에 정보만 표시하고 평가를 실패시키지 않는다.
	Info,
	// 사용자가 확인해야 하지만 평가를 계속할 수 있는 상태다.
	Warning,
	// 관계 평가 결과를 신뢰할 수 없는 상태다.
	Error
};

enum class EDataTableRelationshipDiagnosticCode : uint8
{
	DuplicateTableAlias,
	MissingTableReference,
	TableLoadFailed,
	DuplicateRelationshipId,
	UnknownTableAlias,
	EmptyKey,
	KeyArityMismatch,
	InvalidPropertyPath,
	UnsupportedPropertyType,
	TargetArrayExpansion,
	MultipleSourceArrayExpansions,
	KeyTypeMismatch,
	InvalidNullLiteral,
	NullRequiredKey,
	MissingTarget,
	DuplicateTargetKey,
	CardinalityViolation
};

struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipRowReference
{
	// 테이블, 행, 키 컴포넌트 위치를 함께 저장해 UI에서 바로 이동할 수 있게 한다.
	FSoftObjectPath TablePath;
	FName RowName = NAME_None;
	FString PropertyPath;
	int32 ArrayIndex = INDEX_NONE;

	bool operator==(const FDataTableRelationshipRowReference& Other) const
	{
		return TablePath == Other.TablePath
			&& RowName == Other.RowName
			&& PropertyPath == Other.PropertyPath
			&& ArrayIndex == Other.ArrayIndex;
	}

	friend uint32 GetTypeHash(const FDataTableRelationshipRowReference& Value)
	{
		uint32 Hash = GetTypeHash(Value.TablePath);
		Hash = HashCombine(Hash, GetTypeHash(Value.RowName));
		Hash = HashCombine(Hash, GetTypeHash(Value.PropertyPath));
		return HashCombine(Hash, GetTypeHash(Value.ArrayIndex));
	}
};

struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipDiagnostic
{
	// 진단에는 관계 ID와 source/target 위치를 함께 넣어 원인을 추적할 수 있게 한다.
	EDataTableRelationshipDiagnosticSeverity Severity = EDataTableRelationshipDiagnosticSeverity::Error;
	EDataTableRelationshipDiagnosticCode Code = EDataTableRelationshipDiagnosticCode::InvalidPropertyPath;
	FName RelationshipId = NAME_None;
	FDataTableRelationshipRowReference Source;
	FDataTableRelationshipRowReference Target;
	FString KeyDisplay;
	FString Message;
};

enum class EDataTableRelationshipMatchStatus : uint8
{
	Resolved,
	OptionalNull,
	MissingTarget,
	AmbiguousTarget
};

struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipMatch
{
	FName RelationshipId = NAME_None;
	FDataTableRelationshipRowReference Source;
	FString KeyDisplay;
	EDataTableRelationshipMatchStatus Status = EDataTableRelationshipMatchStatus::Resolved;
	TArray<FDataTableRelationshipRowReference> Targets;
	TArray<FString> PreviewValues;
};

struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipEvaluationOptions
{
	// 패널이 필요로 하는 결과만 수집해 대형 테이블의 평가 비용을 줄인다.
	bool bCollectMatches = true;
	bool bCollectReverseReferences = true;
};

struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipReverseReference
{
	FName RelationshipId = NAME_None;
	FDataTableRelationshipRowReference Source;

	bool operator==(const FDataTableRelationshipReverseReference& Other) const
	{
		return RelationshipId == Other.RelationshipId && Source == Other.Source;
	}
};

struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipEvaluationResult
{
	TArray<FDataTableRelationshipMatch> Matches;
	TArray<FDataTableRelationshipDiagnostic> Diagnostics;
	TMap<FDataTableRelationshipRowReference, TArray<FDataTableRelationshipReverseReference>> ReverseReferences;

	int32 NumResolved = 0;
	int32 NumOptionalNull = 0;
	int32 NumMissing = 0;
	int32 NumAmbiguous = 0;

	bool HasErrors() const
	{
		return Diagnostics.ContainsByPredicate([](const FDataTableRelationshipDiagnostic& Diagnostic)
		{
			return Diagnostic.Severity == EDataTableRelationshipDiagnosticSeverity::Error;
		});
	}
};

class DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipEvaluator
{
public:
	// 프로필에 명시된 테이블만 로드해 forward match, 진단, reverse index를 계산한다.
	static FDataTableRelationshipEvaluationResult Evaluate(
		const UDataTableRelationshipProfile& Profile,
		const FDataTableRelationshipEvaluationOptions& Options = {});
};
