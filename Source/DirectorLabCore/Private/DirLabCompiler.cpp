// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabCore.h"
#include "Algo/Count.h"
#include "NodeLangExprCompiler.h"

namespace FDirLabCompiler
{
	struct FCompiler
	{
		FDirLabScript& Out;
		TArray<FDirLabDiagnostic>& Diags;
		const FNodeLangEnvironment& Environment;
		const FDirLabDirectorConfig& Config;
		TMap<FName, int32> SeenIds;
		/** Steps whose Index must be patched to a node's first step: (step, node name, source line, path). */
		struct FPendingJump { int32 Step; FName Target; int32 Line; FString Path; };
		TArray<FPendingJump> PendingJumps;

		void Error(int32 Line, const FString& Path, const FString& Message, bool bError = true)
		{
			FDirLabDiagnostic& D = Diags.AddDefaulted_GetRef();
			D.bError = bError;
			D.Line = Line;
			D.Path = Path;
			D.Message = Message;
		}

		void CompileExpr(const FString& Expr, int32 Line, const FString& Path, const TCHAR* What,
			FNodeLangExpr& OutExpression, ENodeLangExprType RequiredType = ENodeLangExprType::Bool)
		{
			TArray<FNodeLangExprDiagnostic> ExprDiagnostics;
			if (!NodeLangCompileExpr(Expr, Environment, OutExpression, ExprDiagnostics))
			{
				for (const FNodeLangExprDiagnostic& Diagnostic : ExprDiagnostics)
				{
					Error(Line, Path, FString::Printf(TEXT("%s '%s': NLX%04d at column %d: %s"), What, *Expr,
						Diagnostic.Code, Diagnostic.Offset + 1, *Diagnostic.Message));
				}
				return;
			}
			if (OutExpression.ResultType != RequiredType || OutExpression.bResultOptional)
			{
				Error(Line, Path, FString::Printf(TEXT("%s '%s' must produce a non-optional %s"), What, *Expr,
					RequiredType == ENodeLangExprType::Bool ? TEXT("bool") : TEXT("declared fact type")));
				OutExpression = FNodeLangExpr();
			}
		}

		void ValidateCommand(const FDirLabAstStmt& Statement)
		{
			if (Statement.Name != TEXT("sequence")) return;
			TSet<FString> Seen;
			for (const TPair<FString, FString>& Arg : Statement.Args)
			{
				if (Seen.Contains(Arg.Key)) Error(Statement.SourceLine, Statement.Path, TEXT("duplicate sequence argument '") + Arg.Key + TEXT("'"));
				Seen.Add(Arg.Key);
				if (Arg.Key != TEXT("0") && Arg.Key != TEXT("marker") && Arg.Key != TEXT("to") && Arg.Key != TEXT("wait"))
				{
					Error(Statement.SourceLine, Statement.Path, TEXT("unknown sequence argument '") + Arg.Key + TEXT("'"));
				}
			}
			const auto Has = [&Statement](const TCHAR* Key) { return Statement.Args.ContainsByPredicate([Key](const TPair<FString, FString>& Arg) { return Arg.Key == Key && !Arg.Value.IsEmpty(); }); };
			if (!Has(TEXT("0")) || !Has(TEXT("marker")) || !Has(TEXT("to")))
			{
				Error(Statement.SourceLine, Statement.Path, TEXT("sequence requires an asset path, marker and to"));
			}
			for (const TPair<FString, FString>& Arg : Statement.Args)
			{
				if (Arg.Key == TEXT("wait") && Arg.Value != TEXT("true") && Arg.Value != TEXT("false")) Error(Statement.SourceLine, Statement.Path, TEXT("sequence wait must be true or false"));
			}
		}

		int32 AddStep(EDirLabStepType Type, int32 Line)
		{
			FDirLabStep& S = Out.Steps.AddDefaulted_GetRef();
			S.Type = Type;
			S.SourceLine = Line;
			return Out.Steps.Num() - 1;
		}

