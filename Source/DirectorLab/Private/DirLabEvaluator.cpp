// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// UDirLabSubsystem: expression evaluation - fact slots, function providers, the live environment hash -
// and the fact facade.
#include "DirLabSubsystem.h"

#include "DirLabConversation.h"
#include "DirLabCore.h"
#include "DirLabSettings.h"
#include "DirLabEnvironment.h"
#include "DirLabFunctionProvider.h"
#include "DirLabProviderWatch.h"
#include "GameFramework/Actor.h"

namespace DirLabSubsystemPrivate
{
	FNodeLangExprValue FactValue(const FDirLabFactDef& Definition, const FDirLabFact* Fact,
		FDirLabStringIds& Strings)
	{
		FNodeLangExprValue Result;
		if (!Fact && Definition.bOptional) { Result.Type = ENodeLangExprType::None; return Result; }
		const FDirLabFactValue* Value = Fact ? &Fact->Value : nullptr;
		switch (Definition.Type)
		{
		case EDirLabFactType::Bool:
			Result.Type = ENodeLangExprType::Bool; Result.B = Value ? Value->bBool : false; break;
		case EDirLabFactType::Number:
			Result.Type = ENodeLangExprType::Number; Result.N = Value ? Value->Number : 0.0; break;
		case EDirLabFactType::String:
			// An unset fact reads as the type's zero (empty text), like a slot fact.
			Result.Type = ENodeLangExprType::String; Result.Id = Strings.Id(Value ? Value->String : FString()); break;
		case EDirLabFactType::Name:
			Result.Type = ENodeLangExprType::Name; Result.Id = Strings.Id(Value ? Value->String : FName(NAME_None).ToString(), ESearchCase::IgnoreCase); break;
		}
		return Result;
	}

	class FCallee final : public INodeLangExprCallee
	{
	public:
		FCallee(const UDirLabSubsystem& InOwner, const FDirLabDirectorConfig& InConfig, const UDirLabFactStore& InFacts, IDirLabHost* InHost,
			TConstArrayView<FName> InScopes, FDirLabStringIds& InStrings)
			: Owner(InOwner), Config(InConfig), Facts(InFacts), Host(InHost), Scopes(InScopes), Strings(InStrings) {}

		virtual bool Call(int32 FunctionId, TConstArrayView<FNodeLangExprValue> Args,
			TConstArrayView<FString> ProgramStrings, TConstArrayView<TWeakObjectPtr<UObject>> Refs,
			FNodeLangExprValue& Out) override
		{
			if (Config.Facts.IsValidIndex(FunctionId))
			{
				const FDirLabFactDef& Definition = Config.Facts[FunctionId];
				FName Scope = NAME_None;
				if (Args.Num() > 1 && Args[1].Type == ENodeLangExprType::Ref && Scopes.IsValidIndex(Args[1].Id)) Scope = Scopes[Args[1].Id];
				Out = FactValue(Definition, Facts.Find(Definition.Name, Scope), Strings);
				return true;
			}
			if (FunctionId == DirLabHasFunctionId(Config))
			{
				if (Args.Num() != 1 || !ProgramStrings.IsValidIndex(Args[0].Id)) return false;
				Out.Type = ENodeLangExprType::Bool;
				Out.B = Facts.HasPrefix(FName(*ProgramStrings[Args[0].Id]), NAME_None);
				return true;
			}
			// The provider that declared the function evaluates it.
			const TArray<FDirLabFunctionBinding>& Bindings = Owner.GetFunctionBindings();
			const int32 Local = FunctionId - DirLabProviderFunctionBase(Config);
			if (!Bindings.IsValidIndex(Local) || !Bindings[Local].Provider) return false;
			const FDirLabFunctionBinding& Binding = Bindings[Local];
			FDirLabFunctionCall Call;
			Call.World = Owner.GetWorld();
			Call.Args = Args;
			Call.ProgramStrings = ProgramStrings;
			Call.Refs = Refs;
			switch (Binding.Provider->EvaluateFunction(Binding.Index, Call, Out))
			{
			case EDirLabFunctionResult::Ok: return true;
			case EDirLabFunctionResult::Failed: return false;
			case EDirLabFunctionResult::NotImplemented: break;
			}
			// Legacy: a provider that only declares, evaluated by the game host with the provider-relative index.
			if (Host && Host->EvaluateFunction(Binding.Index, Args, ProgramStrings, Refs, Out)) return true;
			Owner.ReportUnevaluatedFunction(Binding, Host != nullptr);
			return false;
		}

