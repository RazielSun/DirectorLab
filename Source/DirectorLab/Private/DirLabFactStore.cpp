// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabFactStore.h"

FDirLabValue FDirLabFactValue::ToValue() const
{
	switch (Kind)
	{
	case EDirLabFactKind::Bool: return FDirLabValue::Bool(bBool);
	case EDirLabFactKind::Number: return FDirLabValue::Number(Number);
	case EDirLabFactKind::String: return FDirLabValue::String(String);
	default: return FDirLabValue::Name(FName(*String));
	}
}

void UDirLabFactStore::Configure(const FDirLabDirectorConfig& Config)
{
	Facts.Reset();
	++Generation;
	Definitions = Config.Facts;
	SlotValues.SetNum(Definitions.Num());
	PresentSlots.Init(false, Definitions.Num());
	for (int32 Index = 0; Index < Definitions.Num(); ++Index)
	{
		switch (Definitions[Index].Type)
		{
		case EDirLabFactType::Bool: SlotValues[Index] = FDirLabFactValue::MakeBool(false); break;
		case EDirLabFactType::Number: SlotValues[Index] = FDirLabFactValue::MakeNumber(0.0); break;
		case EDirLabFactType::String: SlotValues[Index] = FDirLabFactValue::MakeString(FString()); break;
		case EDirLabFactType::Name: SlotValues[Index] = FDirLabFactValue::MakeName(NAME_None); break;
		}
	}
}

const FDirLabFactDef* UDirLabFactStore::FindDefinition(FName Key) const
{
	return Definitions.FindByPredicate([Key](const FDirLabFactDef& Definition) { return Definition.Name == Key; });
}

bool UDirLabFactStore::MatchesDefinition(const FDirLabFactDef& Definition, const FDirLabFactValue& Value) const
{
	return (Definition.Type == EDirLabFactType::Bool && Value.Kind == EDirLabFactKind::Bool)
		|| (Definition.Type == EDirLabFactType::Number && Value.Kind == EDirLabFactKind::Number)
		|| (Definition.Type == EDirLabFactType::String && Value.Kind == EDirLabFactKind::String)
		|| (Definition.Type == EDirLabFactType::Name && Value.Kind == EDirLabFactKind::Name);
}

bool UDirLabFactStore::ValidateFact(const FDirLabFact& Fact, FString& OutError)
{
	if (Fact.Key.IsNone()) { OutError = TEXT("fact key is empty"); return false; }
	if (!Fact.Value.IsFinite()) { OutError = TEXT("fact value is not finite"); return false; }
	if (!FMath::IsFinite(Fact.SetTime)) { OutError = TEXT("fact set time is not finite"); return false; }
	if (!FMath::IsFinite(Fact.Ttl) || Fact.Ttl == 0.0f) { OutError = TEXT("fact ttl must be finite and non-zero (negative = none)"); return false; }
	if (Fact.bPersist && Fact.Ttl > 0.0f) { OutError = TEXT("a persistent fact cannot have a ttl"); return false; }
	return true;
}

bool UDirLabFactStore::Set(FName Key, FName Scope, const FDirLabFactValue& Value, double Now, float Ttl, bool bPersist, FString& OutError)
{
	const FDirLabFactDef* Definition = FindDefinition(Key);
	if (!Definition) { OutError = TEXT("fact is not declared: ") + Key.ToString(); return false; }
	if (!MatchesDefinition(*Definition, Value)) { OutError = TEXT("fact value type does not match declaration: ") + Key.ToString(); return false; }
	if (bPersist != Definition->bPersist) { OutError = TEXT("fact persistence does not match declaration: ") + Key.ToString(); return false; }
	if ((Ttl > 0.0f) != (Definition->Ttl > 0.0)) { OutError = TEXT("fact ttl does not match declaration: ") + Key.ToString(); return false; }
	FDirLabFact Fact;
	Fact.Key = Key;
	Fact.Scope = Scope;
	Fact.Value = Value;
	Fact.SetTime = Now;
	Fact.Ttl = Ttl;
	Fact.bPersist = bPersist;
	if (!ValidateFact(Fact, OutError)) return false;
	if (FDirLabFact* Existing = Facts.FindByPredicate([&](const FDirLabFact& F) { return F.Key == Key && F.Scope == Scope; })) *Existing = Fact;
	else Facts.Add(Fact);
	if (Scope.IsNone()) RefreshSlot(Key);
	OutError.Reset();
	return true;
}

bool UDirLabFactStore::ValidateDeclaredFact(const FDirLabFact& Fact, FString& OutError) const
{
	const FDirLabFactDef* Definition = FindDefinition(Fact.Key);
	if (!Definition) { OutError = TEXT("saved fact is not declared: ") + Fact.Key.ToString(); return false; }
	if (!MatchesDefinition(*Definition, Fact.Value)) { OutError = TEXT("saved fact type does not match declaration: ") + Fact.Key.ToString(); return false; }
	if (Fact.bPersist != Definition->bPersist) { OutError = TEXT("saved fact persistence does not match declaration: ") + Fact.Key.ToString(); return false; }
	if ((Fact.Ttl > 0.0f) != (Definition->Ttl > 0.0)) { OutError = TEXT("saved fact ttl does not match declaration: ") + Fact.Key.ToString(); return false; }
	return true;
}

