#include "GCViewerSnapshotService.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Serialization/ArchiveCountMem.h"
#include "UObject/UObjectIterator.h"

UClass* FGCViewerSnapshotService::ResolveFilterClass(const FString& ClassFilter, FString& OutError) const
{
	// UObject의 관례적 U 접두사는 한 번만 제거하며 부분 일치 검색은 허용하지 않는다.
	FString ClassName = ClassFilter.TrimStartAndEnd();
	if (ClassName.IsEmpty() || ClassName.Equals(TEXT("UObject"), ESearchCase::IgnoreCase) || ClassName.Equals(TEXT("Object"), ESearchCase::IgnoreCase))
	{
		return UObject::StaticClass();
	}
	UClass* Result = FindFirstObject<UClass>(*ClassName, EFindFirstObjectOptions::None, ELogVerbosity::NoLogging);
	if (!Result && ClassName.StartsWith(TEXT("U")) && ClassName.Len() > 1)
	{
		const FString WithoutNativePrefix = ClassName.RightChop(1);
		Result = FindFirstObject<UClass>(*WithoutNativePrefix, EFindFirstObjectOptions::None, ELogVerbosity::NoLogging);
	}
	if (!Result)
	{
		OutError = FString::Printf(TEXT("Class not found: %s"), *ClassName);
	}
	return Result;
}

bool FGCViewerSnapshotService::HasActivePIEWorld() const
{
	if (!GEngine)
	{
		return false;
	}
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if (WorldContext.WorldType == EWorldType::PIE && WorldContext.World())
		{
			return true;
		}
	}
	return false;
}

bool FGCViewerSnapshotService::IsObjectInPIEWorld(const UObject* Object) const
{
	if (!IsValid(Object))
	{
		return false;
	}

	const UWorld* World = Cast<UWorld>(Object);
	if (!World)
	{
		World = Object->GetWorld();
	}
	if (!World)
	{
		World = Object->GetTypedOuter<UWorld>();
	}
	return World && World->WorldType == EWorldType::PIE;
}

void FGCViewerSnapshotService::CaptureObjects(UClass* FilterClass, TMap<FObjectKey, FGCViewerObjectInfo>& OutObjects) const
{
	OutObjects.Reset();
	if (!FilterClass)
	{
		return;
	}

	// 에디터에 로드된 BP CDO/Designer Preview가 Added로 오인되지 않도록 PIE 인스턴스만 수집한다.
	for (FThreadSafeObjectIterator It(FilterClass); It; ++It)
	{
		UObject* Object = *It;
		if (Object->HasAnyFlags(RF_ClassDefaultObject) || !IsObjectInPIEWorld(Object))
		{
			continue;
		}

		FArchiveCountMem MemoryCounter(Object);
		FGCViewerObjectInfo Info;
		Info.Key = FObjectKey(Object);
		Info.Name = Object->GetName();
		Info.Path = Object->GetPathName();
		Info.ClassName = Object->GetClass()->GetName();
		Info.OuterPath = Object->GetOuter() ? Object->GetOuter()->GetPathName() : FString();
		Info.Size = static_cast<int64>(MemoryCounter.GetMax());
		Info.Object = Object;
		OutObjects.Add(Info.Key, MoveTemp(Info));
	}
}

void FGCViewerSnapshotService::Compare(const TMap<FObjectKey, FGCViewerObjectInfo>& BaselineObjects,
	const TMap<FObjectKey, FGCViewerObjectInfo>& CurrentObjects,
	TArray<TSharedPtr<FGCViewerObjectInfo>>& OutRows,
	int32& OutAddedCount, int32& OutRemovedCount, int32& OutExistingCount) const
{
	OutRows.Reset(BaselineObjects.Num() + CurrentObjects.Num());
	OutAddedCount = OutRemovedCount = OutExistingCount = 0;

	// 경로 문자열 대신 FObjectKey를 비교해 이름이 같은 서로 다른 인스턴스를 구분한다.
	for (const TPair<FObjectKey, FGCViewerObjectInfo>& Pair : CurrentObjects)
	{
		TSharedPtr<FGCViewerObjectInfo> Row = MakeShared<FGCViewerObjectInfo>(Pair.Value);
		if (BaselineObjects.Contains(Pair.Key))
		{
			Row->State = EGCViewerObjectState::Existing;
			++OutExistingCount;
		}
		else
		{
			Row->State = EGCViewerObjectState::Added;
			++OutAddedCount;
		}
		OutRows.Add(Row);
	}

	for (const TPair<FObjectKey, FGCViewerObjectInfo>& Pair : BaselineObjects)
	{
		if (!CurrentObjects.Contains(Pair.Key))
		{
			TSharedPtr<FGCViewerObjectInfo> Row = MakeShared<FGCViewerObjectInfo>(Pair.Value);
			Row->State = EGCViewerObjectState::Removed;
			Row->Object.Reset();
			OutRows.Add(Row);
			++OutRemovedCount;
		}
	}

	OutRows.Sort([](const TSharedPtr<FGCViewerObjectInfo>& A, const TSharedPtr<FGCViewerObjectInfo>& B)
	{
		return A->State != B->State ? static_cast<uint8>(A->State) < static_cast<uint8>(B->State) : A->Path < B->Path;
	});
}
