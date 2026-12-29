// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabDirectorConfig.h"

#include "DirLabEnvironment.h"
#include "NodeLang.h"
#include "NodeLangExpr.h"

namespace FDirLabConfigFrontEnd
{
	struct FSink
	{
		const FString& File;
		TArray<FNodeLangDiagnostic>& Out;
		void Add(ENodeLangSeverity Severity, int32 Line, const FString& Message) const
		{
			FNodeLangDiagnostic& D = Out.AddDefaulted_GetRef();
			D.Severity = Severity;
			D.File = File;
			D.Line = FMath::Max(1, Line);
			D.ByteColumn = 1;
			D.Message = Message;
		}
		void Error(int32 Line, const FString& Message) const { Add(ENodeLangSeverity::Error, Line, Message); }
		void Warn(int32 Line, const FString& Message) const { Add(ENodeLangSeverity::Warning, Line, Message); }
	};

	bool IsIdentifier(const FString& Text)
	{
		if (Text.IsEmpty() || !(FChar::IsAlpha(Text[0]) || Text[0] == TEXT('_'))) return false;
		for (TCHAR C : Text) if (!(FChar::IsAlnum(C) || C == TEXT('_'))) return false;
		return true;
	}

	bool Number(const FNodeLangArg& Arg, double& Out, double Min, double Max, bool bExclusiveMin, const FSink& S)
	{
		if (Arg.Value.Kind != ENodeLangValueKind::Number) { S.Error(Arg.Line, TEXT("argument '") + Arg.Name + TEXT("' must be a number")); return false; }
		const double V = Arg.Value.Number;
		if (!FMath::IsFinite(V) || V > Max || V < Min || (bExclusiveMin && V <= Min))
		{
			S.Error(Arg.Line, FString::Printf(TEXT("argument '%s' must be finite and %s %g%s"), *Arg.Name, bExclusiveMin ? TEXT(">") : TEXT(">="), Min, Max < 1e300 ? *FString::Printf(TEXT(" and <= %g"), Max) : TEXT("")));
			return false;
		}
		Out = V;
		return true;
	}

	bool Time(const FNodeLangArg& Arg, double& Out, const FSink& S) { return Number(Arg, Out, 0.0, 1e300, false, S); }

	bool Integer(const FNodeLangArg& Arg, int32& Out, int32 Min, const FSink& S)
	{
		double V = 0.0;
		if (!Number(Arg, V, Min, MAX_int32, false, S)) return false;
		if (V != FMath::TruncToDouble(V)) { S.Error(Arg.Line, TEXT("argument '") + Arg.Name + TEXT("' must be an integer")); return false; }
		Out = static_cast<int32>(V);
		return true;
	}

	bool Bool(const FNodeLangArg& Arg, bool& Out, const FSink& S)
	{
		if (Arg.Value.Kind != ENodeLangValueKind::Bool) { S.Error(Arg.Line, TEXT("argument '") + Arg.Name + TEXT("' must be true or false")); return false; }
		Out = Arg.Value.bBool;
		return true;
	}

	bool Text(const FNodeLangArg& Arg, FString& Out, const FSink& S)
	{
		if (Arg.Value.Kind != ENodeLangValueKind::String) { S.Error(Arg.Line, TEXT("argument '") + Arg.Name + TEXT("' must be a string")); return false; }
		Out = Arg.Value.Text;
		return true;
	}

	/** Returns the index of the matching word, or INDEX_NONE after reporting. */
	int32 Enum(const FNodeLangArg& Arg, std::initializer_list<const TCHAR*> Words, const FSink& S)
	{
		if (Arg.Value.Kind == ENodeLangValueKind::Ident)
		{
			int32 Index = 0;
			for (const TCHAR* Word : Words) { if (Arg.Value.Text == Word) return Index; ++Index; }
		}
		TArray<FString> Names;
		for (const TCHAR* Word : Words) Names.Add(Word);
		S.Error(Arg.Line, FString::Printf(TEXT("argument '%s' must be one of: %s"), *Arg.Name, *FString::Join(Names, TEXT(", "))));
		return INDEX_NONE;
	}

	template <typename TDef, typename TParse>
	void Walk(const FNodeLangDecl& Decl, TDef& Def, const FSink& S, TParse Parse)
	{
		TSet<FString> Seen;
		for (const FNodeLangArg& Arg : Decl.Args)
		{
			if (!Arg.IsNamed()) { S.Error(Arg.Line, TEXT("arguments must be named")); continue; }
			if (Seen.Contains(Arg.Name)) { S.Error(Arg.Line, TEXT("duplicate argument '") + Arg.Name + TEXT("'")); continue; }
			Seen.Add(Arg.Name);
			if (!Parse(Def, Arg)) S.Error(Arg.Line, TEXT("unknown argument '") + Arg.Name + TEXT("'"));
		}
	}

