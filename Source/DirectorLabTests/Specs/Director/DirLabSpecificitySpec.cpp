// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabSpecificityPrivate
{
	using F = FDirLabDirectorFixture;
	const TCHAR* Cfg() { return TEXT("ch = channel(slots: 1, queue: true)\n"); }

	FString Rule(const TCHAR* Id, const FString& Args)
	{
		return F::Node(Id, TEXT("trigger: T, channel: ch, ") + Args, F::Lines(TEXT("A"), 1, Id));
	}

	FString Decisions(const F& Fx, int32 Mark = 0)
	{
		TArray<FString> Out;
		for (const FString& Entry : Fx.TraceKinds(Mark)) if (Entry.StartsWith(TEXT("Start")) || Entry.StartsWith(TEXT("Reject"))) Out.Add(Entry);
		return F::Join(Out);
	}

	/** One adjacent pair of the exact filter order: both conditions hold, the earlier one must be the reason. */
	struct FPairCase
	{
		const TCHAR* Label;
		FString Config;
		FString Args;
		const TCHAR* Speaker = TEXT("A");
		bool bPlayFirst = false;
		/** Story rules are only allowed in combat: raise the intensity before the first play. */
		bool bCombatFirst = false;
		const TCHAR* Expected = TEXT("");
		TFunction<void(F&)> Prepare;
		TFunction<void(F&)> Arrange;
		TMap<FName, FName> RoleSpeakers;
	};

	const TCHAR* ExtraConfig()
	{
		return TEXT("hch = channel(slots: 1, queue: true, hear: 100)\nnq = channel(slots: 1)\n")
			TEXT("pacing(low: 0.3, high: 0.7, hold_down: 0, post: 0, rise_half_life: 0, fall_half_life: 0)\n")
			TEXT("category(name: story, phases: \"combat\")\n");
	}

	FString RunPair(FPairCase& Case)
	{
		F Fx(FString(Cfg()) + ExtraConfig() + Case.Config);
		if (Case.Prepare) Case.Prepare(Fx);
		Fx.Director->SetConfig(Fx.Config);
		FString Body = F::Lines(Case.Speaker, 1, TEXT("r"));
		if (!Fx.AddScript(TEXT("s"), F::Node(TEXT("r"), TEXT("trigger: T, ") + Case.Args, Body))) return TEXT("compile failed");
		Fx.SetFlag(TEXT("ok"), true);
		if (Case.bCombatFirst) { Fx.Subsystem->SetTargetIntensityForTest(1.0f); Fx.Tick(0.5f); }
		if (Case.bPlayFirst) { Fx.Trigger(TEXT("T"), Case.RoleSpeakers); Fx.RunToIdle(); }
		if (Case.Arrange) Case.Arrange(Fx);
		const int32 Mark = Fx.Mark();
		// An explicit origin (a trigger without one is heard from its speaker's actor, and these speakers have none).
		Fx.Trigger(TEXT("T"), Case.RoleSpeakers, FVector(1.0, 0.0, 0.0)); Fx.Tick();
		return Decisions(Fx, Mark);
	}
}

