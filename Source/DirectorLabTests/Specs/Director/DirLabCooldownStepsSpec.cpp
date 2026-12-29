// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabCooldownStepsSpecPrivate
{
	using F = FDirLabDirectorFixture;
	const TCHAR* Cfg() { return TEXT("ch = channel(slots: 2, queue: true)\n"); }

	FString Rule(const FString& Args) { return F::Node(TEXT("p"), TEXT("trigger: P, channel: ch, ") + Args, F::Lines(TEXT("A"), 1, TEXT("p"))); }

	double CooldownRemaining(F& Fx)
	{
		const FDirLabSaveState State = Fx.Subsystem->CaptureSaveState();
		return State.RuleCooldowns.IsEmpty() ? -1.0 : State.RuleCooldowns[0].Remaining;
	}

	int32 Starts(F& Fx)
	{
		const FDirLabSaveState State = Fx.Subsystem->CaptureSaveState();
		return State.CooldownSteps.IsEmpty() ? 0 : State.CooldownSteps[0].Starts;
	}

	/** Triggers once and ticks so the rule starts (or is rejected) at the end of this call. */
	void Fire(F& Fx) { Fx.Trigger(TEXT("P")); Fx.Tick(); }

	bool Compiles(const TCHAR* Args) { return DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), Args).bOk; }
}

using namespace FDirLabCooldownStepsSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabCooldownStepsSpec, "DirectorLab.Director.CooldownSteps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(EachStartTakesTheNextStepAndTheLastRepeats)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("cooldown: [4, 7]")))));
		Fire(Fx);
		ASSERT_THAT(AreEqual(1, Starts(Fx)));
		ASSERT_THAT(IsNear(4.0, CooldownRemaining(Fx), 0.0001));
		// Rejected candidates do not advance the steps.
		Fire(Fx);
		Fire(Fx);
		ASSERT_THAT(AreEqual(1, Starts(Fx)));
		Fx.Tick(0.5f, 9);
		Fire(Fx);
		ASSERT_THAT(AreEqual(2, Starts(Fx)));
		ASSERT_THAT(IsNear(7.0, CooldownRemaining(Fx), 0.0001));
		Fx.Tick(0.5f, 15);
		Fire(Fx);
		ASSERT_THAT(AreEqual(2, Starts(Fx)));
		ASSERT_THAT(IsNear(7.0, CooldownRemaining(Fx), 0.0001));
	}

	TEST_METHOD(SilenceBeginsTheStepsAgain)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("cooldown: [4, 7], cooldown_reset: 10")))));
		Fire(Fx);
		Fx.Tick(0.5f, 9);
		Fire(Fx);
		ASSERT_THAT(AreEqual(2, Starts(Fx)));
		Fx.Tick(0.5f, 24);
		Fire(Fx);
		ASSERT_THAT(AreEqual(1, Starts(Fx)));
		ASSERT_THAT(IsNear(4.0, CooldownRemaining(Fx), 0.0001));
	}

	TEST_METHOD(ALoadedRowContinuesAndAnyCountIsSafe)
	{
		F Source(Cfg());
		ASSERT_THAT(IsTrue(Source.AddScript(TEXT("s"), Rule(TEXT("cooldown: [4, 7, 9]")))));
		Fire(Source);
		FDirLabSaveState Saved = Source.Subsystem->CaptureSaveState();
		FString Error;
		F Loaded(Cfg());
		ASSERT_THAT(IsTrue(Loaded.AddScript(TEXT("s"), Rule(TEXT("cooldown: [4, 7, 9]")))));
		ASSERT_THAT(IsTrue(Loaded.Subsystem->ApplySaveState(Saved, Error)));
		Loaded.Tick(0.5f, 9);
		Fire(Loaded);
		ASSERT_THAT(AreEqual(2, Starts(Loaded)));
		ASSERT_THAT(IsNear(7.0, CooldownRemaining(Loaded), 0.0001));
		// A count past the list (a shorter list than at the save, or a damaged save) takes the last step.
		Saved.CooldownSteps[0].Starts = MAX_int32;
		F Extreme(Cfg());
		ASSERT_THAT(IsTrue(Extreme.AddScript(TEXT("s"), Rule(TEXT("cooldown: [4, 7]")))));
		ASSERT_THAT(IsTrue(Extreme.Subsystem->ApplySaveState(Saved, Error)));
		Extreme.Tick(0.5f, 9);
		Fire(Extreme);
		ASSERT_THAT(AreEqual(2, Starts(Extreme)));
		ASSERT_THAT(IsNear(7.0, CooldownRemaining(Extreme), 0.0001));
	}

	TEST_METHOD(UnreachableStepsWarn)
	{
		auto Warnings = [](const TCHAR* Args)
		{
			const FDirLabCompileResult R = DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), Args);
			return R.bOk ? R.Diagnostics.FilterByPredicate([](const FNodeLangDiagnostic& D) { return D.Severity == ENodeLangSeverity::Warning && D.Message.Contains(TEXT("never run")); }).Num() : -1;
		};
		ASSERT_THAT(AreEqual(1, Warnings(TEXT("cooldown: [4, 10, 20], cooldown_reset: 10"))));
		ASSERT_THAT(AreEqual(0, Warnings(TEXT("cooldown: [4, 10, 20], cooldown_reset: 11"))));
		// The last step may outlast the reset: nothing comes after it.
		ASSERT_THAT(AreEqual(0, Warnings(TEXT("cooldown: [4, 10, 20], cooldown_reset: 15"))));
		ASSERT_THAT(AreEqual(0, Warnings(TEXT("cooldown: [4, 10, 20]"))));
	}

	TEST_METHOD(HeaderValidation)
	{
		ASSERT_THAT(IsTrue(Compiles(TEXT("cooldown: 2"))));
		ASSERT_THAT(IsTrue(Compiles(TEXT("cooldown: [2, 5.5], cooldown_reset: 0"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("cooldown: []"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("cooldown: [2, -1]"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("cooldown: [2, fast]"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("cooldown: 2, cooldown_reset: 5"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("cooldown: [2], cooldown_reset: -1"))));
		ASSERT_THAT(IsTrue(Compiles(TEXT("speaker_lost: continue"))));
		ASSERT_THAT(IsTrue(Compiles(TEXT("speaker_lost: end"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("speaker_lost: maybe"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("speaker_lost: true"))));
	}

	TEST_METHOD(TopicClosesOtherRulesAndSpeakers)
	{
		F Fx(Cfg());
		const TCHAR* Topic = TEXT(", channel: ch, topic: reload, topic_cooldown: 5");
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("a"), FString(TEXT("trigger: T1")) + Topic, F::Lines(TEXT("A"), 1, TEXT("a")))
			+ F::Node(TEXT("b"), FString(TEXT("trigger: T2, chance: 0")) + Topic, F::Lines(TEXT("B"), 1, TEXT("b"))))));
		Fx.Trigger(TEXT("T1")); Fx.Tick();
		int32 Mark = Fx.Mark();
		// The topic is checked before the chance roll.
		Fx.Trigger(TEXT("T2")); Fx.Tick();
		ASSERT_THAT(IsTrue(Fx.TraceKinds(Mark).Contains(TEXT("Reject:b:topic_cooldown"))));
		Fx.Tick(0.5f, 12);
		Mark = Fx.Mark();
		Fx.Trigger(TEXT("T2")); Fx.Tick();
		ASSERT_THAT(IsTrue(Fx.TraceKinds(Mark).Contains(TEXT("Reject:b:chance"))));
	}
};
#endif