	void ParseDirector(const FNodeLangDecl& Decl, FDirLabDirectorSettings& Out, const FSink& S)
	{
		Walk(Decl, Out, S, [&S](FDirLabDirectorSettings& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("global_gap")) Time(A, D.GlobalGap, S);
			else if (N == TEXT("story_silence")) Time(A, D.StorySilence, S);
			else if (N == TEXT("seed")) Integer(A, D.Seed, 0, S);
			else if (N == TEXT("seconds_per_character")) Time(A, D.SecondsPerCharacter, S);
			else if (N == TEXT("min_line_seconds")) Time(A, D.MinLineSeconds, S);
			else if (N == TEXT("line_padding")) Time(A, D.LinePadding, S);
			else if (N == TEXT("max_deferred_triggers")) Integer(A, D.MaxDeferredTriggers, 1, S);
			else return false;
			return true;
		});
	}

	void ParseChannel(const FNodeLangDecl& Decl, FDirLabChannelDef& Out, const FSink& S)
	{
		bool bHasPerSpeaker = false;
		int32 PerSpeakerLine = Decl.Line;
		Walk(Decl, Out, S, [&](FDirLabChannelDef& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("slots")) Integer(A, D.Slots, 1, S);
			else if (N == TEXT("per_speaker")) { bHasPerSpeaker = Integer(A, D.PerSpeaker, 1, S) || bHasPerSpeaker; PerSpeakerLine = A.Line; }
			else if (N == TEXT("gap")) Time(A, D.Gap, S);
			else if (N == TEXT("queue")) Bool(A, D.bQueue, S);
			else if (N == TEXT("hear")) Time(A, D.Hear, S);
			else if (N == TEXT("hold"))
			{
				Text(A, D.Hold.Source, S);
			}
			else if (N == TEXT("kind"))
			{
				const int32 Index = Enum(A, {TEXT("spatial"), TEXT("radio")}, S);
				if (Index != INDEX_NONE) D.Kind = static_cast<EDirLabChannelKind>(Index);
			}
			else return false;
			return true;
		});
		if (!bHasPerSpeaker) Out.PerSpeaker = Out.Slots;
		else if (Out.PerSpeaker > Out.Slots) S.Error(PerSpeakerLine, TEXT("per_speaker must be <= slots"));
	}

	void ParsePool(const FNodeLangDecl& Decl, FDirLabPoolDef& Out, const FSink& S)
	{
		Walk(Decl, Out, S, [&S](FDirLabPoolDef& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("select"))
			{
				const int32 Index = Enum(A, {TEXT("random"), TEXT("sequential"), TEXT("all")}, S);
				if (Index != INDEX_NONE) D.Select = static_cast<EDirLabPoolSelect>(Index);
			}
			else if (N == TEXT("repeat_after")) Integer(A, D.RepeatAfter, 0, S);
			else if (N == TEXT("loop")) Bool(A, D.bLoop, S);
			else return false;
			return true;
		});
	}

	void ParseHide(const FNodeLangArg& A, FString& Out, const FSink& S)
	{
		FString Value = A.Value.Text;
		if (A.Value.Kind != ENodeLangValueKind::Ident && A.Value.Kind != ENodeLangValueKind::String) { S.Error(A.Line, TEXT("hide must be 'others' or a role string")); return; }
		TArray<FString> Names;
		Value.ParseIntoArray(Names, TEXT(","), false);
		for (FString& Name : Names)
		{
			Name.TrimStartAndEndInline();
			if (!IsIdentifier(Name)) { S.Error(A.Line, TEXT("hide has an invalid role '") + Name + TEXT("'")); return; }
		}
		Out = Value;
	}

	void ParseProfile(const FNodeLangDecl& Decl, FDirLabProfileDef& Out, const FSink& S)
	{
		Walk(Decl, Out, S, [&S](FDirLabProfileDef& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("input")) { const int32 I = Enum(A, {TEXT("full"), TEXT("look"), TEXT("none")}, S); if (I != INDEX_NONE) D.Input = static_cast<EDirLabInputMode>(I); }
			else if (N == TEXT("hud")) { const int32 I = Enum(A, {TEXT("full"), TEXT("subtitles"), TEXT("none")}, S); if (I != INDEX_NONE) D.Hud = static_cast<EDirLabHudMode>(I); }
			else if (N == TEXT("camera"))
			{
				if (A.Value.Kind == ENodeLangValueKind::Ident && A.Value.Text == TEXT("focus")) S.Error(A.Line, TEXT("camera 'focus' is not supported in this version; use keep or sequence"));
				else { const int32 I = Enum(A, {TEXT("keep"), TEXT("sequence")}, S); if (I != INDEX_NONE) D.Camera = static_cast<EDirLabCameraMode>(I); }
			}
			else if (N == TEXT("ai"))
			{
				const int32 I = Enum(A, {TEXT("run"), TEXT("hold"), TEXT("freeze")}, S);
				if (I == 2) { S.Warn(A.Line, TEXT("ai 'freeze' is an alias of 'hold' in this version")); D.Ai = EDirLabAiMode::Hold; D.bAiFreezeAlias = true; }
				else if (I != INDEX_NONE) D.Ai = static_cast<EDirLabAiMode>(I);
			}
			else if (N == TEXT("damage")) { const int32 I = Enum(A, {TEXT("on"), TEXT("off")}, S); if (I != INDEX_NONE) D.bDamageOff = I == 1; }
			else if (N == TEXT("hide")) ParseHide(A, D.Hide, S);
			else if (N == TEXT("fade_in")) Time(A, D.FadeIn, S);
			else if (N == TEXT("fade_out")) Time(A, D.FadeOut, S);
			else if (N == TEXT("skippable")) Bool(A, D.bSkippable, S);
			else if (N == TEXT("skip_hold")) Time(A, D.SkipHold, S);
			else if (N == TEXT("blend_out")) Time(A, D.BlendOut, S);
			else return false;
			return true;
		});
	}

	bool ParseColor(const FString& Text, FColor& Out)
	{
		if (Text.Len() != 7 || Text[0] != TEXT('#')) return false;
		for (int32 I = 1; I < 7; ++I) if (!FChar::IsHexDigit(Text[I])) return false;
		Out = FColor::FromHex(Text);
		return true;
	}

	void ParseSpeaker(const FNodeLangDecl& Decl, FDirLabSpeakerDef& Out, const FSink& S)
	{
		Walk(Decl, Out, S, [&S](FDirLabSpeakerDef& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("display")) Text(A, D.Display, S);
			else if (N == TEXT("color"))
			{
				FString Value;
				if (Text(A, Value, S) && !ParseColor(Value, D.Color)) S.Error(A.Line, TEXT("color must be #RRGGBB"));
			}
			else if (N == TEXT("radio")) Bool(A, D.bRadio, S);
			else if (N == TEXT("icon"))
			{
				if (A.Value.Kind != ENodeLangValueKind::Ident) S.Error(A.Line, TEXT("argument 'icon' must be an identifier"));
				else D.Icon = FName(*A.Value.Text);
			}
			else return false;
			return true;
		});
	}

	bool FactType(const FNodeLangArg& Arg, EDirLabFactType& Out, const FSink& S)
	{
		if (Arg.Value.Kind != ENodeLangValueKind::Ident) { S.Error(Arg.Line, TEXT("argument 'type' must be an identifier")); return false; }
		if (Arg.Value.Text == TEXT("bool")) Out = EDirLabFactType::Bool;
		else if (Arg.Value.Text == TEXT("number")) Out = EDirLabFactType::Number;
		else if (Arg.Value.Text == TEXT("string")) Out = EDirLabFactType::String;
		else if (Arg.Value.Text == TEXT("name")) Out = EDirLabFactType::Name;
		else { S.Error(Arg.Line, TEXT("argument 'type' must be one of: bool, number, string, name")); return false; }
		return true;
	}

	void ParseFact(const FNodeLangDecl& Decl, FDirLabDirectorConfig& Config, const FSink& S)
	{
		FDirLabFactDef Fact;
		Fact.SourceLine = Decl.Line;
		bool bHasName = false;
		bool bHasType = false;
		Walk(Decl, Fact, S, [&](FDirLabFactDef& D, const FNodeLangArg& A)
		{
			if (A.Name == TEXT("name"))
			{
				if (A.Value.Kind != ENodeLangValueKind::Ident && A.Value.Kind != ENodeLangValueKind::String) { S.Error(A.Line, TEXT("argument 'name' must be an identifier or string")); return true; }
				if (A.Value.Text.IsEmpty()) { S.Error(A.Line, TEXT("argument 'name' must not be empty")); return true; }
				D.Name = FName(*A.Value.Text); bHasName = true;
			}
			else if (A.Name == TEXT("type")) { bHasType = FactType(A, D.Type, S) || bHasType; }
			else if (A.Name == TEXT("persist")) Bool(A, D.bPersist, S);
			else if (A.Name == TEXT("ttl")) Number(A, D.Ttl, 0.0, 1e300, true, S);
			else if (A.Name == TEXT("optional")) Bool(A, D.bOptional, S);
			else return false;
			return true;
		});
		if (!bHasName) S.Error(Decl.Line, TEXT("fact requires argument 'name'"));
		if (!bHasType) S.Error(Decl.Line, TEXT("fact requires argument 'type'"));
		if (Fact.bPersist && Fact.Ttl > 0.0) S.Error(Decl.Line, TEXT("a persistent fact cannot have a ttl"));
		if (bHasName)
		{
			if (const FDirLabFactDef* Existing = Config.FindFact(Fact.Name))
			{
				S.Error(Decl.Line, Existing->Type == Fact.Type
					? TEXT("duplicate fact '") + Fact.Name.ToString() + TEXT("'")
					: TEXT("incompatible fact declaration '") + Fact.Name.ToString() + TEXT("'"));
				return;
			}
		}
		if (bHasName && bHasType) Config.Facts.Add(MoveTemp(Fact));
	}

	/** `"calm, tense"`: a quoted comma-separated list of the fixed phase words. */
	void ParsePhases(const FNodeLangArg& Arg, int32& OutMask, const FSink& S)
	{
		FString Value;
		if (!Text(Arg, Value, S)) return;
		TArray<FString> Words;
		Value.ParseIntoArray(Words, TEXT(","), false);
		int32 Mask = 0;
		for (FString Word : Words)
		{
			Word.TrimStartAndEndInline();
			EDirLabPhase Phase;
			if (!DirLab::ParsePhase(Word, Phase)) { S.Error(Arg.Line, TEXT("phases has an unknown phase '") + Word + TEXT("' (calm, tense, combat, post)")); return; }
			const int32 Bit = 1 << static_cast<int32>(Phase);
			if (Mask & Bit) { S.Error(Arg.Line, TEXT("phases lists '") + Word + TEXT("' twice")); return; }
			Mask |= Bit;
		}
		if (Mask == 0) { S.Error(Arg.Line, TEXT("phases must list at least one phase")); return; }
		OutMask = Mask;
	}

	void ParsePacing(const FNodeLangDecl& Decl, FDirLabDirectorConfig& Config, const FSink& S)
	{
		if (Config.Pacing.bDeclared) { S.Error(Decl.Line, TEXT("pacing(...) may appear at most once")); return; }
		FDirLabPacingDef& Def = Config.Pacing;
		Def.bDeclared = true;
		Def.SourceLine = Decl.Line;
		Walk(Decl, Def, S, [&S](FDirLabPacingDef& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("low")) Number(A, D.Low, 0.0, 1.0, false, S);
			else if (N == TEXT("high")) Number(A, D.High, 0.0, 1.0, false, S);
			else if (N == TEXT("hold_down")) Time(A, D.HoldDown, S);
			else if (N == TEXT("post")) Time(A, D.Post, S);
			else if (N == TEXT("rise_half_life")) Time(A, D.RiseHalfLife, S);
			else if (N == TEXT("fall_half_life")) Time(A, D.FallHalfLife, S);
			else return false;
			return true;
		});
		if (!(Def.Low < Def.High)) S.Error(Decl.Line, TEXT("pacing requires 0 <= low < high <= 1"));
	}

	void ParseBudget(const FNodeLangDecl& Decl, FDirLabBudgetDef& Out, const FSink& S)
	{
		bool bHasCategory = false;
		bool bHasPhase = false;
		bool bHasSeconds = false;
		bool bHasWindow = false;
		Walk(Decl, Out, S, [&](FDirLabBudgetDef& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("category"))
			{
				if (A.Value.Kind != ENodeLangValueKind::Ident || !DirLab::IsKnownCategory(FName(*A.Value.Text))) S.Error(A.Line, TEXT("argument 'category' must be one of: story, squad, combat, ambient"));
				else { D.Category = FName(*A.Value.Text); bHasCategory = true; }
			}
			else if (N == TEXT("phase"))
			{
				if (A.Value.Kind != ENodeLangValueKind::Ident || !DirLab::ParsePhase(A.Value.Text, D.Phase)) S.Error(A.Line, TEXT("argument 'phase' must be one of: calm, tense, combat, post"));
				else bHasPhase = true;
			}
			else if (N == TEXT("seconds")) bHasSeconds = Number(A, D.Seconds, 0.0, 1e300, true, S) || bHasSeconds;
			else if (N == TEXT("window")) bHasWindow = Number(A, D.Window, 0.0, 1e300, true, S) || bHasWindow;
			else return false;
			return true;
		});
		if (!bHasCategory) S.Error(Decl.Line, TEXT("budget requires argument 'category'"));
		if (!bHasPhase) S.Error(Decl.Line, TEXT("budget requires argument 'phase'"));
		if (!bHasSeconds) S.Error(Decl.Line, TEXT("budget requires argument 'seconds'"));
		if (!bHasWindow) S.Error(Decl.Line, TEXT("budget requires argument 'window'"));
	}

	/** meta(name: emotion, values: "calm, nervous") - a tag key of the vocabulary. */
	void ParseMeta(const FNodeLangDecl& Decl, FDirLabDirectorConfig& Config, const FSink& S)
	{
		FDirLabMetaDef Def;
		Def.SourceLine = Decl.Line;
		bool bHasName = false;
		Walk(Decl, Def, S, [&](FDirLabMetaDef& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("name"))
			{
				if ((A.Value.Kind != ENodeLangValueKind::Ident && A.Value.Kind != ENodeLangValueKind::String) || !IsIdentifier(A.Value.Text)) { S.Error(A.Line, TEXT("argument 'name' must be an identifier")); return true; }
				D.Name = FName(*A.Value.Text);
				bHasName = true;
			}
			else if (N == TEXT("values"))
			{
				if (A.Value.Kind != ENodeLangValueKind::String) { S.Error(A.Line, TEXT("argument 'values' must be a string: \"a, b, c\"")); return true; }
				TArray<FString> Parts;
				A.Value.Text.ParseIntoArray(Parts, TEXT(","));
				for (FString& Part : Parts) { Part.TrimStartAndEndInline(); if (!Part.IsEmpty()) D.Values.AddUnique(Part); }
				if (D.Values.IsEmpty()) S.Error(A.Line, TEXT("argument 'values' lists no value"));
			}
			else return false;
			return true;
		});
		if (!bHasName) { S.Error(Decl.Line, TEXT("meta requires argument 'name'")); return; }
		if (Config.FindMeta(Def.Name)) { S.Error(Decl.Line, TEXT("duplicate meta '") + Def.Name.ToString() + TEXT("'")); return; }
		Config.Metas.Add(MoveTemp(Def));
	}

	void ParseCategory(const FNodeLangDecl& Decl, FDirLabDirectorConfig& Config, const FSink& S)
	{
		FDirLabCategoryDef Def;
		Def.SourceLine = Decl.Line;
		bool bHasName = false;
		Walk(Decl, Def, S, [&](FDirLabCategoryDef& D, const FNodeLangArg& A)
		{
			const FString& N = A.Name;
			if (N == TEXT("name"))
			{
				if (A.Value.Kind != ENodeLangValueKind::Ident && A.Value.Kind != ENodeLangValueKind::String) { S.Error(A.Line, TEXT("argument 'name' must be an identifier")); return true; }
				D.Name = FName(*A.Value.Text);
				bHasName = true;
				if (!DirLab::IsKnownCategory(D.Name)) S.Error(A.Line, TEXT("unknown category '") + A.Value.Text + TEXT("' (story, squad, combat, ambient)"));
			}
			else if (N == TEXT("channel"))
			{
				if (A.Value.Kind != ENodeLangValueKind::Ident || !IsIdentifier(A.Value.Text)) S.Error(A.Line, TEXT("argument 'channel' must be a channel name"));
				else { D.Channel = FName(*A.Value.Text); D.bHasChannel = true; }
			}
			else if (N == TEXT("priority")) D.bHasPriority = Integer(A, D.Priority, MIN_int32, S);
			else if (N == TEXT("expire")) D.bHasExpire = Time(A, D.Expire, S);
			else if (N == TEXT("hear")) D.bHasHear = Time(A, D.Hear, S);
			else if (N == TEXT("phases")) ParsePhases(A, D.PhaseMask, S);
			else return false;
			return true;
		});
		if (!bHasName) { S.Error(Decl.Line, TEXT("category requires argument 'name'")); return; }
		if (Config.FindCategory(Def.Name)) { S.Error(Decl.Line, TEXT("duplicate category '") + Def.Name.ToString() + TEXT("'")); return; }
		Config.Categories.Add(MoveTemp(Def));
	}

	template <typename TDef>
	TDef* AddNamed(TArray<TDef>& Defs, const FNodeLangDecl& Decl, const FSink& S)
	{
		const FName Name(*Decl.Name);
		if (!IsIdentifier(Decl.Name)) S.Error(Decl.Line, TEXT("name must be an identifier"));
		if (Defs.ContainsByPredicate([Name](const TDef& D) { return D.Name == Name; })) { S.Error(Decl.Line, TEXT("duplicate name '") + Decl.Name + TEXT("'")); return nullptr; }
		TDef& Def = Defs.AddDefaulted_GetRef();
		Def.Name = Name;
		Def.SourceLine = Decl.Line;
		return &Def;
	}

	void ParseDecl(const FNodeLangDecl& Decl, FDirLabDirectorConfig& Config, bool& bHasDirector, TSet<FString>& Names, const FSink& S)
	{
		if (Decl.Kind == ENodeLangDeclKind::Anonymous && Decl.Callee == TEXT("director"))
		{
			if (bHasDirector) { S.Error(Decl.Line, TEXT("director(...) may appear at most once")); return; }
			bHasDirector = true;
			ParseDirector(Decl, Config.Settings, S);
			return;
		}
		if (Decl.Kind == ENodeLangDeclKind::Anonymous && Decl.Callee == TEXT("fact")) { ParseFact(Decl, Config, S); return; }
		if (Decl.Kind == ENodeLangDeclKind::Anonymous && Decl.Callee == TEXT("category")) { ParseCategory(Decl, Config, S); return; }
		if (Decl.Kind == ENodeLangDeclKind::Anonymous && Decl.Callee == TEXT("meta")) { ParseMeta(Decl, Config, S); return; }
		if (Decl.Kind == ENodeLangDeclKind::Anonymous && Decl.Callee == TEXT("pacing")) { ParsePacing(Decl, Config, S); return; }
		if (Decl.Kind != ENodeLangDeclKind::Node || Decl.Body.bPresent)
		{
			S.Error(Decl.Line, TEXT("expected director(...) or '<name> = channel|pool|profile|speaker(...)'"));
			return;
		}
		if (Names.Contains(Decl.Name)) { S.Error(Decl.Line, TEXT("duplicate name '") + Decl.Name + TEXT("'")); return; }
		Names.Add(Decl.Name);
		if (Decl.Callee == TEXT("channel")) { if (FDirLabChannelDef* D = AddNamed(Config.Channels, Decl, S)) ParseChannel(Decl, *D, S); }
		else if (Decl.Callee == TEXT("pool")) { if (FDirLabPoolDef* D = AddNamed(Config.Pools, Decl, S)) ParsePool(Decl, *D, S); }
		else if (Decl.Callee == TEXT("profile")) { if (FDirLabProfileDef* D = AddNamed(Config.Profiles, Decl, S)) ParseProfile(Decl, *D, S); }
		else if (Decl.Callee == TEXT("speaker")) { if (FDirLabSpeakerDef* D = AddNamed(Config.Speakers, Decl, S)) ParseSpeaker(Decl, *D, S); }
		else if (Decl.Callee == TEXT("budget")) { if (FDirLabBudgetDef* D = AddNamed(Config.Budgets, Decl, S)) ParseBudget(Decl, *D, S); }
		else S.Error(Decl.Line, TEXT("unknown declaration '") + Decl.Callee + TEXT("'"));
	}
}

