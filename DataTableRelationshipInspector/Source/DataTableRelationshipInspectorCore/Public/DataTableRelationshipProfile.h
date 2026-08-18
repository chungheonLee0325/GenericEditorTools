#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "DataTableRelationshipProfile.generated.h"

class FDataValidationContext;
class UDataTable;

UENUM(BlueprintType)
enum class EDataTableRelationshipCardinality : uint8
{
	// 하나의 source 행이 target을 몇 개까지 가리킬 수 있는지 정의한다.
	ManyToOne,
	OneToOne,
	OneToMany,
	ManyToMany
};

UENUM(BlueprintType)
enum class EDataTableRelationshipStringComparison : uint8
{
	// 문자열 키 비교 방식. 숫자나 FName 키에는 적용되지 않는다.
	Exact,
	IgnoreCase
};

USTRUCT(BlueprintType)
struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipKeyComponent
{
	GENERATED_BODY()

	// 행 구조체 안에서 키로 읽을 프로퍼티 경로다. 예: ItemId, Reward.ItemId, Rewards[].ItemId.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	FString Path;

	// FString 키를 비교할 때만 사용한다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	EDataTableRelationshipStringComparison StringComparison =
		EDataTableRelationshipStringComparison::Exact;

	// 이 값 중 하나면 관계를 조회하지 않는 null 키로 취급한다. 예: 정수 ID의 "0".
	UPROPERTY(EditAnywhere, Category = "Relationship")
	TArray<FString> NullLiterals;
};

USTRUCT(BlueprintType)
struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipTable
{
	GENERATED_BODY()

	// 프로필 안에서 사용할 짧은 이름이다. 관계 정의는 이 alias로 테이블을 연결한다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	FName Alias = NAME_None;

	// 관계 평가 시 로드할 DataTable이다. 프로필은 테이블을 직접 소유하지 않는다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	TSoftObjectPtr<UDataTable> Table;

	// 선택한 행을 빠르게 확인하기 위해 Inspector에 표시할 추가 경로다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	TArray<FString> DefaultPreviewPaths;
};

USTRUCT(BlueprintType)
struct DATATABLERELATIONSHIPINSPECTORCORE_API FDataTableRelationshipDefinition
{
	GENERATED_BODY()

	// 프로필 안에서 유일해야 하는 관계 이름이다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	FName Id = NAME_None;

	// Source와 Target은 위 Tables 배열의 Alias를 사용한다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	FName SourceTableAlias = NAME_None;

	UPROPERTY(EditAnywhere, Category = "Relationship")
	TArray<FDataTableRelationshipKeyComponent> SourceKey;

	UPROPERTY(EditAnywhere, Category = "Relationship")
	FName TargetTableAlias = NAME_None;

	// SourceKey와 TargetKey는 같은 개수의 컴포넌트로 typed tuple을 만든다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	TArray<FDataTableRelationshipKeyComponent> TargetKey;

	// 관계 cardinality를 검사할 때 사용하는 방향이다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	EDataTableRelationshipCardinality Cardinality =
		EDataTableRelationshipCardinality::ManyToOne;

	// true이면 null이 아닌 source 키가 target을 찾지 못할 때 오류로 진단한다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	bool bRequired = true;

	// 같은 forward edge를 이용해 target 행에서 source 행으로 이동할 수 있게 한다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	bool bBuildReverseReferences = true;

	// target 행을 선택했을 때 Inspector에 표시할 추가 경로다.
	UPROPERTY(EditAnywhere, Category = "Relationship")
	TArray<FString> TargetPreviewPaths;
};

UCLASS(BlueprintType, NotBlueprintable)
class DATATABLERELATIONSHIPINSPECTORCORE_API UDataTableRelationshipProfile final : public UDataAsset
{
	GENERATED_BODY()

public:
	// 구조가 바뀌는 프로필을 구분하기 위한 버전이다.
	UPROPERTY(VisibleAnywhere, Category = "Relationship")
	int32 SchemaVersion = 1;

	UPROPERTY(EditAnywhere, Category = "Relationship", meta = (TitleProperty = "Alias"))
	TArray<FDataTableRelationshipTable> Tables;

	UPROPERTY(EditAnywhere, Category = "Relationship", meta = (TitleProperty = "Id"))
	TArray<FDataTableRelationshipDefinition> Relationships;

	virtual bool IsEditorOnly() const override
	{
		return true;
	}

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
