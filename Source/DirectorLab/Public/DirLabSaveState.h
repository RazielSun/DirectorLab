// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabFactStore.h"
#include "DirLabSaveState.generated.h"

/** How UDirLabSubsystem::ApplySaveState treats entries for content that no longer exists. */
enum class EDirLabSaveApply : uint8
{
	/** Drop them with a warning and load the rest (shipping default: story facts survive a content change). */
	Lenient,
	/** Reject the whole save (tests, save validators). */
	Strict,
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabRuleCounter
{
	GENERATED_BODY()
	/** Stable identity `AssetPath:NodeId`. */
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FString Identity;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") int32 Plays = 0;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") bool bOnceConsumed = false;
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabCooldownRemainder
{
	GENERATED_BODY()
	/** Rule identity for rule cooldowns, speaker id or topic for the others. */
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FString Key;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") double Remaining = 0.0;
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabPoolCursor
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FName Pool;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") int32 Cursor = 0;
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabPoolHistory
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FName Pool;
	/** Rule identities of recent successful starts, oldest first. */
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FString> Recent;
};

/** Where a rule stands in its cooldown steps, and the silence still needed before they begin again. */
USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabCooldownStepSave
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FString RuleId;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") int32 Starts = 0;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") double ResetRemaining = 0.0;
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabBudgetEntrySave
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") double Duration = 0.0;
	/** Window time left before the entry stops counting. */
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") double Remaining = 0.0;
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabBudgetSave
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabBudgetEntrySave> Entries;
};

/** DL1 variant state of one rule. */
USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabVariantSave
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") FString RuleId;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") int32 Cursor = 0;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<int32> History;
};

/** Versioned persistent state. Arrays, never maps, so a capture is sorted and byte-stable. */
USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabSaveState
{
	GENERATED_BODY()
	static constexpr int32 CurrentVersion = 3;
	static constexpr int32 MaxEntries = 4096;
	/** Bound of a variant history and of the entries of one budget. */
	static constexpr int32 MaxHistory = 64;
	static constexpr int32 MaxBudgetEntries = 256;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") int32 Version = CurrentVersion;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabFact> PersistentFacts;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabRuleCounter> RuleCounters;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabPoolCursor> PoolCursors;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabPoolHistory> PoolHistory;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabCooldownRemainder> RuleCooldowns;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabCooldownRemainder> SpeakerCooldowns;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabCooldownRemainder> TopicCooldowns;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") double GlobalCooldown = 0.0;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") double StorySilenceCooldown = 0.0;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FName> SeenStagedScenes;
	/** Version 3 (an older save loads with every rule at its first step). */
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabCooldownStepSave> CooldownSteps;
	/** Version 2. A version 1 save has both arrays empty. */
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabBudgetSave> Budgets;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") TArray<FDirLabVariantSave> Variants;
	/** The director stream's current seed (FRandomStream::GetCurrentSeed), not the configured initial seed. */
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") bool bHasRandomStreamState = false;
	UPROPERTY(VisibleAnywhere, SaveGame, Category = "DirectorLab") int32 RandomStreamState = 0;
};

namespace DirLabSave
{
	/** Version, array sizes, finite and non-negative values, fact validity. Identity checks need the director. */
	DIRECTORLAB_API bool ValidateShape(const FDirLabSaveState& State, FString& OutError);
}