		/** With a declared vocabulary (meta(...) in the .director.ng) every tag key must be declared and, when the
		 *  declaration lists values, use one of them. weight, to and short are built in. */
		void CheckTag(const FString& Key, const FString& Value, int32 Line, const FString& Path)
		{
			if (Config.Metas.IsEmpty() || Key == TEXT("weight") || Key == TEXT("to") || Key == TEXT("short")) return;
			const FDirLabMetaDef* Meta = Config.FindMeta(FName(*Key));
			if (!Meta)
			{
				Error(Line, Path, FString::Printf(TEXT("unknown tag '%s' (declare meta(name: %s) in the .director.ng)"), *Key, *Key));
			}
			else if (!Meta->Values.IsEmpty() && !Meta->Values.Contains(Value))
			{
				Error(Line, Path, FString::Printf(TEXT("tag %s=%s: allowed values are %s"), *Key, *Value, *FString::Join(Meta->Values, TEXT(", "))));
			}
		}

		int32 AddLine(const FString& Id, const FString& Speaker, const FString& Text, const FString& Comment, const FDirLabPairs& Tags, bool bOption, int32 Line, const FString& Path)
		{
			FDirLabLine& L = Out.Lines.AddDefaulted_GetRef();
			L.Id = FName(*Id);
			L.Speaker = Speaker.IsEmpty() ? NAME_None : FName(*Speaker);
			L.Text = Text;
			L.Comment = Comment;
			L.bIsOption = bOption;
			L.SourceLine = Line;
			for (const TPair<FString, FString>& T : Tags)
			{
				L.Tags.Add(FName(*T.Key), T.Value);
				CheckTag(T.Key, T.Value, Line, Path);
			}
			if (Id.IsEmpty())
			{
				Error(Line, Path, FString::Printf(TEXT("line '%s' has no id (the importer assigns one)"), *Text.Left(32)), false);
			}
			else if (const int32* Prev = SeenIds.Find(L.Id))
			{
				Error(Line, Path, FString::Printf(TEXT("duplicate line id '%s' (first used at line %d)"), *Id, *Prev));
			}
			else
			{
				SeenIds.Add(L.Id, Line);
			}
			if (!L.Speaker.IsNone()) Out.Speakers.AddUnique(L.Speaker);
			return Out.Lines.Num() - 1;
		}

		void Body(const TArray<FDirLabAstStmt>& Body)
		{
			for (const FDirLabAstStmt& S : Body) Stmt(S);
		}

		/** Reads `[weight=N]` from a variant line: finite and above zero, default 1. */
		double VariantWeight(const FDirLabAstStmt& S)
		{
			const TPair<FString, FString>* Tag = S.Tags.FindByPredicate([](const TPair<FString, FString>& T) { return T.Key == TEXT("weight"); });
			if (!Tag) return 1.0;
			double Weight = 0.0;
			if (!LexTryParseString(Weight, *Tag->Value) || !FMath::IsFinite(Weight) || Weight <= 0.0)
			{
				Error(S.SourceLine, S.Path, FString::Printf(TEXT("variant weight '%s' must be a finite number above 0"), *Tag->Value));
				return 1.0;
			}
			return Weight;
		}

		/** DL1: one VariantSelect step, then one Line step per variant, all joining at the node's end. */
		void CompileVariants(const TArray<FDirLabAstStmt>& Statements, int32 NodeLine)
		{
			const int32 SelectStep = AddStep(EDirLabStepType::VariantSelect, NodeLine);
			const int32 First = Out.Variants.Num();
			Out.Variants.AddDefaulted(Statements.Num());
			Out.Steps[SelectStep].Index = First;
			Out.Steps[SelectStep].Count = Statements.Num();
			TArray<int32> ExitJumps;
			for (int32 Index = 0; Index < Statements.Num(); ++Index)
			{
				const FDirLabAstStmt& S = Statements[Index];
				const double Weight = VariantWeight(S);
				const int32 LineIndex = AddLine(S.Id, S.Speaker, S.Text, S.Comment, S.Tags, false, S.SourceLine, S.Path);
				Out.Variants[First + Index].LineIndex = LineIndex;
				Out.Variants[First + Index].TargetStep = Out.Steps.Num();
				Out.Variants[First + Index].Weight = Weight;
				AddStep(EDirLabStepType::Line, S.SourceLine);
				Out.Steps.Last().Index = LineIndex;
				ExitJumps.Add(AddStep(EDirLabStepType::Jump, S.SourceLine));
			}
			for (int32 Jump : ExitJumps) Out.Steps[Jump].Index = Out.Steps.Num();
			Out.Steps[SelectStep].Exit = Out.Steps.Num();
		}