FNodeLangTypeDesc FDirLabFactDef::ToNodeLangType() const
{
	switch (Type)
	{
	case EDirLabFactType::Bool: return FNodeLangTypeDesc::Of(ENodeLangExprType::Bool, bOptional);
	case EDirLabFactType::Number: return FNodeLangTypeDesc::Of(ENodeLangExprType::Number, bOptional);
	case EDirLabFactType::String: return FNodeLangTypeDesc::Of(ENodeLangExprType::String, bOptional);
	default: return FNodeLangTypeDesc::Of(ENodeLangExprType::Name, bOptional);
	}
}

bool DirLab::ParsePhase(const FString& Word, EDirLabPhase& Out)
{
	static const TCHAR* Words[] = {TEXT("calm"), TEXT("tense"), TEXT("combat"), TEXT("post")};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		if (Word == Words[Index]) { Out = static_cast<EDirLabPhase>(Index); return true; }
	}
	return false;
}

bool DirLab::IsKnownCategory(FName Category)
{
	static const FName Known[] = {FName(TEXT("story")), FName(TEXT("squad")), FName(TEXT("combat")), FName(TEXT("ambient"))};
	for (const FName& Name : Known) if (Name == Category) return true;
	return false;
}

namespace FDirLabConfigFrontEnd
{
	/** `$intensity` is the one built-in fact; pacing-dependent declarations are rejected without `pacing(...)`. */
	void ApplyPacingRules(FDirLabDirectorConfig& Config, const FSink& S)
	{
		if (Config.Pacing.bDeclared)
		{
			// Owned by the director, never persisted, readable by every expression.
			if (Config.FindFact(TEXT("intensity"))) S.Error(Config.Pacing.SourceLine, TEXT("fact 'intensity' is built in when pacing(...) is declared"));
			else
			{
				FDirLabFactDef& Intensity = Config.Facts.AddDefaulted_GetRef();
				Intensity.Name = TEXT("intensity");
				Intensity.Type = EDirLabFactType::Number;
				Intensity.SourceLine = Config.Pacing.SourceLine;
			}
			return;
		}
		for (const FDirLabCategoryDef& Category : Config.Categories)
		{
			if (Category.PhaseMask != 0) S.Error(Category.SourceLine, TEXT("category '") + Category.Name.ToString() + TEXT("': phases requires a pacing(...) declaration"));
		}
		for (const FDirLabBudgetDef& Budget : Config.Budgets)
		{
			S.Error(Budget.SourceLine, TEXT("budget '") + Budget.Name.ToString() + TEXT("' requires a pacing(...) declaration"));
		}
	}
}


