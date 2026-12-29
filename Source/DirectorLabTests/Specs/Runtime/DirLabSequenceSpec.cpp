// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabSequenceDriver.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"
#include "LevelSequence.h"
#include "LevelSequencePlayer.h"
#include "MovieScene.h"
#include "MovieSceneMarkedFrame.h"
#include "UObject/Package.h"

/*
 * Shots against a real (transient) LevelSequence in a ticking game world: segments stop on their `to` marker, the same
 * asset keeps one player and one actor, a pause holds the shot, only reaching `to` ends it, a skip shows
 * the end of the last shot it passed and runs sets/events from a paused scene.
 */
namespace FDirLabSequenceSpecPrivate
{
	constexpr float Dt = 1.0f / 30.0f;

	/** Markers A..E one second apart (display rate 30 fps), playback range 0..5 s. */
	ULevelSequence* MakeSequence()
	{
		ULevelSequence* Sequence = NewObject<ULevelSequence>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), ULevelSequence::StaticClass(), TEXT("DirLabSpecSequence")));
		Sequence->Initialize();
		UMovieScene* MovieScene = Sequence->GetMovieScene();
		MovieScene->SetDisplayRate(FFrameRate(30, 1));
		const FFrameRate Tick = MovieScene->GetTickResolution();
		MovieScene->SetPlaybackRange(FFrameNumber(0), Tick.AsFrameNumber(5.0).Value);
		const TCHAR* Labels[] = { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("D"), TEXT("E") };
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Labels); ++Index)
		{
			FMovieSceneMarkedFrame Mark(Tick.AsFrameNumber(static_cast<double>(Index)));
			Mark.Label = Labels[Index];
			MovieScene->AddMarkedFrame(Mark);
		}
		return Sequence;
	}

	FString Shot(const ULevelSequence* Sequence, const TCHAR* From, const TCHAR* To, bool bWait = true)
	{
		return FString::Printf(TEXT("<<sequence %s marker=%s to=%s wait=%s>>\n"), *Sequence->GetPathName(), From, To, bWait ? TEXT("true") : TEXT("false"));
	}

	void Step(FDirLabLifecycleTestFixture& Fixture, float Seconds)
	{
		for (float T = 0.0f; T < Seconds; T += Dt) Fixture.Spawner.GetWorld().Tick(LEVELTICK_All, Dt);
	}

	/** Ticks until the predicate holds (true) or MaxSeconds pass (false). */
	template <typename FPredicate>
	bool StepUntil(FDirLabLifecycleTestFixture& Fixture, float MaxSeconds, FPredicate&& Predicate)
	{
		for (float T = 0.0f; T < MaxSeconds; T += Dt)
		{
			if (Predicate()) return true;
			Fixture.Spawner.GetWorld().Tick(LEVELTICK_All, Dt);
		}
		return Predicate();
	}

	/** Play position minus the marker's time, in display-rate frames. */
	double FramesFrom(const UDirLabConversation& Conversation, const TCHAR* Marker)
	{
		const UDirLabSequenceDriver* Driver = Conversation.GetSequenceDriverForTest();
		const ULevelSequencePlayer* Player = Driver ? Driver->GetPlayerForTest() : nullptr;
		if (!Player) return 1.0e6;
		return (Player->GetCurrentTime().Time - Driver->GetMarkerTimeForTest(Marker)).AsDecimal();
	}

	bool IsLine(const UDirLabConversation& Conversation, const TCHAR* LineId)
	{
		return Conversation.GetState() == EDirLabConversationState::Line && Conversation.GetLineView().LineId == FName(LineId);
	}
}

