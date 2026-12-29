// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabEnvironment.h"
#include "DirLabTypes.h"
#include "UObject/SoftObjectPtr.h"

class ULevelSequence;
class UStringTable;

/** Immutable conversation input copied from one fully committed script asset generation. */
struct DIRECTORLAB_API FDirLabCompiledScript
{
	FDirLabScript Script;
	TSoftObjectPtr<UStringTable> StringTable;
	/** Source text captured at commit: the fallback for lines without a String Table entry. */
	TMap<FName, FString> LineTexts;
	/** Lines whose key exists in StringTableId; their text is FText::FromStringTable, so the current culture's
	 *  translation shows (and follows a culture switch). */
	FName StringTableId;
	TSet<FName> TableLines;
	TMap<FSoftObjectPath, TSoftObjectPtr<ULevelSequence>> Sequences;
	/** <<sequence>> path text as written -> soft reference (renames and the cook fix the reference, never the text). */
	TMap<FString, TSoftObjectPtr<ULevelSequence>> SequenceRefs;
	FDirLabEnvironmentInfo EnvironmentInfo;
	TArray<FName> EnvironmentRoles;

	bool IsValid() const { return EnvironmentInfo.Hash != 0; }
	FText GetLineText(const FDirLabLine& Line) const;
};