FDirLabConfigCompileResult DirLabCompileDirectorConfig(TConstArrayView<uint8> Utf8, const FString& File)
{
	using namespace FDirLabConfigFrontEnd;
	FDirLabConfigCompileResult Result;
	FNodeLangDocument Document;
	const bool bParsed = FNodeLang::Parse(Utf8, File, Document, Result.Diagnostics);
	if (!bParsed || !FNodeLang::CheckHeader(Document, FNodeLangHeaderRule(TEXT("directorlab.config")), File, Result.Diagnostics)) return Result;
	const FSink Sink{File, Result.Diagnostics};
	bool bHasDirector = false;
	TSet<FString> Names;
	for (const FNodeLangDecl& Decl : Document.Decls) ParseDecl(Decl, Result.Config, bHasDirector, Names, Sink);
	for (const FDirLabCategoryDef& Category : Result.Config.Categories)
	{
		if (Category.bHasChannel && !Result.Config.FindChannel(Category.Channel))
		{
			Sink.Error(Category.SourceLine, TEXT("category '") + Category.Name.ToString() + TEXT("': unknown channel '") + Category.Channel.ToString() + TEXT("'"));
		}
	}
	ApplyPacingRules(Result.Config, Sink);
	FNodeLangEnvironment Environment;
	FDirLabEnvironmentInfo EnvironmentInfo;
	if (!Result.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Severity == ENodeLangSeverity::Error; })
		&& DirLabBuildEnvironment(Result.Config, Environment, EnvironmentInfo, Result.Diagnostics))
	{
		for (FDirLabChannelDef& Channel : Result.Config.Channels)
		{
			if (Channel.Hold.Source.IsEmpty()) continue;
			const FString Source = Channel.Hold.Source;
			TArray<FNodeLangExprDiagnostic> ExprDiagnostics;
			if (NodeLangCompileExpr(Source, Environment, Channel.Hold, ExprDiagnostics)
				&& Channel.Hold.ResultType == ENodeLangExprType::Bool && !Channel.Hold.bResultOptional) continue;
			for (const FNodeLangExprDiagnostic& Diagnostic : ExprDiagnostics)
			{
				Sink.Error(Channel.SourceLine, FString::Printf(TEXT("hold '%s': NLX%04d at column %d: %s"),
					*Source, Diagnostic.Code, Diagnostic.Offset + 1, *Diagnostic.Message));
			}
			if (ExprDiagnostics.IsEmpty()) Sink.Error(Channel.SourceLine, TEXT("hold must produce a non-optional bool"));
			Channel.Hold = FNodeLangExpr();
		}
	}
	Result.bOk = !Result.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Severity == ENodeLangSeverity::Error; });
	return Result;
}

