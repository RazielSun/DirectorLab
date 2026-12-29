// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabTypes.h"
#include "NodeLangDocument.h"
#include "NodeLangExpr.h"
#include "DirLabDirectorConfig.generated.h"

UENUM(BlueprintType) enum class EDirLabChannelKind : uint8 { Spatial, Radio };
UENUM(BlueprintType) enum class EDirLabPoolSelect : uint8 { Random, Sequential, All };
UENUM(BlueprintType) enum class EDirLabInputMode : uint8 { Full, Look, None };
UENUM(BlueprintType) enum class EDirLabHudMode : uint8 { Full, Subtitles, None };
UENUM(BlueprintType) enum class EDirLabCameraMode : uint8 { Keep, Sequence };
UENUM(BlueprintType) enum class EDirLabAiMode : uint8 { Run, Hold, Freeze };
UENUM(BlueprintType) enum class EDirLabFactType : uint8 { Bool, Number, String, Name };
/** The fixed pacing phases; the numeric value is the bit used by category phase masks. */
UENUM(BlueprintType) enum class EDirLabPhase : uint8 { Calm, Tense, Combat, Post };

/** One declared fact. Declaration order is the environment and later fact-store slot order. */
USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabFactDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabFactType Type = EDirLabFactType::Bool;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bPersist = false;
	/** Negative means no expiry. A persistent fact may not have a positive ttl. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Ttl = -1.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bOptional = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;

	FNodeLangTypeDesc ToNodeLangType() const;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabDirectorSettings
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double GlobalGap = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double StorySilence = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 Seed = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double SecondsPerCharacter = 0.055;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double MinLineSeconds = 1.6;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double LinePadding = 0.25;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 MaxDeferredTriggers = 64;
};

/** `pacing(...)`: thresholds on the smoothed `$intensity` and the timing of the fixed phase machine. */
USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabPacingDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bDeclared = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Low = 0.3;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double High = 0.7;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double HoldDown = 4.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Post = 6.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double RiseHalfLife = 0.5;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double FallHalfLife = 3.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

/** `name = budget(category:, phase:, seconds:, window:)`: caps category airtime while the phase is active. */
USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabBudgetDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Category;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabPhase Phase = EDirLabPhase::Combat;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Seconds = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Window = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabChannelDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 Slots = 1;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 PerSpeaker = 1;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Gap = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bQueue = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FNodeLangExpr Hold;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Hear = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabChannelKind Kind = EDirLabChannelKind::Spatial;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabPoolDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabPoolSelect Select = EDirLabPoolSelect::Random;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 RepeatAfter = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bLoop = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

/** DL2: header defaults for one of the fixed categories. A header the category does not set is left alone. */
USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabCategoryDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bHasChannel = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Channel;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bHasPriority = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 Priority = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bHasExpire = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Expire = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bHasHear = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Hear = 0.0;
	/** Bit per EDirLabPhase; 0 = the category does not restrict phases. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 PhaseMask = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabProfileDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabInputMode Input = EDirLabInputMode::Full;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabHudMode Hud = EDirLabHudMode::Full;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabCameraMode Camera = EDirLabCameraMode::Keep;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabAiMode Ai = EDirLabAiMode::Run;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bAiFreezeAlias = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bDamageOff = false;
	/** Empty = none, "others", or a comma-separated role list. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FString Hide;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double FadeIn = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double FadeOut = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bSkippable = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double SkipHold = 0.5;
	/** Seconds of camera blend back to gameplay when the scene's sequence ends; < 0: the project default. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double BlendOut = -1.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

/** `meta(name: emotion, values: "calm, nervous")`: a tag key lines and options may use; with Values, only those values. */
USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabMetaDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FString> Values;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabSpeakerDef
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Name;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FString Display;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FColor Color = FColor::White;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bRadio = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Icon;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 SourceLine = 0;
};

/** Compiled `.director.ng`. Arrays keep declaration order so lookups and saves are deterministic. */
USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabDirectorConfig
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FDirLabDirectorSettings Settings;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabChannelDef> Channels;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabPoolDef> Pools;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabProfileDef> Profiles;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabSpeakerDef> Speakers;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabFactDef> Facts;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabCategoryDef> Categories;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FDirLabPacingDef Pacing;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabBudgetDef> Budgets;
	/** The tag vocabulary. Empty: tags are free; otherwise every tag key must be declared (built-ins aside). */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FDirLabMetaDef> Metas;
	const FDirLabMetaDef* FindMeta(FName Name) const { return Metas.FindByPredicate([Name](const FDirLabMetaDef& D) { return D.Name == Name; }); }
	const FDirLabBudgetDef* FindBudget(FName Name) const { return Budgets.FindByPredicate([Name](const FDirLabBudgetDef& D) { return D.Name == Name; }); }
	const FDirLabCategoryDef* FindCategory(FName Name) const { return Categories.FindByPredicate([Name](const FDirLabCategoryDef& D) { return D.Name == Name; }); }
	const FDirLabChannelDef* FindChannel(FName Name) const { return Channels.FindByPredicate([Name](const FDirLabChannelDef& D) { return D.Name == Name; }); }
	const FDirLabPoolDef* FindPool(FName Name) const { return Pools.FindByPredicate([Name](const FDirLabPoolDef& D) { return D.Name == Name; }); }
	const FDirLabProfileDef* FindProfile(FName Name) const { return Profiles.FindByPredicate([Name](const FDirLabProfileDef& D) { return D.Name == Name; }); }
	const FDirLabSpeakerDef* FindSpeaker(FName Name) const { return Speakers.FindByPredicate([Name](const FDirLabSpeakerDef& D) { return D.Name == Name; }); }
	const FDirLabFactDef* FindFact(FName Name) const { return Facts.FindByPredicate([Name](const FDirLabFactDef& D) { return D.Name == Name; }); }
};

struct DIRECTORLABCORE_API FDirLabConfigCompileResult
{
	FDirLabDirectorConfig Config;
	TArray<FNodeLangDiagnostic> Diagnostics;
	bool bOk = false;
};

namespace DirLab
{
	/** Phase by its authored word (calm, tense, combat, post). Returns false for anything else. */
	DIRECTORLABCORE_API bool ParsePhase(const FString& Word, EDirLabPhase& Out);
	/** The fixed category set: story, squad, combat, ambient. */
	DIRECTORLABCORE_API bool IsKnownCategory(FName Category);
}

DIRECTORLABCORE_API FDirLabConfigCompileResult DirLabCompileDirectorConfig(TConstArrayView<uint8> Utf8, const FString& File);

/** Cross-reference check of one screenplay; every diagnostic carries `File` and the offending header/line number.
 *  Returns false when any error was appended. */
DIRECTORLABCORE_API bool DirLabValidateScript(const FDirLabScript& Script, const FDirLabDirectorConfig& Config, const FString& File, TArray<FNodeLangDiagnostic>& OutDiagnostics);

/** sum(channel.slots) must fit the subtitle row pool the caller supplies. */
DIRECTORLABCORE_API bool DirLabValidateSubtitleCapacity(const FDirLabDirectorConfig& Config, int32 SubtitleRowPool, const FString& File, TArray<FNodeLangDiagnostic>& OutDiagnostics);
