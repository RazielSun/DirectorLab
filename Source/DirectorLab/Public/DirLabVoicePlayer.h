// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabVoiceBackend.h"
#include "UObject/Object.h"
#include "DirLabVoicePlayer.generated.h"

class AActor;
class USoundWave;

/** One conversation's asynchronous load, playback and fixed-delta padding state. */
UCLASS()
class DIRECTORLAB_API UDirLabVoicePlayer : public UObject
{
	GENERATED_BODY()
public:
	virtual void BeginDestroy() override;
	void Initialize(IDirLabVoiceBackend* InBackend);
	void TakeBackend(TUniquePtr<IDirLabVoiceBackend> InBackend);
	/** bPositional: the speaker is bound to an actor; without it (gone) the line gets no voice ("speaker_gone"), never a
	 *  2D sound. A load slower than DirLabSettings::VoiceLoadTimeout falls back to the subtitle timing
	 *  ("load_timeout"), and a sound whose finish never arrives ends 2 s after its duration (watchdogs). */
	void BeginLine(const TSoftObjectPtr<USoundWave>& Sound, AActor* AttachTo, bool bRadio, FName Channel,
		float Padding, bool bEnabled, bool bPositional, TFunction<void()> Completed, TFunction<void(FName)> Fallback);
	/** RealDeltaSeconds: unscaled seconds for the load timeout and the sound watchdog (< 0: DeltaSeconds). */
	void Advance(float DeltaSeconds, float RealDeltaSeconds = -1.0f);
	void Pause();
	void Resume();
	void StopAll();
	bool IsControllingLine() const { return bControlsLine; }
	uint32 GetGeneration() const { return Generation; }

private:
	void Resolve(uint32 ExpectedGeneration, USoundWave* Sound);
	void StartResolved(uint32 ExpectedGeneration);
	void FallBack(FName Cause);
	void OnFinished(uint32 ExpectedGeneration);
	TUniquePtr<IDirLabVoiceBackend> OwnedBackend;
	IDirLabVoiceBackend* Backend = nullptr;
	TWeakObjectPtr<AActor> AttachActor;
	/** UPROPERTY: the voice cache may release its reference (LRU) while this line still plays. */
	UPROPERTY() TObjectPtr<USoundWave> ResolvedWave;
	TFunction<void()> OnCompleted;
	TFunction<void(FName)> OnFallback;
	FName ActiveChannel;
	uint32 Generation = 0;
	uint32 LoadHandle = 0;
	uint32 SoundHandle = 0;
	float VoicePadding = 0.0f;
	float PaddingElapsed = 0.0f;
	float LoadElapsed = 0.0f;
	float LoadTimeout = 5.0f;
	float PlayElapsed = 0.0f;
	float WaveDuration = 0.0f;
	bool bPositional = false;
	bool bRadio = false;
	bool bPaused = false;
	bool bControlsLine = false;
	bool bPadding = false;
	bool bFallbackReported = false;
};
