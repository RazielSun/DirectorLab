// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "DirLabConversation.h"

namespace FDirLabQueuePrivate
{
	using F = FDirLabDirectorFixture;
	FString Rule(const TCHAR* Id, const TCHAR* Trigger, int32 Priority, const TCHAR* Speaker, int32 Lines, const TCHAR* Extra = TEXT(""))
	{
		return F::Node(Id, FString::Printf(TEXT("trigger: %s, channel: ch, priority: %d%s"), Trigger, Priority, Extra), F::Lines(Speaker, Lines, Id));
	}
	TArray<FString> OfKind(const TArray<FString>& Trace, const TCHAR* Kind)
	{
		TArray<FString> Out;
		for (const FString& Entry : Trace) if (Entry.StartsWith(Kind)) Out.Add(Entry);
		return Out;
	}
}

using namespace FDirLabQueuePrivate;

TEST_CLASS_WITH_FLAGS(FDirLabQueueSpec, "DirectorLab.Director", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(DuplicateRefreshKeepsFifo)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("b"), TEXT("B"), 5, TEXT("A"), 4) + Rule(TEXT("q1"), TEXT("Q1"), 1, TEXT("B"), 1, TEXT(", expire: 3")) + Rule(TEXT("q2"), TEXT("Q2"), 1, TEXT("C"), 1, TEXT(", expire: 3")) + Rule(TEXT("q3"), TEXT("Q3"), 1, TEXT("D"), 1, TEXT(", expire: 20")))));
		Fx.Trigger(TEXT("B")); Fx.Trigger(TEXT("Q1")); Fx.Trigger(TEXT("Q2")); Fx.Trigger(TEXT("Q3")); Fx.Tick();
		Fx.Tick(0.5f, 3);
		Fx.Trigger(TEXT("Q1")); Fx.Tick(0.5f, 12);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:b|Queue:q1|Queue:q2|Queue:q3|Refresh:q1|Expire:q2:Dropped|End:b:Completed|Start:q1|End:q1:Completed|Start:q3|End:q3:Completed")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(ServiceOrderPriorityThenFifo)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("block"), TEXT("B"), 9, TEXT("A"), 2) + Rule(TEXT("lo1"), TEXT("L1"), 1, TEXT("B"), 1) + Rule(TEXT("hi"), TEXT("H"), 3, TEXT("C"), 1) + Rule(TEXT("lo2"), TEXT("L2"), 1, TEXT("D"), 1) + Rule(TEXT("mid"), TEXT("M"), 2, TEXT("E"), 1))));
		for (const TCHAR* Concept : {TEXT("B"), TEXT("L1"), TEXT("H"), TEXT("L2"), TEXT("M")}) Fx.Trigger(Concept);
		Fx.Tick(0.5f, 30);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:block|Start:hi|Start:mid|Start:lo1|Start:lo2")), F::Join(OfKind(Fx.TraceKinds(), TEXT("Start")))));
	}

	TEST_METHOD(QueueExpiryDropped)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("block"), TEXT("B"), 9, TEXT("A"), 6) + Rule(TEXT("q"), TEXT("Q"), 1, TEXT("B"), 1, TEXT(", expire: 1, once: true, cooldown: 9")))));
		Fx.Trigger(TEXT("B")); Fx.Trigger(TEXT("Q")); Fx.Tick(0.5f, 6);
		const FDirLabSaveState State = Fx.Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:block|Queue:q|Expire:q:Dropped")), F::Join(Fx.TraceKinds())));
		ASSERT_THAT(AreEqual(0, Fx.Director->GetQueuedCount(TEXT("ch"))));
		ASSERT_THAT(AreEqual(1, Fx.Subsystem->GetConversations().Num()));
		ASSERT_THAT(AreEqual(0, Fx.Director->GetPlays(Fx.RuleId(TEXT("s"), TEXT("q")))));
		ASSERT_THAT(IsTrue(State.RuleCooldowns.IsEmpty()));
	}

	TEST_METHOD(QueueServiceRechecksWhen)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("block"), TEXT("B"), 9, TEXT("A"), 2) + Rule(TEXT("q"), TEXT("Q"), 1, TEXT("B"), 1, TEXT(", when: \"$ok\"")))));
		Fx.SetFlag(TEXT("ok"), true);
		Fx.Trigger(TEXT("B")); Fx.Trigger(TEXT("Q")); Fx.Tick();
		Fx.SetFlag(TEXT("ok"), false);
		Fx.Tick(0.5f, 10);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:block|Queue:q|End:block:Completed|Reject:q:when")), F::Join(Fx.TraceKinds())));
		ASSERT_THAT(AreEqual(0, Fx.Director->GetQueuedCount(TEXT("ch"))));
	}

	TEST_METHOD(HoldAtLineBoundary)
	{
		F Fx(TEXT("ch = channel(slots: 2, queue: true, hold: \"$hold\")\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("r"), TEXT("T"), 1, TEXT("A"), 3) + Rule(TEXT("other"), TEXT("U"), 1, TEXT("B"), 1))));
		Fx.Trigger(TEXT("T")); Fx.Tick();
		Fx.SetFlag(TEXT("hold"), true);
		Fx.Tick(0.5f, 3);
		TArray<UDirLabConversation*> Active;
		Fx.Director->GetActiveConversations(TEXT("ch"), Active);
		ASSERT_THAT(AreEqual(1, Active.Num()));
		ASSERT_THAT(IsTrue(Active[0]->GetState() == EDirLabConversationState::Paused && Active[0]->IsHoldPaused()));
		ASSERT_THAT(AreEqual(1, Active[0]->GetShownLines().Num()));
		Fx.Trigger(TEXT("U")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:r|Queue:other")), F::Join(Fx.TraceKinds())));
		Fx.SetFlag(TEXT("hold"), false);
		Fx.Tick(0.5f, 1);
		ASSERT_THAT(AreEqual(2, Active[0]->GetShownLines().Num()));
	}
};
#endif