namespace FDirLabConfigValidate
{
	int32 ArgLine(const FDirLabNodeEntry& Node, const TCHAR* Arg)
	{
		const int32* Line = Node.Rules.ArgLines.Find(FName(Arg));
		return Line ? *Line : Node.SourceLine;
	}

	void Add(TArray<FNodeLangDiagnostic>& Out, const FString& File, int32 Line, const FString& Message)
	{
		FNodeLangDiagnostic& D = Out.AddDefaulted_GetRef();
		D.File = File;
		D.Line = FMath::Max(1, Line);
		D.ByteColumn = 1;
		D.Message = Message;
	}

	bool BodyHasSequence(const FDirLabScript& Script, int32 NodeIndex)
	{
		const int32 First = Script.Nodes[NodeIndex].FirstStep;
		const int32 Last = Script.Nodes.IsValidIndex(NodeIndex + 1) ? Script.Nodes[NodeIndex + 1].FirstStep : Script.Steps.Num();
		for (int32 I = First; I < Last && Script.Steps.IsValidIndex(I); ++I)
		{
			if (Script.Steps[I].Type == EDirLabStepType::Command && Script.Steps[I].Name == TEXT("sequence")) return true;
		}
		return false;
	}

	void CollectSpeakers(const FDirLabScript& Script, int32 NodeIndex, TSet<int32>& OutLines)
	{
		const int32 First = Script.Nodes[NodeIndex].FirstStep;
		const int32 Last = Script.Nodes.IsValidIndex(NodeIndex + 1) ? Script.Nodes[NodeIndex + 1].FirstStep : Script.Steps.Num();
		for (int32 I = First; I < Last && Script.Steps.IsValidIndex(I); ++I)
		{
			const FDirLabStep& Step = Script.Steps[I];
			if (Step.Type == EDirLabStepType::Line) OutLines.Add(Step.Index);
			if (Step.Type == EDirLabStepType::Choice)
				for (int32 O = 0; O < Step.Count && Script.Options.IsValidIndex(Step.Index + O); ++O) OutLines.Add(Script.Options[Step.Index + O].LineIndex);
		}
	}
}

