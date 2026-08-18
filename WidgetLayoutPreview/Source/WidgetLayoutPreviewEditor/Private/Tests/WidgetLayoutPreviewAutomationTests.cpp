#if WITH_DEV_AUTOMATION_TESTS

#include <limits>

#include "Animation/WidgetAnimation.h"
#include "Animation/UMGSequencePlayer.h"
#include "Blueprint/WidgetTree.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "MovieScene.h"
#include "SWidgetLayoutPreviewTab.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Tests/WidgetLayoutPreviewTestObjects.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"
#include "WidgetLayoutPreviewAnimation.h"
#include "WidgetLayoutPreviewEditorModule.h"
#include "WidgetLayoutPreviewProfile.h"
#include "WidgetLayoutPreviewSession.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetLayoutPreviewEmptyProfileTest,
	"WidgetLayoutPreview.Profile.EmptyProfileIsValid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetLayoutPreviewEmptyProfileTest::RunTest(const FString& Parameters)
{
	UWidgetLayoutPreviewProfile* Profile = NewObject<UWidgetLayoutPreviewProfile>(GetTransientPackage());
	FDataValidationContext Context;
	TestEqual(TEXT("Default resolution width"), Profile->PreviewResolution.X, 1920);
	TestEqual(TEXT("Default resolution height"), Profile->PreviewResolution.Y, 1080);
	TestFalse(TEXT("PreConstruct execution is opt-in"), Profile->bExecutePreConstruct);
	TestFalse(TEXT("Safe-zone visualization is opt-in"), Profile->bShowSafeZone);
	TestEqual(TEXT("Default safe-zone inset is five percent"), Profile->SafeZonePaddingPercent, FMargin(0.05f));
	const FWidgetLayoutPreviewEntry DefaultEntry;
	TestTrue(TEXT("A new entry has no project-specific category"), DefaultEntry.Category.IsNone());
	TestFalse(TEXT("A new entry is a full-screen entry unless marked as a fragment"), DefaultEntry.bFragment);
	TestEqual(TEXT("An empty profile is valid"), Profile->IsDataValid(Context), EDataValidationResult::Valid);
	TestEqual(TEXT("An empty profile has no validation errors"), Context.GetNumErrors(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetLayoutPreviewInvalidProfileTest,
	"WidgetLayoutPreview.Profile.InvalidEntries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetLayoutPreviewInvalidProfileTest::RunTest(const FString& Parameters)
{
	UWidgetLayoutPreviewProfile* Profile = NewObject<UWidgetLayoutPreviewProfile>(GetTransientPackage());
	Profile->PreviewResolution = FIntPoint::ZeroValue;
	Profile->BackgroundColor.R = std::numeric_limits<float>::quiet_NaN();
	Profile->SafeZonePaddingPercent = FMargin(0.75f, 0.0f, 0.3f, 0.0f);

	FWidgetLayoutPreviewEntry First;
	First.EntryName = TEXT("Duplicate");
	Profile->Entries.Add(First);
	FWidgetLayoutPreviewEntry Second;
	Second.EntryName = TEXT("Duplicate");
	Profile->Entries.Add(Second);

	FDataValidationContext Context;
	TestEqual(TEXT("Invalid profile fails validation"), Profile->IsDataValid(Context), EDataValidationResult::Invalid);
	TestTrue(TEXT("Invalid profile reports resolution, background, safe-zone, path, and duplicate errors"), Context.GetNumErrors() >= 6);

	FWidgetLayoutPreviewSession Session;
	TestFalse(TEXT("The runtime build path rejects the same invalid profile"), Session.Build(*Profile));
	TestNull(TEXT("An invalid profile never creates a preview Canvas"), Session.GetCanvas());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetLayoutPreviewExecutionSafetyTest,
	"WidgetLayoutPreview.Preview.ExecutionSafety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetLayoutPreviewExecutionSafetyTest::RunTest(const FString& Parameters)
{
	FWidgetLayoutPreviewSession Session;
	TestNotNull(TEXT("The session owns a dedicated preview world"), Session.GetPreviewWorld());
	if (!Session.GetPreviewWorld())
	{
		return false;
	}

	TStrongObjectPtr<UWidgetLayoutPreviewAnimationFixture> Fixture(
		NewObject<UWidgetLayoutPreviewAnimationFixture>(Session.GetPreviewWorld()));
	Fixture->WidgetTree = NewObject<UWidgetTree>(Fixture.Get());
	Fixture->SetRenderOpacity(1.0f);
	Fixture->FixtureAnimation = NewObject<UWidgetAnimation>(Fixture.Get());
	Fixture->FixtureAnimation->MovieScene = NewObject<UMovieScene>(Fixture->FixtureAnimation);
	UMovieScene* MovieScene = Fixture->FixtureAnimation->MovieScene;
	MovieScene->SetTickResolutionDirectly(FFrameRate(30, 1));
	MovieScene->SetPlaybackRange(0, 30);

	const FGuid FixtureBinding = MovieScene->AddPossessable(
		Fixture->GetName(),
		Fixture->GetClass());
	Fixture->FixtureAnimation->BindPossessableObject(
		FixtureBinding,
		*Fixture,
		Fixture.Get());
	Fixture->FixtureAnimation->AnimationBindings[0].DynamicBinding.Function =
		UWidget::StaticClass()->FindFunctionByName(TEXT("SetVisibility"));
	TestNotNull(
		TEXT("The fixture contains a project-code-capable dynamic resolver before preview duplication"),
		Fixture->FixtureAnimation->AnimationBindings[0].DynamicBinding.Function.Get());
	UMovieSceneFloatTrack* OpacityTrack = MovieScene->AddTrack<UMovieSceneFloatTrack>(FixtureBinding);
	OpacityTrack->SetPropertyNameAndPath(TEXT("RenderOpacity"), TEXT("RenderOpacity"));
	UMovieSceneFloatSection* OpacitySection = CastChecked<UMovieSceneFloatSection>(
		OpacityTrack->CreateNewSection());
	OpacitySection->SetRange(MovieScene->GetPlaybackRange());
	FMovieSceneFloatChannel* OpacityChannel =
		OpacitySection->GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0);
	OpacityChannel->SetDefault(0.25f);
	OpacityTrack->AddSection(*OpacitySection);

	FWidgetLayoutPreviewAnimationPlayer Player;
	TestTrue(
		TEXT("A non-zero standard Widget Animation initializes a callback-free preview player"),
		Player.Initialize(Fixture.Get(), Fixture->FixtureAnimation, 1.0f));
	TestEqual(TEXT("Initialization does not broadcast the widget start callback"), Fixture->AnimationStartedCount, 0);
	TestEqual(TEXT("Initialization evaluates the selected property pose synchronously"), Fixture->GetRenderOpacity(), 0.25f);
	UWidgetAnimation* PreviewAnimation = Player.GetPreviewAnimationForTesting();
	TestNotNull(TEXT("The preview owns a duplicated animation"), PreviewAnimation);
	if (PreviewAnimation)
	{
		TestTrue(
			TEXT("Preview duplication strips every dynamic binding resolver"),
			!PreviewAnimation->GetBindings().ContainsByPredicate(
				[](const FWidgetAnimationBinding& Binding)
				{
					return Binding.DynamicBinding.Function != nullptr;
				}));
	}
	UUMGSequencePlayer* SequencePlayer = Player.GetSequencePlayerForTesting();
	TestNotNull(TEXT("The preview owns a dedicated sequence evaluator"), SequencePlayer);
	if (!SequencePlayer)
	{
		return false;
	}
	FFrameTime DisabledUntilTime;
	TestTrue(TEXT("Movie Scene event triggers are disabled for preview evaluation"), SequencePlayer->IsDisablingEventTriggers(DisabledUntilTime));
	TestEqual(TEXT("Preview evaluation exposes no project event contexts"), SequencePlayer->GetEventContexts().Num(), 0);
	TestTrue(TEXT("Playback starts through the dedicated player"), Player.Play(0.0f, false, 1.0f));
	Player.Tick(2.0f);
	TestFalse(TEXT("Logical playback stops at the end without naturally stopping the sequence player"), Player.IsPlaying());
	TestEqual(TEXT("Non-loop playback clamps to its duration"), Player.GetCurrentTime(), 1.0f);
	TestEqual(TEXT("Reaching the end does not broadcast the widget finish callback"), Fixture->AnimationFinishedCount, 0);
	TestTrue(TEXT("Playback can restart after reaching the end"), Player.Play(0.0f, false, 1.0f));
	Player.Tick(0.1f);
	Player.Pause();
	Player.Stop();
	TestEqual(TEXT("Play, tick, pause, and stop do not broadcast project animation callbacks"), Fixture->AnimationStartedCount, 0);
	TestEqual(TEXT("Pause and stop do not broadcast the widget finish callback"), Fixture->AnimationFinishedCount, 0);
	TWeakObjectPtr<UUMGSequencePlayer> WeakSequencePlayer(SequencePlayer);
	Player.Reset();
	TestEqual(TEXT("Reset restores the pre-animated widget property"), Fixture->GetRenderOpacity(), 1.0f);
	CollectGarbage(RF_NoFlags, true);
	TestFalse(TEXT("Reset leaves no widget-owned stopped-player retention"), WeakSequencePlayer.IsValid());

	UWidgetAnimation* ZeroDurationAnimation = NewObject<UWidgetAnimation>(Fixture.Get());
	ZeroDurationAnimation->MovieScene = NewObject<UMovieScene>(ZeroDurationAnimation);
	FWidgetLayoutPreviewAnimationPlayer ZeroDurationPlayer;
	TestFalse(
		TEXT("A zero-duration animation cannot enter a permanent playing state"),
		ZeroDurationPlayer.Initialize(Fixture.Get(), ZeroDurationAnimation, 0.0f));
	TestFalse(TEXT("The rejected zero-duration player is not playing"), ZeroDurationPlayer.IsPlaying());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetLayoutPreviewCanvasSlotTest,
	"WidgetLayoutPreview.Layout.CanvasSlotApplication",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetLayoutPreviewCanvasSlotTest::RunTest(const FString& Parameters)
{
	UCanvasPanel* Canvas = NewObject<UCanvasPanel>(GetTransientPackage());
	UTextBlock* Text = NewObject<UTextBlock>(Canvas);
	UCanvasPanelSlot* Slot = Canvas->AddChildToCanvas(Text);
	TestNotNull(TEXT("Canvas slot is created"), Slot);
	if (!Slot)
	{
		return false;
	}

	FWidgetLayoutPreviewEntry Entry;
	Entry.CanvasLayout.Anchors = FAnchors(0.25f, 0.2f, 0.75f, 0.8f);
	Entry.CanvasLayout.Alignment = FVector2D(0.5f, 0.25f);
	Entry.CanvasLayout.Offsets = FMargin(10.0f, 20.0f, -30.0f, -40.0f);
	Entry.bAutoSize = true;
	Entry.ZOrder = 17;
	FWidgetLayoutPreviewSession::ApplyEntryLayout(*Slot, Entry);

	const FAnchorData Applied = Slot->GetLayout();
	TestEqual(TEXT("Minimum anchor"), Applied.Anchors.Minimum, Entry.CanvasLayout.Anchors.Minimum);
	TestEqual(TEXT("Maximum anchor"), Applied.Anchors.Maximum, Entry.CanvasLayout.Anchors.Maximum);
	TestEqual(TEXT("Alignment"), Applied.Alignment, Entry.CanvasLayout.Alignment);
	TestEqual(TEXT("Offsets"), Applied.Offsets, Entry.CanvasLayout.Offsets);
	TestEqual(TEXT("Auto size"), Slot->GetAutoSize(), Entry.bAutoSize);
	TestEqual(TEXT("Z-order"), Slot->GetZOrder(), Entry.ZOrder);
	Entry.EntryName = TEXT("SelectedEntry");
	Entry.bVisible = false;
	TestTrue(
		TEXT("The selected widget remains inspectable after Clear checks"),
		FWidgetLayoutPreviewSession::ShouldDisplayEntry(Entry, Entry.EntryName));
	TestFalse(
		TEXT("An unchecked non-selected widget remains hidden"),
		FWidgetLayoutPreviewSession::ShouldDisplayEntry(Entry, TEXT("OtherEntry")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetLayoutPreviewAnimationDiscoveryTest,
	"WidgetLayoutPreview.Animation.StandardPropertyDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetLayoutPreviewAnimationDiscoveryTest::RunTest(const FString& Parameters)
{
	UWidgetLayoutPreviewAnimationFixture* Fixture =
		NewObject<UWidgetLayoutPreviewAnimationFixture>(GetTransientPackage());
	Fixture->FixtureAnimation = NewObject<UWidgetAnimation>(Fixture);
	Fixture->FixtureAnimation->MovieScene = NewObject<UMovieScene>(Fixture->FixtureAnimation);

	const TArray<FWidgetLayoutPreviewAnimationInfo> Animations =
		FWidgetLayoutPreviewAnimation::Discover(Fixture);
	TestEqual(TEXT("One reflected standard animation is found"), Animations.Num(), 1);
	if (!Animations.IsEmpty())
	{
		TestEqual(TEXT("Animation property name is stable"), Animations[0].PropertyName, FName(TEXT("FixtureAnimation")));
		TestTrue(TEXT("Discovered pointer is the instance-bound animation"), Animations[0].Animation.Get() == Fixture->FixtureAnimation);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetLayoutPreviewPlaybackTimeTest,
	"WidgetLayoutPreview.Animation.PlaybackTime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetLayoutPreviewPlaybackTimeTest::RunTest(const FString& Parameters)
{
	TestEqual(
		TEXT("Non-loop playback clamps at duration"),
		FWidgetLayoutPreviewAnimation::ComputePlaybackTime(0.8f, 0.5f, 1.0f, 1.0f, false),
		1.0f);
	TestEqual(
		TEXT("Loop playback wraps"),
		FWidgetLayoutPreviewAnimation::ComputePlaybackTime(0.8f, 0.5f, 1.0f, 1.0f, true),
		0.3f,
		KINDA_SMALL_NUMBER);
	TestEqual(
		TEXT("Negative loop playback wraps from the end"),
		FWidgetLayoutPreviewAnimation::ComputePlaybackTime(0.1f, -0.2f, 1.0f, 1.0f, true),
		0.9f,
		KINDA_SMALL_NUMBER);
	TestEqual(
		TEXT("Zero duration is stable"),
		FWidgetLayoutPreviewAnimation::ComputePlaybackTime(0.5f, 1.0f, 1.0f, 0.0f, true),
		0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetLayoutPreviewDesignFlagsAndTabTest,
	"WidgetLayoutPreview.Preview.DesignFlagsAndTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetLayoutPreviewDesignFlagsAndTabTest::RunTest(const FString& Parameters)
{
	const EWidgetDesignFlags DefaultFlags = FWidgetLayoutPreviewSession::BuildDesignFlags(false);
	TestTrue(TEXT("Designing flag is always set"), EnumHasAnyFlags(DefaultFlags, EWidgetDesignFlags::Designing));
	TestTrue(TEXT("Previewing flag is always set"), EnumHasAnyFlags(DefaultFlags, EWidgetDesignFlags::Previewing));
	TestFalse(TEXT("ExecutePreConstruct flag is opt-in"), EnumHasAnyFlags(DefaultFlags, EWidgetDesignFlags::ExecutePreConstruct));

	const EWidgetDesignFlags OptInFlags = FWidgetLayoutPreviewSession::BuildDesignFlags(true);
	TestTrue(TEXT("ExecutePreConstruct flag is added on opt-in"), EnumHasAnyFlags(OptInFlags, EWidgetDesignFlags::ExecutePreConstruct));
	TestTrue(
		TEXT("The preview tab spawner is registered"),
		FGlobalTabmanager::Get()->HasTabSpawner(FWidgetLayoutPreviewEditorModule::TabName));
	const TSharedRef<SWidgetLayoutPreviewTab> Panel = SNew(SWidgetLayoutPreviewTab);
	TestEqual(TEXT("The restored preview workspace constructs one root child"), Panel->GetChildren()->Num(), 1);
	TestEqual(
		TEXT("DPI scales the Canvas logical width inside a fixed physical viewport"),
		SWidgetLayoutPreviewTab::ComputeLogicalPreviewSize(FIntPoint(1920, 1080), 2.0f),
		FVector2D(960.0f, 540.0f));
	TestEqual(
		TEXT("Normalized safe-zone insets scale independently on both axes"),
		SWidgetLayoutPreviewTab::ComputeSafeZonePadding(FVector2D(1000.0f, 500.0f), FMargin(0.1f, 0.2f, 0.15f, 0.25f)),
		FMargin(100.0f, 100.0f, 150.0f, 125.0f));
	return true;
}

#endif