		/** A node with `select:` and two or more top-level speaker lines is a variant block; anything else is linear. */
		void NodeBody(const TArray<FDirLabAstStmt>& Statements, bool bSelect, int32 NodeLine)
		{
			const int32 LineCount = Algo::CountIf(Statements, [](const FDirLabAstStmt& S) { return S.Kind == EDirLabAstKind::Line; });
			if (!bSelect || LineCount < 2) { Body(Statements); return; }
			bool bClean = true;
			for (const FDirLabAstStmt& S : Statements)
			{
				if (S.Kind == EDirLabAstKind::Line) continue;
				bClean = false;
				Error(S.SourceLine, S.Path, TEXT("a variant block may only contain speaker lines (no commands, choices or flow)"));
			}
			if (bClean) CompileVariants(Statements, NodeLine);
		}

		void CompileLine(const FDirLabAstStmt& S)
		{
			if (S.Tags.ContainsByPredicate([](const TPair<FString, FString>& T) { return T.Key == TEXT("weight"); }))
			{
				Error(S.SourceLine, S.Path, TEXT("[weight=N] is valid only on variant lines (a node with select: and two or more lines)"));
			}
			const int32 Step = AddStep(EDirLabStepType::Line, S.SourceLine);
			Out.Steps[Step].Index = AddLine(S.Id, S.Speaker, S.Text, S.Comment, S.Tags, false, S.SourceLine, S.Path);
		}

		void CompileChoice(const FDirLabAstStmt& S)
		{
			if (S.Options.IsEmpty()) { Error(S.SourceLine, S.Path, TEXT("choice without options")); return; }
			const int32 ChoiceStep = AddStep(EDirLabStepType::Choice, S.SourceLine);
			const int32 FirstOption = Out.Options.Num();
			Out.Options.AddDefaulted(S.Options.Num());
			Out.Steps[ChoiceStep].Index = FirstOption;
			Out.Steps[ChoiceStep].Count = S.Options.Num();
			TArray<int32> ExitJumps;
			for (int32 Index = 0; Index < S.Options.Num(); ++Index)
			{
				const FDirLabAstOption& Option = S.Options[Index];
				FDirLabOption& Compiled = Out.Options[FirstOption + Index];
				if (!Option.Condition.IsEmpty()) CompileExpr(Option.Condition, Option.SourceLine, Option.Path, TEXT("option condition"), Compiled.Condition);
				Compiled.LineIndex = AddLine(Option.Id, FString(), Option.Text, Option.Comment, Option.Tags, true, Option.SourceLine, Option.Path);
				Compiled.TargetStep = Out.Steps.Num();
				Body(Option.Body);
				ExitJumps.Add(AddStep(EDirLabStepType::Jump, Option.SourceLine));
			}
			for (int32 Jump : ExitJumps) Out.Steps[Jump].Index = Out.Steps.Num();
			Out.Steps[ChoiceStep].Exit = Out.Steps.Num();
		}

		void CompileIf(const FDirLabAstStmt& S)
		{
			TArray<int32> ExitJumps;
			for (int32 Index = 0; Index < S.Branches.Num(); ++Index)
			{
				const FDirLabAstBranch& Branch = S.Branches[Index];
				int32 Test = INDEX_NONE;
				if (!Branch.Condition.IsEmpty())
				{
					Test = AddStep(EDirLabStepType::JumpIfFalse, Branch.SourceLine);
					CompileExpr(Branch.Condition, Branch.SourceLine, S.Path, TEXT("condition"), Out.Steps[Test].Expression);
				}
				Body(Branch.Body);
				if (Index + 1 < S.Branches.Num()) ExitJumps.Add(AddStep(EDirLabStepType::Jump, Branch.SourceLine));
				if (Test != INDEX_NONE) Out.Steps[Test].Index = Out.Steps.Num();
			}
			for (int32 Jump : ExitJumps) Out.Steps[Jump].Index = Out.Steps.Num();
		}

		void CompileSet(const FDirLabAstStmt& S)
		{
			const int32 Step = AddStep(EDirLabStepType::Set, S.SourceLine);
			Out.Steps[Step].Name = FName(*S.Var);
			const FDirLabFactDef* Fact = Config.FindFact(Out.Steps[Step].Name);
			if (!Fact)
			{
				Error(S.SourceLine, S.Path, TEXT("set target '$") + S.Var + TEXT("' is not a declared fact"));
				return;
			}
			CompileExpr(S.Expr, S.SourceLine, S.Path, TEXT("value"), Out.Steps[Step].Expression, Fact->ToNodeLangType().Type);
		}

