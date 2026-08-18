#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "GCViewerTestObjects.generated.h"

USTRUCT()
struct FGCViewerReferenceTestStore
{
	// Map -> Struct -> Array 중첩 강참조 경로를 재현하는 테스트 컨테이너다.
	GENERATED_BODY()

	UPROPERTY()
	TArray<TObjectPtr<UObject>> Entries;
};

UCLASS()
class UGCViewerReferenceTestHolder : public UObject
{
	GENERATED_BODY()

public:
	// 단일/배열/중첩 컨테이너 강참조와 Weak 참조 제외를 한 객체에서 검증한다.
	UPROPERTY()
	TObjectPtr<UObject> Reference;

	UPROPERTY()
	TArray<TObjectPtr<UObject>> References;

	UPROPERTY()
	TWeakObjectPtr<UObject> WeakReference;

	UPROPERTY()
	TMap<int32, FGCViewerReferenceTestStore> Stores;
};
