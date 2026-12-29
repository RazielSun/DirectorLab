// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "NodeLangDocument.h"

class UDirLabScriptAsset;
struct FDirLabDirectorConfig;

struct FDirLabImportOptions
{
	bool bWriteBackIds = true;
	/** Check this file's ids against the other screenplays of its director set (FindDirectorRoot) and never generate
	 *  an id one of them uses. */
	bool bCheckIdsAcrossFiles = true;
	bool bSave = false;
	bool bValidateSequences = true;
	/** Cross-reference config. When null the project's configured DirectorConfig is used; if there is none the import warns that references are unchecked. */
	const FDirLabDirectorConfig* Config = nullptr;
	/** When false and Config is null, the project's configured DirectorConfig is not consulted (isolated tests). */
	bool bUseProjectConfig = true;
	/** Isolated-test seam. Normal imports always use UDirLabSettings::VoiceRoot. */
	bool bOverrideVoiceRoot = false;
	FString VoiceRootOverride;
};

struct DIRECTORLABEDITOR_API FDirLabImportResult
{
	UDirLabScriptAsset* Asset = nullptr;
	TArray<FNodeLangDiagnostic> Diagnostics;
	int32 NewIds = 0;
	bool bWroteBack = false;
	bool HasErrors() const;
	FString Report() const;
};

namespace DirLabImporter
{
	DIRECTORLABEDITOR_API FDirLabImportResult ImportFile(const FString& SourceFile, const FString& PackagePath, const FDirLabImportOptions& Options, UDirLabScriptAsset* Existing = nullptr);
	DIRECTORLABEDITOR_API bool CheckFile(const FString& SourceFile, TArray<FNodeLangDiagnostic>& OutDiagnostics);
	/** Full in-memory validation used before a config transaction touches any destination object. */
	DIRECTORLABEDITOR_API bool ValidateFile(const FString& SourceFile, const FDirLabDirectorConfig& Config,
		bool bValidateSequences, TArray<FNodeLangDiagnostic>& OutDiagnostics);

	/** Where an id is written: file and one-based file line. */
	struct FIdSite
	{
		FString File;
		int32 Line = 0;
	};

	/**
	 * The line and option ids (`#line:`) a screenplay declares, by id. Ids are global across a director set: voice
	 * files are found as <VoiceRoot>/<culture>/<id> and saves name lines by id. Empty when the file does not parse.
	 */
	DIRECTORLABEDITOR_API TMap<FString, FIdSite> CollectIds(const FString& SourceFile);

	/** The director set a screenplay belongs to: the nearest folder at or above it (inside the project) that holds a
	 *  `.director.ng`. Empty when there is none (a lone file is checked alone). */
	DIRECTORLABEDITOR_API FString FindDirectorRoot(const FString& SourceFile);

	/** Every `.dlg.ng` under Root (sorted, absolute). */
	DIRECTORLABEDITOR_API TArray<FString> ScreenplaysUnder(const FString& Root);

	/** One error per id that more than one file declares, reported at every use after the first (files in the given
	 *  order). Returns true when the ids are unique. */
	DIRECTORLABEDITOR_API bool CheckIdsAcrossFiles(TConstArrayView<FString> Files, TArray<FNodeLangDiagnostic>& OutDiagnostics);
}
