// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabBudgetSpecPrivate
{
	using F = FDirLabDirectorFixture;
	/** Everything runs in the calm phase. One line reserves exactly one second. */
	FString Cfg(const TCHAR* Seconds, const TCHAR* Window)
	{
		return FString::Printf(TEXT("pacing(low: 0.3, high: 0.7, hold_down: 1, post: 0, rise_half_life: 0, fall_half_life: 0)\nch = channel(slots: 3, queue: true)\ncb = budget(category: combat, phase: calm, seconds: %s, window: %s)\n"), Seconds, Window);
	}

	FString Nodes()
	{
		FString Out;
		Out += F::Node(TEXT("a"), TEXT("trigger: A, channel: ch, category: combat"), F::Lines(TEXT("A"), 1, TEXT("a")));
		Out += F::Node(TEXT("b"), TEXT("trigger: B, channel: ch, category: combat"), F::Lines(TEXT("B"), 1, TEXT("b")));
		Out += F::Node(TEXT("free"), TEXT("trigger: F, channel: ch, category: ambient"), F::Lines(TEXT("C"), 1, TEXT("f")));
		return Out;
	}

	FString Decisions(const F& Fx, int32 Mark)
	{
		TArray<FString> Out;
		for (const FString& Entry : Fx.TraceKinds(Mark)) if (Entry.StartsWith(TEXT("Start")) || Entry.StartsWith(TEXT("Reject"))) Out.Add(Entry);
		return F::Join(Out);
	}

	UDirLabConversation* ActiveOn(F& Fx)
	{
		TArray<UDirLabConversation*> Active;
		Fx.Director->GetActiveConversations(TEXT("ch"), Active);
		return Active.IsEmpty() ? nullptr : Active[0];
	}
}

