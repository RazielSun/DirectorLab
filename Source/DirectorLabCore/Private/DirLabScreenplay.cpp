// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabCore.h"

/*
 * DSL grammar (line based, Yarn/SUDS-like):
 *
 *   title: briefing            node headers until ---  (any "key: value"; title is required)
 *   priority: 50
 *   ---
 *   /// note for translators and actors (attached to the next line or option)
 *   // ordinary comment
 *   Commander [emotion=calm]: Text with {gold} #line:k3f9a2
 *   Narration without a speaker #line:p01abc
 *   -> Option text <<if $gold >= 100>> #line:b81d0q
 *       body (deeper indent)
 *   <<if expr>> ... <<elseif expr>> ... <<else>> ... <<endif>>   (same indent as the surroundings)
 *   <<set $var = expr>>   <<jump node>>   <<end>>
 *   <<event Name key=value "positional">>
 *   <<anything else args>>  -> Command (sequence, wait, ...)
 *   ===                        end of node
 *
 * A file without any --- is one node called "start".
 */

namespace FDirLabScreenplay
{
	struct FSrcLine
	{
		int32 No = 0;
		int32 Indent = 0;
		FString Text;
		FString Note;
	};

	bool IsIdChar(TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('_'); }

	/** k=v k2="v v" positional "quoted positional" -> ordered pairs, positional keys "0","1",... */
	bool ParseArgs(const FString& In, FDirLabPairs& Out, FString& Error)
	{
		int32 Pos = 0, Positional = 0;
		const int32 Len = In.Len();
		auto ReadToken = [&](FString& Tok) -> bool
		{
			Tok.Reset();
			if (Pos < Len && (In[Pos] == TEXT('"') || In[Pos] == TEXT('\'')))
			{
				const TCHAR Q = In[Pos++];
				while (Pos < Len && In[Pos] != Q)
				{
					if (In[Pos] == TEXT('\\') && Pos + 1 < Len) ++Pos;
					Tok.AppendChar(In[Pos++]);
				}
				if (Pos >= Len) { Error = TEXT("unterminated quote"); return false; }
				++Pos;
				return true;
			}
			while (Pos < Len && !FChar::IsWhitespace(In[Pos]) && In[Pos] != TEXT('=')) Tok.AppendChar(In[Pos++]);
			return true;
		};
		while (Pos < Len)
		{
			while (Pos < Len && FChar::IsWhitespace(In[Pos])) ++Pos;
			if (Pos >= Len) break;
			FString Key;
			if (!ReadToken(Key)) return false;
			if (Pos < Len && In[Pos] == TEXT('='))
			{
				++Pos;
				FString Value;
				if (!ReadToken(Value)) return false;
				Out.Emplace(Key, Value);
			}
			else
			{
				Out.Emplace(FString::FromInt(Positional++), Key);
			}
		}
		return true;
	}