	private:
		const UDirLabSubsystem& Owner;
		const FDirLabDirectorConfig& Config;
		const UDirLabFactStore& Facts;
		IDirLabHost* Host;
		TConstArrayView<FName> Scopes;
		FDirLabStringIds& Strings;
	};
}

ENodeLangEvalStatus UDirLabSubsystem::EvaluateExpression(const FNodeLangExpr& Expression,
	TConstArrayView<FName> EnvironmentRoles, const FDirLabTriggerRequest* Request, const FDirLabRuleId& Rule,
	FNodeLangExprValue& Out, int32& OutErrorOffset, FString* OutText)
{
	// No condition written is "true"; a written one that cannot run (unknown bytecode, never compiled) is an error,
	// never "always true".
	if (!Expression.IsSet()) { Out.Type = ENodeLangExprType::Bool; Out.B = true; OutErrorOffset = INDEX_NONE; return ENodeLangEvalStatus::Ok; }
	if (!Expression.IsValid())
	{
		OutErrorOffset = 0;
		if (Director) Director->TraceExpressionError(Rule, Expression, ENodeLangEvalStatus::BadProgram, OutErrorOffset);
		return ENodeLangEvalStatus::BadProgram;
	}
	const FDirLabDirectorConfig* Config = GetDirectorConfig();
	if (!Config || !FactStore) { OutErrorOffset = 0; return ENodeLangEvalStatus::BadProgram; }
	// The fact slots come from the store's cache (rebuilt only when a fact changed); only text ids are mapped to
	// this program's string table here. Inline storage: no heap allocation for a typical evaluation.
	FDirLabStringIds Strings(Expression.Strings, FactStore->GetSlotCache().Texts);
	TArray<FNodeLangExprValue, TInlineAllocator<64>> Slots;
	FactStore->BuildSlots(Strings, Slots);
	TArray<TWeakObjectPtr<UObject>, TInlineAllocator<8>> Refs;
	TArray<FName, TInlineAllocator<8>> Scopes;
	for (FName Role : EnvironmentRoles)
	{
		const TWeakObjectPtr<AActor>* Actor = Request ? Request->Roles.Find(Role) : nullptr;
		Refs.Add(Actor ? TWeakObjectPtr<UObject>(Actor->Get()) : TWeakObjectPtr<UObject>());
		const FName* Speaker = Request ? Request->RoleSpeakerIds.Find(Role) : nullptr;
		Scopes.Add(Speaker ? *Speaker : Role);
		FNodeLangExprValue& Slot = Slots.AddDefaulted_GetRef();
		Slot.Type = ENodeLangExprType::Ref;
		Slot.Id = Refs.Num() - 1;
	}
	TArray<FNodeLangExprValue, TInlineAllocator<32>> Stack;
	Stack.SetNum(FMath::Max(1, Expression.MaxStack));
	DirLabSubsystemPrivate::FCallee Callee(*this, *Config, *FactStore, GetHost(), Scopes, Strings);
	FNodeLangEvalContext Context;
	Context.Slots = Slots;
	Context.Refs = Refs;
	Context.Callee = &Callee;
	Context.Stack = Stack;
	// The environment that runs now (config + roles + the registered providers), not the program's own hash: after a
	// provider change an old program is refused (BadProgram) instead of calling whatever function has its id now.
	// NodeLang API 2.3: the enforcing overload also refuses undeclared function ids and provider values of
	// another type than declared.
	Context.ExtraStringCount = FDirLabStringIds::MaxExtra;
	const FNodeLangEnvironment* Environment = GetLiveEnvironment(EnvironmentRoles);
	ENodeLangEvalStatus Status = ENodeLangEvalStatus::BadProgram;
	if (Environment) Status = NodeLangEvaluate(Expression, *Environment, Context, Out, OutErrorOffset);
	else OutErrorOffset = 0;
	if (Status != ENodeLangEvalStatus::Ok && Director) Director->TraceExpressionError(Rule, Expression, Status, OutErrorOffset);
	if (OutText && Status == ENodeLangEvalStatus::Ok && (Out.Type == ENodeLangExprType::String || Out.Type == ENodeLangExprType::Name))
	{
		const FString* Text = Strings.Text(Out.Id);
		*OutText = Text ? *Text : FString();
	}
	return Status;
}

