// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabCategoryDefaultsPrivate
{
	FDirLabDirectorConfig Config(const FString& Extra, bool& bOk)
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\nch = channel(slots: 1)\nother = channel(slots: 1)\n") + Extra;
		const FDirLabConfigCompileResult Result = DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("cat.director.ng"));
		bOk = Result.bOk;
		return Result.Config;
	}
}

using namespace FDirLabCategoryDefaultsPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabCategoryDefaultsSpec, "DirectorLab.Config", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(CategoryDefaultsResolveOrder)
	{
		bool bOk = false;
		const FDirLabDirectorConfig Cfg = Config(TEXT("category(name: combat, channel: ch, priority: 40, expire: 6, hear: 900)\n"), bOk);
		ASSERT_THAT(IsTrue(bOk));
		// No node value: the category default applies.
		FDirLabCompileResult Defaulted = DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), TEXT("category: combat"), TEXT("n"), Cfg);
		ASSERT_THAT(IsTrue(Defaulted.bOk));
		const FDirLabRuleHeaders& D = Defaulted.Script.Nodes[0].Rules;
		ASSERT_THAT(AreEqual(FName(TEXT("ch")), D.Channel));
		ASSERT_THAT(AreEqual(40, D.Priority));
		ASSERT_THAT(IsTrue(6.0 == D.Expire));
		ASSERT_THAT(IsTrue(900.0 == D.Hear));
		// A node value wins, including an explicit zero.
		FDirLabCompileResult Explicit = DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), TEXT("category: combat, channel: other, priority: 0, hear: 0"), TEXT("n"), Cfg);
		ASSERT_THAT(IsTrue(Explicit.bOk));
		const FDirLabRuleHeaders& E = Explicit.Script.Nodes[0].Rules;
		ASSERT_THAT(AreEqual(FName(TEXT("other")), E.Channel));
		ASSERT_THAT(AreEqual(0, E.Priority));
		ASSERT_THAT(IsTrue(0.0 == E.Hear));
		ASSERT_THAT(IsTrue(6.0 == E.Expire));
		// No category: runtime defaults stay.
		FDirLabCompileResult Plain = DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), FString(), TEXT("n"), Cfg);
		ASSERT_THAT(IsTrue(Plain.bOk));
		ASSERT_THAT(IsTrue(Plain.Script.Nodes[0].Rules.Channel.IsNone()));
		ASSERT_THAT(AreEqual(0, Plain.Script.Nodes[0].Rules.Priority));
	}

	TEST_METHOD(CategoryRejectsBadDeclarations)
	{
		bool bOk = true;
		Config(TEXT("category(name: nonsense)\n"), bOk); ASSERT_THAT(IsFalse(bOk));
		Config(TEXT("category(name: combat, channel: missing)\n"), bOk); ASSERT_THAT(IsFalse(bOk));
		Config(TEXT("category(name: combat)\ncategory(name: combat)\n"), bOk); ASSERT_THAT(IsFalse(bOk));
		Config(TEXT("category(name: combat, expire: -1)\n"), bOk); ASSERT_THAT(IsFalse(bOk));
	}
};
#endif
