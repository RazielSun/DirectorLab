// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "NodeLangExpr.h"
#include "DirLabRuleHeaders.generated.h"

UENUM(BlueprintType)
enum class EDirLabInterruptPolicy : uint8 { Resume, Restart, Drop };
/** What a scene does when its speaker becomes unavailable (dead, destroyed): go on, or end with SpeakerLost. */
UENUM(BlueprintType)
enum class EDirLabSpeakerLost : uint8 { Continue, End };
/** DL1: how a node with several variant lines picks the one it plays. None = ordinary linear node. */
UENUM(BlueprintType)
enum class EDirLabVariantSelect : uint8 { None, Random, Sequential };

USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabRuleHeaders
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Trigger;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Channel;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Category;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Pool;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Profile;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName Topic;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 Priority = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") bool bOnce = false;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabSpeakerLost SpeakerLost = EDirLabSpeakerLost::Continue;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 MaxPlays = 0; // 0 = unlimited
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Hear = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Expire = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Delay = 0.0;
	/** `cooldown: S`, or the first step of `cooldown: [S1, S2, ...]`. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Cooldown = 0.0;
	/** `cooldown: [S1, S2, ...]`: the nth start in a row uses the nth step, later ones the last. Empty for one number. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<double> CooldownSteps;
	/** Seconds without a start after which the steps begin again (0 = never). */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double CooldownReset = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double SpeakerCooldown = 0.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double TopicCooldown = 0.0;
	/** Bit per EDirLabPhase the rule may start in, resolved from its category at import. 0 = every phase. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 PhaseMask = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Chance = 1.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") double Weight = 1.0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabInterruptPolicy Interrupt = EDirLabInterruptPolicy::Resume;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") EDirLabVariantSelect VariantSelect = EDirLabVariantSelect::None;
	/** Random variants: the last N picks are not repeated while another variant exists. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") int32 VariantRepeatAfter = 0;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FName> Roles;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FNodeLangExpr When;
	/** Each element is its own bool program; the number that evaluate true is the rule's specificity score. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TArray<FNodeLangExpr> Criteria;
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") FName FollowUp;
	/** One-based file line of each header argument, for cross-reference diagnostics. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TMap<FName, int32> ArgLines;
	/** One-based byte column of each header value, including an opening quote. */
	UPROPERTY(VisibleAnywhere, Category = "DirectorLab") TMap<FName, int32> ArgColumns;
};
