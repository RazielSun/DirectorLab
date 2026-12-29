// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabHost.h"
#include "UObject/Object.h"
#include "DirLabDefaultHost.generated.h"

class AAIController;
class APlayerController;
class UWorld;

/**
 * The host a project gets without writing one (DirLabSettings::bUseDefaultHost): every speaker is available while its
 * actor lives, the listener is the first local player's pawn, script events reach Blueprint through
 * UDirLabSubsystem::OnScriptEventEvent, and staging is the default stager below. A game host that registers later
 * replaces it (scenes it staged are still released here).
 *
 * Default stager, per staging handle, each one undoing only what it did (nested scenes release in any order:
 * input through the engine's counters, HUD, invulnerability, AI pause and hiding through a hold count per object).
 * Only locally controlled players are staged - never a remote player's controller or pawn on a server. only
 * the request's LocalPlayers (the players taking part in the scene: their pawn is a role, else the listener's player, as
 * a sequence's camera cut), every local player for a request without them:
 * - input: Look ignores move input, None ignores move and look input (the engine's counters on each local player);
 * - hud: Subtitles / None hide each local player's AHUD while any scene asks for it;
 * - fade_in / fade_out: camera fade of each local player from black when the scene starts / ends.
 * World-wide effects, standalone only (in a networked world they would change other players' game; a networked game
 * stages those itself in its own host):
 * - ai: Hold pauses the brain of every AI controller whose pawn is not a participant;
 * - damage: off makes the staged players' pawns invulnerable;
 * - hide: others hides every other pawn, a role list hides those roles' actors.
 */
UCLASS()
class DIRECTORLAB_API UDirLabDefaultHost : public UObject, public IDirLabHost
{
	GENERATED_BODY()
public:
	virtual bool IsSpeakerAvailable(FName SpeakerId, const AActor* Actor) const override;
	virtual float GetTargetIntensity() const override { return TargetIntensity; }
	virtual AActor* GetListener() const override;
	virtual bool ApplyStaging(const FDirLabStagingRequest& Request, FDirLabStagingHandle& OutHandle) override;
	virtual void ReleaseStaging(FDirLabStagingHandle Handle) override;
	/** Script events reach Blueprint through the subsystem's OnScriptEventEvent (for every host). */
	virtual void OnScriptEvent(FName Event, const FDirLabEventArgs& Args) override {}
	TScriptInterface<IDirLabHost> AsInterface();
	/** `$intensity` target in [0,1] (UDirLabSubsystem::SetDefaultHostIntensity). */
	float TargetIntensity = 0.0f;
	int32 NumLiveStagingForTest() const { return Applied.Num(); }
	/** Locally controlled players in controller order (the first is the listener's). */
	void GetLocalPlayers(TArray<APlayerController*>& Out) const;
private:
	struct FPlayerEntry
	{
		TWeakObjectPtr<APlayerController> Controller;
		bool bIgnoreMove = false;
		bool bIgnoreLook = false;
		bool bHidHud = false;
	};
	struct FApplied
	{
		uint32 Id = 0;
		float FadeOut = 0.0f;
		TArray<FPlayerEntry> Players;
		/** Objects whose hold count this handle raised. */
		TArray<TWeakObjectPtr<APawn>> InvulnerablePawns;
		TArray<TWeakObjectPtr<AAIController>> PausedAi;
		TArray<TWeakObjectPtr<AActor>> Hidden;
	};
	struct FHudState
	{
		int32 Hiders = 0;
		bool bWasShown = true;
	};
	TArray<FApplied> Applied;
	TMap<TWeakObjectPtr<APlayerController>, FHudState> HudStates;
	/** How many live handles hold each object changed by this host; the object is restored when it reaches zero.
	 *  An object the game had already changed (invulnerable, paused, hidden) is never counted, so never restored. */
	TMap<TWeakObjectPtr<UObject>, int32> DamageHolds;
	TMap<TWeakObjectPtr<UObject>, int32> AiHolds;
	TMap<TWeakObjectPtr<UObject>, int32> HideHolds;
	uint32 NextId = 1;
	bool bNetworkSkipLogged = false;
};
