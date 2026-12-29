// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"

namespace FDirLabSaveV2Private
{
	using F = FDirLabDirectorFixture;
	const TCHAR* Cfg()
	{
		return TEXT("pacing(low: 0.3, high: 0.7, hold_down: 1, post: 0, rise_half_life: 0, fall_half_life: 0)\n")
			TEXT("bud = budget(category: combat, phase: calm, seconds: 50, window: 40)\n")
			TEXT("ch = channel(slots: 1, queue: true)\n");
	}

	FString Nodes()
	{
		FString Out;
		Out += F::Node(TEXT("pr"), TEXT("trigger: P, channel: ch, cooldown: [4, 8], cooldown_reset: 100"), F::Lines(TEXT("A"), 1, TEXT("pr")));
		Out += F::Node(TEXT("bd"), TEXT("trigger: B, channel: ch, category: combat, max_plays: 10"), F::Lines(TEXT("B"), 1, TEXT("bd")));
		Out += F::Node(TEXT("va"), TEXT("trigger: V, channel: ch, select: sequential"), F::Lines(TEXT("C"), 3, TEXT("va")));
		return Out;
	}

	FString Describe(const FDirLabSaveState& S)
	{
		FString Out = FString::Printf(TEXT("v%d g%.3f;"), S.Version, S.GlobalCooldown);
		for (const FDirLabRuleCounter& C : S.RuleCounters) Out += FString::Printf(TEXT("count %s %d;"), *C.Identity, C.Plays);
		for (const FDirLabCooldownRemainder& C : S.RuleCooldowns) Out += FString::Printf(TEXT("rule %s %.3f;"), *C.Key, C.Remaining);
		for (const FDirLabCooldownStepSave& E : S.CooldownSteps) Out += FString::Printf(TEXT("step %s %d %.3f;"), *E.RuleId, E.Starts, E.ResetRemaining);
		for (const FDirLabBudgetSave& B : S.Budgets)
		{
			for (const FDirLabBudgetEntrySave& E : B.Entries) Out += FString::Printf(TEXT("budget %s %.3f %.3f;"), *B.Name.ToString(), E.Duration, E.Remaining);
		}
		for (const FDirLabVariantSave& E : S.Variants) Out += FString::Printf(TEXT("variant %s %d [%d];"), *E.RuleId, E.Cursor, E.History.Num());
		return Out;
	}

	/** Plays every kind of v2 state once. */
	void Populate(F& Fx)
	{
		Fx.Trigger(TEXT("P")); Fx.RunToIdle();
		Fx.Trigger(TEXT("B")); Fx.RunToIdle();
		Fx.Trigger(TEXT("V")); Fx.RunToIdle();
		Fx.Trigger(TEXT("V")); Fx.RunToIdle();
	}
}

using namespace FDirLabSaveV2Private;