void UDirLabSubsystem::RefreshEnvironmentCache(const FDirLabDirectorConfig& Config) const
{
	// One cache per config generation and provider generation (a provider registered or removed at runtime).
	const uint64 Stamp = (static_cast<uint64>(Director->GetConfigGeneration()) << 32) | DirLabProviderGeneration();
	if (Stamp == EnvironmentHashStamp) return;
	LiveEnvironments.Reset();
	EnvironmentHashStamp = Stamp;
	bEnvironmentErrorLogged = false;
	FunctionBindings.Reset();
	ReportedFunctions.Reset();
	FNodeLangEnvironment Environment;
	FDirLabEnvironmentInfo Info;
	TArray<FNodeLangDiagnostic> Diagnostics;
	DirLabBuildEnvironment(Config, TConstArrayView<FName>(), Environment, Info, Diagnostics, &FunctionBindings);
}

const TArray<FDirLabFunctionBinding>& UDirLabSubsystem::GetFunctionBindings() const
{
	if (const FDirLabDirectorConfig* Config = GetDirectorConfig()) RefreshEnvironmentCache(*Config);
	return FunctionBindings;
}

void UDirLabSubsystem::ReportUnevaluatedFunction(const FDirLabFunctionBinding& Binding, bool bHasHost) const
{
	// A condition that calls a function nobody evaluates is never silently false: one error per function.
	if (ReportedFunctions.Contains(Binding.Name)) return;
	ReportedFunctions.Add(Binding.Name);
	UE_LOG(LogDirLab, Error, TEXT("DirectorLab: function '%s' (provider %s) is not evaluated: the provider does not implement EvaluateFunction%s; every condition that calls it is false"),
		*Binding.Name.ToString(), Binding.Provider ? *Binding.Provider->GetProviderId().ToString() : TEXT("?"),
		bHasHost ? TEXT(" and the host's EvaluateFunction failed") : TEXT(" and no host is registered"));
}

const FNodeLangEnvironment* UDirLabSubsystem::GetLiveEnvironment(TConstArrayView<FName> Roles) const
{
	const FDirLabDirectorConfig* Config = GetDirectorConfig();
	if (!Config) return nullptr;
	RefreshEnvironmentCache(*Config);
	uint32 Key = 0x9e3779b9u;
	for (const FName Role : Roles) Key = HashCombine(Key, GetTypeHash(Role));
	if (const TSharedPtr<FNodeLangEnvironment>* Cached = LiveEnvironments.Find(Key)) return Cached->Get();
	TSharedPtr<FNodeLangEnvironment> Environment = MakeShared<FNodeLangEnvironment>();
	FDirLabEnvironmentInfo Info;
	TArray<FNodeLangDiagnostic> Diagnostics;
	// A broken environment (no provider, a clash) is cached as null: every expression fails loudly (BadProgram).
	if (!DirLabBuildEnvironment(*Config, Roles, *Environment, Info, Diagnostics))
	{
		Environment.Reset();
		if (!bEnvironmentErrorLogged)
		{
			bEnvironmentErrorLogged = true;
			UE_LOG(LogDirLab, Error, TEXT("DirectorLab: the expression environment cannot be built now (%s); every condition fails until it can"),
				Diagnostics.IsEmpty() ? TEXT("unknown") : *Diagnostics[0].Message);
		}
	}
	LiveEnvironments.Add(Key, Environment);
	return Environment.Get();
}

bool UDirLabSubsystem::SetExpressionFact(FName Name, const FNodeLangExpr& Expression,
	const FNodeLangExprValue& Value, FString& OutError, const FString* ResolvedText)
{
	const FString* Text = Expression.Strings.IsValidIndex(Value.Id) ? &Expression.Strings[Value.Id] : ResolvedText;
	const FDirLabFactDef* Definition = GetDirectorConfig() ? GetDirectorConfig()->FindFact(Name) : nullptr;
	if (!Definition) { OutError = TEXT("fact is not declared: ") + Name.ToString(); return false; }
	FDirLabFactValue Converted;
	switch (Value.Type)
	{
	case ENodeLangExprType::Bool: Converted = FDirLabFactValue::MakeBool(Value.B); break;
	case ENodeLangExprType::Number: Converted = FDirLabFactValue::MakeNumber(Value.N); break;
	case ENodeLangExprType::String:
		if (!Text) { OutError = TEXT("invalid expression string result"); return false; }
		Converted = FDirLabFactValue::MakeString(*Text); break;
	case ENodeLangExprType::Name:
		if (!Text) { OutError = TEXT("invalid expression name result"); return false; }
		Converted = FDirLabFactValue::MakeName(FName(**Text)); break;
	default: OutError = TEXT("expression result cannot be stored as a fact"); return false;
	}
	return GetFactStore()->Set(Name, NAME_None, Converted, Now, static_cast<float>(Definition->Ttl), Definition->bPersist, OutError);
}

