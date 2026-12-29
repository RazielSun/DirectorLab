// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabEnvironment.h"
#include "DirLabTypes.h"
#include "UObject/Object.h"
#include "DirLabScriptAsset.generated.h"

class ULevelSequence;
class UStringTable;
class USoundWave;
struct FDirLabCompiledScript;

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabVoiceEntry
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName LineId;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FString Culture;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TSoftObjectPtr<USoundWave> Sound;
};

UCLASS(BlueprintType)
class DIRECTORLAB_API UDirLabScriptAsset : public UObject
{
	GENERATED_BODY()
public:
	static constexpr int32 CurrentAssetFormatVersion = 3;
	/** 0 in the class defaults, so every asset file carries its version: a value equal to the default is not saved, and a
	 *  file without one (saved before version 3) reads 0 and asks for a reimport. New objects get the current version. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 AssetFormatVersion = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FDirLabEnvironmentInfo EnvironmentInfo;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FDirLabScript Script;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TSoftObjectPtr<UStringTable> StringTable;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TMap<FSoftObjectPath, TSoftObjectPtr<ULevelSequence>> Sequences;
	/** Keyed by the <<sequence>> path exactly as the script writes it. A rename or the cook redirects the values (soft
	 *  references) but never a string key, so the script's text keeps resolving. Filled by the importer. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TMap<FString, TSoftObjectPtr<ULevelSequence>> SequenceRefs;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabVoiceEntry> Voice;
#if WITH_EDITORONLY_DATA
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FString SourceFile;
#endif
	FText GetLineText(const FDirLabLine& Line) const;
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
	void RebuildSnapshot();
	TSharedPtr<const FDirLabCompiledScript> GetCompiledSnapshot() const { return CompiledSnapshot; }
private:
	TSharedPtr<const FDirLabCompiledScript> CompiledSnapshot;
};
