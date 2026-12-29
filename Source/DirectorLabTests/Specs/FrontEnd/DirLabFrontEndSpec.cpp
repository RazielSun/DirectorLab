// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabFrontEndSpecPrivate
{
	FDirLabCompileResult CompileSource(const FString& Source) { return DirLabCompileScreenplay(DirLabTest::Utf8(Source), TEXT("front.dlg.ng")); }
	FString Doc(const FString& Args, const FString& Body = TEXT("A: Hello. #line:a\n")) { return FString::Printf(TEXT("#! nodelang 0.4 directorlab\nn = node(%s) \"\"\"\n%s\"\"\"\n"), *Args, *Body); }
}

using namespace FDirLabFrontEndSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabFrontEndSpec, "DirectorLab.FrontEnd", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(HeaderMissing) { ASSERT_THAT(IsFalse(CompileSource(TEXT("n = node() \"\"\"\nA: x #line:a\n\"\"\"\n")).bOk)); }
	TEST_METHOD(HeaderFuture)
	{
		const FDirLabCompileResult Result = CompileSource(TEXT("#! nodelang 0.6 directorlab\nn = node() \"\"\"\nA: x #line:a\n\"\"\"\n"));
		ASSERT_THAT(IsFalse(Result.bOk)); ASSERT_THAT(AreEqual(1, Result.Diagnostics.Num()));
	}
	TEST_METHOD(RolesString)
	{
		const FDirLabCompileResult Result = CompileSource(Doc(TEXT("roles: \"Speaker,Downed\""), TEXT("Speaker: {Downed} is down. #line:a\n")));
		ASSERT_THAT(IsTrue(Result.bOk)); ASSERT_THAT(AreEqual(2, Result.Script.Nodes[0].Rules.Roles.Num()));
	}
	TEST_METHOD(RolesInvalid)
	{
		ASSERT_THAT(IsFalse(CompileSource(Doc(TEXT("roles: \"A,,A,bad-name\""), TEXT("A: {X}. #line:a\n"))).bOk));
	}
	// Grammar 0.5 (DL4): a list literal is the roles syntax; the quoted string above is the 0.4 form, still read.
	TEST_METHOD(RolesList)
	{
		const FDirLabCompileResult Result = CompileSource(Doc(TEXT("roles: [Speaker, Downed]"), TEXT("Speaker: {Downed} is down. #line:a\n")));
		ASSERT_THAT(IsTrue(Result.bOk)); ASSERT_THAT(AreEqual(2, Result.Script.Nodes[0].Rules.Roles.Num()));
	}
	TEST_METHOD(RolesListRejectsNonNames) { ASSERT_THAT(IsFalse(CompileSource(Doc(TEXT("roles: [A, 2]"))).bOk)); }
	TEST_METHOD(WhenUnquotedMatchesQuoted)
	{
		// DirLabTest::Compile declares the bool fact `x` the expressions read.
		const FDirLabCompileResult Quoted = DirLabTest::Compile(TEXT("A: Hello. #line:a\n"), TEXT("trigger: A, when: \"$x and not $x == false\""));
		const FDirLabCompileResult Unquoted = DirLabTest::Compile(TEXT("A: Hello. #line:a\n"), TEXT("trigger: A, when: $x and not $x == false"));
		ASSERT_THAT(IsTrue(Quoted.bOk)); ASSERT_THAT(IsTrue(Unquoted.bOk));
		ASSERT_THAT(AreEqual(Quoted.Script.Nodes[0].Rules.When.Source, Unquoted.Script.Nodes[0].Rules.When.Source));
	}
	TEST_METHOD(CriteriaList)
	{
		const FDirLabCompileResult Result = DirLabTest::Compile(TEXT("A: Hello. #line:a\n"), TEXT("trigger: A, criteria: [$x, not $x]"));
		ASSERT_THAT(IsTrue(Result.bOk)); ASSERT_THAT(AreEqual(2, Result.Script.Nodes[0].Rules.Criteria.Num()));
	}
	TEST_METHOD(SpacedRolesAccepted)
	{
		const FDirLabCompileResult Result = CompileSource(Doc(TEXT("roles: \" Speaker ,  Downed \""), TEXT("Speaker: {Downed} is down. #line:a\n")));
		ASSERT_THAT(IsTrue(Result.bOk));
		ASSERT_THAT(AreEqual(2, Result.Script.Nodes[0].Rules.Roles.Num()));
		ASSERT_THAT(AreEqual(FName(TEXT("Downed")), Result.Script.Nodes[0].Rules.Roles[1]));
		ASSERT_THAT(IsFalse(CompileSource(Doc(TEXT("roles: \"Speaker, bad name\""), TEXT("Speaker: x #line:a\n"))).bOk));
	}
	TEST_METHOD(BodyLineMapping)
	{
		const FDirLabCompileResult Result = CompileSource(Doc(FString(), TEXT("A: one #line:a\n<<if $x>>\nA: two #line:b\n")));
		ASSERT_THAT(IsFalse(Result.bOk));
		ASSERT_THAT(IsTrue(Result.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Line == 4; })));
	}
	TEST_METHOD(ChanceRange) { ASSERT_THAT(IsFalse(CompileSource(Doc(TEXT("chance: 1.1"))).bOk)); }
	TEST_METHOD(NonFinite) { ASSERT_THAT(IsFalse(CompileSource(Doc(TEXT("cooldown: 1e999"))).bOk)); }
	TEST_METHOD(UnknownArg) { ASSERT_THAT(IsFalse(CompileSource(Doc(TEXT("mystery: true"))).bOk)); }
	TEST_METHOD(ParitySamplesCompile)
	{
		const FString Root = IPluginManager::Get().FindPlugin(TEXT("DirectorLab"))->GetBaseDir() / TEXT("Fixtures/Parity");
		TArray<uint8> ConfigBytes;
		ASSERT_THAT(IsTrue(FFileHelper::LoadFileToArray(ConfigBytes, *(Root / TEXT("parity.director.ng")))));
		const FDirLabConfigCompileResult Config = DirLabCompileDirectorConfig(ConfigBytes, TEXT("parity.director.ng"));
		ASSERT_THAT(IsTrue(Config.bOk));
		for (const FString Name : {TEXT("synthetic"), TEXT("strategy_briefing"), TEXT("strategy_chatter")})
		{
			TArray<uint8> Bytes; ASSERT_THAT(IsTrue(FFileHelper::LoadFileToArray(Bytes, *(Root / (Name + FString(TEXT(".dlg.ng")))))));
			const FDirLabCompileResult Result = DirLabCompileScreenplay(Bytes, Name + FString(TEXT(".dlg.ng")), Config.Config);
			ASSERT_THAT(IsTrue(Result.bOk)); ASSERT_THAT(AreEqual(0, Result.Diagnostics.FilterByPredicate([](const FNodeLangDiagnostic& D) { return D.Severity == ENodeLangSeverity::Error; }).Num()));
		}
	}
};
#endif