bool DirLabValidateScript(const FDirLabScript& Script, const FDirLabDirectorConfig& Config, const FString& File, TArray<FNodeLangDiagnostic>& OutDiagnostics)
{
	using namespace FDirLabConfigValidate;
	const int32 Before = OutDiagnostics.Num();
	for (int32 Index = 0; Index < Script.Nodes.Num(); ++Index)
	{
		const FDirLabNodeEntry& Node = Script.Nodes[Index];
		const FDirLabRuleHeaders& R = Node.Rules;
		const FString Rule = TEXT("rule '") + Node.Title.ToString() + TEXT("': ");
		if (!R.Channel.IsNone() && !Config.FindChannel(R.Channel)) Add(OutDiagnostics, File, ArgLine(Node, TEXT("channel")), Rule + TEXT("unknown channel '") + R.Channel.ToString() + TEXT("'"));
		if (!R.Category.IsNone() && !DirLab::IsKnownCategory(R.Category)) Add(OutDiagnostics, File, ArgLine(Node, TEXT("category")), Rule + TEXT("unknown category '") + R.Category.ToString() + TEXT("' (story, squad, combat, ambient)"));
		if (!R.Pool.IsNone() && !Config.FindPool(R.Pool)) Add(OutDiagnostics, File, ArgLine(Node, TEXT("pool")), Rule + TEXT("unknown pool '") + R.Pool.ToString() + TEXT("'"));
		if (!R.Profile.IsNone())
		{
			const FDirLabProfileDef* Profile = Config.FindProfile(R.Profile);
			if (!Profile) Add(OutDiagnostics, File, ArgLine(Node, TEXT("profile")), Rule + TEXT("unknown profile '") + R.Profile.ToString() + TEXT("'"));
			else if (Profile->Camera == EDirLabCameraMode::Sequence && !BodyHasSequence(Script, Index))
				Add(OutDiagnostics, File, ArgLine(Node, TEXT("profile")), Rule + TEXT("profile '") + R.Profile.ToString() + TEXT("' uses camera: sequence but the body has no <<sequence>> command"));
		}
		TSet<int32> LineIndices;
		CollectSpeakers(Script, Index, LineIndices);
		TSet<FName> Reported;
		for (int32 LineIndex : LineIndices)
		{
			if (!Script.Lines.IsValidIndex(LineIndex)) continue;
			const FDirLabLine& Line = Script.Lines[LineIndex];
			if (Line.Speaker.IsNone() || Line.bIsOption || R.Roles.Contains(Line.Speaker) || Config.FindSpeaker(Line.Speaker) || Reported.Contains(Line.Speaker)) continue;
			Reported.Add(Line.Speaker);
			Add(OutDiagnostics, File, Line.SourceLine, Rule + TEXT("unknown speaker '") + Line.Speaker.ToString() + TEXT("'"));
		}
	}
	// A choice indexes Options[Index, Index + Count) at run time: a span outside the array is an error, not a skip.
	for (const FDirLabStep& Step : Script.Steps)
	{
		if (Step.Type == EDirLabStepType::Choice
			&& (Step.Index < 0 || Step.Count < 0 || static_cast<int64>(Step.Index) + Step.Count > Script.Options.Num()))
		{
			Add(OutDiagnostics, File, Step.SourceLine, FString::Printf(TEXT("choice options %d..%d are outside the script's %d options"),
				Step.Index, Step.Index + Step.Count, Script.Options.Num()));
		}
	}
	for (int32 Index = Before; Index < OutDiagnostics.Num(); ++Index) if (OutDiagnostics[Index].Severity == ENodeLangSeverity::Error) return false;
	return true;
}

bool DirLabValidateSubtitleCapacity(const FDirLabDirectorConfig& Config, int32 SubtitleRowPool, const FString& File, TArray<FNodeLangDiagnostic>& OutDiagnostics)
{
	int64 Total = 0;
	int32 Line = 1;
	for (const FDirLabChannelDef& Channel : Config.Channels) { Total += Channel.Slots; Line = FMath::Max(Line, Channel.SourceLine); }
	if (Total <= SubtitleRowPool) return true;
	FDirLabConfigValidate::Add(OutDiagnostics, File, Line, FString::Printf(TEXT("sum of channel slots (%lld) exceeds the subtitle row pool (%d)"), Total, SubtitleRowPool));
	return false;
}
