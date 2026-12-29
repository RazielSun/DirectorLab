// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabFrontEnd.h"

#include "DirLabCore.h"
#include "DirLabEnvironment.h"
#include "DirLabRuleHeaders.h"
#include "Misc/Paths.h"
#include "NodeLang.h"
#include "NodeLangVersion.h"

// The one header check of NodeLang (dialect without case, grammar not older than 0.4, dialect version 1).
NODELANG_REQUIRE_API(2, 3);

namespace FDirLabFrontEnd
{
	void AddError(TArray<FNodeLangDiagnostic>& Diagnostics, const FString& File, int32 Line, const FString& Message)
	{
		FNodeLangDiagnostic& Diagnostic = Diagnostics.AddDefaulted_GetRef();
		Diagnostic.File = File;
		Diagnostic.Line = FMath::Max(1, Line);
		Diagnostic.ByteColumn = 1;
		Diagnostic.Message = Message;
	}

	bool IsIdentifier(const FString& Text)
	{
		if (Text.IsEmpty() || !(FChar::IsAlpha(Text[0]) || Text[0] == TEXT('_'))) return false;
		for (TCHAR Character : Text) if (!(FChar::IsAlnum(Character) || Character == TEXT('_'))) return false;
		return true;
	}

	bool RequireKind(const FNodeLangArg& Arg, ENodeLangValueKind Kind, const FString& File, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		if (Arg.Value.Kind == Kind) return true;
		AddError(Diagnostics, File, Arg.Line, TEXT("argument '") + Arg.Name + TEXT("' has the wrong type"));
		return false;
	}

	bool ParseName(const FNodeLangArg& Arg, FName& Out, const FString& File, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		if (!RequireKind(Arg, ENodeLangValueKind::Ident, File, Diagnostics)) return false;
		if (!IsIdentifier(Arg.Value.Text) && !Arg.Value.Text.Contains(TEXT(".")))
		{
			AddError(Diagnostics, File, Arg.Line, TEXT("argument '") + Arg.Name + TEXT("' must be a name"));
			return false;
		}
		Out = FName(*Arg.Value.Text);
		return true;
	}

	bool ParseNonNegative(const FNodeLangArg& Arg, double& Out, const FString& File, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		if (!RequireKind(Arg, ENodeLangValueKind::Number, File, Diagnostics)) return false;
		if (!FMath::IsFinite(Arg.Value.Number) || Arg.Value.Number < 0.0)
		{
			AddError(Diagnostics, File, Arg.Line, TEXT("argument '") + Arg.Name + TEXT("' must be finite and >= 0"));
			return false;
		}
		Out = Arg.Value.Number;
		return true;
	}

	/** Grammar 0.5 (DL4): `roles: [Speaker, Downed]`; the 0.4 quoted form `"Speaker, Downed"` is still read. */
	void ParseRoles(const FNodeLangArg& Arg, FDirLabRuleHeaders& Headers, const FString& File, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		TArray<FString> Names;
		if (Arg.Value.Kind == ENodeLangValueKind::List)
		{
			for (const FNodeLangValue& Item : Arg.Value.Items) Names.Add(Item.Kind == ENodeLangValueKind::Ident ? Item.Text : FString());
		}
		else if (Arg.Value.Kind == ENodeLangValueKind::String)
		{
			Arg.Value.Text.ParseIntoArray(Names, TEXT(","), false);
		}
		else
		{
			AddError(Diagnostics, File, Arg.Line, TEXT("roles takes a list such as [Speaker, Downed]"));
			return;
		}
		if (Names.IsEmpty()) AddError(Diagnostics, File, Arg.Line, TEXT("roles must contain at least one identifier"));
		for (FString Name : Names)
		{
			Name.TrimStartAndEndInline();
			if (!IsIdentifier(Name)) { AddError(Diagnostics, File, Arg.Line, TEXT("invalid role '") + Name + TEXT("'")); continue; }
			const FName Role(*Name);
			if (Headers.Roles.Contains(Role)) AddError(Diagnostics, File, Arg.Line, TEXT("duplicate role '") + Name + TEXT("'"));
			else Headers.Roles.Add(Role);
		}
	}

	/** An NLX expression: unquoted since grammar 0.5 (an Expr, or one Ident / Number / Bool token), quoted before. */
	bool IsExpressionValue(const FNodeLangValue& Value)
	{
		return Value.Kind == ENodeLangValueKind::Expr || Value.Kind == ENodeLangValueKind::String || Value.Kind == ENodeLangValueKind::Ident
			|| Value.Kind == ENodeLangValueKind::Number || Value.Kind == ENodeLangValueKind::Bool;
	}

