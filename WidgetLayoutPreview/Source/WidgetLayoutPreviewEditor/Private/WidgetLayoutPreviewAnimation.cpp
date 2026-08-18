#include "WidgetLayoutPreviewAnimation.h"

#include "Animation/WidgetAnimation.h"
#include "Blueprint/UserWidget.h"
#include "Evaluation/MovieScenePlayback.h"
#include "MovieScene.h"
#include "MovieSceneTimeHelpers.h"
#include "UObject/UnrealType.h"
#include "WidgetLayoutPreviewSequencePlayer.h"

TArray<FWidgetLayoutPreviewAnimationInfo> FWidgetLayoutPreviewAnimation::Discover(UUserWidget* Widget)
{
	TArray<FWidgetLayoutPreviewAnimationInfo> Result;
	if (!Widget)
	{
		return Result;
	}

	for (TFieldIterator<FObjectPropertyBase> PropertyIt(
		Widget->GetClass(),
		EFieldIteratorFlags::IncludeSuper);
		PropertyIt;
		++PropertyIt)
	{
		FObjectPropertyBase* Property = *PropertyIt;
		if (!Property->PropertyClass
			|| !Property->PropertyClass->IsChildOf(UWidgetAnimation::StaticClass()))
		{
			continue;
		}

		UWidgetAnimation* Animation = Cast<UWidgetAnimation>(
			Property->GetObjectPropertyValue_InContainer(Widget));
		if (!Animation || !Animation->GetMovieScene())
		{
			continue;
		}

		FWidgetLayoutPreviewAnimationInfo Info;
		Info.PropertyName = Property->GetFName();
		Info.DisplayName = Animation->GetDisplayName();
		Info.Animation = Animation;
		Info.Duration = FMath::Max(0.0f, Animation->GetEndTime() - Animation->GetStartTime());
		Result.Add(MoveTemp(Info));
	}

	Result.Sort([](
		const FWidgetLayoutPreviewAnimationInfo& Left,
		const FWidgetLayoutPreviewAnimationInfo& Right)
	{
		return Left.PropertyName.ToString() < Right.PropertyName.ToString();
	});
	return Result;
}

float FWidgetLayoutPreviewAnimation::ComputePlaybackTime(
	float CurrentTime,
	float DeltaSeconds,
	float PlaybackSpeed,
	float Duration,
	bool bLoop)
{
	if (!FMath::IsFinite(Duration) || Duration <= SMALL_NUMBER)
	{
		return 0.0f;
	}

	const float SafeCurrentTime = FMath::IsFinite(CurrentTime) ? CurrentTime : 0.0f;
	const float SafeDelta = FMath::IsFinite(DeltaSeconds) ? DeltaSeconds : 0.0f;
	const float SafeSpeed = FMath::IsFinite(PlaybackSpeed) ? PlaybackSpeed : 0.0f;
	float NextTime = SafeCurrentTime + SafeDelta * SafeSpeed;

	if (bLoop)
	{
		NextTime = FMath::Fmod(NextTime, Duration);
		if (NextTime < 0.0f)
		{
			NextTime += Duration;
		}
		return NextTime;
	}
	return FMath::Clamp(NextTime, 0.0f, Duration);
}

FWidgetLayoutPreviewAnimationPlayer::~FWidgetLayoutPreviewAnimationPlayer()
{
	Reset();
}

bool FWidgetLayoutPreviewAnimationPlayer::Initialize(
	UUserWidget* Widget,
	UWidgetAnimation* Animation,
	float InDuration)
{
	Reset();
	if (!Widget
		|| !Animation
		|| !Animation->GetMovieScene()
		|| !FMath::IsFinite(InDuration)
		|| InDuration <= SMALL_NUMBER)
	{
		return false;
	}

	Duration = InDuration;
	PreviewAnimation = DuplicateObject<UWidgetAnimation>(Animation, Widget);
	if (!PreviewAnimation || !PreviewAnimation->GetMovieScene())
	{
		Reset();
		return false;
	}
	PreviewAnimation->SetSequenceFlags(
		PreviewAnimation->GetFlags() | EMovieSceneSequenceFlags::BlockingEvaluation);
	PreviewAnimation->IterateDynamicBindings(
		[](const FGuid&, FMovieSceneDynamicBinding& Binding)
		{
			Binding = FMovieSceneDynamicBinding();
		});
	SequencePlayer = NewObject<UWidgetLayoutPreviewSequencePlayer>(Widget, NAME_None, RF_Transient);
	SequencePlayer->InitSequencePlayer(*PreviewAnimation, *Widget);
	FMovieSceneRootEvaluationTemplateInstance& EvaluationTemplate =
		SequencePlayer->GetEvaluationTemplate();
	EvaluationTemplate.Initialize(*PreviewAnimation, *SequencePlayer, nullptr);
	EvaluationTemplate.EnableGlobalPreAnimatedStateCapture();
	CurrentTime = 0.0f;
	PlaybackSpeed = 1.0f;
	bLooping = false;
	bPlaying = false;
	EvaluateCurrentPose();
	return true;
}

