// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPtr.h"

class AActor;
class UDirLabSubsystem;
class USoundWave;

/** Injectable voice I/O. Handles are non-zero and unique while live. */
class DIRECTORLAB_API IDirLabVoiceBackend
{
public:
	virtual ~IDirLabVoiceBackend() = default;
	virtual uint32 RequestLoad(const TSoftObjectPtr<USoundWave>& Sound, TFunction<void(USoundWave*)> Done) = 0;
	virtual void CancelLoad(uint32 Handle) = 0;
	virtual float GetDuration(const USoundWave* Sound) const = 0;
	virtual uint32 Start(USoundWave* Sound, AActor* AttachTo, bool bRadio, FName Channel, TFunction<void()> Finished) = 0;
	virtual void Stop(uint32 Handle) = 0;
	virtual void SetPaused(uint32 Handle, bool bPaused) = 0;
};

/** Production backend; load ownership remains in the subsystem cache. */
DIRECTORLAB_API TUniquePtr<IDirLabVoiceBackend> MakeDirLabAudioComponentBackend(UDirLabSubsystem* Subsystem);