	void ParseWhen(const FNodeLangArg& Arg, FDirLabRuleHeaders& Headers, const FString& File, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		if (!IsExpressionValue(Arg.Value))
		{
			AddError(Diagnostics, File, Arg.Line, TEXT("argument 'when' must be an expression"));
			return;
		}
		Headers.When.Source = Arg.Value.Text;
	}

	void ParseCriteria(const FNodeLangArg& Arg, FDirLabRuleHeaders& Headers, const FString& File, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		// Grammar 0.5: `criteria: [Hp < 30, Alone]`, one NLX expression per item.
		if (Arg.Value.Kind == ENodeLangValueKind::List)
		{
			for (const FNodeLangValue& Item : Arg.Value.Items)
			{
				if (!IsExpressionValue(Item)) { AddError(Diagnostics, File, Arg.Line, TEXT("each criterion must be an expression")); continue; }
				Headers.Criteria.AddDefaulted_GetRef().Source = Item.Text;
			}
			return;
		}
		if (!RequireKind(Arg, ENodeLangValueKind::String, File, Diagnostics)) return;
		FString Text = Arg.Value.Text.TrimStartAndEnd();
		if (!Text.StartsWith(TEXT("[")) || !Text.EndsWith(TEXT("]")))
		{
			AddError(Diagnostics, File, Arg.Line, TEXT("criteria must be a quoted NLX list"));
			return;
		}
		Text = Text.Mid(1, Text.Len() - 2);
		int32 Start = 0;
		int32 Depth = 0;
		bool bString = false;
		for (int32 Index = 0; Index <= Text.Len(); ++Index)
		{
			const TCHAR Character = Index < Text.Len() ? Text[Index] : TEXT(',');
			if (Character == TEXT('\'') && (Index == 0 || Text[Index - 1] != TEXT('\\'))) bString = !bString;
			if (!bString && Character == TEXT('(')) ++Depth;
			if (!bString && Character == TEXT(')')) --Depth;
			if (bString || Depth != 0 || Character != TEXT(',')) continue;
			const FString Item = Text.Mid(Start, Index - Start).TrimStartAndEnd();
			if (!Item.IsEmpty()) Headers.Criteria.AddDefaulted_GetRef().Source = Item;
			Start = Index + 1;
		}
	}

	void ParseInteger(const FNodeLangArg& Arg, int32& Out, int32 Minimum, const FString& File, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		if (!RequireKind(Arg, ENodeLangValueKind::Number, File, Diagnostics)) return;
		if (!FMath::IsFinite(Arg.Value.Number) || Arg.Value.Number != FMath::TruncToDouble(Arg.Value.Number) || Arg.Value.Number < Minimum || Arg.Value.Number > MAX_int32)
		{
			AddError(Diagnostics, File, Arg.Line, TEXT("argument '") + Arg.Name + TEXT("' must be an integer >= ") + FString::FromInt(Minimum));
			return;
		}
		Out = static_cast<int32>(Arg.Value.Number);
	}

	bool ParseNameHeader(const FNodeLangArg& Arg, FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		FName* Value = nullptr;
		if (Arg.Name == TEXT("trigger")) Value = &H.Trigger;
		else if (Arg.Name == TEXT("channel")) Value = &H.Channel;
		else if (Arg.Name == TEXT("category")) Value = &H.Category;
		else if (Arg.Name == TEXT("pool")) Value = &H.Pool;
		else if (Arg.Name == TEXT("profile")) Value = &H.Profile;
		else if (Arg.Name == TEXT("topic")) Value = &H.Topic;
		else if (Arg.Name == TEXT("follow_up")) Value = &H.FollowUp;
		if (!Value) return false;
		ParseName(Arg, *Value, File, D);
		return true;
	}

	bool ParseTimingHeader(const FNodeLangArg& Arg, FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		double* Value = nullptr;
		if (Arg.Name == TEXT("hear")) Value = &H.Hear;
		else if (Arg.Name == TEXT("expire")) Value = &H.Expire;
		else if (Arg.Name == TEXT("delay")) Value = &H.Delay;
		else if (Arg.Name == TEXT("speaker_cooldown")) Value = &H.SpeakerCooldown;
		else if (Arg.Name == TEXT("topic_cooldown")) Value = &H.TopicCooldown;
		else if (Arg.Name == TEXT("cooldown_reset")) Value = &H.CooldownReset;
		if (!Value) return false;
		ParseNonNegative(Arg, *Value, File, D);
		return true;
	}

