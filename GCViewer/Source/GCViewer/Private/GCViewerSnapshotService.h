#pragma once

#include "CoreMinimal.h"
#include "GCViewerModel.h"

class FGCViewerSnapshotService
{
public:
	// 정확한 클래스 이름만 해석한다. 부분 문자열 검색으로 유사 클래스가 섞이지 않도록 한다.
	UClass* ResolveFilterClass(const FString& ClassFilter, FString& OutError) const;
	bool HasActivePIEWorld() const;
	bool IsObjectInPIEWorld(const UObject* Object) const;
	// CDO와 에디터 미리보기 객체를 제외하고 현재 PIE World의 객체만 캡처한다.
	void CaptureObjects(UClass* FilterClass, TMap<FObjectKey, FGCViewerObjectInfo>& OutObjects) const;
	// FObjectKey 기준으로 Added/Removed/Existing을 계산한다.
	void Compare(const TMap<FObjectKey, FGCViewerObjectInfo>& BaselineObjects,
		const TMap<FObjectKey, FGCViewerObjectInfo>& CurrentObjects,
		TArray<TSharedPtr<FGCViewerObjectInfo>>& OutRows,
		int32& OutAddedCount, int32& OutRemovedCount, int32& OutExistingCount) const;
};
