// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"

namespace FDirLabSelectionPoolPrivate
{
	using F = FDirLabDirectorFixture;
	FString Member(const TCHAR* Id, const FString& Extra = FString())
	{
		return F::Node(Id, TEXT("trigger: T, channel: ch, pool: pl") + Extra, F::Lines(TEXT("A"), 1, Id));
	}
	FString Pool(const TCHAR* Args) { return FString::Printf(TEXT("ch = channel(slots: 1, queue: true)\npl = pool(%s)\n"), Args); }
	TArray<FString> Starts(F& Fx, int32 Count)
	{
		TArray<FString> Out;
		for (int32 I = 0; I < Count; ++I)
		{
			const int32 Mark = Fx.Mark();
			Fx.Trigger(TEXT("T")); Fx.RunToIdle();
			for (const FString& Kind : Fx.TraceKinds(Mark)) if (Kind.StartsWith(TEXT("Start"))) Out.Add(Kind);
		}
		return Out;
	}
}

using namespace FDirLabSelectionPoolPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabSelectionPoolSpec, "DirectorLab.Director", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(RandomPoolWeightedSeeded)
	{
		const FString Nodes = Member(TEXT("p1")) + Member(TEXT("p2"), TEXT(", weight: 3")) + Member(TEXT("p3"));
		F First(Pool(TEXT("select: random"))), Second(Pool(TEXT("select: random"))), Other(Pool(TEXT("select: random")), 99);
		ASSERT_THAT(IsTrue(First.AddScript(TEXT("s"), Nodes) && Second.AddScript(TEXT("s"), Nodes) && Other.AddScript(TEXT("s"), Nodes)));
		const TArray<FString> A = Starts(First, 12);
		ASSERT_THAT(AreEqual(F::Join(A), F::Join(Starts(Second, 12))));
		ASSERT_THAT(IsTrue(F::Join(A) != F::Join(Starts(Other, 12))));
		ASSERT_THAT(AreEqual(7, First.Director->GetSeed()));
	}

	TEST_METHOD(RandomPoolRepeatAfter)
	{
		F Fx(Pool(TEXT("select: random, repeat_after: 2")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Member(TEXT("p1")) + Member(TEXT("p2")) + Member(TEXT("p3")))));
		const TArray<FString> Picks = Starts(Fx, 12);
		ASSERT_THAT(AreEqual(12, Picks.Num()));
		for (int32 I = 2; I < Picks.Num(); ++I) ASSERT_THAT(IsTrue(Picks[I] != Picks[I - 1] && Picks[I] != Picks[I - 2]));
	}

	TEST_METHOD(SequentialPoolAdvancesOnStartOnly)
	{
		F Fx(Pool(TEXT("select: sequential")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Member(TEXT("s1"), TEXT(", when: \"$ok\"")) + Member(TEXT("s2")))));
		Fx.SetFlag(TEXT("ok"), false);
		Fx.Trigger(TEXT("T")); Fx.Tick();
		// The pool waiting on its cursor member says why.
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:s1:when|Reject:s2:pool_waits_for_cursor")), F::Join(Fx.TraceKinds())));
		ASSERT_THAT(IsTrue(Fx.Subsystem->CaptureSaveState().PoolCursors.IsEmpty()));
		Fx.SetFlag(TEXT("ok"), true);
		const int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("T")); Fx.RunToIdle(); Fx.Trigger(TEXT("T")); Fx.RunToIdle();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:s1|End:s1:Completed|Start:s2|End:s2:Completed")), F::Join(Fx.TraceKinds(Mark))));
		ASSERT_THAT(AreEqual(2, Fx.Subsystem->CaptureSaveState().PoolCursors[0].Cursor));
	}

	TEST_METHOD(SequentialExhaustedRejects)
	{
		F Fx(Pool(TEXT("select: sequential")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Member(TEXT("s1")) + Member(TEXT("s2")))));
		Starts(Fx, 2);
		const int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:s1:pool_exhausted|Reject:s2:pool_exhausted")), F::Join(Fx.TraceKinds(Mark))));
		F Looping(Pool(TEXT("select: sequential, loop: true")));
		ASSERT_THAT(IsTrue(Looping.AddScript(TEXT("s"), Member(TEXT("s1")) + Member(TEXT("s2")))));
		TArray<FString> Run;
		for (const FString& Start : Starts(Looping, 3)) Run.Add(Start);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:s1|Start:s2|Start:s1")), F::Join(Run)));
	}

	TEST_METHOD(AllPoolRevalidatesEach)
	{
		F Fx(Pool(TEXT("select: all")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Member(TEXT("m1")) + Member(TEXT("m2"), TEXT(", when: \"$ok\"")) + Member(TEXT("m3")))));
		Fx.SetFlag(TEXT("ok"), true);
		Fx.Trigger(TEXT("T")); Fx.Tick();
		Fx.SetFlag(TEXT("ok"), false);
		Fx.RunToIdle();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:m1|Queue:m2|Queue:m3|End:m1:Completed|Reject:m2:when|Start:m3|End:m3:Completed")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(CommitOnlyOnStart)
	{
		F Fx(Pool(TEXT("select: random")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("block"), TEXT("trigger: B, channel: ch, priority: 5"), F::Lines(TEXT("A"), 6, TEXT("b"))) + F::Node(TEXT("rq"), TEXT("trigger: Q, channel: ch, once: true, cooldown: 10, speaker_cooldown: 10, topic: t, topic_cooldown: 10, expire: 2"), F::Lines(TEXT("Z"), 1, TEXT("q"))) + F::Node(TEXT("rw"), TEXT("trigger: W, channel: ch, once: true, cooldown: 10, when: \"$never\""), F::Lines(TEXT("Y"), 1, TEXT("w"))))));
		Fx.Trigger(TEXT("B")); Fx.Tick();
		const FDirLabSaveState Baseline = Fx.Subsystem->CaptureSaveState();
		Fx.Trigger(TEXT("Q")); Fx.Trigger(TEXT("W")); Fx.Tick(0.5f, 6);
		const FDirLabSaveState After = Fx.Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(0, Fx.Director->GetPlays(Fx.RuleId(TEXT("s"), TEXT("rq")))));
		ASSERT_THAT(AreEqual(Baseline.RuleCounters.Num(), After.RuleCounters.Num()));
		ASSERT_THAT(AreEqual(Baseline.RuleCooldowns.Num(), After.RuleCooldowns.Num()));
		ASSERT_THAT(AreEqual(0, After.SpeakerCooldowns.Num() + After.TopicCooldowns.Num()));
		ASSERT_THAT(AreEqual(FString(TEXT("Start:block|Queue:rq|Reject:rw:when|Expire:rq:Dropped")), F::Join(Fx.TraceKinds())));
	}
};
#endif
