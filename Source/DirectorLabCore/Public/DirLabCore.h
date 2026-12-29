// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabAst.h"
#include "DirLabDirectorConfig.h"
#include "DirLabTypes.h"
#include "NodeLangExprCompiler.h"

DIRECTORLABCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogDirLab, Log, All);

struct DIRECTORLABCORE_API FDirLabPath
{
	TArray<FName> LineIds;
	TArray<FString> Decisions;
	bool bTruncated = false;
	bool bLooped = false;
};

struct DIRECTORLABCORE_API FDirLabPathReport
{
	TArray<FDirLabPath> Paths;
	TArray<FName> UnreachedLines;
	bool bHitPathLimit = false;
};

namespace DirLab
{
	DIRECTORLABCORE_API FDirLabParseResult ParseScreenplayBody(const FString& Text);
	DIRECTORLABCORE_API bool Compile(const FDirLabAstDocument& Doc, const FNodeLangEnvironment& Environment,
		const FDirLabDirectorConfig& Config, FDirLabScript& Out, TArray<FDirLabDiagnostic>& OutDiagnostics);
	DIRECTORLABCORE_API TArray<TArray<int32>> ComputePreviousLines(const FDirLabScript& Script);
	DIRECTORLABCORE_API FDirLabPathReport EnumeratePaths(const FDirLabScript& Script, FName StartNode = NAME_None, int32 MaxPaths = 256, int32 MaxSteps = 4096);
}
