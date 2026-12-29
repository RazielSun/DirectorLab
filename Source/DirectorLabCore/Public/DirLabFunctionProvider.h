// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeatures.h"
#include "NodeLangExpr.h"

class UWorld;

/** A world-free host function declaration, supplied while importing and checking DirectorLab assets. */
struct DIRECTORLABCORE_API FDirLabFunctionSignature
{
	FName Name;
	TArray<FNodeLangTypeDesc> Params;
	FNodeLangTypeDesc Result;
};

/** One call of a provider function at runtime. Ref arguments index Refs (an invalid ref is a null object), name
 *  and string arguments index ProgramStrings; every table belongs to the caller and lives for the call only. */
struct DIRECTORLABCORE_API FDirLabFunctionCall
{
	/** The world whose DirectorLab evaluates (never null at runtime). */
	UWorld* World = nullptr;
	TConstArrayView<FNodeLangExprValue> Args;
	TConstArrayView<FString> ProgramStrings;
	TConstArrayView<TWeakObjectPtr<UObject>> Refs;

	/** The object a ref argument names, or null (not a ref, unbound role, destroyed actor). */
	UObject* RefArg(int32 Index) const
	{
		return Args.IsValidIndex(Index) && Args[Index].Type == ENodeLangExprType::Ref && Refs.IsValidIndex(Args[Index].Id) ? Refs[Args[Index].Id].Get() : nullptr;
	}
	/** The text of a string or name argument, or null. */
	const FString* TextArg(int32 Index) const
	{
		return Args.IsValidIndex(Index) && (Args[Index].Type == ENodeLangExprType::String || Args[Index].Type == ENodeLangExprType::Name)
			&& ProgramStrings.IsValidIndex(Args[Index].Id) ? &ProgramStrings[Args[Index].Id] : nullptr;
	}
};

enum class EDirLabFunctionResult : uint8
{
	/** Out holds the result. */
	Ok,
	/** The function ran and cannot answer now (a missing actor): the condition is false, as before. */
	Failed,
	/** The provider declares the function but does not evaluate it here (legacy: the game host's
	 *  IDirLabHost::EvaluateFunction is asked with the provider-relative index). */
	NotImplemented,
};

/**
 * Functions for DirectorLab conditions (`when:`, `criteria:`, `<<if>>`, `<<set>>`), registered as a modular feature
 * (any number, from any module: the game, bridge plugins). 
 * - every registered provider contributes; the built-in "DirectorLab.Core" provider is always there, so a project
 *   without C++ imports and runs (facts and has() need no provider);
 * - a provider with a namespace exposes its functions and enums as `ns.name` (`anim.is_playing(Unit)`); without one
 *   the names are plain (one such provider per project is the usual case: the game's);
 * - the environment is composed in provider-id order: facts, has(), then each provider's functions in its own order.
 *   With exactly one contributing provider the environment (hash, function ids, provider identity) is the same as
 *   before, so content imported against it stays valid;
 * - the signature and the implementation live in the same object (EvaluateFunction); a function nobody evaluates is a
 *   logged error at runtime, never a silently false condition.
 * Registering, unregistering or changing a provider changes the environment hash: reimport the content
 * (`-run=DirLab -mode=import`; the editor does it for stale assets on startup).
 */
class DIRECTORLABCORE_API IDirLabFunctionProvider : public IModularFeature
{
public:
	static FName GetModularFeatureName() { return TEXT("DirLabFunctionProvider"); }
	virtual FName GetProviderId() const = 0;
	virtual int32 GetProviderVersion() const = 0;
	virtual void GetEnums(TArray<TPair<FName, TArray<FName>>>& Out) const = 0;
	virtual void GetFunctions(TArray<FDirLabFunctionSignature>& Out) const = 0;
	/** Prefix of this provider's function and enum names (`anim` -> `anim.is_playing`); empty: plain names. */
	virtual FString GetNamespace() const { return FString(); }
	/** Runs function FunctionIndex (its index in GetFunctions). Game thread only. */
	virtual EDirLabFunctionResult EvaluateFunction(int32 FunctionIndex, const FDirLabFunctionCall& Call, FNodeLangExprValue& Out) const
	{
		return EDirLabFunctionResult::NotImplemented;
	}
};

/** The built-in provider (no functions, no enums): what the environment is built from when no module registers one. */
DIRECTORLABCORE_API const IDirLabFunctionProvider& DirLabCoreFunctionProvider();