using namespace FDirLabSpecificityPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabSpecificitySpec, "DirectorLab.Director.Specificity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(HigherScoreWinsInTier)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("r1"), TEXT("criteria: \"[$ok]\"")) + Rule(TEXT("r2"), TEXT("criteria: \"[$ok, $ok]\"")) + Rule(TEXT("r3"), TEXT("criteria: \"[$ok, $never]\"")))));
		Fx.SetFlag(TEXT("ok"), true);
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:r2 score=2/2")), Decisions(Fx)));
	}

	TEST_METHOD(PriorityTierBeforeScore)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("r_score"), TEXT("criteria: \"[$ok, $ok]\"")) + Rule(TEXT("r_pri"), TEXT("priority: 5")))));
		Fx.SetFlag(TEXT("ok"), true);
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:r_pri score=0/0")), Decisions(Fx)));
	}

	TEST_METHOD(EmptyCriteriaScoresZero)
	{
		F Fx(Cfg());
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), TEXT("criteria: \"[]\""));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		ASSERT_THAT(AreEqual(0, Compiled.Script.Nodes[0].Rules.Criteria.Num()));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("b_false"), TEXT("criteria: \"[$never]\"")) + Rule(TEXT("a_empty"), TEXT("criteria: \"[]\"")))));
		Fx.Trigger(TEXT("T")); Fx.Tick();
		// Both score 0; the tie falls to the existing least-recently-played then identity order.
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a_empty score=0/0")), Decisions(Fx)));
	}

	TEST_METHOD(FilterOrderExact)
	{
		TArray<FPairCase> Cases;
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("once > cooldown"); C.Args = TEXT("channel: ch, once: true, cooldown: 100"); C.bPlayFirst = true; C.Expected = TEXT("Reject:r:once");
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("cooldown > speaker_cooldown"); C.Args = TEXT("channel: ch, cooldown: 100, speaker_cooldown: 100"); C.bPlayFirst = true; C.Expected = TEXT("Reject:r:cooldown");
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("speaker_cooldown > topic_cooldown"); C.Args = TEXT("channel: ch, speaker_cooldown: 100, topic: t, topic_cooldown: 100"); C.bPlayFirst = true; C.Expected = TEXT("Reject:r:speaker_cooldown");
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("topic_cooldown > global_gap"); C.Args = TEXT("channel: ch, topic: t, topic_cooldown: 100"); C.bPlayFirst = true; C.Expected = TEXT("Reject:r:topic_cooldown");
			C.Prepare = [](F& Fx) { Fx.Config.Settings.GlobalGap = 100.0; };
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("global_gap > story_silence"); C.Args = TEXT("channel: nq, category: story"); C.bPlayFirst = true; C.Expected = TEXT("Reject:r:global_gap");
			C.Prepare = [](F& Fx) { Fx.Config.Settings.GlobalGap = 100.0; Fx.Config.Settings.StorySilence = 100.0; };
			C.bCombatFirst = true;
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("story_silence > phase"); C.Args = TEXT("channel: ch, category: story"); C.bPlayFirst = true; C.Expected = TEXT("Reject:r:story_silence");
			C.Prepare = [](F& Fx) { Fx.Config.Settings.StorySilence = 100.0; };
			C.bCombatFirst = true;
			C.Arrange = [](F& Fx) { Fx.Subsystem->SetTargetIntensityForTest(0.0f); Fx.Tick(0.5f, 2); };
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("phase > roles"); C.Args = TEXT("channel: ch, category: story, roles: \"Speaker, Downed\""); C.Speaker = TEXT("Speaker"); C.Expected = TEXT("Reject:r:phase");
			C.RoleSpeakers.Add(TEXT("Speaker"), TEXT("S1"));
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("roles > speaker_unavailable"); C.Args = TEXT("channel: ch, roles: \"Speaker, Downed\""); C.Speaker = TEXT("Speaker"); C.Expected = TEXT("Reject:r:roles");
			C.RoleSpeakers.Add(TEXT("Speaker"), TEXT("S1"));
			C.Arrange = [](F& Fx) { Fx.Director->SpeakerAvailability = [](FName, const AActor*) { return false; }; };
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("speaker_unavailable > hearing"); C.Args = TEXT("channel: hch"); C.Expected = TEXT("Reject:r:speaker_unavailable");
			C.Arrange = [](F& Fx)
			{
				Fx.Director->SpeakerAvailability = [](FName, const AActor*) { return false; };
				Fx.Director->ListenerLocation = [](FVector& Out) { Out = FVector(1000.0, 0.0, 0.0); return true; };
			};
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("hearing > when"); C.Args = TEXT("channel: hch, when: \"$never\""); C.Expected = TEXT("Reject:r:hearing");
			C.Arrange = [](F& Fx) { Fx.Director->ListenerLocation = [](FVector& Out) { Out = FVector(1000.0, 0.0, 0.0); return true; }; };
		}
		{
			FPairCase& C = Cases.AddDefaulted_GetRef();
			C.Label = TEXT("when > chance"); C.Args = TEXT("channel: ch, when: \"$never\", chance: 0"); C.Expected = TEXT("Reject:r:when");
		}
		for (FPairCase& Case : Cases)
		{
			ASSERT_THAT(AreEqual(FString(Case.Expected), RunPair(Case), Case.Label));
		}
	}

	TEST_METHOD(FollowUpUsesScorer)
	{
		F Fx(Cfg());
		FString Nodes = F::Node(TEXT("lead"), TEXT("trigger: L, channel: ch, follow_up: T"), F::Lines(TEXT("A"), 1, TEXT("lead")));
		Nodes += Rule(TEXT("n_lo"), TEXT("criteria: \"[$ok, $never]\"")) + Rule(TEXT("n_hi"), TEXT("criteria: \"[$ok, $ok]\""));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes)));
		Fx.SetFlag(TEXT("ok"), true);
		Fx.Trigger(TEXT("L")); Fx.RunToIdle();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:lead|Start:n_hi score=2/2")), Decisions(Fx)));
	}

	TEST_METHOD(TraceUnchangedWithoutCriteria)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("r1"), TEXT("cooldown: 100")))));
		Fx.Trigger(TEXT("T")); Fx.RunToIdle();
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:r1|End:r1:Completed|Reject:r1:cooldown")), F::Join(Fx.TraceKinds())));
		TArray<FDirLabTraceEntry> Trace;
		Fx.Director->GetTrace(Trace);
		for (const FDirLabTraceEntry& Entry : Trace) ASSERT_THAT(AreEqual(-1, Entry.ScoreTrue));
	}

	TEST_METHOD(TraceScoreWhenAuthored)
	{
		F Fx(Cfg());
		FString Nodes = Rule(TEXT("r_never"), TEXT("when: \"$never\", criteria: \"[$ok]\""));
		Nodes += Rule(TEXT("r_plain"), TEXT("when: \"$never\""));
		Nodes += Rule(TEXT("r_ok"), TEXT("criteria: \"[$ok, $never]\""));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes)));
		Fx.SetFlag(TEXT("ok"), true);
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:r_never:when score=0/1|Reject:r_plain:when score=0/0|Start:r_ok score=1/2")), Decisions(Fx)));
	}
};
#endif
