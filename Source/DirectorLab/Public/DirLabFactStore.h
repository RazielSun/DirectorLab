// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirectorConfig.h"
#include "DirLabValue.h"
#include "NodeLangExpr.h"
#include "UObject/Object.h"
#include "DirLabFactStore.generated.h"

UENUM(BlueprintType)
enum class EDirLabFactKind : uint8 { Bool, Number, String, Name };

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabFactValue
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") EDirLabFactKind Kind = EDirLabFactKind::Bool;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") bool bBool = false;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") double Number = 0.0;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FString String;
	static FDirLabFactValue MakeBool(bool V) { FDirLabFactValue R; R.Kind = EDirLabFactKind::Bool; R.bBool = V; return R; }
	static FDirLabFactValue MakeNumber(double V) { FDirLabFactValue R; R.Kind = EDirLabFactKind::Number; R.Number = V; return R; }
	static FDirLabFactValue MakeString(const FString& V) { FDirLabFactValue R; R.Kind = EDirLabFactKind::String; R.String = V; return R; }
	static FDirLabFactValue MakeName(FName V) { FDirLabFactValue R; R.Kind = EDirLabFactKind::Name; R.String = V.ToString(); return R; }
	FDirLabValue ToValue() const;
	bool IsFinite() const { return Kind != EDirLabFactKind::Number || FMath::IsFinite(Number); }
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabFact
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FName Key;
	/** NAME_None = global, otherwise a stable speaker id. Never an actor or role name. */
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FName Scope;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FDirLabFactValue Value;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") double SetTime = 0.0;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") float Ttl = -1.0f;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") bool bPersist = false;
};

/**
 * Per-evaluation string ids: a text found in the program's table keeps its index; any other text gets
 * Program.Num() + k, the same k for equal texts, so `$current_target == $last_target` compares by value. Pass Num() as
 * FNodeLangEvalContext::ExtraStringCount.
 */
struct FDirLabStringIds
{
	/** Shared: the texts of the global string and name facts, interned once per fact-store generation. Ids
	 *  Program.Num() + k for k < Shared.Num() are these texts; later extras follow them. */
	explicit FDirLabStringIds(TConstArrayView<FString> InProgram, TConstArrayView<FString> InShared = TConstArrayView<FString>())
		: Program(InProgram), Shared(InShared) {}
	/** Strings compare case-sensitively; names (FName semantics) case-insensitively. */
	int32 Id(const FString& Text, ESearchCase::Type Case = ESearchCase::CaseSensitive)
	{
		const auto Same = [&Text, Case](const FString& Other) { return Other.Equals(Text, Case); };
		const int32 InProgram = Program.IndexOfByPredicate(Same);
		if (InProgram != INDEX_NONE) return InProgram;
		const int32 InShared = Shared.IndexOfByPredicate(Same);
		if (InShared != INDEX_NONE) return Program.Num() + InShared;
		int32 Index = Extra.IndexOfByPredicate(Same);
		if (Index == INDEX_NONE)
		{
			if (Shared.Num() + Extra.Num() >= MaxExtra) return INDEX_NONE;  // foreign: equals nothing
			Index = Extra.Add(Text);
		}
		return Program.Num() + Shared.Num() + Index;
	}
	/** The id of a shared text known by its index (the slot cache): its program id when the program has the same text. */
	int32 SharedId(int32 SharedIndex, ESearchCase::Type Case)
	{
		const FString& Text = Shared[SharedIndex];
		const int32 InProgram = Program.IndexOfByPredicate([&Text, Case](const FString& Other) { return Other.Equals(Text, Case); });
		return InProgram != INDEX_NONE ? InProgram : Program.Num() + SharedIndex;
	}
	int32 Num() const { return Shared.Num() + Extra.Num(); }
	/** The text behind an id this table handed out (program, shared or extra); null for a foreign id. */
	const FString* Text(int32 InId) const
	{
		if (Program.IsValidIndex(InId)) return &Program[InId];
		const int32 Rest = InId - Program.Num();
		if (Shared.IsValidIndex(Rest)) return &Shared[Rest];
		return Extra.IsValidIndex(Rest - Shared.Num()) ? &Extra[Rest - Shared.Num()] : nullptr;
	}
	/** Fact calls intern during evaluation, after the VM view exists: the context declares this fixed bound instead. */
	static constexpr int32 MaxExtra = 1024;
private:
	TConstArrayView<FString> Program;
	TConstArrayView<FString> Shared;
	TArray<FString, TInlineAllocator<8>> Extra;
};