	/** Strips a trailing "#line:<id>" and returns the id. */
	FString TakeLineId(FString& Text)
	{
		const int32 At = Text.Find(TEXT("#line:"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		if (At == INDEX_NONE) return FString();
		FString Rest = Text.Mid(At + 6).TrimEnd();
		for (TCHAR C : Rest)
		{
			if (!IsIdChar(C)) return FString();
		}
		Text.LeftInline(At);
		Text.TrimEndInline();
		return Rest;
	}

	struct FDslParser
	{
		FDirLabParseResult& R;
		TArray<FSrcLine> L;
		int32 I = 0;

		explicit FDslParser(FDirLabParseResult& InR) : R(InR) {}

		static bool IsCommand(const FString& T, const TCHAR* Word)
		{
			if (!T.StartsWith(TEXT("<<"))) return false;
			FString Inner = T.Mid(2).TrimStart();
			const int32 WL = FCString::Strlen(Word);
			return Inner.StartsWith(Word, ESearchCase::CaseSensitive) && (Inner.Len() == WL || !IsIdChar(Inner[WL]));
		}

		bool IsBlockEnd(const FString& T) const
		{
			return IsCommand(T, TEXT("elseif")) || IsCommand(T, TEXT("else")) || IsCommand(T, TEXT("endif"));
		}

		/** "<<word rest>>" -> (word, rest). */
		bool SplitCommand(const FSrcLine& Line, FString& Word, FString& Rest)
		{
			const FString& T = Line.Text;
			if (!T.EndsWith(TEXT(">>")))
			{
				R.Error(Line.No, Line.Indent + T.Len(), TEXT("command is missing its closing '>>'"));
				return false;
			}
			FString Inner = T.Mid(2, T.Len() - 4).TrimStartAndEnd();
			int32 Space = 0;
			while (Space < Inner.Len() && !FChar::IsWhitespace(Inner[Space])) ++Space;
			Word = Inner.Left(Space);
			Rest = Inner.Mid(Space).TrimStartAndEnd();
			if (Word.IsEmpty())
			{
				R.Error(Line.No, Line.Indent + 1, TEXT("empty command"));
				return false;
			}
			return true;
		}

		void Block(int32 Indent, TArray<FDirLabAstStmt>& Out)
		{
			while (I < L.Num())
			{
				const FSrcLine& Line = L[I];
				if (Line.Indent < Indent) return;
				if (Line.Indent > Indent)
				{
					R.Error(Line.No, Line.Indent + 1, FString::Printf(TEXT("unexpected indentation (%d, expected %d): only option bodies are indented"), Line.Indent, Indent));
					++I;
					continue;
				}
				if (IsBlockEnd(Line.Text)) return;

				if (Line.Text.StartsWith(TEXT("->")))
				{
					Choice(Indent, Out);
				}
				else if (Line.Text.StartsWith(TEXT("<<")))
				{
					Command(Indent, Out);
				}
				else
				{
					SpeakerLine(Out);
				}
			}
		}

		void SpeakerLine(TArray<FDirLabAstStmt>& Out)
		{
			const FSrcLine& Line = L[I++];
			FDirLabAstStmt& S = Out.AddDefaulted_GetRef();
			S.Kind = EDirLabAstKind::Line;
			S.SourceLine = Line.No;
			S.Comment = Line.Note;
			FString Text = Line.Text;
			S.Id = TakeLineId(Text);

			// Speaker: identifier, optional [tags], then ':'.
			int32 P = 0;
			while (P < Text.Len() && IsIdChar(Text[P])) ++P;
			int32 Q = P;
			while (Q < Text.Len() && Text[Q] == TEXT(' ')) ++Q;
			FString TagText;
			bool bTags = false;
			if (P > 0 && Q < Text.Len() && Text[Q] == TEXT('['))
			{
				const int32 Close = Text.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Q);
				if (Close != INDEX_NONE)
				{
					TagText = Text.Mid(Q + 1, Close - Q - 1);
					bTags = true;
					Q = Close + 1;
					while (Q < Text.Len() && Text[Q] == TEXT(' ')) ++Q;
				}
			}
			if (P > 0 && Q < Text.Len() && Text[Q] == TEXT(':'))
			{
				S.Speaker = Text.Left(P);
				S.Text = Text.Mid(Q + 1).TrimStartAndEnd();
				if (bTags)
				{
					FString Error;
					if (!ParseArgs(TagText, S.Tags, Error)) R.Error(Line.No, Line.Indent + P + 2, TEXT("bad tags: ") + Error);
				}
			}
			else
			{
				S.Text = Text;
			}
			if (S.Text.IsEmpty()) R.Error(Line.No, Line.Indent + 1, TEXT("empty line text"));
		}

		void Choice(int32 Indent, TArray<FDirLabAstStmt>& Out)
		{
			FDirLabAstStmt& S = Out.AddDefaulted_GetRef();
			S.Kind = EDirLabAstKind::Choice;
			S.SourceLine = L[I].No;
			while (I < L.Num() && L[I].Indent == Indent && L[I].Text.StartsWith(TEXT("->")))
			{
				const FSrcLine Line = L[I++];
				FDirLabAstOption Opt;
				Opt.SourceLine = Line.No;
				Opt.Comment = Line.Note;
				FString Text = Line.Text.Mid(2).TrimStartAndEnd();
				Opt.Id = TakeLineId(Text);
				const int32 IfAt = Text.Find(TEXT("<<if"), ESearchCase::CaseSensitive);
				if (IfAt != INDEX_NONE)
				{
					const int32 Close = Text.Find(TEXT(">>"), ESearchCase::CaseSensitive, ESearchDir::FromStart, IfAt);
					if (Close == INDEX_NONE)
					{
						R.Error(Line.No, Line.Indent + IfAt + 3, TEXT("option condition is missing '>>'"));
					}
					else
					{
						Opt.Condition = Text.Mid(IfAt + 4, Close - IfAt - 4).TrimStartAndEnd();
						Text = (Text.Left(IfAt) + Text.Mid(Close + 2)).TrimStartAndEnd();
					}
				}
				// Option tags: a trailing ` [key=value ...]` (after the text, before or after <<if>>), the same grammar as
				// line tags. Brackets inside the text, or glued to the last word, stay text.
				if (Text.EndsWith(TEXT("]")))
				{
					int32 Open = INDEX_NONE;
					Text.FindLastChar(TEXT('['), Open);
					if (Open > 0 && Text[Open - 1] == TEXT(' '))
					{
						FString Error;
						if (!ParseArgs(Text.Mid(Open + 1, Text.Len() - Open - 2), Opt.Tags, Error)) R.Error(Line.No, Line.Indent + 3 + Open, TEXT("bad option tags: ") + Error);
						Text = Text.Left(Open).TrimStartAndEnd();
					}
				}
				Opt.Text = Text;
				if (Opt.Text.IsEmpty()) R.Error(Line.No, Line.Indent + 3, TEXT("empty option text"));
				if (I < L.Num() && L[I].Indent > Indent)
				{
					Block(L[I].Indent, Opt.Body);
				}
				S.Options.Add(MoveTemp(Opt));
			}
		}

		void ParseSet(const FSrcLine& Line, const FString& Rest, FDirLabAstStmt& S)
		{
			S.Kind = EDirLabAstKind::Set;
			FString Var, Expr;
			if (!Rest.Split(TEXT("="), &Var, &Expr) && !Rest.Split(TEXT(" to "), &Var, &Expr))
			{
				R.Error(Line.No, Line.Indent + 3, TEXT("expected <<set $var = expr>>"));
				return;
			}
			Var.TrimStartAndEndInline();
			if (!Var.StartsWith(TEXT("$"))) R.Error(Line.No, Line.Indent + 7, TEXT("variable name must start with '$'"));
			S.Var = Var.Mid(1);
			S.Expr = Expr.TrimStartAndEnd();
		}

		void ParseCall(const FSrcLine& Line, const FString& Word, const FString& Rest, FDirLabAstStmt& S)
		{
			S.Kind = Word == TEXT("event") ? EDirLabAstKind::Event : EDirLabAstKind::Command;
			FString ArgText = Rest;
			if (S.Kind == EDirLabAstKind::Event)
			{
				int32 Space = 0;
				while (Space < ArgText.Len() && !FChar::IsWhitespace(ArgText[Space])) ++Space;
				S.Name = ArgText.Left(Space);
				ArgText = ArgText.Mid(Space);
				if (S.Name.IsEmpty()) R.Error(Line.No, Line.Indent + 3, TEXT("<<event>> needs a name"));
			}
			else S.Name = Word;
			FString Error;
			if (!ParseArgs(ArgText, S.Args, Error)) R.Error(Line.No, Line.Indent + 3, TEXT("bad arguments: ") + Error);
		}

		void Command(int32 Indent, TArray<FDirLabAstStmt>& Out)
		{
			const FSrcLine Line = L[I];
			FString Word, Rest;
			if (!SplitCommand(Line, Word, Rest))
			{
				++I;
				return;
			}
			if (Word == TEXT("if"))
			{
				If(Indent, Out, Rest);
				return;
			}
			++I;
			FDirLabAstStmt& S = Out.AddDefaulted_GetRef();
			S.SourceLine = Line.No;
			S.Comment = Line.Note;
			if (Word == TEXT("set"))
			{
				ParseSet(Line, Rest, S);
			}
			else if (Word == TEXT("jump"))
			{
				S.Kind = EDirLabAstKind::Jump;
				S.Target = Rest;
				if (Rest.IsEmpty()) R.Error(Line.No, Line.Indent + 3, TEXT("<<jump>> needs a node name"));
			}
			else if (Word == TEXT("end") || Word == TEXT("stop"))
			{
				S.Kind = EDirLabAstKind::End;
			}
			else if (Word == TEXT("elseif") || Word == TEXT("else") || Word == TEXT("endif"))
			{
				R.Error(Line.No, Line.Indent + 1, FString::Printf(TEXT("<<%s>> without <<if>>"), *Word));
				Out.Pop();
			}
			else
			{
				ParseCall(Line, Word, Rest, S);
			}
		}

		void If(int32 Indent, TArray<FDirLabAstStmt>& Out, const FString& FirstCondition)
		{
			FDirLabAstStmt& S = Out.AddDefaulted_GetRef();
			S.Kind = EDirLabAstKind::If;
			S.SourceLine = L[I].No;
			FDirLabAstBranch First;
			First.Condition = FirstCondition;
			First.SourceLine = L[I].No;
			if (FirstCondition.IsEmpty()) R.Error(L[I].No, L[I].Indent + 3, TEXT("<<if>> needs a condition"));
			++I;
			S.Branches.Add(MoveTemp(First));
			for (;;)
			{
				Block(Indent, S.Branches.Last().Body);
				if (I >= L.Num() || L[I].Indent < Indent)
				{
					R.Error(S.SourceLine, Indent + 1, TEXT("<<if>> is missing its <<endif>>"));
					return;
				}
				const FSrcLine Line = L[I];
				FString Word, Rest;
				SplitCommand(Line, Word, Rest);
				++I;
				if (Word == TEXT("endif")) return;
				FDirLabAstBranch Next;
				Next.SourceLine = Line.No;
				if (Word == TEXT("elseif"))
				{
					Next.Condition = Rest;
					if (Rest.IsEmpty()) R.Error(Line.No, Line.Indent + 3, TEXT("<<elseif>> needs a condition"));
				}
				else if (!S.Branches.Last().Condition.IsEmpty())
				{
					// <<else>>
				}
				else
				{
					R.Error(Line.No, Line.Indent + 1, TEXT("a second <<else>>"));
				}
				S.Branches.Add(MoveTemp(Next));
			}
		}
	};

	void ParseSourceLines(const FString& Text, FDirLabParseResult& Result, TArray<FSrcLine>& OutLines)
	{
		TArray<FString> Raw;
		Text.ParseIntoArray(Raw, TEXT("\n"), false);
		FString Note;
		bool bWarnedTabs = false;
		for (int32 Index = 0; Index < Raw.Num(); ++Index)
		{
			const FString& SourceLine = Raw[Index];
			FString Trimmed = SourceLine.TrimStartAndEnd();
			if (Trimmed.IsEmpty()) continue;
			if (Trimmed.StartsWith(TEXT("///")))
			{
				Note = Note.IsEmpty() ? Trimmed.Mid(3).TrimStart() : Note + TEXT(" ") + Trimmed.Mid(3).TrimStart();
				continue;
			}
			if (Trimmed.StartsWith(TEXT("//"))) continue;
			int32 Indent = 0;
			for (TCHAR Character : SourceLine)
			{
				if (Character == TEXT(' ')) ++Indent;
				else if (Character == TEXT('\t'))
				{
					Indent += 4;
					if (!bWarnedTabs) { Result.Warning(Index + 1, 1, TEXT("tab indentation counted as 4 spaces")); bWarnedTabs = true; }
				}
				else break;
			}
			FSrcLine& Line = OutLines.AddDefaulted_GetRef();
			Line.No = Index + 1;
			Line.Indent = Indent;
			Line.Text = MoveTemp(Trimmed);
			Line.Note = MoveTemp(Note);
			Note.Reset();
		}
	}
}

using namespace FDirLabScreenplay;

FDirLabParseResult DirLab::ParseScreenplayBody(const FString& Text)
{
	FDirLabParseResult R;
	FDirLabAstNode Node;
	Node.Title = TEXT("start");
	Node.SourceLine = 1;
	FDslParser Parser(R);
	ParseSourceLines(Text, R, Parser.L);
	const int32 BaseIndent = Parser.L.IsEmpty() ? 0 : Parser.L[0].Indent;
	Parser.Block(BaseIndent, Node.Body);
	while (Parser.I < Parser.L.Num())
	{
		const FSrcLine& Line = Parser.L[Parser.I];
		R.Error(Line.No, Line.Indent + 1, FString::Printf(TEXT("unexpected '%s'"), *Line.Text.Left(24)));
		++Parser.I;
		Parser.Block(Line.Indent, Node.Body);
	}
	R.Doc.Nodes.Add(MoveTemp(Node));
	return R;
}
