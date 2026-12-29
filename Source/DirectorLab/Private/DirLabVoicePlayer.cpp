// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabVoicePlayer.h"
#include "GameFramework/Actor.h"

#include "DirLabSettings.h"
#include "DirLabVoiceBackend.h"
#include "Sound/SoundWave.h"
#include "AudioDefines.h"

void UDirLabVoicePlayer::BeginDestroy()
{
	StopAll();
	OwnedBackend.Reset();
	Backend = nullptr;
	Super::BeginDestroy();
}

void UDirLabVoicePlayer::Initialize(IDirLabVoiceBackend* InBackend)
{
	StopAll();
	OwnedBackend.Reset();
	Backend = InBackend;
}

void UDirLabVoicePlayer::TakeBackend(TUniquePtr<IDirLabVoiceBackend> InBackend)
{
	StopAll();
	OwnedBackend = MoveTemp(InBackend);
	Backend = OwnedBackend.Get();
}

void UDirLabVoicePlayer::BeginLine(const TSoftObjectPtr<USoundWave>& Sound, AActor* AttachTo, bool bInRadio,
	FName Channel, float Padding, bool bEnabled, bool bInPositional, TFunction<void()> Completed, TFunction<void(FName)> Fallback)
{
	StopAll();
	OnCompleted = MoveTemp(Completed);
	OnFallback = MoveTemp(Fallback);
	AttachActor = AttachTo;
	bRadio = bInRadio;
	bPositional = bInPositional && !bInRadio;
	ActiveChannel = Channel;
	VoicePadding = FMath::Max(0.0f, FMath::IsFinite(Padding) ? Padding : 0.0f);
	const float Timeout = GetDefault<UDirLabSettings>()->VoiceLoadTimeout;
	LoadTimeout = FMath::IsFinite(Timeout) && Timeout > 0.0f ? Timeout : 5.0f;
	if (!bEnabled || !Backend) { FallBack(TEXT("disabled")); return; }
	if (Sound.IsNull()) { FallBack(TEXT("missing")); return; }
	if (bPositional && !AttachTo) { FallBack(TEXT("speaker_gone")); return; }
	bControlsLine = true;
	const uint32 ExpectedGeneration = Generation;
	LoadHandle = Backend->RequestLoad(Sound, [WeakThis = TWeakObjectPtr<UDirLabVoicePlayer>(this), ExpectedGeneration](USoundWave* Loaded)
	{
		if (UDirLabVoicePlayer* Self = WeakThis.Get()) Self->Resolve(ExpectedGeneration, Loaded);
	});
}

void UDirLabVoicePlayer::Resolve(uint32 ExpectedGeneration, USoundWave* Sound)
{
	if (ExpectedGeneration != Generation) return;
	LoadHandle = 0;
	if (!Sound) { FallBack(TEXT("failed")); return; }
	const float Duration = Backend ? Backend->GetDuration(Sound) : 0.0f;
	if (!FMath::IsFinite(Duration) || Duration <= 0.0f) { FallBack(TEXT("zero_duration")); return; }
	if (Duration >= INDEFINITELY_LOOPING_DURATION) { FallBack(TEXT("indefinite")); return; }
	ResolvedWave = Sound;
	WaveDuration = Duration;
	if (!bPaused) StartResolved(ExpectedGeneration);
}

void UDirLabVoicePlayer::StartResolved(uint32 ExpectedGeneration)
{
	if (!Backend || !ResolvedWave || SoundHandle != 0 || ExpectedGeneration != Generation) return;
	// The speaker's actor went away while the voice loaded.
	if (bPositional && !AttachActor.IsValid()) { FallBack(TEXT("speaker_gone")); return; }
	PlayElapsed = 0.0f;
	SoundHandle = Backend->Start(ResolvedWave, AttachActor.Get(), bRadio, ActiveChannel,
		[WeakThis = TWeakObjectPtr<UDirLabVoicePlayer>(this), ExpectedGeneration]()
		{
			if (UDirLabVoicePlayer* Self = WeakThis.Get()) Self->OnFinished(ExpectedGeneration);
		});
	if (SoundHandle == 0) FallBack(TEXT("failed"));
}

void UDirLabVoicePlayer::FallBack(FName Cause)
{
	bControlsLine = false;
	bPadding = false;
	ResolvedWave = nullptr;
	if (!bFallbackReported && OnFallback)
	{
		bFallbackReported = true;
		OnFallback(Cause);
	}
}

void UDirLabVoicePlayer::OnFinished(uint32 ExpectedGeneration)
{
	if (ExpectedGeneration != Generation) return;
	SoundHandle = 0;
	// The wave is done; a resume during the padding must not play it again.
	ResolvedWave = nullptr;
	bPadding = true;
	PaddingElapsed = 0.0f;
	if (VoicePadding <= 0.0f && OnCompleted) OnCompleted();
}

void UDirLabVoicePlayer::Advance(float DeltaSeconds, float RealDeltaSeconds)
{
	if (bPaused || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.0f) return;
	// Loads and sounds run in real time, not in DirectorLab's scaled time (dirlab.timescale, world time dilation):
	// the load timeout and the "sound never ended" watchdog count real seconds.
	const float RealDelta = FMath::IsFinite(RealDeltaSeconds) && RealDeltaSeconds >= 0.0f ? RealDeltaSeconds : DeltaSeconds;
	if (bControlsLine && !bPadding && SoundHandle == 0 && !ResolvedWave)
	{
		// The load has not answered: after the timeout the line runs on its subtitle timing; a late load is ignored.
		LoadElapsed += RealDelta;
		if (LoadElapsed < LoadTimeout) return;
		if (Backend && LoadHandle != 0) Backend->CancelLoad(LoadHandle);
		LoadHandle = 0;
		if (++Generation == 0) ++Generation;
		FallBack(TEXT("load_timeout"));
		return;
	}
	if (SoundHandle != 0)
	{
		// The sound never reported its end (component destroyed, device lost): end the line anyway.
		PlayElapsed += RealDelta;
		if (PlayElapsed < WaveDuration + 2.0f) return;
		if (Backend) Backend->Stop(SoundHandle);
		SoundHandle = 0;
		OnFinished(Generation);
		return;
	}
	if (!bPadding) return;
	PaddingElapsed += DeltaSeconds;
	if (PaddingElapsed < VoicePadding) return;
	bPadding = false;
	if (OnCompleted) OnCompleted();
}

void UDirLabVoicePlayer::Pause()
{
	if (bPaused) return;
	bPaused = true;
	if (Backend && SoundHandle != 0) Backend->SetPaused(SoundHandle, true);
}

void UDirLabVoicePlayer::Resume()
{
	if (!bPaused) return;
	bPaused = false;
	if (Backend && SoundHandle != 0) Backend->SetPaused(SoundHandle, false);
	else if (ResolvedWave) StartResolved(Generation);
}

void UDirLabVoicePlayer::StopAll()
{
	++Generation;
	if (Generation == 0) ++Generation;
	if (Backend && LoadHandle != 0) Backend->CancelLoad(LoadHandle);
	if (Backend && SoundHandle != 0) Backend->Stop(SoundHandle);
	LoadHandle = 0;
	SoundHandle = 0;
	ResolvedWave = nullptr;
	AttachActor.Reset();
	OnCompleted = nullptr;
	OnFallback = nullptr;
	bControlsLine = false;
	bPadding = false;
	bPaused = false;
	bFallbackReported = false;
	bPositional = false;
	LoadElapsed = 0.0f;
	PlayElapsed = 0.0f;
	WaveDuration = 0.0f;
}