using namespace FDirLabSequenceSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabSequenceSpec, "DirectorLab.Runtime.Sequence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** Each segment stops on its `to`; consecutive segments of one asset share one player and one actor. */
	TEST_METHOD(SegmentsStopAtMarkersInOnePlayer)
	{
		FDirLabLifecycleTestFixture Fixture;
		ULevelSequence* Sequence = MakeSequence();
		UDirLabConversation* Conversation = Fixture.Start(Shot(Sequence, TEXT("A"), TEXT("B")) + TEXT("A: Between shots. #line:m1\n")
			+ Shot(Sequence, TEXT("B"), TEXT("C")) + TEXT("A: After. #line:m2\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Sequence));
		Step(Fixture, 0.5f);
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Sequence, TEXT("half way through A..B the shot still plays")));
		ASSERT_THAT(IsTrue(StepUntil(Fixture, 2.0f, [&] { return IsLine(*Conversation, TEXT("m1")); }), TEXT("the script continues after A..B")));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Conversation, TEXT("B"))) <= 1.0, FString::Printf(TEXT("stopped on B (off by %.2f frames)"), FramesFrom(*Conversation, TEXT("B")))));
		ASSERT_THAT(IsTrue(StepUntil(Fixture, 4.0f, [&] { return Conversation->GetState() == EDirLabConversationState::Sequence; })));
		ASSERT_THAT(IsTrue(StepUntil(Fixture, 2.0f, [&] { return IsLine(*Conversation, TEXT("m2")); }), TEXT("the script continues after B..C")));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Conversation, TEXT("C"))) <= 1.0, FString::Printf(TEXT("stopped on C (off by %.2f frames)"), FramesFrom(*Conversation, TEXT("C")))));
		ASSERT_THAT(AreEqual(1, Conversation->GetSequenceDriversCreatedForTest(), TEXT("one driver for both segments")));
		ASSERT_THAT(AreEqual(1, Fixture.NumSequenceActors(), TEXT("one sequence actor for both segments")));
		Conversation->Stop();
		Fixture.DrainFinished();
		ASSERT_THAT(AreEqual(0, Fixture.NumSequenceActors()));
	}

	/** A shot of another asset replaces the previous driver; nothing is orphaned. */
	TEST_METHOD(AnotherAssetReplacesTheDriver)
	{
		FDirLabLifecycleTestFixture Fixture;
		ULevelSequence* First = MakeSequence();
		ULevelSequence* Second = MakeSequence();
		UDirLabConversation* Conversation = Fixture.Start(Shot(First, TEXT("A"), TEXT("B")) + Shot(Second, TEXT("C"), TEXT("D")) + TEXT("A: Done. #line:d\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		ASSERT_THAT(IsTrue(StepUntil(Fixture, 4.0f, [&] { return IsLine(*Conversation, TEXT("d")); })));
		ASSERT_THAT(AreEqual(2, Conversation->GetSequenceDriversCreatedForTest()));
		ASSERT_THAT(AreEqual(1, Fixture.NumSequenceActors(), TEXT("the first asset's actor is gone")));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Conversation, TEXT("D"))) <= 1.0));
	}

	/** An interruption during <<sequence wait=true>> holds the shot; on resume it plays to `to` and the script goes on. */
	TEST_METHOD(SuspendDuringShotHoldsAndResumes)
	{
		FDirLabLifecycleTestFixture Fixture;
		ULevelSequence* Sequence = MakeSequence();
		UDirLabConversation* Conversation = Fixture.Start(Shot(Sequence, TEXT("A"), TEXT("B")) + TEXT("A: After. #line:z\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		Step(Fixture, 0.3f);
		Conversation->Suspend(false);
		const double Held = FramesFrom(*Conversation, TEXT("A"));
		Step(Fixture, 2.0f);
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Paused));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Conversation, TEXT("A")) - Held) <= 1.0, TEXT("the shot holds its frame while the conversation is suspended")));
		Conversation->Resume();
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Sequence));
		ASSERT_THAT(IsTrue(StepUntil(Fixture, 2.0f, [&] { return IsLine(*Conversation, TEXT("z")); }), TEXT("the conversation does not hang after the resume")));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Conversation, TEXT("B"))) <= 1.0));
	}

	/** A pause from outside (debugger, other code) is not the end of the shot. */
	TEST_METHOD(ExternalPauseDoesNotEndTheShot)
	{
		FDirLabLifecycleTestFixture Fixture;
		ULevelSequence* Sequence = MakeSequence();
		UDirLabConversation* Conversation = Fixture.Start(Shot(Sequence, TEXT("A"), TEXT("B")) + TEXT("A: After. #line:z\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		Step(Fixture, 0.3f);
		ULevelSequencePlayer* Player = Conversation->GetSequenceDriverForTest()->GetPlayerForTest();
		Player->Pause();
		Step(Fixture, 1.5f);
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Sequence, TEXT("the script still waits for the shot")));
		FMovieSceneSequencePlayToParams PlayTo;
		PlayTo.bExclusive = false;
		Player->PlayTo(FMovieSceneSequencePlaybackParams(FString(TEXT("B")), EUpdatePositionMethod::Play), PlayTo);
		ASSERT_THAT(IsTrue(StepUntil(Fixture, 2.0f, [&] { return IsLine(*Conversation, TEXT("z")); })));
	}

	/** Skipping through shots up to a choice shows the end of the last shot the script reached. */
	TEST_METHOD(SkipShowsLastShotBeforeChoice)
	{
		FDirLabLifecycleTestFixture Fixture;
		ULevelSequence* Sequence = MakeSequence();
		UDirLabConversation* Conversation = Fixture.Start(Shot(Sequence, TEXT("A"), TEXT("B")) + TEXT("A: One. #line:s1\n")
			+ Shot(Sequence, TEXT("B"), TEXT("C")) + TEXT("A: Pick. #line:s2\n-> Left. #line:o1\n-> Right. #line:o2\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		Step(Fixture, 0.2f);
		Conversation->RequestSkip();
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Choice));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Conversation, TEXT("C"))) <= 1.0, FString::Printf(TEXT("held on C (off by %.2f frames)"), FramesFrom(*Conversation, TEXT("C")))));
		ASSERT_THAT(AreEqual(1, Conversation->GetSequenceDriversCreatedForTest()));
		Step(Fixture, 1.0f);
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Conversation, TEXT("C"))) <= 1.0, TEXT("the held frame does not play on")));
	}

	/** As in the briefing: a skip while a wait=false shot still plays to its `to` seeks past that marker (the player
	 *  would clamp a jump past its pending PlayTo). Also a later segment that starts before the playing one ended. */
	TEST_METHOD(SkipWhileAShotPlaysSeeksPastIt)
	{
		FDirLabLifecycleTestFixture Fixture;
		ULevelSequence* Sequence = MakeSequence();
		UDirLabConversation* Conversation = Fixture.Start(Shot(Sequence, TEXT("A"), TEXT("B"), false) + TEXT("A: One. #line:w1\n")
			+ Shot(Sequence, TEXT("C"), TEXT("D"), false) + TEXT("A: Two. #line:w2\n-> Left. #line:wl\n-> Right. #line:wr\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		Step(Fixture, 0.2f);
		ASSERT_THAT(IsTrue(IsLine(*Conversation, TEXT("w1")) && Conversation->GetSequenceDriverForTest()->GetPlayerForTest()->IsPlaying()));
		Conversation->RequestSkip();
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Choice));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Conversation, TEXT("D"))) <= 1.0, FString::Printf(TEXT("held on D (off by %.2f frames)"), FramesFrom(*Conversation, TEXT("D")))));

		FDirLabLifecycleTestFixture Jump;
		UDirLabConversation* Early = Jump.Start(Shot(Sequence, TEXT("A"), TEXT("B"), false) + Shot(Sequence, TEXT("C"), TEXT("D")) + TEXT("A: Done. #line:j\n"));
		ASSERT_THAT(IsNotNull(Early));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Early, TEXT("C"))) <= 1.0, FString::Printf(TEXT("C..D starts on C (off by %.2f frames)"), FramesFrom(*Early, TEXT("C")))));
		ASSERT_THAT(IsTrue(StepUntil(Jump, 2.0f, [&] { return IsLine(*Early, TEXT("j")); })));
		ASSERT_THAT(IsTrue(FMath::Abs(FramesFrom(*Early, TEXT("D"))) <= 1.0));
	}

	/** Skipping a paused scene still runs its events; a suspended one stays paused at the choice and re-announces it. */
	TEST_METHOD(SkipWhilePausedRunsEvents)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Ended = Fixture.Start(TEXT("A: One. #line:p1\n<<event Test.Done>>\nA: Two. #line:p2\n"));
		ASSERT_THAT(IsNotNull(Ended));
		Ended->Pause();
		Ended->RequestSkip();
		ASSERT_THAT(IsTrue(Ended->IsFinished() && Ended->GetEndReason() == EDirLabEndReason::Skipped));
		ASSERT_THAT(IsTrue(Fixture.Host->Events.Contains(FName(TEXT("Test.Done")))));

		FDirLabLifecycleTestFixture Choice;
		int32 Announced = 0;
		Choice.Subsystem->OnChoiceStarted.AddLambda([&Announced](UDirLabConversation*, const TArray<FDirLabLineView>&) { ++Announced; });
		UDirLabConversation* Suspended = Choice.Start(TEXT("A: One. #line:q1\n<<event Test.Before>>\n-> X. #line:x\n-> Y. #line:y\n"));
		ASSERT_THAT(IsNotNull(Suspended));
		Suspended->Suspend(false);
		Suspended->RequestSkip();
		ASSERT_THAT(IsTrue(Choice.Host->Events.Contains(FName(TEXT("Test.Before")))));
		ASSERT_THAT(IsTrue(Suspended->GetState() == EDirLabConversationState::Paused, TEXT("still suspended")));
		Suspended->Resume();
		ASSERT_THAT(IsTrue(Suspended->GetState() == EDirLabConversationState::Choice));
		ASSERT_THAT(IsTrue(Announced >= 1, TEXT("the choice is announced when the scene resumes")));
	}

	/** A staged scene that is not skippable ignores SkipLine. */
	TEST_METHOD(SkipLineObeysProfile)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.StartProfile(TEXT("overlay"), TEXT("A: One. #line:a\nA: Two. #line:b\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		ASSERT_THAT(IsTrue(IsLine(*Conversation, TEXT("a"))));
		Conversation->SkipLine();
		ASSERT_THAT(IsTrue(IsLine(*Conversation, TEXT("a")), TEXT("overlay is not skippable")));
		UDirLabConversation* Skippable = Fixture.Start(TEXT("A: One. #line:c\nA: Two. #line:d\n"));
		ASSERT_THAT(IsNotNull(Skippable));
		Skippable->SkipLine();
		ASSERT_THAT(IsTrue(IsLine(*Skippable, TEXT("d"))));
	}
};

