// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "NodeLangDocument.h"

struct FDirLabDirectorConfig;
struct FDirLabScript;

/** JSON used by the `dirlab` tool. Diagnostics, environment and graph all come from the importer's own compile results. */
namespace DirLabToolJson
{
	/** Stable code derived from the message template: quoted text and digits are ignored, so a code survives a changed name or line. */
	DIRECTORLABEDITOR_API FString CodeFor(const FNodeLangDiagnostic& Diagnostic);
	/** One compact JSON object per diagnostic: code, severity, file, line, col, length, message. `length` is 0 when the importer has no span width. */
	DIRECTORLABEDITOR_API FString DiagnosticLine(const FNodeLangDiagnostic& Diagnostic);
	DIRECTORLABEDITOR_API FString DiagnosticLines(const TArray<FNodeLangDiagnostic>& Diagnostics);
	/** Facts, enums, provider id/version, function signatures and the environment hash stored in assets. Empty and false when no provider is registered. */
	DIRECTORLABEDITOR_API bool EnvironmentJson(const FDirLabDirectorConfig& Config, FString& OutJson, FString& OutHash, TArray<FNodeLangDiagnostic>& Diagnostics);
	/** Node graph, variables (`set` targets plus the declared facts with their types) and the enumerated path list of every node. */
	DIRECTORLABEDITOR_API FString GraphJson(const FDirLabScript& Script, const FString& File, const FDirLabDirectorConfig& Config);
}
