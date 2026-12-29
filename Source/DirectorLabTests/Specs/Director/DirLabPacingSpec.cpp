// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabPacingSpecPrivate
{
	using F = FDirLabDirectorFixture;

	/** Instant smoothing so the phase tests drive the machine with the raw target. */
	const TCHAR* Instant() { return TEXT("pacing(low: 0.3, high: 0.7, hold_down: 2, post: 3, rise_half_life: 0, fall_half_life: 0)\nch = channel(slots: 2, queue: true)\n"); }

	FString Decisions(const F& Fx, int32 Mark)
	{
		TArray<FString> Out;
		for (const FString& Entry : Fx.TraceKinds(Mark)) if (Entry.StartsWith(TEXT("Start")) || Entry.StartsWith(TEXT("Reject"))) Out.Add(Entry);
		return F::Join(Out);
	}

	FDirLabConfigCompileResult CompileConfig(const FString& Body)
	{
		return DirLabCompileDirectorConfig(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab.config\n") + Body), TEXT("pacing.director.ng"));
	}
}

using namespace FDirLabPacingSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabPacingSpec, "DirectorLab.Director.Pacing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(SmoothingRiseFall)
	{
		F Fx(TEXT("pacing(low: 0.3, high: 0.7, hold_down: 2, post: 3, rise_half_life: 1, fall_half_life: 2)\n"));
		Fx.Subsystem->SetTargetIntensityForTest(1.0f);
		Fx.Tick(0.5f, 2);
		// One rise half-life closes half of the gap.
		ASSERT_THAT(IsNear(0.5, Fx.Director->GetIntensity(), 0.000001));
		const FDirLabFact* Fact = Fx.Subsystem->GetFactStore()->Find(TEXT("intensity"), NAME_None);
		ASSERT_THAT(IsTrue(Fact != nullptr));
		ASSERT_THAT(IsNear(0.5, Fact->Value.Number, 0.000001));
		Fx.Subsystem->SetTargetIntensityForTest(0.0f);
		Fx.Tick(0.5f, 4);
		// Two seconds is one fall half-life.
		ASSERT_THAT(IsNear(0.25, Fx.Director->GetIntensity(), 0.000001));
	}

	TEST_METHOD(IntensityIsABuiltInFact)
	{
		F Fx(TEXT("pacing(low: 0.3, high: 0.7)\n"));
		ASSERT_THAT(IsFalse(Fx.Config.FindFact(TEXT("intensity")) == nullptr));
		const FDirLabConfigCompileResult Clash = CompileConfig(TEXT("pacing(low: 0.3, high: 0.7)\nfact(name: intensity, type: number)\n"));
		ASSERT_THAT(IsFalse(Clash.bOk));
		ASSERT_THAT(IsTrue(CompileConfig(TEXT("fact(name: intensity, type: number)\n")).bOk));
	}

	TEST_METHOD(HysteresisHoldDown)
	{
		F Fx(Instant());
		Fx.Subsystem->SetTargetIntensityForTest(0.5f);
		Fx.Tick(0.5f);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Tense));
		// A dip shorter than hold_down changes nothing.
		Fx.Subsystem->SetTargetIntensityForTest(0.0f);
		Fx.Tick(0.5f, 3);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Tense));
		Fx.Subsystem->SetTargetIntensityForTest(0.5f);
		Fx.Tick(0.5f, 2);
		Fx.Subsystem->SetTargetIntensityForTest(0.0f);
		Fx.Tick(0.5f, 3);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Tense));
		Fx.Tick(0.5f);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Calm));
		// Upward changes are immediate.
		Fx.Subsystem->SetTargetIntensityForTest(1.0f);
		Fx.Tick(0.5f);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Combat));
	}

	TEST_METHOD(PostAfterCombat)
	{
		F Fx(Instant());
		Fx.Subsystem->SetTargetIntensityForTest(1.0f);
		Fx.Tick(0.5f);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Combat));
		Fx.Subsystem->SetTargetIntensityForTest(0.0f);
		Fx.Tick(0.5f, 3);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Combat));
		Fx.Tick(0.5f);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Post));
		Fx.Tick(0.5f, 5);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Post));
		Fx.Tick(0.5f);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Calm));
		// A renewed fight cuts the cool-down short.
		Fx.Subsystem->SetTargetIntensityForTest(1.0f);
		Fx.Tick(0.5f);
		Fx.Subsystem->SetTargetIntensityForTest(0.0f);
		Fx.Tick(0.5f, 4);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Post));
		Fx.Subsystem->SetTargetIntensityForTest(1.0f);
		Fx.Tick(0.5f);
		ASSERT_THAT(IsTrue(Fx.Director->GetPhase() == EDirLabPhase::Combat));
	}

	TEST_METHOD(PhaseFilterRejects)
	{
		F Fx(FString(Instant()) + TEXT("category(name: ambient, phases: \"calm, tense\")\ncategory(name: combat, phases: \"combat\")\n"));
		FString Nodes = F::Node(TEXT("chat"), TEXT("trigger: C, channel: ch, category: ambient"), F::Lines(TEXT("A"), 1, TEXT("c")));
		Nodes += F::Node(TEXT("shout"), TEXT("trigger: S, channel: ch, category: combat"), F::Lines(TEXT("B"), 1, TEXT("s")));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes)));
		ASSERT_THAT(AreEqual(3, Fx.Config.FindCategory(TEXT("ambient"))->PhaseMask));
		int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("C")); Fx.Trigger(TEXT("S")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:chat|Reject:shout:phase")), Decisions(Fx, Mark)));
		Fx.RunToIdle();
		Fx.Subsystem->SetTargetIntensityForTest(1.0f);
		Fx.Tick(0.5f);
		Mark = Fx.Mark();
		Fx.Trigger(TEXT("C")); Fx.Trigger(TEXT("S")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:chat:phase|Start:shout")), Decisions(Fx, Mark)));
	}

	TEST_METHOD(PacingDeclaration)
	{
		ASSERT_THAT(IsTrue(CompileConfig(TEXT("pacing(low: 0, high: 1, hold_down: 0, post: 0, rise_half_life: 0, fall_half_life: 0)\n")).bOk));
		ASSERT_THAT(IsFalse(CompileConfig(TEXT("pacing(low: 0.5, high: 0.5)\n")).bOk));
		ASSERT_THAT(IsFalse(CompileConfig(TEXT("pacing(low: 0.8, high: 0.4)\n")).bOk));
		ASSERT_THAT(IsFalse(CompileConfig(TEXT("pacing(low: -0.1, high: 0.4)\n")).bOk));
		ASSERT_THAT(IsFalse(CompileConfig(TEXT("pacing(low: 0.1, high: 1.5)\n")).bOk));
		ASSERT_THAT(IsFalse(CompileConfig(TEXT("pacing(low: 0.1, high: 0.5, hold_down: -1)\n")).bOk));
		ASSERT_THAT(IsFalse(CompileConfig(TEXT("pacing(low: 0.1, high: 0.5)\npacing(low: 0.1, high: 0.5)\n")).bOk));
		ASSERT_THAT(IsFalse(CompileConfig(TEXT("category(name: ambient, phases: \"calm, loud\")\npacing(low: 0.1, high: 0.5)\n")).bOk));
		ASSERT_THAT(IsFalse(CompileConfig(TEXT("category(name: ambient, phases: \"calm\")\n")).bOk));
	}
};
#endif
