// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabVariantSpecPrivate
{
	using F = FDirLabDirectorFixture;
	const TCHAR* TwoLines = TEXT("A: One. #line:v1\nA: Two. #line:v2\n");

	int32 CountSteps(const FDirLabScript& Script, EDirLabStepType Type)
	{
		return Script.Steps.FilterByPredicate([Type](const FDirLabStep& S) { return S.Type == Type; }).Num();
	}

	/** Starts the rule once and returns the id of the line it presents first. */
	FName PlayOnce(F& Fx)
	{
		Fx.Trigger(TEXT("T"));
		Fx.Tick(0.1f);
		TArray<UDirLabConversation*> Active;
		Fx.Director->GetActiveConversations(TEXT("ch"), Active);
		const FName Id = Active.IsEmpty() ? NAME_None : Active[0]->GetLineView().LineId;
		Fx.RunToIdle();
		return Id;
	}
}

using namespace FDirLabVariantSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabVariantSpec, "DirectorLab.FrontEnd", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(VariantOneRuleOneStep)
	{
		const FDirLabCompileResult Result = DirLabTest::Compile(TwoLines, TEXT("select: random"));
		ASSERT_THAT(IsTrue(Result.bOk));
		ASSERT_THAT(AreEqual(1, Result.Script.Nodes.Num()));
		ASSERT_THAT(AreEqual(1, CountSteps(Result.Script, EDirLabStepType::VariantSelect)));
		ASSERT_THAT(AreEqual(2, Result.Script.Variants.Num()));
		ASSERT_THAT(AreEqual(EDirLabVariantSelect::Random, Result.Script.Nodes[0].Rules.VariantSelect));
	}

	TEST_METHOD(VariantWeightRejectsZero)
	{
		ASSERT_THAT(IsFalse(DirLabTest::Compile(TEXT("A [weight=0]: One. #line:v1\nA: Two. #line:v2\n"), TEXT("select: random")).bOk));
		ASSERT_THAT(IsFalse(DirLabTest::Compile(TEXT("A [weight=1e999]: One. #line:v1\nA: Two. #line:v2\n"), TEXT("select: random")).bOk));
		ASSERT_THAT(IsFalse(DirLabTest::Compile(TEXT("A [weight=2]: One. #line:v1\n"), TEXT("")).bOk));
		const FDirLabCompileResult Weighted = DirLabTest::Compile(TEXT("A [weight=3]: One. #line:v1\nA: Two. #line:v2\n"), TEXT("select: random"));
		ASSERT_THAT(IsTrue(Weighted.bOk));
		ASSERT_THAT(IsTrue(3.0 == Weighted.Script.Variants[0].Weight));
		ASSERT_THAT(IsTrue(1.0 == Weighted.Script.Variants[1].Weight));
	}

	TEST_METHOD(VariantRejectsCommands)
	{
		ASSERT_THAT(IsFalse(DirLabTest::Compile(TEXT("A: One. #line:v1\n<<wait 1>>\nA: Two. #line:v2\n"), TEXT("select: sequential")).bOk));
		ASSERT_THAT(IsFalse(DirLabTest::Compile(TEXT("A: One. #line:v1\n-> Yes #line:o1\n    A: Ok. #line:v3\nA: Two. #line:v2\n"), TEXT("select: sequential")).bOk));
	}

	TEST_METHOD(VariantKeepsLineIds)
	{
		const FDirLabCompileResult Result = DirLabTest::Compile(TwoLines, TEXT("select: sequential"));
		ASSERT_THAT(IsTrue(Result.bOk));
		ASSERT_THAT(AreEqual(2, Result.Script.Lines.Num()));
		ASSERT_THAT(AreEqual(FName(TEXT("v1")), Result.Script.Lines[Result.Script.Variants[0].LineIndex].Id));
		ASSERT_THAT(AreEqual(FName(TEXT("v2")), Result.Script.Lines[Result.Script.Variants[1].LineIndex].Id));
	}

	TEST_METHOD(VariantSequentialCommitOnStart)
	{
		F Fx(TEXT("ch = channel(slots: 1, queue: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("v"), TEXT("trigger: T, channel: ch, select: sequential, when: \"$ok\""), TwoLines))));
		Fx.SetFlag(TEXT("ok"), false);
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:v:when")), F::Join(Fx.TraceKinds())));
		Fx.SetFlag(TEXT("ok"), true);
		ASSERT_THAT(AreEqual(FName(TEXT("v1")), PlayOnce(Fx)));
		ASSERT_THAT(AreEqual(FName(TEXT("v2")), PlayOnce(Fx)));
		ASSERT_THAT(AreEqual(FName(TEXT("v1")), PlayOnce(Fx)));
	}
};
#endif
