// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "DirLabConversation.h"

namespace FDirLabArbitrationPrivate
{
	using F = FDirLabDirectorFixture;
	FString Rule(const TCHAR* Id, const TCHAR* Trigger, int32 Priority, const TCHAR* Speaker, int32 Lines = 1, const TCHAR* Extra = TEXT(""))
	{
		return F::Node(Id, FString::Printf(TEXT("trigger: %s, channel: ch, priority: %d%s"), Trigger, Priority, Extra), F::Lines(Speaker, Lines, Id));
	}
	UDirLabConversation* ActiveFor(F& Fx, const TCHAR* Node)
	{
		TArray<UDirLabConversation*> Active;
		Fx.Director->GetActiveConversations(TEXT("ch"), Active);
		for (UDirLabConversation* C : Active) if (C->GetRuleId().Node == FName(Node)) return C;
		return nullptr;
	}
}

using namespace FDirLabArbitrationPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabArbitrationSpec, "DirectorLab.Director", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(SlotsAndPerSpeaker)
	{
		F Fx(TEXT("ch = channel(slots: 2, per_speaker: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("a"), TEXT("Ta"), 1, TEXT("A")) + Rule(TEXT("a2"), TEXT("Ta2"), 1, TEXT("A")) + Rule(TEXT("b"), TEXT("Tb"), 1, TEXT("B")) + Rule(TEXT("c"), TEXT("Tc"), 1, TEXT("C")))));
		for (const TCHAR* Concept : {TEXT("Ta"), TEXT("Ta2"), TEXT("Tb"), TEXT("Tc")}) { Fx.Trigger(Concept); Fx.Tick(0.0f); }
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|Queue:a2|Start:b|Queue:c")), F::Join(Fx.TraceKinds())));
		ASSERT_THAT(AreEqual(2, Fx.Director->GetQueuedCount(TEXT("ch"))));
	}

	TEST_METHOD(HigherPriorityInterruptsLowest)
	{
		F Fx(TEXT("ch = channel(slots: 2, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("low1"), TEXT("T1"), 1, TEXT("A"), 3) + Rule(TEXT("low2"), TEXT("T2"), 2, TEXT("B"), 3) + Rule(TEXT("high"), TEXT("T3"), 5, TEXT("C"), 1))));
		for (const TCHAR* Concept : {TEXT("T1"), TEXT("T2"), TEXT("T3")}) { Fx.Trigger(Concept); Fx.Tick(0.0f); }
		ASSERT_THAT(AreEqual(FString(TEXT("Start:low1|Start:low2|Interrupt:low1:resume|Start:high")), F::Join(Fx.TraceKinds())));
		ASSERT_THAT(AreEqual(1, Fx.Director->GetInterruptedCount(TEXT("ch"))));
	}

	TEST_METHOD(VictimTieOldest)
	{
		F Fx(TEXT("ch = channel(slots: 2, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("zeta"), TEXT("T1"), 1, TEXT("A"), 4) + Rule(TEXT("alpha"), TEXT("T2"), 1, TEXT("B"), 4) + Rule(TEXT("high"), TEXT("T3"), 9, TEXT("C")))));
		Fx.Trigger(TEXT("T1")); Fx.Tick(); Fx.Trigger(TEXT("T2")); Fx.Tick(); Fx.Trigger(TEXT("T3")); Fx.Tick(0.0f);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:zeta|Start:alpha|Interrupt:zeta:resume|Start:high")), F::Join(Fx.TraceKinds())));
		F Same(TEXT("ch = channel(slots: 2, queue: true)\n"));
		ASSERT_THAT(IsTrue(Same.AddScript(TEXT("s"), Rule(TEXT("zeta"), TEXT("T1"), 1, TEXT("A"), 4) + Rule(TEXT("alpha"), TEXT("T2"), 1, TEXT("B"), 4) + Rule(TEXT("high"), TEXT("T3"), 9, TEXT("C")))));
		Same.Trigger(TEXT("T1")); Same.Trigger(TEXT("T2")); Same.Tick(); Same.Trigger(TEXT("T3")); Same.Tick(0.0f);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:zeta|Start:alpha|Interrupt:alpha:resume|Start:high")), F::Join(Same.TraceKinds())));
	}

	TEST_METHOD(EqualPriorityQueues)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("a"), TEXT("T1"), 3, TEXT("A"), 3) + Rule(TEXT("b"), TEXT("T2"), 3, TEXT("B")))));
		Fx.Trigger(TEXT("T1")); Fx.Trigger(TEXT("T2")); Fx.Tick(0.0f);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|Queue:b")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(InterruptResumeKeepsPc)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("v"), TEXT("T1"), 1, TEXT("A"), 3) + Rule(TEXT("h"), TEXT("T2"), 9, TEXT("B")))));
		Fx.Trigger(TEXT("T1")); Fx.Tick(); Fx.Tick();
		UDirLabConversation* Victim = ActiveFor(Fx, TEXT("v"));
		ASSERT_THAT(IsNotNull(Victim));
		const int32 Pc = Victim->GetProgramCounter();
		const int32 Shown = Victim->GetShownLines().Num();
		Fx.Trigger(TEXT("T2")); Fx.Tick(); 
		ASSERT_THAT(IsTrue(Victim->IsSuspended()));
		Fx.Tick(0.5f, 2);
		ASSERT_THAT(IsFalse(Victim->IsSuspended()));
		ASSERT_THAT(AreEqual(Pc, Victim->GetProgramCounter()));
		ASSERT_THAT(AreEqual(Shown, Victim->GetShownLines().Num()));
		ASSERT_THAT(AreEqual(FString(TEXT("Start:v|Interrupt:v:resume|Start:h|End:h:Completed|Resume:v")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(InterruptRestart)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("v"), TEXT("T1"), 1, TEXT("A"), 3, TEXT(", interrupt: restart")) + Rule(TEXT("h"), TEXT("T2"), 9, TEXT("B")))));
		Fx.Trigger(TEXT("T1")); Fx.Tick(); Fx.Tick();
		UDirLabConversation* Victim = ActiveFor(Fx, TEXT("v"));
		ASSERT_THAT(AreEqual(2, Victim->GetShownLines().Num()));
		Fx.Trigger(TEXT("T2")); Fx.Tick(0.5f, 3);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:v|Interrupt:v:restart|Start:h|End:h:Completed|Resume:v")), F::Join(Fx.TraceKinds())));
		ASSERT_THAT(AreEqual(3, Victim->GetShownLines().Num()));
		ASSERT_THAT(AreEqual(Victim->GetShownLines()[0], Victim->GetShownLines()[2]));
	}

	TEST_METHOD(InterruptDrop)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("v"), TEXT("T1"), 1, TEXT("A"), 3, TEXT(", interrupt: drop")) + Rule(TEXT("h"), TEXT("T2"), 9, TEXT("B")))));
		Fx.Trigger(TEXT("T1")); Fx.Tick();
		UDirLabConversation* Victim = ActiveFor(Fx, TEXT("v"));
		Fx.Trigger(TEXT("T2")); Fx.RunToIdle();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:v|Interrupt:v:drop|Start:h|End:v:Dropped|End:h:Completed")), F::Join(Fx.TraceKinds())));
		ASSERT_THAT(IsTrue(Victim->IsFinished()));
		ASSERT_THAT(IsTrue(Victim->GetEndReason() == EDirLabEndReason::Dropped));
		ASSERT_THAT(AreEqual(0, Fx.Director->GetInterruptedCount(TEXT("ch"))));
	}

	TEST_METHOD(InterruptedStackLifo)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("a"), TEXT("Ta"), 1, TEXT("A"), 3) + Rule(TEXT("b"), TEXT("Tb"), 2, TEXT("B"), 3) + Rule(TEXT("c"), TEXT("Tc"), 3, TEXT("C")))));
		for (const TCHAR* Concept : {TEXT("Ta"), TEXT("Tb"), TEXT("Tc")}) { Fx.Trigger(Concept); Fx.Tick(); }
		ASSERT_THAT(AreEqual(2, Fx.Director->GetInterruptedCount(TEXT("ch"))));
		Fx.Tick(0.5f, 20);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|Interrupt:a:resume|Start:b|Interrupt:b:resume|Start:c|End:c:Completed|Resume:b|End:b:Completed|Resume:a|End:a:Completed")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(ChannelGapFromEnd)
	{
		F Fx(TEXT("ch = channel(slots: 1, gap: 2, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("a"), TEXT("Ta"), 1, TEXT("A")) + Rule(TEXT("b"), TEXT("Tb"), 1, TEXT("B")))));
		Fx.Trigger(TEXT("Ta")); Fx.Tick(0.5f, 2);
		Fx.Trigger(TEXT("Tb")); Fx.Tick(0.5f, 8);
		// The end of a (last tick) is settled before the trigger of b is decided.
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|End:a:Completed|Queue:b|Start:b|End:b:Completed")), F::Join(Fx.TraceKinds())));
		ASSERT_THAT(IsNear(1.5, Fx.TimeOf(EDirLabTraceKind::Queue, TEXT("b")), 0.0001));
		ASSERT_THAT(IsNear(3.0, Fx.TimeOf(EDirLabTraceKind::Start, TEXT("b")), 0.0001));
	}
};
#endif
