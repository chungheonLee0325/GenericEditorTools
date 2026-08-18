// Copyright Epic Games, Inc. All Rights Reserved.

#include "Analysis/AnimationVisibilityAnalyzer.h"
#include "WidgetBlueprint.h"
#include "Animation/WidgetAnimation.h"
#include "MovieScene.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Tracks/MovieSceneByteTrack.h"
#include "Tracks/MovieScenePropertyTrack.h"
#include "Components/Widget.h"

FAnimationVisibilityResult FAnimationVisibilityAnalyzer::Analyze(UWidgetBlueprint* WidgetBP)
{
	FAnimationVisibilityResult Result;

	if (!WidgetBP)
	{
		return Result;
	}

	// 모든 애니메이션 순회
	for (UWidgetAnimation* Animation : WidgetBP->Animations)
	{
		if (Animation)
		{
			AnalyzeAnimation(Animation, Result);
		}
	}

	if (bEnableDebugLogs && !Result.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("[AnimationVisibilityAnalyzer] Found %d widgets with visibility control"),
			Result.WidgetVisibilityMap.Num());
		for (const auto& Pair : Result.WidgetVisibilityMap)
		{
			UE_LOG(LogTemp, Warning, TEXT("  Widget: %s"), *Pair.Key);
			for (const FAnimVisibilityInfo& Info : Pair.Value.AffectingAnimations)
			{
				UE_LOG(LogTemp, Warning, TEXT("    - %s: %s"), *Info.AnimationName, *Info.GetTypeString());
			}
		}
	}

	return Result;
}

void FAnimationVisibilityAnalyzer::AnalyzeAnimation(UWidgetAnimation* Animation, FAnimationVisibilityResult& OutResult)
{
	if (!Animation)
	{
		return;
	}

	UMovieScene* MovieScene = Animation->GetMovieScene();
	if (!MovieScene)
	{
		return;
	}

	FString AnimationName = Animation->GetName();

	// 바인딩별로 트랙 분석
	for (const FMovieSceneBinding& Binding : MovieScene->GetBindings())
	{
		FString WidgetName = Binding.GetName();

		// 이 바인딩의 모든 트랙 검사
		for (UMovieSceneTrack* Track : Binding.GetTracks())
		{
			if (!Track)
			{
				continue;
			}

			EAnimVisibilityType DetectedType = EAnimVisibilityType::None;

			// 프로퍼티 트랙인 경우 프로퍼티 이름으로 판단
			if (UMovieScenePropertyTrack* PropTrack = Cast<UMovieScenePropertyTrack>(Track))
			{
				FName PropertyName = PropTrack->GetPropertyName();
				FString PropertyNameStr = PropertyName.ToString();

				// RenderOpacity 트랙
				if (PropertyNameStr.Contains(TEXT("RenderOpacity")) ||
					PropertyNameStr.Contains(TEXT("Render Opacity")))
				{
					DetectedType = EAnimVisibilityType::Opacity;
				}
				// Visibility 트랙
				else if (PropertyNameStr.Contains(TEXT("Visibility")))
				{
					DetectedType = EAnimVisibilityType::Visibility;
				}
				// ColorAndOpacity 트랙 (Alpha 채널)
				else if (PropertyNameStr.Contains(TEXT("ColorAndOpacity")) ||
						 PropertyNameStr.Contains(TEXT("Color and Opacity")))
				{
					DetectedType = EAnimVisibilityType::ColorAlpha;
				}
			}

			// 감지된 타입이 있으면 결과에 추가
			if (DetectedType != EAnimVisibilityType::None)
			{
				FWidgetAnimVisibilityData& WidgetData = OutResult.WidgetVisibilityMap.FindOrAdd(WidgetName);

				// 같은 애니메이션이 이미 있는지 확인
				FAnimVisibilityInfo* ExistingInfo = WidgetData.AffectingAnimations.FindByPredicate(
					[&AnimationName](const FAnimVisibilityInfo& Info)
					{
						return Info.AnimationName == AnimationName;
					});

				if (ExistingInfo)
				{
					// 기존 항목에 타입 추가
					ExistingInfo->VisibilityType |= DetectedType;
				}
				else
				{
					// 새 항목 추가
					FAnimVisibilityInfo NewInfo;
					NewInfo.AnimationName = AnimationName;
					NewInfo.Animation = Animation;
					NewInfo.VisibilityType = DetectedType;
					WidgetData.AffectingAnimations.Add(NewInfo);
				}
			}
		}
	}
}
