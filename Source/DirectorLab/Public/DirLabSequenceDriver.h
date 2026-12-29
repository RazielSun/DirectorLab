// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "DirLabSequenceDriver.generated.h"

class AActor;
class ALevelSequenceActor;
class APlayerController;
class ULevelSequence;
class ULevelSequencePlayer;

DECLARE_DELEGATE(FDirLabSequenceFinished);

/**
 * Plays the shots of one LevelSequence for a conversation. Each <<sequence path marker=A to=B>> is a segment: from marked
 * frame A up to marked frame B (PlayTo), then OnFinished. Marked frames are passed by label, so the engine converts tick
 * resolution to display rate.
 *
 * One driver = one player and one sequence actor for every segment of the same asset: the next segment continues
 * where the previous one stopped (no jump when it starts at the previous `to`), spawnables stay spawned and no
 * RestoreState runs between segments.
 *
 * A segment ends only when the play position reaches `to` (or the sequence ends): a pause from anywhere else, including
 * the conversation's own Pause, never counts as the end of a shot.
 */
UCLASS()
class DIRECTORLAB_API UDirLabSequenceDriver : public UObject
{
	GENERATED_BODY()
public:
	/** Creates the player and actor and plays the first segment. */
	bool Start(ULevelSequence* Sequence, const TMap<FName, AActor*>& Roles, const FTransform& Origin, FName FromMarker, FName ToMarker);
	/** Same asset, next segment: continues in this player. False when the markers are missing or out of order. */
	bool PlaySegment(FName FromMarker, FName ToMarker);
	/** Puts the segment's end on screen without playing it: jump to `to` and hold (skip fast-forward). */
	bool SeekSegmentEnd(FName FromMarker, FName ToMarker);
	bool IsFor(const ULevelSequence* Sequence) const;
	/** Jumps to the current segment's `to` marker and holds there (the shot counts as played; no OnFinished). */
	bool SkipToEnd();
	/** The conversation paused: the shot holds its frame. Resume continues to `to`. */
	void Pause();
	void Resume();
	/** The current segment reached `to` (also true after SkipToEnd / SeekSegmentEnd). */
	bool IsSegmentDone() const { return bSegmentDone; }
	/** Stops, destroys the sequence actor and, with bRestoreCamera, gives the view back to what it was before the first shot. */
	void StopAndRestore(bool bRestoreCamera = true);
	/** A driver for another asset takes over the camera the first shot saved, so the scene restores to the gameplay view. */
	void InheritViewTarget(const UDirLabSequenceDriver& Previous) { PreviousViewTarget = Previous.PreviousViewTarget; bInheritedViewTarget = true; }
	/** Seconds of camera blend back to gameplay on StopAndRestore; < 0: DirLabSettings::CameraReturnBlend. */
	void SetReturnBlend(float Seconds) { ReturnBlend = Seconds; }
#if WITH_DEV_AUTOMATION_TESTS
	bool HasBoundDelegatesForTest() const { return OnFinished.IsBound(); }
	ULevelSequencePlayer* GetPlayerForTest() const { return Player; }
	ALevelSequenceActor* GetSequenceActorForTest() const { return SequenceActor; }
	/** Display-rate frame of a marker of this driver's sequence (INDEX_NONE frame when missing). */
	FFrameTime GetMarkerTimeForTest(FName Marker) const;
#endif
	FDirLabSequenceFinished OnFinished;
private:
	bool ResolveSegment(FName FromMarker, FName ToMarker) const;
	FFrameTime MarkerTime(const FString& Marker) const;
	void Play();
	UFUNCTION() void HandlePause();
	UFUNCTION() void HandleFinished();
	void ReportDone();
	UPROPERTY() TObjectPtr<ALevelSequenceActor> SequenceActor;
	UPROPERTY() TObjectPtr<ULevelSequencePlayer> Player;
	UPROPERTY() TObjectPtr<ULevelSequence> PlayedSequence;
	TWeakObjectPtr<APlayerController> PlayerController;
	TWeakObjectPtr<AActor> PreviousViewTarget;
	FString EndMarker;
	bool bInheritedViewTarget = false;
	bool bStopped = false;
	bool bSegmentDone = false;
	bool bHeldByOwner = false;
	float ReturnBlend = -1.0f;
};
