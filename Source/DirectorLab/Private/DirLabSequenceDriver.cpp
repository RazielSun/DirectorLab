// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabSequenceDriver.h"

#include "DefaultLevelSequenceInstanceData.h"
#include "DirLabSettings.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Misc/EngineVersionComparison.h"
#include "MovieScene.h"

bool UDirLabSequenceDriver::Start(ULevelSequence* Sequence, const TMap<FName, AActor*>& Roles, const FTransform& Origin, FName FromMarker, FName ToMarker)
{
	if (!Sequence || FromMarker.IsNone() || ToMarker.IsNone()) return false;
	UWorld* World = GetWorld();
	if (!World) return false;
	PlayedSequence = Sequence;
	if (!ResolveSegment(FromMarker, ToMarker)) return false;
	// The player whose view the engine's camera cuts change: the first local one (UE::MovieScene camera cut handler).
	const UGameInstance* GameInstance = World->GetGameInstance();
	PlayerController = GameInstance ? GameInstance->GetFirstLocalPlayerController(World) : nullptr;
	if (!PlayerController.IsValid()) PlayerController = World->GetFirstPlayerController();
	if (PlayerController.IsValid() && !bInheritedViewTarget) PreviousViewTarget = PlayerController->GetViewTarget();
	FMovieSceneSequencePlaybackSettings Settings;
	ALevelSequenceActor* CreatedActor = nullptr;
	Player = ULevelSequencePlayer::CreateLevelSequencePlayer(this, Sequence, Settings, CreatedActor);
	SequenceActor = CreatedActor;
	if (!Player || !SequenceActor) { StopAndRestore(); return false; }
	SequenceActor->bOverrideInstanceData = true;
	UDefaultLevelSequenceInstanceData* InstanceData = NewObject<UDefaultLevelSequenceInstanceData>(SequenceActor);
	InstanceData->TransformOrigin = Origin;
	SequenceActor->DefaultInstanceData = InstanceData;
	for (const TPair<FName, AActor*>& Role : Roles)
	{
		// A role without an actor (an extra role of the trigger, an actor gone meanwhile) leaves its binding to the
		// sequence; it never fails the shot as "missing markers".
		if (!Role.Value) continue;
		SequenceActor->SetBindingByTag(Role.Key, {Role.Value}, false);
	}
	Player->OnFinished.AddDynamic(this, &UDirLabSequenceDriver::HandleFinished);
	Player->OnPause.AddDynamic(this, &UDirLabSequenceDriver::HandlePause);
	// The marked-frame form converts tick resolution to display rate.
	Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(FromMarker.ToString(), EUpdatePositionMethod::Jump));
	EndMarker = ToMarker.ToString();
	bSegmentDone = false;
	Play();
	return true;
}

bool UDirLabSequenceDriver::PlaySegment(FName FromMarker, FName ToMarker)
{
	if (!Player || bStopped || !ResolveSegment(FromMarker, ToMarker)) return false;
	// A segment that starts where the previous one stopped continues without a jump (no re-evaluation, no pop).
	const bool bContinues = FromMarker.ToString() == EndMarker && bSegmentDone;
	if (!bContinues)
	{
		// A player still playing to the previous `to` would clamp the jump to that marker: stop it first (its pause is not
		// the end of a shot: bSegmentDone).
		bSegmentDone = true;
		if (Player->IsPlaying()) Player->Pause();
		Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(FromMarker.ToString(), EUpdatePositionMethod::Jump));
	}
	EndMarker = ToMarker.ToString();
	bSegmentDone = false;
	Play();
	return true;
}

bool UDirLabSequenceDriver::SeekSegmentEnd(FName FromMarker, FName ToMarker)
{
	if (!Player || bStopped || !ResolveSegment(FromMarker, ToMarker)) return false;
	EndMarker = ToMarker.ToString();
	return SkipToEnd();
}

bool UDirLabSequenceDriver::IsFor(const ULevelSequence* Sequence) const
{
	return Sequence && Sequence == PlayedSequence && Player && !bStopped;
}

