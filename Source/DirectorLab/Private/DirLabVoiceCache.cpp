// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// UDirLabSubsystem: voice routing and the voice cache.
#include "DirLabVoiceCache.h"
#include "DirLabSubsystem.h"

#include "DirLabConversation.h"
#include "DirLabCore.h"
#include "DirLabSettings.h"
#include "DirLabScriptAsset.h"
#include "DirLabVoiceBackend.h"
#include "Engine/AssetManager.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundWave.h"

void UDirLabSubsystem::LoadVoiceRouting()
{
	const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
	RadioSubmix = Settings->RadioSubmix.LoadSynchronous();
	BarkAttenuation = Settings->BarkAttenuation.LoadSynchronous();
	VoiceConcurrency.Reset();
	for (const TPair<FName, TSoftObjectPtr<USoundConcurrency>>& Pair : Settings->ChannelConcurrency)
	{
		if (USoundConcurrency* Loaded = Pair.Value.LoadSynchronous()) VoiceConcurrency.Add(Pair.Key, Loaded);
	}
	// A configured routing asset that is null here was not cooked (the editor module adds them to the cook).
	const bool bMissing = (!Settings->RadioSubmix.IsNull() && !RadioSubmix) || (!Settings->BarkAttenuation.IsNull() && !BarkAttenuation)
		|| VoiceConcurrency.Num() != Settings->ChannelConcurrency.Num();
	UE_LOG(LogDirLab, Display, TEXT("DirectorLab voice routing: radio submix %s, bark attenuation %s, channel concurrency %d/%d"),
		*GetNameSafe(RadioSubmix), *GetNameSafe(BarkAttenuation), VoiceConcurrency.Num(), Settings->ChannelConcurrency.Num());
	if (bMissing) UE_LOG(LogDirLab, Warning, TEXT("DirectorLab: a voice routing asset from DirLabSettings did not load (not cooked?)"));
}

USoundConcurrency* UDirLabSubsystem::GetVoiceConcurrency(FName Channel) const
{
	const TObjectPtr<USoundConcurrency>* Found = VoiceConcurrency.Find(Channel);
	return Found ? Found->Get() : nullptr;
}

void UDirLabSubsystem::ResetVoiceCache()
{
	if (!VoiceCache) return;
	for (TPair<FDirLabVoiceCacheKey, FDirLabVoiceCache::FEntry>& Pair : VoiceCache->Entries)
	{
		FDirLabVoiceCache::FEntry& Entry = Pair.Value;
		if (Entry.Streamable) Entry.Streamable->CancelHandle();
		if (VoiceCache->TestBackend && Entry.BackendHandle != 0) VoiceCache->TestBackend->CancelLoad(Entry.BackendHandle);
	}
	IDirLabVoiceBackend* TestBackend = VoiceCache->TestBackend;
	const EDirLabVoicePreload Policy = VoiceCache->Policy;
	VoiceCache = MakeShared<FDirLabVoiceCache>();
	VoiceCache->TestBackend = TestBackend;
	VoiceCache->Policy = Policy;
}

const FDirLabVoiceEntry* UDirLabSubsystem::FindVoiceEntry(const UDirLabScriptAsset& Asset, FName LineId)
{
	const TArray<FString> Cultures = FInternationalization::Get().GetCurrentCulture()->GetPrioritizedParentCultureNames();
	for (const FString& Culture : Cultures)
	{
		const FDirLabVoiceEntry* Entry = Asset.Voice.FindByPredicate([LineId, &Culture](const FDirLabVoiceEntry& Candidate)
		{
			return Candidate.LineId == LineId && Candidate.Culture.Equals(Culture, ESearchCase::IgnoreCase);
		});
		if (Entry) return Entry;
	}
	return nullptr;
}

void UDirLabSubsystem::RegisterVoiceAsset(const UDirLabScriptAsset* Asset, bool bPreload)
{
	if (!Asset) return;
	if (!VoiceCache) VoiceCache = MakeShared<FDirLabVoiceCache>();
	for (const FDirLabVoiceEntry& Voice : Asset->Voice)
	{
		if (Voice.Sound.IsNull()) continue;
		const FSoftObjectPath Path = Voice.Sound.ToSoftObjectPath();
		FDirLabVoiceCacheKey Key{FSoftObjectPath(Asset), Voice.Culture, Voice.LineId};
		FDirLabVoiceCache::FEntry& Entry = VoiceCache->Entries.FindOrAdd(Key);
		VoiceCache->Paths.Add(Path, Key);
		Entry.Sound = Voice.Sound;
		// Only the culture the player hears now is preloaded and pinned; another culture loads on demand.
		if (!bPreload || FindVoiceEntry(*Asset, Voice.LineId) != &Voice) continue;
		Entry.bPinnedForever = true;
		StartVoiceCacheEntry(Path);
	}
}

