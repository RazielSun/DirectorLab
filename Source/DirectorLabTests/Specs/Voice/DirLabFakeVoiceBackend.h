// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabVoiceBackend.h"

class FDirLabFakeVoiceBackend final : public IDirLabVoiceBackend
{
public:
	virtual uint32 RequestLoad(const TSoftObjectPtr<USoundWave>& Sound, TFunction<void(USoundWave*)> Done) override
	{
		const uint32 Handle = Allocate(Loads);
		Loads.Add(Handle, MoveTemp(Done));
		return Handle;
	}

	virtual void CancelLoad(uint32 Handle) override
	{
		TFunction<void(USoundWave*)> Callback;
		if (Loads.RemoveAndCopyValue(Handle, Callback)) CancelledLoads.Add(MoveTemp(Callback));
	}

	virtual float GetDuration(const USoundWave* Sound) const override { return Duration; }

	virtual uint32 Start(USoundWave* Sound, AActor* AttachTo, bool bInRadio, FName InChannel, TFunction<void()> Finished) override
	{
		const uint32 Handle = Allocate(Sounds);
		Sounds.Add(Handle, MoveTemp(Finished));
		bLastRadio = bInRadio;
		LastChannel = InChannel;
		++StartCalls;
		return Handle;
	}

	virtual void Stop(uint32 Handle) override { if (Sounds.Remove(Handle) > 0) ++StopCalls; }
	virtual void SetPaused(uint32 Handle, bool bPaused) override
	{
		if (Sounds.Contains(Handle)) PauseEdges.Add(bPaused);
	}

	void CompleteLoad(USoundWave* Wave)
	{
		if (Loads.IsEmpty()) return;
		const uint32 Handle = Loads.CreateConstIterator().Key();
		TFunction<void(USoundWave*)> Callback;
		Loads.RemoveAndCopyValue(Handle, Callback);
		if (Callback) Callback(Wave);
	}

	void FireCancelled(USoundWave* Wave)
	{
		if (CancelledLoads.IsEmpty()) return;
		TFunction<void(USoundWave*)> Callback = MoveTemp(CancelledLoads[0]);
		CancelledLoads.RemoveAt(0);
		if (Callback) Callback(Wave);
	}

	void FinishSound()
	{
		if (Sounds.IsEmpty()) return;
		const uint32 Handle = Sounds.CreateConstIterator().Key();
		TFunction<void()> Callback;
		Sounds.RemoveAndCopyValue(Handle, Callback);
		if (Callback) Callback();
	}

	int32 NumLiveLoads() const { return Loads.Num(); }
	int32 NumLiveSounds() const { return Sounds.Num(); }
	float Duration = 1.0f;
	bool bLastRadio = false;
	FName LastChannel;
	int32 StartCalls = 0;
	int32 StopCalls = 0;
	TArray<bool> PauseEdges;

private:
	template <typename Value>
	uint32 Allocate(const TMap<uint32, Value>& Live)
	{
		do { ++NextHandle; } while (NextHandle == 0 || Live.Contains(NextHandle));
		return NextHandle;
	}
	TMap<uint32, TFunction<void(USoundWave*)>> Loads;
	TArray<TFunction<void(USoundWave*)>> CancelledLoads;
	TMap<uint32, TFunction<void()>> Sounds;
	uint32 NextHandle = 0;
};
