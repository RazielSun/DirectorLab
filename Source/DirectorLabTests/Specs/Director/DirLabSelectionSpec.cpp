// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"

namespace FDirLabSelectionPrivate
{
	using F = FDirLabDirectorFixture;
	const TCHAR* Cfg() { return TEXT("ch = channel(slots: 1, queue: true)\nsp = channel(slots: 1, queue: true, hear: 100)\nrd = channel(slots: 1, queue: true, hear: 100, kind: radio)\nnq = channel(slots: 1)\n"); }
	FString Rule(const TCHAR* Id, const FString& Args, const TCHAR* Speaker = TEXT("A")) { return F::Node(Id, FString::Printf(TEXT("channel: ch, %s"), *Args), F::Lines(Speaker, 1, Id)); }
	bool Same(const TArray<FString>& Actual, std::initializer_list<const TCHAR*> Expected)
	{
		TArray<FString> Wanted;
		for (const TCHAR* Item : Expected) Wanted.Add(Item);
		return Actual == Wanted;
	}
}

using namespace FDirLabSelectionPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabSelectionSpec, "DirectorLab.Director", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(FilterOrder)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("r1"), TEXT("trigger: T, cooldown: 100, when: \"$ok\"")))));
		Fx.SetFlag(TEXT("ok"), true);
		Fx.Trigger(TEXT("T")); Fx.RunToIdle();
		Fx.SetFlag(TEXT("ok"), false);
		const int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:r1:cooldown")), F::Join(Fx.TraceKinds(Mark))));
	}

	TEST_METHOD(OnceAndMaxPlays)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("once"), TEXT("trigger: A, once: true")) + Rule(TEXT("two"), TEXT("trigger: B, max_plays: 2")))));
		for (int32 I = 0; I < 2; ++I) { Fx.Trigger(TEXT("A")); Fx.RunToIdle(); }
		for (int32 I = 0; I < 3; ++I) { Fx.Trigger(TEXT("B")); Fx.RunToIdle(); }
		const TArray<FString> Kinds = Fx.TraceKinds();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:once|End:once:Completed|Reject:once:once|Start:two|End:two:Completed|Start:two|End:two:Completed|Reject:two:max_plays")), F::Join(Kinds)));
	}

	TEST_METHOD(RuleSpeakerTopicCooldowns)
	{
		F Fx(Cfg());
		FString Nodes = Rule(TEXT("ra"), TEXT("trigger: Ta, cooldown: 50"), TEXT("A")) + Rule(TEXT("rb"), TEXT("trigger: Tb, speaker_cooldown: 50"), TEXT("B")) + Rule(TEXT("re"), TEXT("trigger: Te"), TEXT("B"));
		Nodes += Rule(TEXT("rc"), TEXT("trigger: Tc, topic: chat, topic_cooldown: 50"), TEXT("C")) + Rule(TEXT("rd"), TEXT("trigger: Td, topic: chat"), TEXT("D"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes)));
		for (const TCHAR* Concept : {TEXT("Ta"), TEXT("Ta"), TEXT("Tb"), TEXT("Te"), TEXT("Tc"), TEXT("Td")}) { Fx.Trigger(Concept); Fx.RunToIdle(); }
		TArray<FString> Rejects;
		for (const FString& Kind : Fx.TraceKinds()) if (Kind.StartsWith(TEXT("Reject"))) Rejects.Add(Kind);
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:ra:cooldown|Reject:re:speaker_cooldown|Reject:rd:topic_cooldown")), F::Join(Rejects)));
	}

	TEST_METHOD(GlobalGapStorySilence)
	{
		F Fx(Cfg() + FString(TEXT("")));
		Fx.Config.Settings.GlobalGap = 5.0;
		Fx.Config.Settings.StorySilence = 10.0;
		Fx.Director->SetConfig(Fx.Config);
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("st"), TEXT("trigger: S, category: story")) + Rule(TEXT("am"), TEXT("trigger: N, category: ambient")))));
		Fx.Trigger(TEXT("S")); Fx.Tick(0.5f, 6);
		int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("N")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:am:global_gap")), F::Join(Fx.TraceKinds(Mark))));
		Fx.Tick(0.5f, 12);
		Mark = Fx.Mark();
		Fx.Trigger(TEXT("S")); Fx.Trigger(TEXT("N")); Fx.Tick();
		// The story rule's channel queues, so it waits out the silence and the ambient line plays now.
		ASSERT_THAT(AreEqual(FString(TEXT("Queue:st|Start:am")), F::Join(Fx.TraceKinds(Mark))));
	}

	TEST_METHOD(FreshStoryWaitsOutSilenceOnlyOnAQueueChannel)
	{
		F Fx(Cfg());
		Fx.Config.Settings.StorySilence = 10.0;
		Fx.Director->SetConfig(Fx.Config);
		FString Nodes = Rule(TEXT("st"), TEXT("trigger: S, category: story"));
		Nodes += F::Node(TEXT("q"), TEXT("trigger: Q, channel: ch, category: story"), F::Lines(TEXT("B"), 1, TEXT("q")));
		Nodes += F::Node(TEXT("n"), TEXT("trigger: N, channel: nq, category: story"), F::Lines(TEXT("C"), 1, TEXT("n")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes)));
		Fx.Trigger(TEXT("S")); Fx.RunToIdle();
		const int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("Q")); Fx.Trigger(TEXT("N")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Queue:q|Reject:n:story_silence")), F::Join(Fx.TraceKinds(Mark))));
		Fx.Tick(0.5f, 8);
		const bool bEarly = Fx.TraceKinds(Mark).Contains(TEXT("Start:q"));
		ASSERT_THAT(IsFalse(bEarly));
		Fx.Tick(0.5f, 16);
		const bool bStarted = Fx.TraceKinds(Mark).Contains(TEXT("Start:q"));
		ASSERT_THAT(IsTrue(bStarted));
	}

	TEST_METHOD(RolesRequired)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("r1"), TEXT("trigger: T, channel: ch, roles: \"Speaker,Downed\""), TEXT("Speaker: {Downed} is down. #line:a\n")))));
		TMap<FName, FName> Partial; Partial.Add(TEXT("Speaker"), TEXT("S1"));
		Fx.Trigger(TEXT("T"), Partial); Fx.Tick();
		TMap<FName, FName> Full = Partial; Full.Add(TEXT("Downed"), TEXT("S2"));
		Fx.Trigger(TEXT("T"), Full); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:r1:roles|Start:r1")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(HearingIgnoredForRadio)
	{
		F Fx(Cfg());
		Fx.Director->ListenerLocation = [](FVector& Out) { Out = FVector::ZeroVector; return true; };
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("near"), TEXT("trigger: T, channel: sp"), F::Lines(TEXT("A"), 1, TEXT("n"))) + F::Node(TEXT("radio"), TEXT("trigger: U, channel: rd"), F::Lines(TEXT("B"), 1, TEXT("r"))))));
		Fx.Trigger(TEXT("T"), TMap<FName, FName>(), FVector(1000, 0, 0));
		Fx.Trigger(TEXT("U"), TMap<FName, FName>(), FVector(1000, 0, 0));
		Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:near:hearing|Start:radio")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(ChanceRolledOnceNotRerolledInQueue)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("block"), TEXT("trigger: B, channel: ch, priority: 5"), F::Lines(TEXT("A"), 3, TEXT("b"))) + F::Node(TEXT("rc"), TEXT("trigger: C, channel: ch, chance: 0.99999, expire: 100"), F::Lines(TEXT("B"), 1, TEXT("c"))))));
		Fx.Trigger(TEXT("B")); Fx.Tick();
		const int32 Before = Fx.Director->GetRandomStreamState();
		Fx.Trigger(TEXT("C")); Fx.Tick();
		const int32 AfterRoll = Fx.Director->GetRandomStreamState();
		ASSERT_THAT(IsTrue(Before != AfterRoll));
		Fx.Trigger(TEXT("C")); Fx.Tick();
		ASSERT_THAT(AreEqual(AfterRoll, Fx.Director->GetRandomStreamState()));
		Fx.RunToIdle();
		ASSERT_THAT(AreEqual(AfterRoll, Fx.Director->GetRandomStreamState()));
		ASSERT_THAT(AreEqual(FString(TEXT("Start:block|Queue:rc|Refresh:rc|End:block:Completed|Start:rc|End:rc:Completed")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(PriorityTier)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("low"), TEXT("trigger: T, channel: sp, priority: 1"), F::Lines(TEXT("A"), 1, TEXT("l"))) + F::Node(TEXT("high"), TEXT("trigger: T, channel: rd, priority: 5"), F::Lines(TEXT("B"), 1, TEXT("h"))))));
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:high")), F::Join(Fx.TraceKinds())));
	}

	TEST_METHOD(TieLeastRecentThenIdentity)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("b"), TEXT("trigger: T")) + Rule(TEXT("a"), TEXT("trigger: T")))));
		for (int32 I = 0; I < 3; ++I) { Fx.Trigger(TEXT("T")); Fx.RunToIdle(); }
		TArray<FString> Starts;
		for (const FString& Kind : Fx.TraceKinds()) if (Kind.StartsWith(TEXT("Start"))) Starts.Add(Kind);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|Start:b|Start:a")), F::Join(Starts)));
	}
};
#endif
