// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "NodeLangExprCompiler.h"
#include "DirLabCore.h"
#include "Support/DirLabTestUtils.h"

TEST_CLASS_WITH_FLAGS(FDirLabCoreSpec, "DirectorLab.Core", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(BodyParses)
	{
		const FDirLabParseResult Parsed = DirLab::ParseScreenplayBody(TEXT("Commander [emotion=calm]: Ready. #line:a00001\n"));
		ASSERT_THAT(IsFalse(Parsed.HasErrors()));
		ASSERT_THAT(AreEqual(1, Parsed.Doc.Nodes[0].Body.Num()));
		ASSERT_THAT(AreEqual(FString(TEXT("Commander")), Parsed.Doc.Nodes[0].Body[0].Speaker));
	}

	TEST_METHOD(DiagnosticsPointAtSource)
	{
		const FDirLabParseResult Parsed = DirLab::ParseScreenplayBody(TEXT("A: one #line:a\n<<if $x>>\nA: two #line:b\n"));
		ASSERT_THAT(IsTrue(Parsed.HasErrors()));
		ASSERT_THAT(AreEqual(2, Parsed.Diagnostics[0].Line));
	}

	TEST_METHOD(Expressions)
	{
		FDirLabDirectorConfig Config;
		FDirLabFactDef& Gold = Config.Facts.AddDefaulted_GetRef(); Gold.Name = TEXT("gold"); Gold.Type = EDirLabFactType::Number;
		FNodeLangEnvironment Environment;
		FDirLabEnvironmentInfo Info;
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(Config, Environment, Info, Diagnostics)));
		FNodeLangExpr Expression;
		TArray<FNodeLangExprDiagnostic> ExprDiagnostics;
		ASSERT_THAT(IsTrue(NodeLangCompileExpr(TEXT("($gold - 20) * 2 == 200"), Environment, Expression, ExprDiagnostics)));
		FNodeLangExprValue Slot; Slot.Type = ENodeLangExprType::Number; Slot.N = 120;
		TArray<FNodeLangExprValue> Stack; Stack.SetNum(Expression.MaxStack);
		FNodeLangEvalContext Context; Context.Slots = MakeArrayView(&Slot, 1); Context.Stack = Stack; Context.EnvironmentHash = Info.Hash;
		FNodeLangExprValue Value; int32 ErrorOffset = INDEX_NONE;
		ASSERT_THAT(IsTrue(NodeLangEvaluate(Expression, Environment, Context, Value, ErrorOffset) == ENodeLangEvalStatus::Ok));
		ASSERT_THAT(IsTrue(Value.B));
	}

	TEST_METHOD(GraphPreviousLines)
	{
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("A: One. #line:a\n-> Pick. #line:o\n    B: Two. #line:b\nA: Three. #line:c\n"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		const TArray<TArray<int32>> Previous = DirLab::ComputePreviousLines(Compiled.Script);
		ASSERT_THAT(AreEqual(1, Previous[Compiled.Script.FindLine(TEXT("c"))].Num()));
	}

	TEST_METHOD(PathEnumeration)
	{
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("A: One. #line:a\n-> Left. #line:l\n    B: L. #line:b\n-> Right. #line:r\n    B: R. #line:c\n"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		ASSERT_THAT(AreEqual(2, DirLab::EnumeratePaths(Compiled.Script, TEXT("start")).Paths.Num()));
	}

	TEST_METHOD(ExpressionCached)
	{
		FDirLabDirectorConfig Config;
		FDirLabFactDef& X = Config.Facts.AddDefaulted_GetRef(); X.Name = TEXT("x"); X.Type = EDirLabFactType::Number;
		FNodeLangEnvironment Environment; FDirLabEnvironmentInfo Info; TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(Config, Environment, Info, Diagnostics)));
		FNodeLangExpr Expression; TArray<FNodeLangExprDiagnostic> ExprDiagnostics;
		ASSERT_THAT(IsTrue(NodeLangCompileExpr(TEXT("$x > 1"), Environment, Expression, ExprDiagnostics)));
		FNodeLangExprValue Slot; Slot.Type = ENodeLangExprType::Number; Slot.N = 2;
		TArray<FNodeLangExprValue> Stack; Stack.SetNum(Expression.MaxStack);
		FNodeLangEvalContext Context; Context.Slots = MakeArrayView(&Slot, 1); Context.Stack = Stack; Context.EnvironmentHash = Info.Hash;
		for (int32 Index = 0; Index < 1000; ++Index)
		{
			FNodeLangExprValue Value; int32 ErrorOffset = INDEX_NONE;
			ASSERT_THAT(IsTrue(NodeLangEvaluate(Expression, Environment, Context, Value, ErrorOffset) == ENodeLangEvalStatus::Ok));
		}
	}
};
#endif
