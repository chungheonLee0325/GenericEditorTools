#pragma once

#include "Animation/UMGSequencePlayer.h"
#include "WidgetLayoutPreviewSequencePlayer.generated.h"

UCLASS(Transient)
class UWidgetLayoutPreviewSequencePlayer final : public UUMGSequencePlayer
{
	GENERATED_BODY()

public:
	virtual TArray<UObject*> GetEventContexts() const override
	{
		return {};
	}

	virtual bool IsDisablingEventTriggers(FFrameTime& DisabledUntilTime) const override
	{
		DisabledUntilTime = FFrameTime(TNumericLimits<int32>::Max());
		return true;
	}
};