/** The global facts as expression slots, rebuilt only after a fact changed (the store's generation). */
struct FDirLabSlotCache
{
	uint64 Generation = ~0ull;
	/** Bool, number and none slots final; string and name slots hold their index into Texts in Id. */
	TArray<FNodeLangExprValue> Base;
	/** Slot indices that hold text, and whether they compare case-insensitively (names). */
	TArray<int32> TextSlots;
	TArray<bool> TextSlotIsName;
	/** Distinct texts of the string and name slots (a name equal to another text ignoring case shares its entry). */
	TArray<FString> Texts;
};

UCLASS()
class DIRECTORLAB_API UDirLabFactStore : public UObject
{
	GENERATED_BODY()
public:
	/** Installs declaration-order slots and resets runtime facts. */
	void Configure(const FDirLabDirectorConfig& Config);
	/** Now is the subsystem game clock. Rejects non-finite values and persist + TTL; Ttl < 0 means no TTL. */
	bool Set(FName Key, FName Scope, const FDirLabFactValue& Value, double Now, float Ttl, bool bPersist, FString& OutError);
	const FDirLabFact* Find(FName Key, FName Scope) const;
	/** Full dotted segment: "Squad" matches Squad and Squad.Downed, not Squadron.X. */
	bool HasPrefix(FName Prefix, FName Scope) const;
	void Expire(double Now);
	void Clear(FName Key, FName Scope);
	void Reset() { Facts.Reset(); Definitions.Reset(); SlotValues.Reset(); PresentSlots.Reset(); ++Generation; }
	/** Changes whenever a global fact's slot value can have changed. */
	uint64 GetGeneration() const { return Generation; }
	/** The slot cache for the current generation (rebuilt here when stale). */
	const FDirLabSlotCache& GetSlotCache() const;
	int32 Num() const { return Facts.Num(); }
	/** Declared facts (0 until Configure). */
	int32 NumDefinitions() const { return Definitions.Num(); }
	/** Persistent facts sorted by key then scope, so a capture is deterministic. */
	void GetPersistentSorted(TArray<FDirLabFact>& Out) const;
	/** Caller validated with ValidateFact; replaces every persistent fact and keeps runtime-only ones. */
	void ReplacePersistent(const TArray<FDirLabFact>& NewFacts);
	static bool ValidateFact(const FDirLabFact& Fact, FString& OutError);
	/** Save/host boundary validation against the installed declaration schema. */
	bool ValidateDeclaredFact(const FDirLabFact& Fact, FString& OutError) const;
	/** Expression-specific conversion: text values get ids from Strings (the program's table, then per-evaluation ids).
	 *  Strings must be built over GetSlotCache().Texts as its shared table. */
	template <typename AllocatorType>
	void BuildSlots(FDirLabStringIds& Strings, TArray<FNodeLangExprValue, AllocatorType>& Out) const
	{
		const FDirLabSlotCache& Cache = GetSlotCache();
		Out.Reset(Cache.Base.Num());
		Out.Append(Cache.Base);
		for (int32 Index = 0; Index < Cache.TextSlots.Num(); ++Index)
		{
			FNodeLangExprValue& Slot = Out[Cache.TextSlots[Index]];
			Slot.Id = Strings.SharedId(Slot.Id, Cache.TextSlotIsName[Index] ? ESearchCase::IgnoreCase : ESearchCase::CaseSensitive);
		}
	}
	const FDirLabFactDef* FindDefinition(FName Key) const;
private:
	bool MatchesDefinition(const FDirLabFactDef& Definition, const FDirLabFactValue& Value) const;
	void RefreshSlot(FName Key);
	UPROPERTY() TArray<FDirLabFact> Facts;
	TArray<FDirLabFactDef> Definitions;
	TArray<FDirLabFactValue> SlotValues;
	TBitArray<> PresentSlots;
	uint64 Generation = 1;
	mutable FDirLabSlotCache SlotCache;
};