bool UDirLabSequenceDriver::ResolveSegment(FName FromMarker, FName ToMarker) const
{
	const UMovieScene* MovieScene = PlayedSequence ? PlayedSequence->GetMovieScene() : nullptr;
	if (!MovieScene || FromMarker.IsNone() || ToMarker.IsNone()) return false;
	const int32 StartIndex = MovieScene->FindMarkedFrameByLabel(FromMarker.ToString());
	const int32 EndIndex = MovieScene->FindMarkedFrameByLabel(ToMarker.ToString());
	if (StartIndex == INDEX_NONE || EndIndex == INDEX_NONE) return false;
	const TArray<FMovieSceneMarkedFrame>& Marks = MovieScene->GetMarkedFrames();
#if !UE_VERSION_OLDER_THAN(5, 9, 0)
	return Marks[EndIndex].GetStartFrame() > Marks[StartIndex].GetStartFrame();
#else
	return Marks[EndIndex].FrameNumber > Marks[StartIndex].FrameNumber;
#endif
}

FFrameTime UDirLabSequenceDriver::MarkerTime(const FString& Marker) const
{
	// Display rate, as UMovieSceneSequencePlayer::GetCurrentTime reports it.
	return Player ? FMovieSceneSequencePlaybackParams(Marker, EUpdatePositionMethod::Jump).GetPlaybackPosition(Player) : FFrameTime(FFrameNumber(int32(INDEX_NONE)));
}

void UDirLabSequenceDriver::Play()
{
	if (bHeldByOwner) return;  // Resume plays
	FMovieSceneSequencePlayToParams PlayTo;
	PlayTo.bExclusive = false;  // stop on `to` itself: the next segment starts from that exact frame
	Player->PlayTo(FMovieSceneSequencePlaybackParams(EndMarker, EUpdatePositionMethod::Play), PlayTo);
}

bool UDirLabSequenceDriver::SkipToEnd()
{
	if (!Player || bStopped || EndMarker.IsEmpty()) return false;
	// The caller continues the script itself: no OnFinished from this jump.
	bSegmentDone = true;
	// Pause before the jump: while playing to an earlier `to`, the player clamps a jump past it to that marker.
	if (Player->IsPlaying()) Player->Pause();
	Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(EndMarker, EUpdatePositionMethod::Jump));
	return true;
}

void UDirLabSequenceDriver::Pause()
{
	bHeldByOwner = true;
	if (Player && !bStopped && Player->IsPlaying()) Player->Pause();  // HandlePause ignores it: the position is not `to`
}

void UDirLabSequenceDriver::Resume()
{
	if (!bHeldByOwner) return;
	bHeldByOwner = false;
	if (Player && !bStopped && !bSegmentDone) Play();
}

void UDirLabSequenceDriver::StopAndRestore(bool bRestoreCamera)
{
	if (bStopped) return;
	bStopped = true;
	if (Player)
	{
		Player->OnFinished.RemoveDynamic(this, &UDirLabSequenceDriver::HandleFinished);
		Player->OnPause.RemoveDynamic(this, &UDirLabSequenceDriver::HandlePause);
		Player->Stop();
	}
	OnFinished.Unbind();
	if (bRestoreCamera && PlayerController.IsValid())
	{
		AActor* Target = PreviousViewTarget.Get();
		if (!Target) Target = PlayerController->GetPawn();
		if (Target) PlayerController->SetViewTargetWithBlend(Target, ReturnBlend >= 0.0f ? ReturnBlend : GetDefault<UDirLabSettings>()->CameraReturnBlend, VTBlend_Cubic);
	}
	if (SequenceActor) SequenceActor->Destroy();
	SequenceActor = nullptr;
	Player = nullptr;
}

void UDirLabSequenceDriver::HandlePause()
{
	// PlayTo pauses on `to`; any other pause (the conversation's, a debugger's, other code's) is not the end of the shot.
	if (bSegmentDone || !Player) return;
	const FFrameTime End = MarkerTime(EndMarker);
	if (End.FrameNumber.Value == INDEX_NONE) return;
	if (Player->GetCurrentTime().Time >= End - FFrameTime(1)) ReportDone();
}

void UDirLabSequenceDriver::HandleFinished()
{
	// The sequence reached its end before `to` (or `to` is the last frame): the shot is over too.
	if (!bSegmentDone) ReportDone();
}

void UDirLabSequenceDriver::ReportDone()
{
	bSegmentDone = true;
	OnFinished.ExecuteIfBound();
}

#if WITH_DEV_AUTOMATION_TESTS
FFrameTime UDirLabSequenceDriver::GetMarkerTimeForTest(FName Marker) const
{
	return MarkerTime(Marker.ToString());
}
#endif
