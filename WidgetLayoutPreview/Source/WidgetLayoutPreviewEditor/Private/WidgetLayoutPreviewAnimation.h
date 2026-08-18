#pragma once

#include "CoreMinimal.h"
#include "UObject/GCObject.h"

class UUMGSequencePlayer;
class UUserWidget;
class UWidgetAnimation;

struct FWidgetLayoutPreviewAnimationInfo
{
	// Widget Blueprint에서 발견한 애니메이션을 탭에 표시하기 위한 메타데이터다.
	FName PropertyName = NAME_None;
	FText DisplayName;
	TWeakObjectPtr<UWidgetAnimation> Animation;
	float Duration = 0.0f;
};

class FWidgetLayoutPreviewAnimation
{
public:
	// 선택한 widget의 UWidgetAnimation 프로퍼티를 찾아 이름순으로 반환한다.
	static TArray<FWidgetLayoutPreviewAnimationInfo> Discover(UUserWidget* Widget);

	// UI 재생 상태만 계산한다. 실제 pose 평가는 preview sequence player가 담당한다.
	static float ComputePlaybackTime(
		float CurrentTime,
		float DeltaSeconds,
		float PlaybackSpeed,
		float Duration,
		bool bLoop);

};

class FWidgetLayoutPreviewAnimationPlayer final : public FGCObject
{
public:
	virtual ~FWidgetLayoutPreviewAnimationPlayer() override;

	// WidgetAnimation을 preview 전용 sequence player에 연결한다.
	bool Initialize(UUserWidget* Widget, UWidgetAnimation* Animation, float Duration);
	bool Play(float StartTime, bool bLoop, float InPlaybackSpeed);
	void Pause();
	void Stop();
	// 콜백을 발생시키는 PlayAnimation 대신 지정한 시점의 pose만 평가한다.
	void SetPose(float RelativeTime);
	void SetLooping(bool bLoop);
	void Tick(float DeltaSeconds);
	void Reset();

	bool IsReady() const
	{
		return SequencePlayer != nullptr;
	}

	bool IsPlaying() const;
	float GetCurrentTime() const
	{
		return CurrentTime;
	}

#if WITH_DEV_AUTOMATION_TESTS
	UUMGSequencePlayer* GetSequencePlayerForTesting() const
	{
		return SequencePlayer;
	}

	UWidgetAnimation* GetPreviewAnimationForTesting() const
	{
		return PreviewAnimation;
	}
#endif

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override
	{
		return TEXT("FWidgetLayoutPreviewAnimationPlayer");
	}

private:
	void EvaluateCurrentPose();

	TObjectPtr<UWidgetAnimation> PreviewAnimation = nullptr;
	TObjectPtr<UUMGSequencePlayer> SequencePlayer = nullptr;
	float Duration = 0.0f;
	float CurrentTime = 0.0f;
	float PlaybackSpeed = 1.0f;
	bool bLooping = false;
	bool bPlaying = false;
};