	void ParseChanceOrWeight(const FNodeLangArg& Arg, FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		if (!RequireKind(Arg, ENodeLangValueKind::Number, File, D)) return;
		const bool bChance = Arg.Name == TEXT("chance");
		const bool bValid = FMath::IsFinite(Arg.Value.Number)
			&& (bChance ? Arg.Value.Number >= 0.0 && Arg.Value.Number <= 1.0 : Arg.Value.Number > 0.0);
		if (!bValid) AddError(D, File, Arg.Line, bChance ? TEXT("chance must be finite and in [0,1]") : TEXT("weight must be finite and > 0"));
		else (bChance ? H.Chance : H.Weight) = Arg.Value.Number;
	}

	/** `cooldown: 4`, or steps for starts in a row: `cooldown: [4, 8, 20]`. */
	void ParseCooldown(const FNodeLangArg& Arg, FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		if (Arg.Value.Kind != ENodeLangValueKind::List) { ParseNonNegative(Arg, H.Cooldown, File, D); return; }
		if (Arg.Value.Items.IsEmpty()) AddError(D, File, Arg.Line, TEXT("cooldown needs at least one step"));
		for (const FNodeLangValue& Item : Arg.Value.Items)
		{
			if (Item.Kind != ENodeLangValueKind::Number || !FMath::IsFinite(Item.Number) || Item.Number < 0.0)
			{
				AddError(D, File, Arg.Line, TEXT("each cooldown step must be a finite number >= 0"));
				return;
			}
			H.CooldownSteps.Add(Item.Number);
		}
		if (!H.CooldownSteps.IsEmpty()) H.Cooldown = H.CooldownSteps[0];
	}

	/** The reset counts from a start, and the next start waits out the step: a step not shorter than the reset ends the row. */
	void WarnUnreachableCooldownSteps(const FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		if (H.CooldownReset <= 0.0) return;
		const int32 Last = H.CooldownSteps.IndexOfByPredicate([&H](double Step) { return Step >= H.CooldownReset; });
		if (Last == INDEX_NONE || Last == H.CooldownSteps.Num() - 1) return;
		AddError(D, File, H.ArgLines.FindRef(TEXT("cooldown_reset")), FString::Printf(
			TEXT("cooldown steps after step %d never run: cooldown_reset is not longer than that step"), Last + 1));
		D.Last().Severity = ENodeLangSeverity::Warning;
	}

	void ParseSpeakerLost(const FNodeLangArg& Arg, FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		if (!RequireKind(Arg, ENodeLangValueKind::Ident, File, D)) return;
		if (Arg.Value.Text == TEXT("continue")) H.SpeakerLost = EDirLabSpeakerLost::Continue;
		else if (Arg.Value.Text == TEXT("end")) H.SpeakerLost = EDirLabSpeakerLost::End;
		else AddError(D, File, Arg.Line, TEXT("speaker_lost must be continue or end"));
	}

	void ParseInterrupt(const FNodeLangArg& Arg, FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		if (!RequireKind(Arg, ENodeLangValueKind::Ident, File, D)) return;
		if (Arg.Value.Text == TEXT("resume")) H.Interrupt = EDirLabInterruptPolicy::Resume;
		else if (Arg.Value.Text == TEXT("restart")) H.Interrupt = EDirLabInterruptPolicy::Restart;
		else if (Arg.Value.Text == TEXT("drop")) H.Interrupt = EDirLabInterruptPolicy::Drop;
		else AddError(D, File, Arg.Line, TEXT("interrupt must be resume, restart or drop"));
	}

	void ParseVariantSelect(const FNodeLangArg& Arg, FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		if (!RequireKind(Arg, ENodeLangValueKind::Ident, File, D)) return;
		if (Arg.Value.Text == TEXT("random")) H.VariantSelect = EDirLabVariantSelect::Random;
		else if (Arg.Value.Text == TEXT("sequential")) H.VariantSelect = EDirLabVariantSelect::Sequential;
		else AddError(D, File, Arg.Line, TEXT("select must be random or sequential"));
	}

