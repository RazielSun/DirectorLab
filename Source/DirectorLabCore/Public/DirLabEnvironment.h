// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirectorConfig.h"
#include "NodeLangExpr.h"
#include "DirLabEnvironment.generated.h"

USTRUCT()
struct DIRECTORLABCORE_API FDirLabEnvironmentInfo
{
	GENERATED_BODY()
	UPROPERTY() uint64 Hash = 0;
	UPROPERTY() FName ProviderId;
	UPROPERTY() int32 ProviderVersion = 0;
	UPROPERTY() uint64 SignatureHash = 0;
};

/** Builds exactly the environment used by import, checking and runtime. */
DIRECTORLABCORE_API bool DirLabBuildEnvironment(const FDirLabDirectorConfig& Config, FNodeLangEnvironment& Out,
	FDirLabEnvironmentInfo& OutInfo, TArray<FNodeLangDiagnostic>& Diags);

class IDirLabFunctionProvider;
struct FDirLabFunctionSignature;

/** Who evaluates a provider function of the environment (its provider and its index in that provider). */
struct FDirLabFunctionBinding
{
	const IDirLabFunctionProvider* Provider = nullptr;
	int32 Index = INDEX_NONE;
	/** As expressions write it (`ns.name`). */
	FName Name;
};

/** Screenplay variant. Roles are appended as ref slots in first-declaration order. OutBindings (optional): one per
 *  provider function, in function-id order from DirLabProviderFunctionBase. */
DIRECTORLABCORE_API bool DirLabBuildEnvironment(const FDirLabDirectorConfig& Config, TConstArrayView<FName> Roles,
	FNodeLangEnvironment& Out, FDirLabEnvironmentInfo& OutInfo, TArray<FNodeLangDiagnostic>& Diags,
	TArray<FDirLabFunctionBinding>* OutBindings = nullptr);

/** Every registered function provider plus the built-in one, in provider-id order. */
DIRECTORLABCORE_API void DirLabGatherFunctionProviders(TArray<const IDirLabFunctionProvider*>& Out);

/** The composed provider declarations as the environment declares them: qualified names (`ns.name`), enum ids into
 *  OutEnums. OutIdentity gets ProviderId / ProviderVersion / SignatureHash (not Hash). False (with diagnostics) when two
 *  providers share an id or a name. */
DIRECTORLABCORE_API bool DirLabCollectProviderDeclarations(TArray<TPair<FName, TArray<FName>>>& OutEnums,
	TArray<FDirLabFunctionSignature>& OutFunctions, TArray<FDirLabFunctionBinding>* OutBindings,
	FDirLabEnvironmentInfo& OutIdentity, TArray<FNodeLangDiagnostic>& Diags);

/** Stable first-declaration order across the compiled nodes. */
DIRECTORLABCORE_API void DirLabCollectRoles(const FDirLabScript& Script, TArray<FName>& OutRoles);

/** Function ids are ordinal: fact overloads, has, then provider functions. */
inline int32 DirLabHasFunctionId(const FDirLabDirectorConfig& Config) { return Config.Facts.Num(); }
inline int32 DirLabProviderFunctionBase(const FDirLabDirectorConfig& Config) { return Config.Facts.Num() + 1; }
