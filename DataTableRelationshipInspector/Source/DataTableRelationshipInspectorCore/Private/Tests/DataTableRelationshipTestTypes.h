#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "DataTableRelationshipTestTypes.generated.h"

UENUM()
enum class EDataTableRelationshipTestEnum : int8
{
	Invalid = -1,
	Valid = 1
};

USTRUCT()
struct FDataTableRelationshipTestNested
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Id = 0;

	UPROPERTY()
	FName Name = NAME_None;
};

USTRUCT()
struct FDataTableRelationshipTestGroup
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FDataTableRelationshipTestNested> Entries;
};

USTRUCT()
struct FDataTableRelationshipTestRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Id = 0;

	UPROPERTY()
	FName NameKey = NAME_None;

	UPROPERTY()
	FString StringKey;

	UPROPERTY()
	FDataTableRelationshipTestNested Nested;

	UPROPERTY()
	TArray<FDataTableRelationshipTestNested> Entries;

	UPROPERTY()
	TArray<FDataTableRelationshipTestGroup> Groups;

	UPROPERTY()
	int32 FixedIds[3] = {};

	UPROPERTY()
	int8 SmallSigned = 0;

	UPROPERTY()
	uint8 SmallUnsigned = 0;

	UPROPERTY()
	EDataTableRelationshipTestEnum EnumKey = EDataTableRelationshipTestEnum::Valid;

	UPROPERTY()
	TSoftObjectPtr<UObject> SoftKey;

	UPROPERTY()
	TMap<int32, int32> UnsupportedMap;
};