void UDirLabSubsystem::PreloadVoiceAsset(const UDirLabScriptAsset* Asset, TConstArrayView<FName> Lines)
{
	if (!Asset || !VoiceCache || VoiceCache->Policy != EDirLabVoicePreload::OnTrigger) return;
	for (const FDirLabVoiceEntry& Voice : Asset->Voice)
	{
		if (Voice.Sound.IsNull() || (!Lines.IsEmpty() && !Lines.Contains(Voice.LineId))) continue;
		if (FindVoiceEntry(*Asset, Voice.LineId) != &Voice) continue;  // Current culture only
		const FSoftObjectPath Path = Voice.Sound.ToSoftObjectPath();
		const FDirLabVoiceCacheKey Key{FSoftObjectPath(Asset), Voice.Culture, Voice.LineId};
		FDirLabVoiceCache::FEntry& Entry = VoiceCache->Entries.FindOrAdd(Key);
		VoiceCache->Paths.Add(Path, Key);
		Entry.Sound = Voice.Sound;
		++Entry.PinCount;
		StartVoiceCacheEntry(Path);
	}
}

void UDirLabSubsystem::ReleaseVoiceAsset(const UDirLabScriptAsset* Asset, TConstArrayView<FName> Lines)
{
	if (!Asset || !VoiceCache || VoiceCache->Policy != EDirLabVoicePreload::OnTrigger) return;
	for (const FDirLabVoiceEntry& Voice : Asset->Voice)
	{
		if (Voice.Sound.IsNull() || (!Lines.IsEmpty() && !Lines.Contains(Voice.LineId))) continue;
		FDirLabVoiceCache::FEntry* Entry = VoiceCache->Entries.Find(FDirLabVoiceCacheKey{FSoftObjectPath(Asset), Voice.Culture, Voice.LineId});
		if (!Entry || Entry->PinCount <= 0) continue;
		// The scene ended: its voice is no longer pinned; loaded entries join the LRU (the next scene may reuse them).
		if (--Entry->PinCount > 0) continue;
		if (Entry->Loaded.IsValid()) VoiceCache->Touch(Voice.Sound.ToSoftObjectPath(), *Entry);
		else if (Entry->Waiters.IsEmpty())
		{
			if (Entry->Streamable) Entry->Streamable->CancelHandle();
			if (VoiceCache->TestBackend && Entry->BackendHandle != 0) VoiceCache->TestBackend->CancelLoad(Entry->BackendHandle);
			Entry->Streamable.Reset();
			Entry->BackendHandle = 0;
		}
	}
}

void UDirLabSubsystem::StartVoiceCacheEntry(const FSoftObjectPath& Path)
{
	if (!VoiceCache) return;
	const FDirLabVoiceCacheKey* Key = VoiceCache->Paths.Find(Path);
	FDirLabVoiceCache::FEntry* Entry = Key ? VoiceCache->Entries.Find(*Key) : nullptr;
	if (!Entry || Entry->Loaded.IsValid() || Entry->Streamable || Entry->BackendHandle != 0) return;
	const TWeakObjectPtr<UDirLabSubsystem> WeakThis(this);
	if (VoiceCache->TestBackend)
	{
		Entry->BackendHandle = VoiceCache->TestBackend->RequestLoad(Entry->Sound, [WeakThis, Path](USoundWave* Wave)
		{
			if (UDirLabSubsystem* Self = WeakThis.Get()) Self->CompleteVoiceLoad(Path, Wave);
		});
		return;
	}
	if (USoundWave* Existing = Entry->Sound.Get()) { CompleteVoiceLoad(Path, Existing); return; }
	Entry->Streamable = UAssetManager::GetStreamableManager().RequestAsyncLoad(Path, [WeakThis, Path]()
	{
		if (UDirLabSubsystem* Self = WeakThis.Get()) Self->CompleteVoiceLoad(Path, Cast<USoundWave>(Path.ResolveObject()));
	});
	if (!Entry->Streamable) CompleteVoiceLoad(Path, nullptr);
}

void UDirLabSubsystem::CompleteVoiceLoad(const FSoftObjectPath& Path, USoundWave* Wave)
{
	if (!VoiceCache) return;
	const FDirLabVoiceCacheKey* Key = VoiceCache->Paths.Find(Path);
	FDirLabVoiceCache::FEntry* Entry = Key ? VoiceCache->Entries.Find(*Key) : nullptr;
	if (!Entry) return;
	Entry->BackendHandle = 0;
	Entry->Streamable.Reset();
	if (Wave) Entry->Loaded.Reset(Wave);
	TMap<uint32, TFunction<void(USoundWave*)>> Waiters = MoveTemp(Entry->Waiters);
	if (Wave) VoiceCache->Touch(Path, *Entry);
	for (TPair<uint32, TFunction<void(USoundWave*)>>& Pair : Waiters)
	{
		VoiceCache->Subscriptions.Remove(Pair.Key);
		if (Pair.Value) Pair.Value(Wave);
	}
}