const FDirLabFact* UDirLabFactStore::Find(FName Key, FName Scope) const
{
	return Facts.FindByPredicate([&](const FDirLabFact& F) { return F.Key == Key && F.Scope == Scope; });
}

bool UDirLabFactStore::HasPrefix(FName Prefix, FName Scope) const
{
	if (Prefix.IsNone()) return false;
	const FString Head = Prefix.ToString();
	const FString Dotted = Head + TEXT(".");
	for (const FDirLabFact& Fact : Facts)
	{
		if (Fact.Scope != Scope) continue;
		const FString Key = Fact.Key.ToString();
		if (Key.Equals(Head, ESearchCase::IgnoreCase) || Key.StartsWith(Dotted, ESearchCase::IgnoreCase)) return true;
	}
	return false;
}

void UDirLabFactStore::Expire(double Now)
{
	TArray<FName> Changed;
	Facts.RemoveAll([Now, &Changed](const FDirLabFact& F)
	{
		const bool bExpired = F.Ttl > 0.0f && Now >= F.SetTime + F.Ttl;
		if (bExpired && F.Scope.IsNone()) Changed.AddUnique(F.Key);
		return bExpired;
	});
	for (FName Key : Changed) RefreshSlot(Key);
}

void UDirLabFactStore::Clear(FName Key, FName Scope)
{
	Facts.RemoveAll([&](const FDirLabFact& F) { return F.Key == Key && F.Scope == Scope; });
	if (Scope.IsNone()) RefreshSlot(Key);
}

void UDirLabFactStore::GetPersistentSorted(TArray<FDirLabFact>& Out) const
{
	Out.Reset();
	for (const FDirLabFact& Fact : Facts) if (Fact.bPersist) Out.Add(Fact);
	Out.Sort([](const FDirLabFact& A, const FDirLabFact& B)
	{
		const int32 Key = A.Key.Compare(B.Key);
		return Key != 0 ? Key < 0 : A.Scope.Compare(B.Scope) < 0;
	});
}

void UDirLabFactStore::ReplacePersistent(const TArray<FDirLabFact>& NewFacts)
{
	Facts.RemoveAll([](const FDirLabFact& F) { return F.bPersist; });
	Facts.Append(NewFacts);
	for (const FDirLabFactDef& Definition : Definitions) RefreshSlot(Definition.Name);
}

void UDirLabFactStore::RefreshSlot(FName Key)
{
	++Generation;
	const int32 Index = Definitions.IndexOfByPredicate([Key](const FDirLabFactDef& Definition) { return Definition.Name == Key; });
	if (!Definitions.IsValidIndex(Index)) return;
	const FDirLabFact* Fact = Find(Key, NAME_None);
	PresentSlots[Index] = Fact != nullptr;
	if (Fact) { SlotValues[Index] = Fact->Value; return; }
	switch (Definitions[Index].Type)
	{
	case EDirLabFactType::Bool: SlotValues[Index] = FDirLabFactValue::MakeBool(false); break;
	case EDirLabFactType::Number: SlotValues[Index] = FDirLabFactValue::MakeNumber(0.0); break;
	case EDirLabFactType::String: SlotValues[Index] = FDirLabFactValue::MakeString(FString()); break;
	case EDirLabFactType::Name: SlotValues[Index] = FDirLabFactValue::MakeName(NAME_None); break;
	}
}

const FDirLabSlotCache& UDirLabFactStore::GetSlotCache() const
{
	// Built once per change of the global facts instead of once per expression evaluation.
	if (SlotCache.Generation == Generation) return SlotCache;
	SlotCache.Generation = Generation;
	SlotCache.Base.Reset(Definitions.Num());
	SlotCache.TextSlots.Reset();
	SlotCache.TextSlotIsName.Reset();
	SlotCache.Texts.Reset();
	auto Intern = [this](const FString& Text, ESearchCase::Type Case)
	{
		const int32 Found = SlotCache.Texts.IndexOfByPredicate([&Text, Case](const FString& Other) { return Other.Equals(Text, Case); });
		return Found != INDEX_NONE ? Found : SlotCache.Texts.Add(Text);
	};
	for (int32 Index = 0; Index < Definitions.Num(); ++Index)
	{
		FNodeLangExprValue& Slot = SlotCache.Base.AddDefaulted_GetRef();
		const FDirLabFactDef& Definition = Definitions[Index];
		if (Definition.bOptional && !PresentSlots[Index]) { Slot.Type = ENodeLangExprType::None; continue; }
		const FDirLabFactValue& Value = SlotValues[Index];
		switch (Definition.Type)
		{
		case EDirLabFactType::Bool: Slot.Type = ENodeLangExprType::Bool; Slot.B = Value.bBool; break;
		case EDirLabFactType::Number: Slot.Type = ENodeLangExprType::Number; Slot.N = Value.Number; break;
		case EDirLabFactType::String:
		case EDirLabFactType::Name:
		{
			const bool bName = Definition.Type == EDirLabFactType::Name;
			Slot.Type = bName ? ENodeLangExprType::Name : ENodeLangExprType::String;
			Slot.Id = Intern(Value.String, bName ? ESearchCase::IgnoreCase : ESearchCase::CaseSensitive);
			SlotCache.TextSlots.Add(Index);
			SlotCache.TextSlotIsName.Add(bName);
			break;
		}
		}
	}
	return SlotCache;
}
