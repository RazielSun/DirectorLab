// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabSettings.h"
#include "Engine/StreamableManager.h"
#include "Sound/SoundWave.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"

class IDirLabVoiceBackend;

/** The voice cache of one UDirLabSubsystem (DirLabVoiceCache.cpp): loads by line and culture, scene pins, an LRU of
 *  unpinned loaded waves. */
struct FDirLabVoiceCacheKey
{
	FSoftObjectPath Asset;
	FString Culture;
	FName LineId;
	bool operator==(const FDirLabVoiceCacheKey& Other) const
	{
		return Asset == Other.Asset && Culture == Other.Culture && LineId == Other.LineId;
	}
	friend uint32 GetTypeHash(const FDirLabVoiceCacheKey& Key)
	{
		return HashCombine(HashCombine(GetTypeHash(Key.Asset), GetTypeHash(Key.Culture)), GetTypeHash(Key.LineId));
	}
};

struct FDirLabVoiceCache
{
	struct FEntry
	{
		TSoftObjectPtr<USoundWave> Sound;
		TStrongObjectPtr<USoundWave> Loaded;
		TSharedPtr<FStreamableHandle> Streamable;
		TMap<uint32, TFunction<void(USoundWave*)>> Waiters;
		uint32 BackendHandle = 0;
		/** Preload OnLoad: pinned while the assets are installed. */
		bool bPinnedForever = false;
		/** Scenes that preloaded this line and have not ended. */
		int32 PinCount = 0;
		bool IsPinned() const { return bPinnedForever || PinCount > 0; }
	};

	TMap<FDirLabVoiceCacheKey, FEntry> Entries;
	TMap<FSoftObjectPath, FDirLabVoiceCacheKey> Paths;
	/** Unpinned loaded entries, least recently used first; only MaxUnpinnedLoaded stay strongly referenced. */
	TArray<FSoftObjectPath> UnpinnedLru;
	static constexpr int32 MaxUnpinnedLoaded = 32;

	void Touch(const FSoftObjectPath& Path, const FEntry& Entry)
	{
		if (Entry.IsPinned()) return;
		UnpinnedLru.Remove(Path);
		UnpinnedLru.Add(Path);
		while (UnpinnedLru.Num() > MaxUnpinnedLoaded)
		{
			const FSoftObjectPath Oldest = UnpinnedLru[0];
			UnpinnedLru.RemoveAt(0);
			const FDirLabVoiceCacheKey* Key = Paths.Find(Oldest);
			if (FEntry* Old = Key ? Entries.Find(*Key) : nullptr; Old && !Old->IsPinned() && Old->Waiters.IsEmpty()) Old->Loaded.Reset();
		}
	}
	TMap<uint32, FSoftObjectPath> Subscriptions;
	IDirLabVoiceBackend* TestBackend = nullptr;
	EDirLabVoicePreload Policy = EDirLabVoicePreload::OnTrigger;
	uint32 NextSubscription = 0;
};
