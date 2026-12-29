// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabRuleHeaders.h"
#include "NodeLangExpr.h"
#include "DirLabTypes.generated.h"

UENUM(BlueprintType)
enum class EDirLabStepType : uint8
{
	Line, Choice, Jump, JumpIfFalse, Set, Event, Command, VariantSelect, End
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabLine
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DirectorLab") FName Id;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DirectorLab") FName Speaker;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DirectorLab") FString Text;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DirectorLab") FString Comment;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DirectorLab") TMap<FName, FString> Tags;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DirectorLab") bool bIsOption = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabOption
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 LineIndex = INDEX_NONE;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FNodeLangExpr Condition;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 TargetStep = INDEX_NONE;
};

/** One DL1 variant: its speaker line, the step that presents it and its random weight. */
USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabVariant
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 LineIndex = INDEX_NONE;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 TargetStep = INDEX_NONE;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Weight = 1.0;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabStep
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabStepType Type = EDirLabStepType::End;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 Index = INDEX_NONE;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 Count = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 Exit = INDEX_NONE;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FNodeLangExpr Expression;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TMap<FName, FString> Args;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabNodeEntry
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Title;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 FirstStep = INDEX_NONE;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TMap<FName, FString> Headers;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FNodeLangExpr When;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FDirLabRuleHeaders Rules;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabScript
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabNodeEntry> Nodes;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabStep> Steps;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabLine> Lines;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabOption> Options;
	/** DL1 variants; a VariantSelect step addresses [Index, Index + Count). */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabVariant> Variants;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FName> Speakers;
	int32 FindNode(FName Title) const;
	int32 FindLine(FName LineId) const;
};