		void CompileJump(const FDirLabAstStmt& S)
		{
			const int32 Step = AddStep(EDirLabStepType::Jump, S.SourceLine);
			Out.Steps[Step].Name = FName(*S.Target);
			PendingJumps.Add({Step, FName(*S.Target), S.SourceLine, S.Path});
		}

		void CompileCall(const FDirLabAstStmt& S)
		{
			ValidateCommand(S);
			const EDirLabStepType Type = S.Kind == EDirLabAstKind::Event ? EDirLabStepType::Event : EDirLabStepType::Command;
			FDirLabStep& Step = Out.Steps[AddStep(Type, S.SourceLine)];
			Step.Name = FName(*S.Name);
			for (const TPair<FString, FString>& Arg : S.Args) Step.Args.Add(FName(*Arg.Key), Arg.Value);
		}

		void Stmt(const FDirLabAstStmt& S)
		{
			switch (S.Kind)
			{
			case EDirLabAstKind::Line: CompileLine(S); break;
			case EDirLabAstKind::Choice: CompileChoice(S); break;
			case EDirLabAstKind::If: CompileIf(S); break;
			case EDirLabAstKind::Set: CompileSet(S); break;
			case EDirLabAstKind::Jump: CompileJump(S); break;
			case EDirLabAstKind::End: AddStep(EDirLabStepType::End, S.SourceLine); break;
			case EDirLabAstKind::Event:
			case EDirLabAstKind::Command: CompileCall(S); break;
			}
		}
	};
}

using namespace FDirLabCompiler;

bool DirLab::Compile(const FDirLabAstDocument& Doc, const FNodeLangEnvironment& Environment,
	const FDirLabDirectorConfig& Config, FDirLabScript& Out, TArray<FDirLabDiagnostic>& OutDiagnostics)
{
	Out = FDirLabScript();
	Out.Name = FName(*Doc.Name);
	const int32 ErrorsBefore = OutDiagnostics.FilterByPredicate([](const FDirLabDiagnostic& D) { return D.bError; }).Num();
	FCompiler C{ Out, OutDiagnostics, Environment, Config };
	for (const FDirLabAstNode& Node : Doc.Nodes)
	{
		if (Out.FindNode(FName(*Node.Title)) != INDEX_NONE && !Node.Title.IsEmpty())
		{
			C.Error(Node.SourceLine, FString(), FString::Printf(TEXT("duplicate node '%s'"), *Node.Title));
		}
		FDirLabNodeEntry& Entry = Out.Nodes.AddDefaulted_GetRef();
		Entry.Title = FName(*Node.Title);
		Entry.FirstStep = Out.Steps.Num();
		Entry.SourceLine = Node.SourceLine;
		for (const TPair<FString, FString>& H : Node.Headers)
		{
			Entry.Headers.Add(FName(*H.Key), H.Value);
			if (H.Key == TEXT("when") || H.Key == TEXT("valid"))
			{
				C.CompileExpr(H.Value, Node.SourceLine, FString(), *FString::Printf(TEXT("header '%s'"), *H.Key), Entry.When);
			}
		}
		const bool bSelect = Node.Headers.ContainsByPredicate([](const TPair<FString, FString>& H) { return H.Key == TEXT("select"); });
		C.NodeBody(Node.Body, bSelect, Node.SourceLine);
		C.AddStep(EDirLabStepType::End, Node.SourceLine);
	}
	for (const FCompiler::FPendingJump& J : C.PendingJumps)
	{
		const int32 Target = Out.FindNode(J.Target);
		if (Target == INDEX_NONE)
		{
			C.Error(J.Line, J.Path, FString::Printf(TEXT("<<jump %s>>: no such node"), *J.Target.ToString()));
		}
		Out.Steps[J.Step].Index = Target;
	}
	const int32 ErrorsAfter = OutDiagnostics.FilterByPredicate([](const FDirLabDiagnostic& D) { return D.bError; }).Num();
	return ErrorsAfter == ErrorsBefore;
}

// ---------------------------------------------------------------------------------------------- previous lines

