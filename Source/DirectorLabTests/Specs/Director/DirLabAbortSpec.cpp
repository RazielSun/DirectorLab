// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Lifecycle/DirLabFakeHost.h"

/*
 * A scene counts as played only when it Completed or was Skipped, a load ends live
 * scenes without a commit, a skip whose staging is refused is not a play, and the ends of the last
 * tick are settled before this tick's triggers.
 */
namespace FDirLabAbortSpecPrivate
{
	using F = FDirLabDirectorFixture;

	const TCHAR* StoryBody = TEXT("A: One. #line:a\nA: Two. #line:b\n<<set $ok = true>>\n");

	UDirLabConversation* Live(F& Fx)
	{
		for (UDirLabConversation* Conversation : Fx.Subsystem->GetConversations()) if (Conversation && !Conversation->IsFinished()) return Conversation;
		return nullptr;
	}

	bool Flag(F& Fx, const TCHAR* Name)
	{
		bool bValue = false;
		return Fx.Subsystem->GetBoolFact(Name, bValue) && bValue;
	}

	const FDirLabRuleCounter* Counter(const FDirLabSaveState& State, const FString& Identity)
	{
		return State.RuleCounters.FindByPredicate([&Identity](const FDirLabRuleCounter& C) { return C.Identity == Identity; });
	}

	bool HasTrace(F& Fx, const FString& Entry)
	{
		return Fx.TraceKinds().Contains(Entry);
	}
}

