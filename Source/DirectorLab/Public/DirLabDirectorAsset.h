// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirectorConfig.h"
#include "DirLabEnvironment.h"
#include "UObject/Object.h"
#include "DirLabDirectorAsset.generated.h"

class UStringTable;

/** Imported `.director.ng`: the compiled config plus the sibling String Table that holds speaker display text. */
UCLASS(BlueprintType)
class DIRECTORLAB_API UDirLabDirectorAsset : public UObject
{
	GENERATED_BODY()
public:
	static constexpr int32 CurrentAssetFormatVersion = 3;
	/** 0 in the class defaults, so every asset file carries its version: a value equal to the default is not saved, and a
	 *  file without one (saved before version 3) reads 0 and asks for a reimport. New objects get the current version. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 AssetFormatVersion = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FDirLabEnvironmentInfo EnvironmentInfo;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FDirLabDirectorConfig Config;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TSoftObjectPtr<UStringTable> SpeakerTable;
#if WITH_EDITORONLY_DATA
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FString SourceFile;
#endif
	virtual void PostInitProperties() override;
	/** Resolved from the speaker String Table by speaker name; falls back to the source string, then the name. */
	FText GetSpeakerDisplay(FName Speaker) const;
	static FString SpeakerNamespace(const FString& AssetName) { return FString::Printf(TEXT("DirectorLab.%s.Speakers"), *AssetName); }
};