namespace FDirLabCompiler
{
	void FillPreviousResult(const FDirLabScript& Script, const TArray<TSet<int32>>& In, TArray<TArray<int32>>& Result)
	{
		for (int32 Index = 0; Index < Script.Steps.Num(); ++Index)
		{
			const FDirLabStep& Step = Script.Steps[Index];
			if (Step.Type == EDirLabStepType::Line) Result[Step.Index] = In[Index].Array();
			if (Step.Type != EDirLabStepType::Choice) continue;
			for (int32 Option = 0; Option < Step.Count; ++Option)
			{
				Result[Script.Options[Step.Index + Option].LineIndex] = In[Index].Array();
			}
		}
		for (TArray<int32>& Lines : Result) Lines.Sort();
	}
}

TArray<TArray<int32>> DirLab::ComputePreviousLines(const FDirLabScript& Script)
{
	// In[step] = speaker lines that may have been shown last when the step is reached. Iterate to a fixpoint.
	const int32 N = Script.Steps.Num();
	TArray<TSet<int32>> In;
	In.SetNum(N);
	TArray<TArray<int32>> Result;
	Result.SetNum(Script.Lines.Num());
	bool bChanged = true;
	for (int32 Guard = 0; bChanged && Guard < 64; ++Guard)
	{
		bChanged = false;
		for (int32 i = 0; i < N; ++i)
		{
			const FDirLabStep& S = Script.Steps[i];
			TSet<int32> OutSet = In[i];
			if (S.Type == EDirLabStepType::Line && !Script.Lines[S.Index].bIsOption) OutSet = { S.Index };
			auto Flow = [&](int32 To)
			{
				if (!Script.Steps.IsValidIndex(To)) return;
				const int32 Before = In[To].Num();
				In[To].Append(OutSet);
				bChanged |= In[To].Num() != Before;
			};
			switch (S.Type)
			{
			case EDirLabStepType::Jump: Flow(S.Index); break;
			case EDirLabStepType::JumpIfFalse: Flow(i + 1); Flow(S.Index); break;
			case EDirLabStepType::Choice:
			{
				bool bAllConditional = true;
				for (int32 o = 0; o < S.Count; ++o)
				{
					Flow(Script.Options[S.Index + o].TargetStep);
					bAllConditional &= Script.Options[S.Index + o].Condition.IsValid();
				}
				// The runtime skips a choice only when no option is available: possible only if all are conditional.
				if (bAllConditional) Flow(S.Exit);
				break;
			}
			case EDirLabStepType::VariantSelect:
				for (int32 v = 0; v < S.Count; ++v) Flow(Script.Variants[S.Index + v].TargetStep);
				break;
			case EDirLabStepType::End: break;
			default: Flow(i + 1); break;
			}
		}
	}
	FillPreviousResult(Script, In, Result);
	return Result;
}

// ---------------------------------------------------------------------------------------------- path enumeration

namespace FDirLabCompiler
{
	struct FPathState
	{
		int32 Step;
		FDirLabPath Path;
		TMap<int32, int32> Visits;
	};

	FString PathArgsText(const FDirLabStep& Step)
	{
		TArray<FString> Parts;
		for (const TPair<FName, FString>& Arg : Step.Args)
		{
			Parts.Add(Arg.Key.ToString().IsNumeric() ? Arg.Value : Arg.Key.ToString() + TEXT("=") + Arg.Value);
		}
		return FString::Join(Parts, TEXT(" "));
	}

	void FinishPath(FPathState& State, FDirLabPathReport& Report, TSet<FName>& Reached, int32 MaxPaths)
	{
		for (const FName& Id : State.Path.LineIds) Reached.Add(Id);
		if (Report.Paths.Num() < MaxPaths) Report.Paths.Add(MoveTemp(State.Path));
		else Report.bHitPathLimit = true;
	}

	void PushChoicePaths(const FDirLabScript& Script, const FDirLabStep& Step, const FPathState& State, TArray<FPathState>& Stack)
	{
		for (int32 Index = Step.Count - 1; Index >= 0; --Index)
		{
			const FDirLabOption& Option = Script.Options[Step.Index + Index];
			FPathState Branch = State;
			Branch.Step = Option.TargetStep;
			Branch.Path.LineIds.Add(Script.Lines[Option.LineIndex].Id);
			const FString Condition = Option.Condition.IsValid()
				? FString::Printf(TEXT(" [if %s]"), *Option.Condition.Source) : FString();
			Branch.Path.Decisions.Add(FString::Printf(TEXT("option %d '%s'%s"), Index + 1,
				*Script.Lines[Option.LineIndex].Text.Left(40), *Condition));
			Stack.Add(MoveTemp(Branch));
		}
	}