TEST_CLASS_WITH_FLAGS(FDirLabSaveV2Spec, "DirectorLab.Save", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(V2RoundTrip)
	{
		F Source(Cfg());
		ASSERT_THAT(IsTrue(Source.AddScript(TEXT("s"), Nodes())));
		Populate(Source);
		const FDirLabSaveState Saved = Source.Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(FDirLabSaveState::CurrentVersion, Saved.Version));
		ASSERT_THAT(AreEqual(1, Saved.CooldownSteps.Num()));
		ASSERT_THAT(AreEqual(1, Saved.Budgets.Num()));
		ASSERT_THAT(AreEqual(1, Saved.Variants.Num()));
		ASSERT_THAT(AreEqual(2, Saved.Variants[0].Cursor));
		F Loaded(Cfg());
		ASSERT_THAT(IsTrue(Loaded.AddScript(TEXT("s"), Nodes())));
		FString Error;
		ASSERT_THAT(IsTrue(Loaded.Subsystem->ApplySaveState(Saved, Error)));
		ASSERT_THAT(AreEqual(Describe(Saved), Describe(Loaded.Subsystem->CaptureSaveState())));
		// Both continue the same way: the stepped cooldown is still closed, the variant cursor moved on.
		const int32 A = Source.Mark();
		const int32 B = Loaded.Mark();
		Source.Trigger(TEXT("P")); Source.Tick();
		Loaded.Trigger(TEXT("P")); Loaded.Tick();
		ASSERT_THAT(AreEqual(F::Join(Source.TraceKinds(A)), F::Join(Loaded.TraceKinds(B))));
		Source.Trigger(TEXT("V")); Source.RunToIdle();
		Loaded.Trigger(TEXT("V")); Loaded.RunToIdle();
		ASSERT_THAT(AreEqual(Describe(Source.Subsystem->CaptureSaveState()), Describe(Loaded.Subsystem->CaptureSaveState())));
	}

	TEST_METHOD(V1MigrationKeepsFields)
	{
		F Source(Cfg());
		ASSERT_THAT(IsTrue(Source.AddScript(TEXT("s"), Nodes())));
		Populate(Source);
		FDirLabSaveState V1 = Source.Subsystem->CaptureSaveState();
		ASSERT_THAT(IsFalse(V1.RuleCounters.IsEmpty()));
		V1.GlobalCooldown = 3.0;
		V1.Version = 1;
		V1.CooldownSteps.Reset();
		V1.Budgets.Reset();
		V1.Variants.Reset();
		F Loaded(Cfg());
		ASSERT_THAT(IsTrue(Loaded.AddScript(TEXT("s"), Nodes())));
		FString Error;
		ASSERT_THAT(IsTrue(Loaded.Subsystem->ApplySaveState(V1, Error)));
		const FDirLabSaveState After = Loaded.Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(FDirLabSaveState::CurrentVersion, After.Version));
		ASSERT_THAT(IsTrue(After.CooldownSteps.IsEmpty() && After.Budgets.IsEmpty() && After.Variants.IsEmpty()));
		ASSERT_THAT(AreEqual(V1.RuleCounters.Num(), After.RuleCounters.Num()));
		for (int32 I = 0; I < V1.RuleCounters.Num(); ++I)
		{
			ASSERT_THAT(AreEqual(V1.RuleCounters[I].Identity, After.RuleCounters[I].Identity));
			ASSERT_THAT(AreEqual(V1.RuleCounters[I].Plays, After.RuleCounters[I].Plays));
		}
		ASSERT_THAT(IsNear(3.0, After.GlobalCooldown, 0.0001));
		ASSERT_THAT(AreEqual(V1.RuleCooldowns.Num(), After.RuleCooldowns.Num()));
		ASSERT_THAT(AreEqual(V1.SeenStagedScenes.Num(), After.SeenStagedScenes.Num()));
		ASSERT_THAT(AreEqual(V1.RandomStreamState, After.RandomStreamState));
		// A version 1 save that carries later arrays is malformed.
		FDirLabSaveState Mixed = V1;
		Mixed.CooldownSteps.AddDefaulted_GetRef().RuleId = TEXT("r");
		ASSERT_THAT(IsFalse(Loaded.Subsystem->ApplySaveState(Mixed, Error)));
	}

	/** A version 2 save keeps its budgets and variants; cooldown steps came with version 3. */
	TEST_METHOD(Version2KeepsBudgetsAndVariants)
	{
		F Source(Cfg());
		ASSERT_THAT(IsTrue(Source.AddScript(TEXT("s"), Nodes())));
		Populate(Source);
		FDirLabSaveState V2 = Source.Subsystem->CaptureSaveState();
		V2.Version = 2;
		F Loaded(Cfg());
		ASSERT_THAT(IsTrue(Loaded.AddScript(TEXT("s"), Nodes())));
		FString Error;
		ASSERT_THAT(IsFalse(Loaded.Subsystem->ApplySaveState(V2, Error)));
		V2.CooldownSteps.Reset();
		ASSERT_THAT(IsTrue(Loaded.Subsystem->ApplySaveState(V2, Error)));
		const FDirLabSaveState After = Loaded.Subsystem->CaptureSaveState();
		V2.Version = FDirLabSaveState::CurrentVersion;
		ASSERT_THAT(AreEqual(Describe(V2), Describe(After)));
		ASSERT_THAT(IsTrue(After.Budgets.Num() == 1 && After.Variants.Num() == 1));
	}

	TEST_METHOD(V2OversizedRejectedAtomically)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		Populate(Fx);
		const FString Before = Describe(Fx.Subsystem->CaptureSaveState());
		const FDirLabSaveState Good = Fx.Subsystem->CaptureSaveState();
		FString Error;
		FDirLabSaveState Over = Good;
		Over.GlobalCooldown = 99.0;
		FDirLabCooldownStepSave Entry;
		Entry.RuleId = Good.CooldownSteps[0].RuleId;
		Entry.Starts = 1;
		Over.CooldownSteps.Init(Entry, FDirLabSaveState::MaxEntries + 1);
		ASSERT_THAT(IsFalse(Fx.Subsystem->ApplySaveState(Over, Error)));
		ASSERT_THAT(AreEqual(Before, Describe(Fx.Subsystem->CaptureSaveState())));
		FDirLabSaveState Budget = Good;
		FDirLabBudgetEntrySave Spent;
		Spent.Duration = 0.1;
		Spent.Remaining = 1.0;
		Budget.Budgets[0].Entries.Init(Spent, FDirLabSaveState::MaxBudgetEntries + 1);
		ASSERT_THAT(IsFalse(Fx.Subsystem->ApplySaveState(Budget, Error)));
		FDirLabSaveState History = Good;
		History.Variants[0].History.Init(0, FDirLabSaveState::MaxHistory + 1);
		ASSERT_THAT(IsFalse(Fx.Subsystem->ApplySaveState(History, Error)));
		ASSERT_THAT(AreEqual(Before, Describe(Fx.Subsystem->CaptureSaveState())));
	}

	TEST_METHOD(V2NonFiniteRejected)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		Populate(Fx);
		const FString Before = Describe(Fx.Subsystem->CaptureSaveState());
		const FDirLabSaveState Good = Fx.Subsystem->CaptureSaveState();
		const double NaN = std::numeric_limits<double>::quiet_NaN();
		FString Error;
		auto Rejected = [&](TFunctionRef<void(FDirLabSaveState&)> Break)
		{
			FDirLabSaveState Bad = Good;
			Bad.GlobalCooldown = 77.0;
			Break(Bad);
			// Strict: unknown rules/budgets reject too (the lenient path is DirectorLab.Save.UnknownContentDroppedLeniently).
			return !Fx.Subsystem->ApplySaveState(Bad, Error, EDirLabSaveApply::Strict) && Before == Describe(Fx.Subsystem->CaptureSaveState());
		};
		ASSERT_THAT(IsTrue(Rejected([NaN](FDirLabSaveState& S) { S.CooldownSteps[0].ResetRemaining = NaN; })));
		ASSERT_THAT(IsTrue(Rejected([](FDirLabSaveState& S) { S.CooldownSteps[0].ResetRemaining = -1.0; })));
		ASSERT_THAT(IsTrue(Rejected([](FDirLabSaveState& S) { S.CooldownSteps[0].RuleId = TEXT("/Test/none.none:none"); })));
		ASSERT_THAT(IsTrue(Rejected([NaN](FDirLabSaveState& S) { S.Budgets[0].Entries[0].Duration = NaN; })));
		ASSERT_THAT(IsTrue(Rejected([](FDirLabSaveState& S) { S.Budgets[0].Entries[0].Remaining = -2.0; })));
		ASSERT_THAT(IsTrue(Rejected([](FDirLabSaveState& S) { S.Budgets[0].Name = TEXT("missing"); })));
		ASSERT_THAT(IsTrue(Rejected([](FDirLabSaveState& S) { S.Variants[0].Cursor = -1; })));
		ASSERT_THAT(IsTrue(Rejected([](FDirLabSaveState& S) { S.Variants[0].RuleId = TEXT("/Test/none.none:none"); })));
	}

	TEST_METHOD(FutureVersionRejected)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		Populate(Fx);
		const FString Before = Describe(Fx.Subsystem->CaptureSaveState());
		FDirLabSaveState Future = Fx.Subsystem->CaptureSaveState();
		Future.Version = FDirLabSaveState::CurrentVersion + 1;
		Future.GlobalCooldown = 55.0;
		FString Error;
		ASSERT_THAT(IsFalse(Fx.Subsystem->ApplySaveState(Future, Error)));
		ASSERT_THAT(AreEqual(Before, Describe(Fx.Subsystem->CaptureSaveState())));
	}
};
#endif
