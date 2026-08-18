#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "WidgetLayoutPreviewTestObjects.generated.h"

class UWidgetAnimation;
class UUMGSequencePlayer;

UCLASS(Transient)
class UWidgetLayoutPreviewAnimationFixture : public UUserWidget
{
	GENERATED_BODY()

public:
	UPROPERTY(Transient)
	TObjectPtr<UWidgetAnimation> FixtureAnimation;

	int32 AnimationStartedCount = 0;
	int32 AnimationFinishedCount = 0;

protected:
	virtual void OnAnimationStartedPlaying(UUMGSequencePlayer& Player) override
	{
		++AnimationStartedCount;
	}

	virtual void OnAnimationFinishedPlaying(UUMGSequencePlayer& Player) override
	{
		++AnimationFinishedCount;
	}
};