	void ParseHeaderArg(const FNodeLangArg& Arg, FDirLabRuleHeaders& H, const FString& File, TArray<FNodeLangDiagnostic>& D)
	{
		const FString& N = Arg.Name;
		H.ArgLines.Add(FName(*N), Arg.Line);
		H.ArgColumns.Add(FName(*N), Arg.Value.ByteColumn);
		if (ParseNameHeader(Arg, H, File, D) || ParseTimingHeader(Arg, H, File, D)) return;
		if (N == TEXT("priority")) ParseInteger(Arg, H.Priority, MIN_int32, File, D);
		else if (N == TEXT("max_plays")) ParseInteger(Arg, H.MaxPlays, 1, File, D);
		else if (N == TEXT("once"))
		{
			if (RequireKind(Arg, ENodeLangValueKind::Bool, File, D)) H.bOnce = Arg.Value.bBool;
		}
		else if (N == TEXT("speaker_lost")) ParseSpeakerLost(Arg, H, File, D);
		else if (N == TEXT("chance") || N == TEXT("weight")) ParseChanceOrWeight(Arg, H, File, D);
		else if (N == TEXT("cooldown")) ParseCooldown(Arg, H, File, D);
		else if (N == TEXT("roles")) ParseRoles(Arg, H, File, D);
		else if (N == TEXT("when")) ParseWhen(Arg, H, File, D);
		else if (N == TEXT("criteria")) ParseCriteria(Arg, H, File, D);
		else if (N == TEXT("interrupt")) ParseInterrupt(Arg, H, File, D);
		else if (N == TEXT("select")) ParseVariantSelect(Arg, H, File, D);
		else if (N == TEXT("repeat_after")) ParseInteger(Arg, H.VariantRepeatAfter, 0, File, D);
		else AddError(D, File, Arg.Line, TEXT("unknown argument '") + N + TEXT("'"));
	}

	void ValidateRoleReferences(const FDirLabAstNode& Node, const FDirLabRuleHeaders& Headers, const FString& File, int32 BodyLine, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		TFunction<void(const TArray<FDirLabAstStmt>&)> Visit = [&](const TArray<FDirLabAstStmt>& Statements)
		{
			for (const FDirLabAstStmt& Statement : Statements)
			{
				for (int32 Open = Statement.Text.Find(TEXT("{")); Open != INDEX_NONE; Open = Statement.Text.Find(TEXT("{"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Open + 1))
				{
					const int32 Close = Statement.Text.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Open + 1);
					if (Close == INDEX_NONE) break;
					const FString Name = Statement.Text.Mid(Open + 1, Close - Open - 1);
					if (IsIdentifier(Name) && FChar::IsUpper(Name[0]) && !Headers.Roles.Contains(FName(*Name))) AddError(Diagnostics, File, BodyLine + Statement.SourceLine - 1, TEXT("undeclared role reference '{") + Name + TEXT("}'"));
				}
				for (const FDirLabAstOption& Option : Statement.Options) Visit(Option.Body);
				for (const FDirLabAstBranch& Branch : Statement.Branches) Visit(Branch.Body);
			}
		};
		Visit(Node.Body);
	}

	/** Body statements carry body-relative lines; compiled scripts and their diagnostics use file lines. */
	void ShiftToFileLines(TArray<FDirLabAstStmt>& Statements, int32 Offset)
	{
		for (FDirLabAstStmt& Statement : Statements)
		{
			Statement.SourceLine += Offset;
			for (FDirLabAstOption& Option : Statement.Options)
			{
				Option.SourceLine += Offset;
				ShiftToFileLines(Option.Body, Offset);
			}
			for (FDirLabAstBranch& Branch : Statement.Branches)
			{
				Branch.SourceLine += Offset;
				ShiftToFileLines(Branch.Body, Offset);
			}
		}
	}

	void MapBodyDiagnostics(const FNodeLangDecl& Decl, const FNodeLangDocument& Document, const FString& File, const FDirLabParseResult& Body, TArray<FNodeLangDiagnostic>& Out)
	{
		for (const FDirLabDiagnostic& Diagnostic : Body.Diagnostics)
		{
			FNodeLangDiagnostic& Mapped = Out.AddDefaulted_GetRef();
			Mapped.Severity = Diagnostic.bError ? ENodeLangSeverity::Error : ENodeLangSeverity::Warning;
			Mapped.File = File;
			Mapped.Line = Document.LineMap.FileLineForBodyLine(Decl.Body, Diagnostic.Line);
			Mapped.ByteColumn = FMath::Max(1, Diagnostic.Column);
			Mapped.Message = Diagnostic.Message;
		}
	}