bool FWidgetLayoutPreviewAnimationPlayer::Play(
	float StartTime,
	bool bLoop,
	float InPlaybackSpeed)
{
	if (!SequencePlayer
		|| !FMath::IsFinite(InPlaybackSpeed)
		|| FMath::IsNearlyZero(InPlaybackSpeed))
	{
		return false;
	}

	CurrentTime = FMath::Clamp(StartTime, 0.0f, Duration);
	PlaybackSpeed = FMath::Abs(InPlaybackSpeed);
	bLooping = bLoop;
	bPlaying = CurrentTime < Duration || bLooping;
	EvaluateCurrentPose();
	return true;
}

void FWidgetLayoutPreviewAnimationPlayer::Pause()
{
	if (SequencePlayer)
	{
		bPlaying = false;
		EvaluateCurrentPose();
	}
}

void FWidgetLayoutPreviewAnimationPlayer::Stop()
{
	bPlaying = false;
	SetPose(0.0f);
}

void FWidgetLayoutPreviewAnimationPlayer::SetPose(float RelativeTime)
{
	if (!SequencePlayer)
	{
		return;
	}
	CurrentTime = FMath::Clamp(
		FMath::IsFinite(RelativeTime) ? RelativeTime : 0.0f,
		0.0f,
		Duration);
	bPlaying = false;
	EvaluateCurrentPose();
}

void FWidgetLayoutPreviewAnimationPlayer::SetLooping(bool bLoop)
{
	bLooping = bLoop;
}

void FWidgetLayoutPreviewAnimationPlayer::Tick(float DeltaSeconds)
{
	if (!SequencePlayer || !bPlaying || !FMath::IsFinite(DeltaSeconds))
	{
		return;
	}

	CurrentTime = FWidgetLayoutPreviewAnimation::ComputePlaybackTime(
		CurrentTime,
		FMath::Max(0.0f, DeltaSeconds),
		PlaybackSpeed,
		Duration,
		bLooping);
	if (!bLooping && CurrentTime >= Duration)
	{
		bPlaying = false;
	}
	EvaluateCurrentPose();
}

bool FWidgetLayoutPreviewAnimationPlayer::IsPlaying() const
{
	return SequencePlayer && bPlaying;
}

void FWidgetLayoutPreviewAnimationPlayer::EvaluateCurrentPose()
{
	if (!SequencePlayer || !PreviewAnimation || !PreviewAnimation->GetMovieScene())
	{
		return;
	}

	UMovieScene* MovieScene = PreviewAnimation->GetMovieScene();
	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const TRange<FFrameNumber> PlaybackRange = MovieScene->GetPlaybackRange();
	const FFrameNumber PlaybackStart = UE::MovieScene::DiscreteInclusiveLower(PlaybackRange);
	const int32 FrameDuration = UE::MovieScene::DiscreteSize(PlaybackRange);
	if (!TickResolution.IsValid() || FrameDuration <= 0)
	{
		return;
	}

	const FFrameTime LastValidFrame(FrameDuration - 1, 0.99999994f);
	const FFrameTime RelativeFrame = FMath::Clamp(
		TickResolution.AsFrameTime(CurrentTime),
		FFrameTime(0),
		LastValidFrame);
	const FFrameTime AbsoluteFrame = FFrameTime(PlaybackStart) + RelativeFrame;
	FMovieSceneContext Context(
		FMovieSceneEvaluationRange(AbsoluteFrame, TickResolution),
		EMovieScenePlayerStatus::Scrubbing);
	Context.SetHasJumped(true);

	SequencePlayer->SetCurrentTime(TickResolution.AsSeconds(RelativeFrame));
	SequencePlayer->SetPlaybackStatus(EMovieScenePlayerStatus::Scrubbing);
	SequencePlayer->GetEvaluationTemplate().EvaluateSynchronousBlocking(Context);
	SequencePlayer->SetPlaybackStatus(EMovieScenePlayerStatus::Stopped);
}

void FWidgetLayoutPreviewAnimationPlayer::Reset()
{
	bPlaying = false;
	if (SequencePlayer)
	{
		SequencePlayer->SetPlaybackStatus(EMovieScenePlayerStatus::Stopped);
		SequencePlayer->RestorePreAnimatedState();
		SequencePlayer->TearDown();
		SequencePlayer = nullptr;
	}
	PreviewAnimation = nullptr;
	Duration = 0.0f;
	CurrentTime = 0.0f;
	PlaybackSpeed = 1.0f;
	bLooping = false;
}

void FWidgetLayoutPreviewAnimationPlayer::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(SequencePlayer);
	Collector.AddReferencedObject(PreviewAnimation);
}
