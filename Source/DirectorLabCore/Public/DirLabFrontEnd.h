// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirectorConfig.h"
#include "DirLabEnvironment.h"
#include "DirLabTypes.h"
#include "NodeLangDocument.h"

struct DIRECTORLABCORE_API FDirLabCompileResult
{
	FDirLabScript Script;
	FDirLabEnvironmentInfo EnvironmentInfo;
	TArray<FName> EnvironmentRoles;
	TArray<FNodeLangDiagnostic> Diagnostics;
	bool bOk = false;
};

DIRECTORLABCORE_API FDirLabCompileResult DirLabCompileScreenplay(TConstArrayView<uint8> Utf8, const FString& File,
	const FDirLabDirectorConfig& Config);

/** Expression-free compatibility overload. Authored imports should always pass their director config. */
DIRECTORLABCORE_API FDirLabCompileResult DirLabCompileScreenplay(TConstArrayView<uint8> Utf8, const FString& File);