	void ParseDeclaration(const FNodeLangDecl& Decl, const FNodeLangDocument& Document, const FString& File,
		FDirLabAstDocument& Ast, TArray<FDirLabRuleHeaders>& Headers, TSet<FString>& NodeIds, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		if (Decl.Kind != ENodeLangDeclKind::Node || Decl.Callee != TEXT("node") || !Decl.Body.bPresent)
		{
			AddError(Diagnostics, File, Decl.Line, TEXT("declaration must be '<id> = node(...)' with a dlg body"));
			return;
		}
		if (!IsIdentifier(Decl.Name)) AddError(Diagnostics, File, Decl.Line, TEXT("node id must be an identifier"));
		if (NodeIds.Contains(Decl.Name)) AddError(Diagnostics, File, Decl.Line, TEXT("duplicate node '") + Decl.Name + TEXT("'"));
		NodeIds.Add(Decl.Name);
		FDirLabRuleHeaders& Rule = Headers.AddDefaulted_GetRef();
		TSet<FString> SeenArgs;
		for (const FNodeLangArg& Arg : Decl.Args)
		{
			if (!Arg.IsNamed()) { AddError(Diagnostics, File, Arg.Line, TEXT("node arguments must be named")); continue; }
			if (SeenArgs.Contains(Arg.Name)) { AddError(Diagnostics, File, Arg.Line, TEXT("duplicate argument '") + Arg.Name + TEXT("'")); continue; }
			SeenArgs.Add(Arg.Name);
			ParseHeaderArg(Arg, Rule, File, Diagnostics);
		}
		if (Rule.CooldownSteps.IsEmpty() && Rule.ArgLines.Contains(TEXT("cooldown_reset")))
		{
			AddError(Diagnostics, File, Rule.ArgLines.FindRef(TEXT("cooldown_reset")), TEXT("cooldown_reset needs cooldown steps such as cooldown: [4, 8, 20]"));
		}
		WarnUnreachableCooldownSteps(Rule, File, Diagnostics);
		FDirLabParseResult Body = DirLab::ParseScreenplayBody(Decl.Body.Text);
		MapBodyDiagnostics(Decl, Document, File, Body, Diagnostics);
		if (Body.Doc.Nodes.IsEmpty()) return;
		FDirLabAstNode Node = MoveTemp(Body.Doc.Nodes[0]);
		Node.Title = Decl.Name;
		Node.SourceLine = Decl.Line;
		for (const FNodeLangArg& Arg : Decl.Args)
		{
			if (Arg.Name == TEXT("when") && IsExpressionValue(Arg.Value))
			{
				Node.Headers.Add({Arg.Name, Arg.Value.Text});
			}
		}
		if (Rule.VariantSelect != EDirLabVariantSelect::None) Node.Headers.Add({TEXT("select"), Rule.VariantSelect == EDirLabVariantSelect::Random ? TEXT("random") : TEXT("sequential")});
		if (Rule.VariantSelect == EDirLabVariantSelect::None && Rule.ArgLines.Contains(TEXT("repeat_after")))
		{
			AddError(Diagnostics, File, Rule.ArgLines.FindRef(TEXT("repeat_after")), TEXT("repeat_after needs select: random or sequential"));
		}
		ValidateRoleReferences(Node, Rule, File, Decl.Body.BodyLine, Diagnostics);
		ShiftToFileLines(Node.Body, Decl.Body.BodyLine - 1);
		Ast.Nodes.Add(MoveTemp(Node));
	}

	void MapCompileDiagnostics(const TArray<FDirLabDiagnostic>& In, const FString& File, TArray<FNodeLangDiagnostic>& Out)
	{
		for (const FDirLabDiagnostic& Diagnostic : In)
		{
			FNodeLangDiagnostic& Mapped = Out.AddDefaulted_GetRef();
			Mapped.Severity = Diagnostic.bError ? ENodeLangSeverity::Error : ENodeLangSeverity::Warning;
			Mapped.File = File;
			Mapped.Line = FMath::Max(1, Diagnostic.Line);
			Mapped.ByteColumn = 1;
			Mapped.Message = Diagnostic.Message;
		}
	}

	/** DL2: node value, then category default; the runtime default applies when neither is set. */
	void ResolveCategoryDefaults(FDirLabRuleHeaders& H, const FDirLabDirectorConfig& Config)
	{
		const FDirLabCategoryDef* Def = H.Category.IsNone() ? nullptr : Config.FindCategory(H.Category);
		if (!Def) return;
		if (Def->bHasChannel && !H.ArgLines.Contains(TEXT("channel"))) H.Channel = Def->Channel;
		if (Def->bHasPriority && !H.ArgLines.Contains(TEXT("priority"))) H.Priority = Def->Priority;
		if (Def->bHasExpire && !H.ArgLines.Contains(TEXT("expire"))) H.Expire = Def->Expire;
		if (Def->bHasHear && !H.ArgLines.Contains(TEXT("hear"))) H.Hear = Def->Hear;
		H.PhaseMask = Def->PhaseMask;
	}