bool UDirLabSubsystem::SetValue(FName Name, const FDirLabValue& Value, FString* OutError)
{
	FString LocalError;
	const FDirLabFactDef* Definition = GetDirectorConfig() ? GetDirectorConfig()->FindFact(Name) : nullptr;
	if (!Definition) { LocalError = TEXT("fact is not declared: ") + Name.ToString(); if (OutError) *OutError = LocalError; return false; }
	FDirLabFactValue FactValue;
	switch (Value.Type)
	{
	case FDirLabValue::EType::Bool: FactValue = FDirLabFactValue::MakeBool(Value.B); break;
	case FDirLabValue::EType::Number: FactValue = FDirLabFactValue::MakeNumber(Value.N); break;
	case FDirLabValue::EType::String: FactValue = FDirLabFactValue::MakeString(Value.S); break;
	case FDirLabValue::EType::Name: FactValue = FDirLabFactValue::MakeName(FName(*Value.S)); break;
	default: LocalError = TEXT("none cannot be assigned to a fact"); if (OutError) *OutError = LocalError; return false;
	}
	const bool bOk = GetFactStore()->Set(Name, NAME_None, FactValue, Now, static_cast<float>(Definition->Ttl), Definition->bPersist, LocalError);
	if (OutError) *OutError = LocalError;
	return bOk;
}

bool UDirLabSubsystem::SetBoolFact(FName Name, bool bValue) { return SetValue(Name, FDirLabValue::Bool(bValue)); }

bool UDirLabSubsystem::SetNumberFact(FName Name, double Value) { return SetValue(Name, FDirLabValue::Number(Value)); }

bool UDirLabSubsystem::SetStringFact(FName Name, const FString& Value)
{
	// A name-typed fact takes the text as a name; a string-typed one as a string.
	const FDirLabFactDef* Definition = GetDirectorConfig() ? GetDirectorConfig()->FindFact(Name) : nullptr;
	return SetValue(Name, Definition && Definition->Type == EDirLabFactType::Name ? FDirLabValue::Name(FName(*Value)) : FDirLabValue::String(Value));
}

bool UDirLabSubsystem::GetBoolFact(FName Name, bool& bOutValue) const
{
	const FDirLabFact* Fact = FactStore ? FactStore->Find(Name, NAME_None) : nullptr;
	bOutValue = Fact && Fact->Value.Kind == EDirLabFactKind::Bool && Fact->Value.bBool;
	return Fact && Fact->Value.Kind == EDirLabFactKind::Bool;
}

bool UDirLabSubsystem::GetNumberFact(FName Name, double& OutValue) const
{
	const FDirLabFact* Fact = FactStore ? FactStore->Find(Name, NAME_None) : nullptr;
	OutValue = Fact && Fact->Value.Kind == EDirLabFactKind::Number ? Fact->Value.Number : 0.0;
	return Fact && Fact->Value.Kind == EDirLabFactKind::Number;
}

bool UDirLabSubsystem::GetStringFact(FName Name, FString& OutValue) const
{
	const FDirLabFact* Fact = FactStore ? FactStore->Find(Name, NAME_None) : nullptr;
	const bool bText = Fact && (Fact->Value.Kind == EDirLabFactKind::String || Fact->Value.Kind == EDirLabFactKind::Name);
	OutValue = bText ? Fact->Value.String : FString();
	return bText;
}

bool UDirLabSubsystem::SetFact(FName Key, FName Scope, const FDirLabFactValue& Value, float Ttl, bool bPersist, FString& OutError)
{
	return GetFactStore()->Set(Key, Scope, Value, Now, Ttl, bPersist, OutError);
}
