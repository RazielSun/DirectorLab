// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabStaging.generated.h"

class AActor;
class APlayerController;
class UDirLabConversation;
class UWorld;

UENUM(BlueprintType) enum class EDirLabInputStage : uint8 { Full, Look, None };
UENUM(BlueprintType) enum class EDirLabHudStage : uint8 { Full, Subtitles, None };
UENUM(BlueprintType) enum class EDirLabCameraStage : uint8 { Keep, Sequence };
UENUM(BlueprintType) enum class EDirLabAiStage : uint8 { Run, Hold };

/** What a scene asks the stager for (its profile), and whom it concerns. */
USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabStagingRequest
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") EDirLabInputStage Input = EDirLabInputStage::Full;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") EDirLabHudStage Hud = EDirLabHudStage::Full;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") EDirLabCameraStage Camera = EDirLabCameraStage::Keep;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") EDirLabAiStage Ai = EDirLabAiStage::Run;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") bool bDamageOff = false;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") bool bHideOthers = false;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TArray<FName> HideRoles;
	/** The scene's role actors (Blueprint: UDirLabSubsystem::GetStagedActors). */
	UPROPERTY() TArray<TWeakObjectPtr<AActor>> Participants;
	/** The resolved actor per role, so a hide-role list can name exactly its actors. */
	UPROPERTY() TMap<FName, TWeakObjectPtr<AActor>> RoleActors;
	/**
	 * The locally controlled players the scene is staged for (input, HUD, fade): those whose pawn is a role actor
	 * of the scene, else the listener's player (the one a <<sequence>> camera cut is shown to). Filled by DirectorLab;
	 * empty in a request built by hand, which the default host then applies to every local player.
	 * Blueprint: UDirLabSubsystem::GetStagedLocalPlayers.
	 */
	UPROPERTY() TArray<TWeakObjectPtr<APlayerController>> LocalPlayers;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") float FadeIn = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") float FadeOut = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") bool bSkippable = false;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") float SkipHoldSeconds = 0.5f;
	/** Camera blend back to gameplay after the scene's sequence (profile blend_out); < 0: DirLabSettings::CameraReturnBlend. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") float BlendOut = -1.0f;
	bool IsDefault() const;
};

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabStagingHandle
{
	GENERATED_BODY()
	UPROPERTY() uint32 Id = 0;
	bool IsValid() const { return Id != 0; }
	void Reset() { Id = 0; }
};

/**
 * "a scene is being staged", for bridges (input blocking, camera adoption, animation adoption) and game code.
 * UDirLabSubsystem::OnStagingBegan / OnStagingEnded carry one of these; see docs/lifecycle.md "Staging contract".
 */
USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabStagingInfo
{
	GENERATED_BODY()
	/** Unique per staging in this world (never reused); pairs a Began with its Ended. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") int32 StagingId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TWeakObjectPtr<UDirLabConversation> Conversation;
	/** The scene's profile (`profile:` of its node). */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName Profile;
	/** The scene's channel. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FName Channel;
	/** What was staged: input, HUD, camera, AI, damage, hide, fades, the role actors and the staged local players. */
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") FDirLabStagingRequest Request;
};

/** The locally controlled player controllers of World in controller order (a standalone game: every controller). */
DIRECTORLAB_API void DirLabGetLocalPlayers(const UWorld* World, TArray<APlayerController*>& Out);
