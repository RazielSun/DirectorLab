// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "DirLabConversation.h"

namespace FDirLabDirectorSavePrivate
{
	using F = FDirLabDirectorFixture;
	const TCHAR* Cfg() { return TEXT("ch = channel(slots: 1, queue: true)\npl = pool(select: random, repeat_after: 1)\nseq = pool(select: sequential)\n"); }

	FString Nodes()
	{
		FString Out;
		for (const TCHAR* Id : {TEXT("p1"), TEXT("p2"), TEXT("p3")}) Out += F::Node(Id, TEXT("trigger: T, channel: ch, pool: pl, weight: 2"), F::Lines(TEXT("A"), 1, Id));
		Out += F::Node(TEXT("cd"), TEXT("trigger: C, channel: ch, cooldown: 10, topic: t, topic_cooldown: 4, speaker_cooldown: 6"), F::Lines(TEXT("B"), 1, TEXT("c")));
		return Out;
	}

	FString Describe(const FDirLabSaveState& S)
	{
		FString Out = FString::Printf(TEXT("v%d g%.3f s%.3f r%d/%d;"), S.Version, S.GlobalCooldown, S.StorySilenceCooldown, S.bHasRandomStreamState, S.RandomStreamState);
		for (const FDirLabRuleCounter& C : S.RuleCounters) Out += FString::Printf(TEXT("count %s %d %d;"), *C.Identity, C.Plays, C.bOnceConsumed);
		for (const FDirLabPoolCursor& C : S.PoolCursors) Out += FString::Printf(TEXT("cursor %s %d;"), *C.Pool.ToString(), C.Cursor);
		for (const FDirLabPoolHistory& H : S.PoolHistory) Out += FString::Printf(TEXT("hist %s %s;"), *H.Pool.ToString(), *FString::Join(H.Recent, TEXT(",")));
		for (const FDirLabCooldownRemainder& C : S.RuleCooldowns) Out += FString::Printf(TEXT("rule %s %.3f;"), *C.Key, C.Remaining);
		for (const FDirLabCooldownRemainder& C : S.SpeakerCooldowns) Out += FString::Printf(TEXT("speaker %s %.3f;"), *C.Key, C.Remaining);
		for (const FDirLabCooldownRemainder& C : S.TopicCooldowns) Out += FString::Printf(TEXT("topic %s %.3f;"), *C.Key, C.Remaining);
		return Out;
	}

	TArray<FString> Picks(F& Fx, int32 Count)
	{
		TArray<FString> Out;
		for (int32 I = 0; I < Count; ++I)
		{
			const int32 Mark = Fx.Mark();
			Fx.Trigger(TEXT("T")); Fx.RunToIdle();
			for (const FString& Entry : Fx.TraceKinds(Mark)) if (Entry.StartsWith(TEXT("Start:"))) Out.Add(Entry);
		}
		return Out;
	}
}

using namespace FDirLabDirectorSavePrivate;

TEST_CLASS_WITH_FLAGS(FDirLabDirectorSaveSpec, "DirectorLab.Save", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(DirectorRoundTrip)
	{
		F Uninterrupted(Cfg());
		ASSERT_THAT(IsTrue(Uninterrupted.AddScript(TEXT("s"), Nodes())));
		Picks(Uninterrupted, 4);
		Uninterrupted.Trigger(TEXT("C")); Uninterrupted.Tick(0.5f, 3);
		const FDirLabSaveState Saved = Uninterrupted.Subsystem->CaptureSaveState();
		// These rules have neither once nor max_plays, so their play counts are not saved (nothing depends on them).
		ASSERT_THAT(IsFalse(Saved.PoolHistory.IsEmpty() || Saved.RuleCooldowns.IsEmpty()));
		ASSERT_THAT(IsTrue(Saved.RuleCounters.IsEmpty()));
		const TArray<FString> Expected = Picks(Uninterrupted, 8);
		F Loaded(Cfg());
		ASSERT_THAT(IsTrue(Loaded.AddScript(TEXT("s"), Nodes())));
		FString Error;
		ASSERT_THAT(IsTrue(Loaded.Subsystem->ApplySaveState(Saved, Error)));
		ASSERT_THAT(AreEqual(Describe(Saved), Describe(Loaded.Subsystem->CaptureSaveState())));
		ASSERT_THAT(AreEqual(F::Join(Expected), F::Join(Picks(Loaded, 8))));
	}

	TEST_METHOD(CooldownRemainder)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		Fx.Trigger(TEXT("C")); Fx.Tick(0.5f, 6);
		const FDirLabSaveState Saved = Fx.Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(1, Saved.RuleCooldowns.Num()));
		ASSERT_THAT(IsNear(7.5, Saved.RuleCooldowns[0].Remaining, 0.0001));
		ASSERT_THAT(IsNear(3.5, Saved.SpeakerCooldowns[0].Remaining, 0.0001));
		F Loaded(Cfg());
		ASSERT_THAT(IsTrue(Loaded.AddScript(TEXT("s"), Nodes())));
		FString Error;
		ASSERT_THAT(IsTrue(Loaded.Subsystem->ApplySaveState(Saved, Error)));
		Loaded.Trigger(TEXT("C")); Loaded.Tick(0.5f, 14);
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:cd:cooldown")), F::Join(Loaded.TraceKinds())));
		const int32 Mark = Loaded.Mark();
		Loaded.Trigger(TEXT("C")); Loaded.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:cd")), F::Join(Loaded.TraceKinds(Mark))));
	}

	TEST_METHOD(LoadDropsTriggersQueuedBeforeIt)
	{
		// A trigger queued before an accepted load does not act on the loaded state.
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		const FDirLabSaveState Saved = Fx.Subsystem->CaptureSaveState();
		Fx.Trigger(TEXT("C"));
		FString Error;
		ASSERT_THAT(IsTrue(Fx.Subsystem->ApplySaveState(Saved, Error)));
		ASSERT_THAT(AreEqual(0, Fx.Subsystem->GetDeferredTriggerCountForTest()));
		Fx.Tick();
		ASSERT_THAT(AreEqual(FString(), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(SaveFromTheEndEventSeesTheRollback)
	{
		// A save taken while a cut-off once scene reports its end does not keep it as played.
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("o"), F::Node(TEXT("story"), TEXT("trigger: S, once: true"), F::Lines(TEXT("A"), 2, TEXT("st"))))));
		FDirLabSaveState Saved;
		bool bSaved = false;
		Fx.Subsystem->OnConversationEnded.AddLambda([&](UDirLabConversation*, EDirLabEndReason) { Saved = Fx.Subsystem->CaptureSaveState(); bSaved = true; });
		Fx.Trigger(TEXT("S")); Fx.Tick();
		ASSERT_THAT(AreEqual(1, Fx.Subsystem->GetConversations().Num()));
		Fx.Subsystem->GetConversations()[0]->Stop();
		ASSERT_THAT(IsTrue(bSaved));
		ASSERT_THAT(IsFalse(Saved.RuleCounters.ContainsByPredicate([](const FDirLabRuleCounter& C) { return C.bOnceConsumed; }), *Describe(Saved)));
	}
};
#endif