using namespace FDirLabBudgetSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabBudgetSpec, "DirectorLab.Director.Budget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(BudgetReserveSettle)
	{
		F Fx(Cfg(TEXT("10"), TEXT("20")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		Fx.Trigger(TEXT("A")); Fx.Tick();
		UDirLabConversation* Conversation = ActiveOn(Fx);
		ASSERT_THAT(IsTrue(Conversation != nullptr));
		// Reserved at start: the expected line duration.
		ASSERT_THAT(IsNear(1.0, Fx.Director->GetBudgetReserved(TEXT("cb")), 0.000001));
		ASSERT_THAT(IsNear(0.0, Fx.Director->GetBudgetUsed(TEXT("cb")), 0.000001));
		Fx.RunToIdle();
		// Settled at the end: the reservation is replaced by the elapsed time.
		ASSERT_THAT(IsNear(0.0, Fx.Director->GetBudgetReserved(TEXT("cb")), 0.000001));
		ASSERT_THAT(IsNear(Conversation->GetEndTime() - Conversation->GetStartTime(), Fx.Director->GetBudgetUsed(TEXT("cb")), 0.000001));
		ASSERT_THAT(IsTrue(Fx.Director->GetBudgetUsed(TEXT("cb")) > 0.0));
		// Other categories are untouched.
		Fx.Trigger(TEXT("F")); Fx.Tick();
		ASSERT_THAT(IsNear(0.0, Fx.Director->GetBudgetReserved(TEXT("cb")), 0.000001));
	}

	TEST_METHOD(BudgetReleaseOnCancel)
	{
		F Fx(Cfg(TEXT("1.2"), TEXT("20")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		Fx.Trigger(TEXT("A")); Fx.Tick();
		ASSERT_THAT(IsNear(1.0, Fx.Director->GetBudgetReserved(TEXT("cb")), 0.000001));
		// Cancelled before any airtime was spent: the whole reservation is released.
		Fx.Subsystem->StopAll();
		ASSERT_THAT(IsNear(0.0, Fx.Director->GetBudgetReserved(TEXT("cb")), 0.000001));
		ASSERT_THAT(IsNear(0.0, Fx.Director->GetBudgetUsed(TEXT("cb")), 0.000001));
		const int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("B")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:b")), Decisions(Fx, Mark)));
	}

	TEST_METHOD(BudgetWindowAging)
	{
		F Fx(Cfg(TEXT("1.2"), TEXT("10")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		int32 Mark = Fx.Mark();
		// Reserved plus expected would exceed the budget while the first line is still live.
		Fx.Trigger(TEXT("A")); Fx.Trigger(TEXT("B")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|Reject:b:budget")), Decisions(Fx, Mark)));
		Fx.RunToIdle();
		const double Used = Fx.Director->GetBudgetUsed(TEXT("cb"));
		ASSERT_THAT(IsTrue(Used > 0.0));
		Mark = Fx.Mark();
		Fx.Trigger(TEXT("B")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:b:budget")), Decisions(Fx, Mark)));
		// The entry ages out only through the fixed-delta tick, exactly when its window time is spent.
		const FDirLabSaveState Held = Fx.Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(1, Held.Budgets.Num()));
		const int32 Steps = FMath::RoundToInt(static_cast<float>(Held.Budgets[0].Entries[0].Remaining / 0.5));
		ASSERT_THAT(IsTrue(Steps >= 2));
		Fx.Tick(0.5f, Steps - 1);
		ASSERT_THAT(IsTrue(Fx.Director->GetBudgetUsed(TEXT("cb")) > 0.0));
		Fx.Tick(0.5f);
		ASSERT_THAT(IsNear(0.0, Fx.Director->GetBudgetUsed(TEXT("cb")), 0.000001));
		Mark = Fx.Mark();
		Fx.Trigger(TEXT("B")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:b")), Decisions(Fx, Mark)));
	}

	TEST_METHOD(BudgetSaveBounded)
	{
		F Fx(Cfg(TEXT("100000"), TEXT("100")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes())));
		FDirLabSaveState State = Fx.Subsystem->CaptureSaveState();
		FDirLabBudgetSave& Budget = State.Budgets.AddDefaulted_GetRef();
		Budget.Name = TEXT("cb");
		FDirLabBudgetEntrySave Spent;
		Spent.Duration = 0.5;
		Spent.Remaining = 50.0;
		Budget.Entries.Init(Spent, FDirLabSaveState::MaxBudgetEntries);
		FString Error;
		ASSERT_THAT(IsTrue(Fx.Subsystem->ApplySaveState(State, Error)));
		ASSERT_THAT(IsNear(0.5 * FDirLabSaveState::MaxBudgetEntries, Fx.Director->GetBudgetUsed(TEXT("cb")), 0.000001));
		// A live reservation is serialized conservatively as used expected duration, and capture stays bounded.
		Fx.Trigger(TEXT("A")); Fx.Tick();
		const FDirLabSaveState Captured = Fx.Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(1, Captured.Budgets.Num()));
		ASSERT_THAT(IsTrue(Captured.Budgets[0].Entries.Num() <= FDirLabSaveState::MaxBudgetEntries));
		double Total = 0.0;
		for (const FDirLabBudgetEntrySave& Entry : Captured.Budgets[0].Entries) Total += Entry.Duration;
		ASSERT_THAT(IsNear(0.5 * FDirLabSaveState::MaxBudgetEntries + 1.0, Total, 0.000001));
		// One entry over the bound rejects the whole apply.
		FDirLabSaveState Over = Captured;
		Over.Budgets[0].Entries.Add(Spent);
		Over.Budgets[0].Entries.Add(Spent);
		ASSERT_THAT(IsFalse(Fx.Subsystem->ApplySaveState(Over, Error)));
		Fx.RunToIdle();
		// Applying restores no live reservation handle.
		ASSERT_THAT(IsTrue(Fx.Subsystem->ApplySaveState(Captured, Error)));
		ASSERT_THAT(IsNear(0.0, Fx.Director->GetBudgetReserved(TEXT("cb")), 0.000001));
	}

	TEST_METHOD(BudgetDeclaration)
	{
		const FString Pace = TEXT("pacing(low: 0.3, high: 0.7)\n");
		auto Compile = [](const FString& Body) { return DirLabCompileDirectorConfig(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab.config\n") + Body), TEXT("b.director.ng")).bOk; };
		ASSERT_THAT(IsTrue(Compile(Pace + TEXT("cb = budget(category: combat, phase: combat, seconds: 6, window: 20)\n"))));
		ASSERT_THAT(IsFalse(Compile(Pace + TEXT("cb = budget(category: nope, phase: combat, seconds: 6, window: 20)\n"))));
		ASSERT_THAT(IsFalse(Compile(Pace + TEXT("cb = budget(category: combat, phase: loud, seconds: 6, window: 20)\n"))));
		ASSERT_THAT(IsFalse(Compile(Pace + TEXT("cb = budget(category: combat, phase: combat, seconds: 0, window: 20)\n"))));
		ASSERT_THAT(IsFalse(Compile(Pace + TEXT("cb = budget(category: combat, phase: combat, seconds: 6)\n"))));
		ASSERT_THAT(IsFalse(Compile(TEXT("cb = budget(category: combat, phase: combat, seconds: 6, window: 20)\n"))));
	}
};
#endif