uint32 UDirLabSubsystem::RequestVoiceLoad(const TSoftObjectPtr<USoundWave>& Sound, TFunction<void(USoundWave*)> Done)
{
	if (!VoiceCache) VoiceCache = MakeShared<FDirLabVoiceCache>();
	const FSoftObjectPath Path = Sound.ToSoftObjectPath();
	const FDirLabVoiceCacheKey* ExistingKey = VoiceCache->Paths.Find(Path);
	const FDirLabVoiceCacheKey Key = ExistingKey ? *ExistingKey : FDirLabVoiceCacheKey{Path, FString(), NAME_None};
	FDirLabVoiceCache::FEntry& Entry = VoiceCache->Entries.FindOrAdd(Key);
	VoiceCache->Paths.FindOrAdd(Path, Key);
	Entry.Sound = Sound;
	if (Entry.Loaded.IsValid()) { VoiceCache->Touch(Path, Entry); if (Done) Done(Entry.Loaded.Get()); return 0; }
	do { ++VoiceCache->NextSubscription; } while (VoiceCache->NextSubscription == 0 || VoiceCache->Subscriptions.Contains(VoiceCache->NextSubscription));
	const uint32 Subscription = VoiceCache->NextSubscription;
	Entry.Waiters.Add(Subscription, MoveTemp(Done));
	VoiceCache->Subscriptions.Add(Subscription, Path);
	StartVoiceCacheEntry(Path);
	return VoiceCache->Subscriptions.Contains(Subscription) ? Subscription : 0;
}

void UDirLabSubsystem::CancelVoiceLoad(uint32 Handle)
{
	if (!VoiceCache || Handle == 0) return;
	FSoftObjectPath Path;
	if (!VoiceCache->Subscriptions.RemoveAndCopyValue(Handle, Path)) return;
	const FDirLabVoiceCacheKey* Key = VoiceCache->Paths.Find(Path);
	FDirLabVoiceCache::FEntry* Entry = Key ? VoiceCache->Entries.Find(*Key) : nullptr;
	if (!Entry) return;
	Entry->Waiters.Remove(Handle);
	if (Entry->IsPinned() || !Entry->Waiters.IsEmpty()) return;
	if (Entry->Streamable) Entry->Streamable->CancelHandle();
	if (VoiceCache->TestBackend && Entry->BackendHandle != 0) VoiceCache->TestBackend->CancelLoad(Entry->BackendHandle);
	Entry->Streamable.Reset();
	Entry->BackendHandle = 0;
}

void UDirLabSubsystem::BeginVoiceAssetReplacement()
{
	ResetVoiceCache();
	if (!VoiceCache) VoiceCache = MakeShared<FDirLabVoiceCache>();
	VoiceCache->Policy = GetDefault<UDirLabSettings>()->Preload;
}

#if WITH_DEV_AUTOMATION_TESTS
void UDirLabSubsystem::SetVoiceLoadBackendForTest(IDirLabVoiceBackend* Backend)
{
	ResetVoiceCache();
	if (!VoiceCache) VoiceCache = MakeShared<FDirLabVoiceCache>();
	VoiceCache->TestBackend = Backend;
}

void UDirLabSubsystem::SetVoicePreloadForTest(EDirLabVoicePreload Policy)
{
	if (!VoiceCache) VoiceCache = MakeShared<FDirLabVoiceCache>();
	VoiceCache->Policy = Policy;
}

void UDirLabSubsystem::InstallVoiceAssetForTest(const UDirLabScriptAsset* Asset)
{
	ResetVoiceCache();
	RegisterVoiceAsset(Asset, VoiceCache && VoiceCache->Policy == EDirLabVoicePreload::OnLoad);
}

int32 UDirLabSubsystem::GetVoicePendingLoadCountForTest() const
{
	if (!VoiceCache) return 0;
	int32 Count = 0;
	for (const TPair<FDirLabVoiceCacheKey, FDirLabVoiceCache::FEntry>& Pair : VoiceCache->Entries)
		if (Pair.Value.Streamable.IsValid() || Pair.Value.BackendHandle != 0) ++Count;
	return Count;
}

int32 UDirLabSubsystem::GetVoicePinnedCountForTest() const
{
	if (!VoiceCache) return 0;
	int32 Count = 0;
	for (const TPair<FDirLabVoiceCacheKey, FDirLabVoiceCache::FEntry>& Pair : VoiceCache->Entries)
		if (Pair.Value.IsPinned()) ++Count;
	return Count;
}

int32 UDirLabSubsystem::GetVoiceStrongEntryCountForTest() const
{
	if (!VoiceCache) return 0;
	int32 Count = 0;
	for (const TPair<FDirLabVoiceCacheKey, FDirLabVoiceCache::FEntry>& Pair : VoiceCache->Entries)
		if (Pair.Value.Loaded.IsValid()) ++Count;
	return Count;
}
#endif
