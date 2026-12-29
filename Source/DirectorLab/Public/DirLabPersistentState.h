// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabSaveState.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "DirLabPersistentState.generated.h"

class UDirLabSubsystem;

/**
 * The narrative state that outlives a world. UDirLabSubsystem lives in the world, so OpenLevel would reset its
 * facts; the world hands its state (persistent facts, once, plays, cooldowns) to this game instance subsystem when it
 * ends, and the next world's DirectorLab takes it back as soon as its assets are installed (DirLabSettings::
 * bCarryStateAcrossLevels). A save loaded before the world is ready waits here too.
 *
 * Blueprint: Capture Save State / Apply Save State work at any time (in a menu, before the level exists): with a live
 * world they act on it, otherwise on the state kept here.
 */
UCLASS()
class DIRECTORLAB_API UDirLabPersistentState : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	/** The current world's state, else what the last world left (a level change in progress), else an empty state. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab|Save", meta = (DisplayName = "Capture DirectorLab Save State"))
	FDirLabSaveState CaptureSaveState() const;
	/** Applies to the current world's DirectorLab, or keeps the state for the next world's install. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab|Save", meta = (DisplayName = "Apply DirectorLab Save State"))
	bool ApplySaveState(const FDirLabSaveState& State, bool bStrict, FString& OutError);
	/** A loaded save or a level change's state waits for the next install. */
	UFUNCTION(BlueprintPure, Category = "DirectorLab|Save")
	bool HasPendingState() const { return bHasPending || bHasCarried; }
	/** "New Game": forgets the carried and pending state and resets the current world's DirectorLab (live scenes
	 *  end with Reloaded, persistent facts, once, plays and cooldowns are cleared). Call before loading the first level. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab|Save", meta = (DisplayName = "Reset DirectorLab For New Game"))
	void ResetForNewGame();
	/** Bumped by every explicit load or new game: a world's retained snapshot older than it must not apply. */
	uint32 GetExplicitSerial() const { return ExplicitSerial; }

	/** World teardown: the state the next world continues from. */
	void Carry(const FDirLabSaveState& State);
	/** Install: an explicit save wins over the carried state; both are consumed. */
	bool Take(FDirLabSaveState& OutState, EDirLabSaveApply& OutMode);

private:
	UDirLabSubsystem* LiveWorldDirector() const;
	FDirLabSaveState Carried;
	FDirLabSaveState Pending;
	EDirLabSaveApply PendingMode = EDirLabSaveApply::Lenient;
	bool bHasCarried = false;
	bool bHasPending = false;
	uint32 ExplicitSerial = 0;
};