	void CompileRuleExpressions(FDirLabCompileResult& Result, TArray<FDirLabRuleHeaders>& Headers,
		const FNodeLangEnvironment& Environment, const FString& File)
	{
		for (int32 Index = 0; Index < Result.Script.Nodes.Num() && Index < Headers.Num(); ++Index)
		{
			FDirLabRuleHeaders& Header = Headers[Index];
			auto Compile = [&](FNodeLangExpr& Expression, const TCHAR* Name)
			{
				if (Expression.Source.IsEmpty()) return;
				const FString Source = Expression.Source;
				TArray<FNodeLangExprDiagnostic> Diagnostics;
				if (NodeLangCompileExpr(Source, Environment, Expression, Diagnostics)
					&& Expression.ResultType == ENodeLangExprType::Bool && !Expression.bResultOptional) return;
				const int32 Line = Header.ArgLines.FindRef(Name);
				const int32 Column = Header.ArgColumns.FindRef(Name) + 1;
				if (Diagnostics.IsEmpty()) AddError(Result.Diagnostics, File, Line, FString(Name) + TEXT(" must produce a non-optional bool"));
				for (const FNodeLangExprDiagnostic& Diagnostic : Diagnostics)
				{
					FNodeLangDiagnostic& Out = Result.Diagnostics.AddDefaulted_GetRef();
					Out.File = File; Out.Line = Line; Out.ByteColumn = Column + Diagnostic.Offset;
					Out.Message = FString::Printf(TEXT("NLX%04d: %s"), Diagnostic.Code, *Diagnostic.Message);
				}
				Expression = FNodeLangExpr();
			};
			Compile(Header.When, TEXT("when"));
			for (FNodeLangExpr& Criterion : Header.Criteria) Compile(Criterion, TEXT("criteria"));
			Result.Script.Nodes[Index].When = Header.When;
			Result.Script.Nodes[Index].Rules = MoveTemp(Header);
		}
	}
}

using namespace FDirLabFrontEnd;

FDirLabCompileResult DirLabCompileScreenplay(TConstArrayView<uint8> Utf8, const FString& File, const FDirLabDirectorConfig& Config)
{
	FDirLabCompileResult Result;
	FNodeLangDocument Document;
	const bool bParsed = FNodeLang::Parse(Utf8, File, Document, Result.Diagnostics);
	if (!bParsed || !FNodeLang::CheckHeader(Document, FNodeLangHeaderRule(TEXT("directorlab")), File, Result.Diagnostics)) return Result;
	FDirLabAstDocument Ast;
	FString Name = FPaths::GetCleanFilename(File);
	Name.RemoveFromEnd(TEXT(".dlg.ng"));
	Ast.Name = Name;
	TArray<FDirLabRuleHeaders> Headers;
	TSet<FString> NodeIds;
	for (const FNodeLangDecl& Decl : Document.Decls)
	{
		ParseDeclaration(Decl, Document, File, Ast, Headers, NodeIds, Result.Diagnostics);
	}
	for (FDirLabRuleHeaders& Header : Headers)
	{
		ResolveCategoryDefaults(Header, Config);
		for (FName Role : Header.Roles) Result.EnvironmentRoles.AddUnique(Role);
	}
	FNodeLangEnvironment Environment;
	if (!DirLabBuildEnvironment(Config, Result.EnvironmentRoles, Environment, Result.EnvironmentInfo, Result.Diagnostics)) return Result;
	TArray<FDirLabDiagnostic> CompileDiagnostics;
	DirLab::Compile(Ast, Environment, Config, Result.Script, CompileDiagnostics);
	MapCompileDiagnostics(CompileDiagnostics, File, Result.Diagnostics);
	CompileRuleExpressions(Result, Headers, Environment, File);
	Result.bOk = !Result.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& Diagnostic) { return Diagnostic.Severity == ENodeLangSeverity::Error; });
	return Result;
}

FDirLabCompileResult DirLabCompileScreenplay(TConstArrayView<uint8> Utf8, const FString& File)
{
	return DirLabCompileScreenplay(Utf8, File, FDirLabDirectorConfig());
}
