// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabEndReason.generated.h"

UENUM(BlueprintType)
enum class EDirLabEndReason : uint8
{
	Completed, Skipped, Cancelled, Dropped, Stale, SpeakerLost, Error, WorldEnd,
	/** A save state was applied while the conversation was live (it is not part of the loaded state). */
	Reloaded
};

/** Only these ends make a scene "played". Any other end of a scene that already
 *  presented something rolls its commit back (plays, once, a sequential pool step): it can play again. */
inline bool DirLabCountsAsPlayed(EDirLabEndReason Reason)
{
	return Reason == EDirLabEndReason::Completed || Reason == EDirLabEndReason::Skipped;
}

/** Why an open choice closed (UI hides its widget on every one of them). */
UENUM(BlueprintType)
enum class EDirLabChoiceEndReason : uint8
{
	/** The player (or code) picked an option. */
	Chosen,
	/** The conversation was paused or interrupted; OnChoiceStarted comes again when it resumes at the same choice. */
	Interrupted,
	/** The conversation ended while the choice was open. */
	Finished,
};