TEST_CLASS_WITH_FLAGS(FDirLabChoiceSpec, "DirectorLab.Runtime.Choice", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** Option tags, stable ids (ChooseById) and OnChoiceEnded paired with every OnChoiceStarted. */
	TEST_METHOD(TagsIdsAndEndReasons)
	{
		FDirLabLifecycleTestFixture Fixture;
		TArray<FDirLabLineView> Options;
		TArray<EDirLabChoiceEndReason> Ends;
		int32 Started = 0;
		Fixture.Subsystem->OnChoiceStarted.AddLambda([&](UDirLabConversation*, const TArray<FDirLabLineView>& In) { Options = In; ++Started; });
		Fixture.Subsystem->OnChoiceEnded.AddLambda([&](UDirLabConversation*, EDirLabChoiceEndReason Reason) { Ends.Add(Reason); });
		UDirLabConversation* Conversation = Fixture.Start(TEXT("-> Calm down. [tone=calm slot=up] #line:c1\n")
			TEXT("-> Shoot. <<if true>> [tone=angry] #line:c2\n-> Wait [sic] here. #line:c3\nA: After. #line:z\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		ASSERT_THAT(AreEqual(3, Options.Num()));
		ASSERT_THAT(AreEqual(FString(TEXT("Calm down.")), Options[0].Text.ToString(), TEXT("tags are not part of the text")));
		ASSERT_THAT(AreEqual(FString(TEXT("calm")), Options[0].Tags.FindRef(TEXT("tone"))));
		ASSERT_THAT(AreEqual(FString(TEXT("up")), Options[0].Tags.FindRef(TEXT("slot"))));
		ASSERT_THAT(AreEqual(FString(TEXT("angry")), Options[1].Tags.FindRef(TEXT("tone")), TEXT("tags after <<if>>")));
		ASSERT_THAT(AreEqual(FString(TEXT("Wait [sic] here.")), Options[2].Text.ToString(), TEXT("brackets inside the text stay text")));
		ASSERT_THAT(AreEqual(FName(TEXT("c2")), Options[1].LineId));

		Conversation->Pause();
		ASSERT_THAT(AreEqual(1, Ends.Num()));
		ASSERT_THAT(IsTrue(Ends[0] == EDirLabChoiceEndReason::Interrupted));
		Conversation->Resume();
		ASSERT_THAT(AreEqual(2, Started, TEXT("re-announced on resume")));
		ASSERT_THAT(IsFalse(Conversation->ChooseById(TEXT("nope"))));
		ASSERT_THAT(IsTrue(Conversation->ChooseById(TEXT("c2"))));
		ASSERT_THAT(AreEqual(2, Ends.Num()));
		ASSERT_THAT(IsTrue(Ends[1] == EDirLabChoiceEndReason::Chosen));
		ASSERT_THAT(IsTrue(Conversation->GetLineView().LineId == FName(TEXT("z"))));

		UDirLabConversation* Abandoned = Fixture.Start(TEXT("-> X. #line:x\n-> Y. #line:y\n"));
		ASSERT_THAT(IsNotNull(Abandoned));
		Abandoned->Stop();
		ASSERT_THAT(AreEqual(3, Ends.Num()));
		ASSERT_THAT(IsTrue(Ends[2] == EDirLabChoiceEndReason::Finished));
	}
};
#endif