using namespace FDirLabAbortSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabAbortSpec, "DirectorLab.Director.Abort", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** The player dies on the second line of a once briefing (host -> CancelBlockingConversations). The briefing
	 *  is not consumed: the next trigger plays it again and its <<set>> runs. */
	TEST_METHOD(DeathMidOnceSceneReplays)
	{
		F Fx(TEXT("cut = profile(input: none)\n"));
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fx.Subsystem);
		ASSERT_THAT(IsTrue(Fx.Subsystem->RegisterHost(Host->AsInterface())));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("story"), TEXT("trigger: T, once: true, profile: cut"), StoryBody))));
		const FString Identity = Fx.RuleId(TEXT("s"), TEXT("story"));
		Fx.Trigger(TEXT("T"));
		Fx.Tick(0.5f, 3);
		ASSERT_THAT(IsTrue(Live(Fx) != nullptr && Live(Fx)->IsCommitted(), TEXT("the briefing presented its lines")));
		ASSERT_THAT(AreEqual(1, Fx.Director->GetPlays(Identity)));
		Fx.Subsystem->CancelBlockingConversations();
		Fx.RunToIdle();
		ASSERT_THAT(IsFalse(Flag(Fx, TEXT("ok")), TEXT("cut before its set")));
		ASSERT_THAT(AreEqual(0, Fx.Director->GetPlays(Identity), TEXT("Cancelled is not a play")));
		ASSERT_THAT(IsTrue(Counter(Fx.Subsystem->CaptureSaveState(), Identity) == nullptr, TEXT("nothing consumed in a save")));
		Fx.Trigger(TEXT("T"));
		Fx.RunToIdle();
		ASSERT_THAT(IsTrue(Flag(Fx, TEXT("ok")), TEXT("the replayed briefing ran its set")));
		ASSERT_THAT(AreEqual(1, Fx.Director->GetPlays(Identity)));
		const FDirLabRuleCounter* Done = Counter(Fx.Subsystem->CaptureSaveState(), Identity);
		ASSERT_THAT(IsTrue(Done && Done->bOnceConsumed, TEXT("completed: consumed")));
		const int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("T"));
		Fx.RunToIdle();
		ASSERT_THAT(IsTrue(Fx.TraceKinds(Mark).Contains(TEXT("Reject:story:once")), *F::Join(Fx.TraceKinds(Mark))));
		ASSERT_THAT(IsTrue(Host->IsAtBase()));
	}

	/** Every end other than Completed / Skipped rolls the commit back (SpeakerLost, Dropped, Error, Cancelled). */
	TEST_METHOD(EveryAbortRollsBack)
	{
		for (const EDirLabEndReason Reason : {EDirLabEndReason::Cancelled, EDirLabEndReason::SpeakerLost, EDirLabEndReason::Dropped,
			EDirLabEndReason::Error, EDirLabEndReason::Stale})
		{
			F Fx(TEXT(""));
			ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("story"), TEXT("trigger: T, once: true"), StoryBody))));
			const FString Identity = Fx.RuleId(TEXT("s"), TEXT("story"));
			Fx.Trigger(TEXT("T"));
			Fx.Tick(0.5f);
			UDirLabConversation* Conversation = Live(Fx);
			ASSERT_THAT(IsTrue(Conversation && Conversation->IsCommitted()));
			Conversation->Finish(Reason);
			Fx.RunToIdle();
			ASSERT_THAT(AreEqual(0, Fx.Director->GetPlays(Identity), *StaticEnum<EDirLabEndReason>()->GetNameStringByValue(static_cast<int64>(Reason))));
			Fx.Trigger(TEXT("T"));
			Fx.RunToIdle();
			ASSERT_THAT(IsTrue(Flag(Fx, TEXT("ok")), TEXT("plays again to its end")));
		}
		// Skipped counts: the skip fast-forwards through the set.
		F Skip(TEXT(""));
		ASSERT_THAT(IsTrue(Skip.AddScript(TEXT("s"), F::Node(TEXT("story"), TEXT("trigger: T, once: true"), StoryBody))));
		Skip.Trigger(TEXT("T"));
		Skip.Tick(0.5f);
		ASSERT_THAT(IsNotNull(Live(Skip)));
		Live(Skip)->Finish(EDirLabEndReason::Skipped);
		Skip.RunToIdle();
		ASSERT_THAT(AreEqual(1, Skip.Director->GetPlays(Skip.RuleId(TEXT("s"), TEXT("story")))));
	}

	/** A sequential pool steps back to the member that was cut off, so it is the one that plays next. */
	TEST_METHOD(SequentialPoolStepsBack)
	{
		F Fx(TEXT("p = pool(select: sequential)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("first"), TEXT("trigger: T, pool: p"), F::Lines(TEXT("A"), 2, TEXT("f")))
			+ F::Node(TEXT("second"), TEXT("trigger: T, pool: p"), F::Lines(TEXT("A"), 1, TEXT("s"))))));
		Fx.Trigger(TEXT("T"));
		Fx.Tick(0.5f);
		ASSERT_THAT(IsTrue(Live(Fx) && Live(Fx)->GetRuleId().Node == FName(TEXT("first"))));
		Live(Fx)->Stop();
		Fx.RunToIdle();
		const int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("T"));
		Fx.RunToIdle();
		ASSERT_THAT(IsTrue(Fx.TraceKinds(Mark).Contains(TEXT("Start:first")), *F::Join(Fx.TraceKinds(Mark))));
	}

	/** A save applied while a scene plays ends it (Reloaded): it neither writes its remaining sets over the loaded
	 *  facts nor has its live commit subtracted from the loaded counters. */
	TEST_METHOD(LoadMidSceneEndsLiveScenes)
	{
		F Fx(TEXT("fact(name: gold, type: number, persist: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("y"), TEXT("trigger: T, max_plays: 10"), TEXT("A: Pay. #line:a\nA: Paid. #line:b\n<<set $gold = $gold - 10>>\n")))));
		const FString Identity = Fx.RuleId(TEXT("s"), TEXT("y"));
		ASSERT_THAT(IsTrue(Fx.Subsystem->SetNumberFact(TEXT("gold"), 100.0)));
		Fx.Trigger(TEXT("T"));
		Fx.RunToIdle();
		double Gold = 0.0;
		ASSERT_THAT(IsTrue(Fx.Subsystem->GetNumberFact(TEXT("gold"), Gold) && Gold == 90.0));
		const FDirLabSaveState Saved = Fx.Subsystem->CaptureSaveState();
		Fx.Trigger(TEXT("T"));
		Fx.Tick(0.5f);
		UDirLabConversation* Conversation = Live(Fx);
		ASSERT_THAT(IsTrue(Conversation && Conversation->IsCommitted()));
		bool bEndedReloaded = false;
		const FDelegateHandle Handle = Fx.Subsystem->OnConversationEnded.AddLambda([&bEndedReloaded](UDirLabConversation*, EDirLabEndReason Reason)
		{
			bEndedReloaded |= Reason == EDirLabEndReason::Reloaded;
		});
		FString Error;
		ASSERT_THAT(IsTrue(Fx.Subsystem->ApplySaveState(Saved, Error), *Error));
		Fx.Subsystem->OnConversationEnded.Remove(Handle);
		ASSERT_THAT(IsTrue(Conversation->IsFinished() && Conversation->GetEndReason() == EDirLabEndReason::Reloaded));
		ASSERT_THAT(IsTrue(bEndedReloaded, TEXT("listeners hear the reason")));
		ASSERT_THAT(AreEqual(0, Fx.Subsystem->NumLiveConversations()));
		const FDirLabRuleCounter* AfterLoad = Counter(Fx.Subsystem->CaptureSaveState(), Identity);
		ASSERT_THAT(IsTrue(AfterLoad && AfterLoad->Plays == 1, TEXT("the loaded play count, not one less")));
		Fx.RunToIdle();
		ASSERT_THAT(IsTrue(Fx.Subsystem->GetNumberFact(TEXT("gold"), Gold) && Gold == 90.0, TEXT("the ended scene did not pay again")));
	}

	/** Skip pressed while a once scene waits for its delay and the host refuses the staging: a failed start
	 *  (Error), never Skipped - not consumed, not seen, plays later. */
	TEST_METHOD(SkipWithRefusedStagingIsNotAPlay)
	{
		F Fx(TEXT("cut = profile(input: none, skippable: true)\n"));
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fx.Subsystem);
		ASSERT_THAT(IsTrue(Fx.Subsystem->RegisterHost(Host->AsInterface())));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("story"), TEXT("trigger: T, once: true, delay: 2, profile: cut"), StoryBody))));
		const FString Identity = Fx.RuleId(TEXT("s"), TEXT("story"));
		Fx.Trigger(TEXT("T"));
		Fx.Tick(0.5f);
		UDirLabConversation* Conversation = Live(Fx);
		ASSERT_THAT(IsTrue(Conversation && Conversation->GetState() == EDirLabConversationState::Delayed));
		Host->bRefuseStaging = true;
		Conversation->RequestSkip();
		ASSERT_THAT(IsTrue(Conversation->IsFinished() && Conversation->GetEndReason() == EDirLabEndReason::Error));
		Fx.RunToIdle();
		ASSERT_THAT(AreEqual(0, Fx.Director->GetPlays(Identity)));
		ASSERT_THAT(IsFalse(Fx.Subsystem->CaptureSaveState().SeenStagedScenes.Contains(TEXT("story"))));
		ASSERT_THAT(IsFalse(Flag(Fx, TEXT("ok"))));
		Host->bRefuseStaging = false;
		Fx.Trigger(TEXT("T"));
		Fx.Tick(0.5f, 12);
		ASSERT_THAT(IsTrue(Flag(Fx, TEXT("ok")), TEXT("plays later")));
	}

	/** A trigger fired from OnConversationEnded starts on a one-slot channel without a queue (the ended scene has
	 *  left its slot before the trigger is decided). */
	TEST_METHOD(TriggerFromEndedHandlerStarts)
	{
		F Fx(TEXT(""));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("a"), TEXT("trigger: A"), F::Lines(TEXT("A"), 1, TEXT("a")))
			+ F::Node(TEXT("next"), TEXT("trigger: N"), F::Lines(TEXT("B"), 1, TEXT("n"))))));
		UDirLabSubsystem* Subsystem = Fx.Subsystem;
		const FDelegateHandle Handle = Subsystem->OnConversationEnded.AddLambda([Subsystem](UDirLabConversation* Conversation, EDirLabEndReason)
		{
			if (Conversation->GetRuleId().Node == FName(TEXT("a"))) Subsystem->TriggerConcept(TEXT("N"));
		});
		Fx.Trigger(TEXT("A"));
		Fx.RunToIdle();
		Subsystem->OnConversationEnded.Remove(Handle);
		const TArray<FString> Trace = Fx.TraceKinds();
		ASSERT_THAT(IsTrue(Trace.Contains(TEXT("Start:next")), *F::Join(Trace)));
		ASSERT_THAT(IsFalse(Trace.Contains(TEXT("Reject:next:busy")), *F::Join(Trace)));
	}

	/** On a channel with free slots the chained trigger still waits for the channel gap of the scene that ended. */
	TEST_METHOD(TriggerFromEndedHandlerKeepsGap)
	{
		F Fx(TEXT("ch = channel(slots: 2, gap: 2, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("a"), TEXT("trigger: A, channel: ch"), F::Lines(TEXT("A"), 1, TEXT("a")))
			+ F::Node(TEXT("next"), TEXT("trigger: N, channel: ch"), F::Lines(TEXT("B"), 1, TEXT("n"))))));
		UDirLabSubsystem* Subsystem = Fx.Subsystem;
		double Ended = -1.0;
		const FDelegateHandle Handle = Subsystem->OnConversationEnded.AddLambda([Subsystem, &Ended](UDirLabConversation* Conversation, EDirLabEndReason)
		{
			if (Conversation->GetRuleId().Node != FName(TEXT("a"))) return;
			Ended = Conversation->GetEndTime();
			Subsystem->TriggerConcept(TEXT("N"));
		});
		Fx.Trigger(TEXT("A"));
		Fx.Tick(0.5f, 12);
		Subsystem->OnConversationEnded.Remove(Handle);
		const double Started = Fx.TimeOf(EDirLabTraceKind::Start, TEXT("next"));
		ASSERT_THAT(IsTrue(Ended >= 0.0 && Started >= 0.0, *F::Join(Fx.TraceKinds())));
		ASSERT_THAT(IsTrue(Started - Ended >= 2.0 - KINDA_SMALL_NUMBER, *FString::Printf(TEXT("end %.2f start %.2f"), Ended, Started)));
	}
};
#endif
