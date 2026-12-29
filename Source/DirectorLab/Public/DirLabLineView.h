// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabLineView.generated.h"

class UDirLabConversation;

UENUM(BlueprintType)
enum class EDirLabLineEndReason : uint8 { Completed, Skipped, Interrupted, Terminated };

/**
 * One line as every consumer sees it (line contract): subtitles and UI (Presenter), the speaking actor
 * (Performer), the camera (Stager). Plain data, safe to copy; actors are weak.
 */
USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabLineView
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName LineId;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FText Text;
	/** The speaker as written in the screenplay (a role or a speaker name); None for narration. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName Speaker;
	/** speaker(display: ...) of the .director.ng, else the speaker's name. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FText SpeakerDisplay;
	/** speaker(color: ...), white when undeclared. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FLinearColor SpeakerColor = FLinearColor::White;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName SpeakerIcon;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") bool bRadio = false;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName Category;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TWeakObjectPtr<AActor> SpeakerActor;
	/** Who the line is said to: the role in `[to=Role]`, else the previous other speaker, else the host's listener. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName Listener;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TWeakObjectPtr<AActor> ListenerActor;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") float Elapsed = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") float Duration = 0.0f;
	/** The line's tags as written (`[emotion=calm gesture=nod]`), for performance and UI. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TMap<FName, FString> Tags;
};

/** One option of an open choice (choice contract). */
USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabOptionView
{
	GENERATED_BODY()
	/** Stable id (the option's `#line:` id): what ChooseById takes, saves and logs use. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName OptionId;
	/** Position among the visible options (what Choose takes). */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") int32 Index = INDEX_NONE;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FText Text;
	/** `[short="..."]` (a dialogue wheel's paraphrase), else empty. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FText ShortText;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TMap<FName, FString> Tags;
	/** Always true for now: unavailable options are hidden (showing them disabled is a later feature). */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") bool bEnabled = true;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FText DisabledReason;
	/** Chosen before in this conversation. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") bool bSeen = false;
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabChoiceView
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TWeakObjectPtr<UDirLabConversation> Conversation;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TArray<FDirLabOptionView> Options;
	/** The line said right before the choice (the question), when there was one. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FDirLabLineView Prompt;
	/** 0: no time limit. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") float TimeoutSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName DefaultOptionId;
};