	bool AdvancePath(const FDirLabScript& Script, FPathState& State, TArray<FPathState>& Stack,
		FDirLabPathReport& Report, TSet<FName>& Reached, int32 MaxPaths)
	{
		const FDirLabStep& Step = Script.Steps[State.Step];
		switch (Step.Type)
		{
		case EDirLabStepType::Line:
			State.Path.LineIds.Add(Script.Lines[Step.Index].Id); ++State.Step; return true;
		case EDirLabStepType::Choice:
			PushChoicePaths(Script, Step, State, Stack); return false;
		case EDirLabStepType::JumpIfFalse:
		{
			FPathState Else = State;
			Else.Step = Step.Index;
			Else.Path.Decisions.Add(FString::Printf(TEXT("%s is false"), *Step.Expression.Source));
			Stack.Add(MoveTemp(Else));
			State.Path.Decisions.Add(FString::Printf(TEXT("%s is true"), *Step.Expression.Source));
			++State.Step;
			return true;
		}
		case EDirLabStepType::VariantSelect:
			for (int32 Index = Step.Count - 1; Index >= 0; --Index)
			{
				FPathState Branch = State;
				Branch.Step = Script.Variants[Step.Index + Index].TargetStep;
				Branch.Path.Decisions.Add(FString::Printf(TEXT("variant %d"), Index + 1));
				Stack.Add(MoveTemp(Branch));
			}
			return false;
		case EDirLabStepType::Jump: State.Step = Step.Index; return true;
		case EDirLabStepType::Set: ++State.Step; return true;
		case EDirLabStepType::Event:
			State.Path.Decisions.Add(FString::Printf(TEXT("event %s %s"), *Step.Name.ToString(), *PathArgsText(Step)).TrimEnd());
			++State.Step; return true;
		case EDirLabStepType::Command:
			State.Path.Decisions.Add(FString::Printf(TEXT("%s %s"), *Step.Name.ToString(), *PathArgsText(Step)).TrimEnd());
			++State.Step; return true;
		case EDirLabStepType::End: FinishPath(State, Report, Reached, MaxPaths); return false;
		}
		return false;
	}

	void WalkPath(const FDirLabScript& Script, FPathState& State, TArray<FPathState>& Stack,
		FDirLabPathReport& Report, TSet<FName>& Reached, int32 MaxPaths, int32 MaxSteps)
	{
		for (int32 Guard = 0;; ++Guard)
		{
			if (!Script.Steps.IsValidIndex(State.Step) || Guard > MaxSteps)
			{
				State.Path.bTruncated = Guard > MaxSteps;
				FinishPath(State, Report, Reached, MaxPaths);
				return;
			}
			int32& Visits = State.Visits.FindOrAdd(State.Step);
			if (++Visits > 2)
			{
				State.Path.bLooped = true;
				State.Path.Decisions.Add(TEXT("loop"));
				FinishPath(State, Report, Reached, MaxPaths);
				return;
			}
			if (!AdvancePath(Script, State, Stack, Report, Reached, MaxPaths)) return;
		}
	}
}

FDirLabPathReport DirLab::EnumeratePaths(const FDirLabScript& Script, FName StartNode, int32 MaxPaths, int32 MaxSteps)
{
	FDirLabPathReport Report;
	const int32 Start = Script.FindNode(StartNode);
	if (Start == INDEX_NONE) return Report;
	TArray<FPathState> Stack;
	Stack.Add({ Start, FDirLabPath(), {} });
	TSet<FName> Reached;
	while (Stack.Num() > 0)
	{
		if (Report.Paths.Num() >= MaxPaths)
		{
			Report.bHitPathLimit = true;
			break;
		}
		FPathState State = Stack.Pop(EAllowShrinking::No);
		WalkPath(Script, State, Stack, Report, Reached, MaxPaths, MaxSteps);
	}
	for (const FDirLabLine& L : Script.Lines)
	{
		if (!Reached.Contains(L.Id)) Report.UnreachedLines.Add(L.Id);
	}
	return Report;
}
