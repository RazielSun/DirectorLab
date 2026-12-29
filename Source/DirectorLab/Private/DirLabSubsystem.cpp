// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabSubsystem.h"

#include "DirLabConversation.h"
#include "DirLabCore.h"
#include "DirLabDirectorAsset.h"
#include "DirLabEnvironment.h"
#include "DirLabScriptAsset.h"
#include "DirLabSettings.h"
#include "DirLabVoiceBackend.h"
#include "DirLabVoiceCache.h"
#include "DirLabHost.h"
#include "DirLabDefaultHost.h"
#include "DirLabFunctionProvider.h"
#include "DirLabPersistentState.h"
#include "DirLabPresentation.h"
#include "DirLabProviderWatch.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/ARFilter.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "LevelSequence.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Internationalization/StringTable.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundWave.h"
#include "Misc/App.h"
#include "UObject/StrongObjectPtr.h"
#include "NodeLangVersion.h"

// FNodeLangExpr::IsSet (2.0), environment validation (2.1) and the case-insensitive FName lookup of a cooked game (2.2:
// names compiled in the editor resolve against FNames whose spelling the cook does not keep).
// API 2.3 is the shared header check (FNodeLangHeaderRule) the front-ends use; it includes 2.2.
NODELANG_REQUIRE_API(2, 3);

namespace DirLabAssetValidation
{
	bool InfoMatches(const FDirLabEnvironmentInfo& A, const FDirLabEnvironmentInfo& B)
	{
		return A.Hash == B.Hash && A.ProviderId == B.ProviderId && A.ProviderVersion == B.ProviderVersion
			&& A.SignatureHash == B.SignatureHash;
	}

	bool ValidateConfig(const UDirLabDirectorAsset& Asset, FDirLabEnvironmentInfo& OutInfo,
		TArray<FNodeLangDiagnostic>& Diagnostics, FString& OutDetail)
	{
		if (Asset.AssetFormatVersion != UDirLabDirectorAsset::CurrentAssetFormatVersion)
		{
			OutDetail = TEXT("asset format version"); return false;
		}
		FNodeLangEnvironment Environment;
		if (!DirLabBuildEnvironment(Asset.Config, Environment, OutInfo, Diagnostics))
		{
			OutDetail = TEXT("environment build failed"); return false;
		}
		if (!InfoMatches(Asset.EnvironmentInfo, OutInfo))
		{
			OutDetail = TEXT("environment or provider mismatch"); return false;
		}
		for (const FDirLabChannelDef& Channel : Asset.Config.Channels)
		{
			if (Channel.Hold.IsSet() && !Channel.Hold.IsCompatible(OutInfo.Hash))
			{
				OutDetail = TEXT("unknown bytecode or environment hash"); return false;
			}
		}
		return true;
	}

	bool ExpressionsCompatible(const FDirLabScript& Script, uint64 Hash)
	{
		auto Compatible = [Hash](const FNodeLangExpr& Expression) { return !Expression.IsSet() || Expression.IsCompatible(Hash); };
		for (const FDirLabNodeEntry& Node : Script.Nodes)
		{
			if (!Compatible(Node.Rules.When)) return false;
			for (const FNodeLangExpr& Criterion : Node.Rules.Criteria) if (!Compatible(Criterion)) return false;
		}
		for (const FDirLabStep& Step : Script.Steps) if (!Compatible(Step.Expression)) return false;
		for (const FDirLabOption& Option : Script.Options) if (!Compatible(Option.Condition)) return false;
		return true;
	}

	bool ValidateScript(const UDirLabScriptAsset& Asset, const FDirLabDirectorConfig& Config,
		TArray<FNodeLangDiagnostic>& Diagnostics, FString& OutDetail)
	{
		if (Asset.AssetFormatVersion != UDirLabScriptAsset::CurrentAssetFormatVersion || !Asset.GetCompiledSnapshot())
		{
			OutDetail = TEXT("asset format version or snapshot"); return false;
		}
		TArray<FName> Roles;
		DirLabCollectRoles(Asset.Script, Roles);
		FNodeLangEnvironment Environment;
		FDirLabEnvironmentInfo LiveInfo;
		if (!DirLabBuildEnvironment(Config, Roles, Environment, LiveInfo, Diagnostics) || !InfoMatches(Asset.EnvironmentInfo, LiveInfo))
		{
			OutDetail = TEXT("environment or provider mismatch"); return false;
		}
		if (!ExpressionsCompatible(Asset.Script, LiveInfo.Hash))
		{
			OutDetail = TEXT("unknown bytecode or environment hash"); return false;
		}
		DirLabValidateScript(Asset.Script, Config, Asset.GetPathName(), Diagnostics);
		return true;
	}
}

bool UDirLabSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	if (!World || (World->WorldType != EWorldType::Game && World->WorldType != EWorldType::PIE)) return false;
	// The story is not replicated; a dedicated server has no player to present it to (a PIE dedicated server too:
	// IsRunningDedicatedServer() is false there, the world's net mode is not).
	if ((World->GetNetMode() == NM_DedicatedServer || IsRunningDedicatedServer()) && !GetDefault<UDirLabSettings>()->bRunOnDedicatedServer) return false;
	return GetDefault<UDirLabSettings>()->AllowsWorld(*World);
}

void UDirLabSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Events reach their listeners through one path each, UDirLabSubsystem::Dispatch* (DirLabPresentationBus.cpp).
}

void UDirLabSubsystem::TriggerWithRoles(FName Concept, const TMap<FName, AActor*>& Roles, FTransform Origin, const TMap<FName, FName>& RoleSpeakerIds)
{
	FDirLabTriggerRequest Request;
	Request.Concept = Concept;
	for (const TPair<FName, AActor*>& Role : Roles) Request.Roles.Add(Role.Key, Role.Value);
	Request.RoleSpeakerIds = RoleSpeakerIds;
	Request.Origin = Origin.GetLocation();
	Request.OriginRotation = Origin.Rotator();
	Request.bHasOrigin = !Origin.Equals(FTransform::Identity);
	EnqueueTrigger(Request);
}

bool UDirLabSubsystem::QueryAvailable(FName Concept, const TMap<FName, AActor*>& Roles, FName& OutRejectReason) const
{
	OutRejectReason = NAME_None;
	if (!Director || !bRuntimeEnabled) { OutRejectReason = TEXT("runtime_disabled"); return false; }
	FDirLabTriggerRequest Request;
	Request.Concept = Concept;
	for (const TPair<FName, AActor*>& Role : Roles) Request.Roles.Add(Role.Key, Role.Value);
	return Director->QueryAvailable(Request, &OutRejectReason);
}

void UDirLabSubsystem::SetDefaultHostIntensity(float Intensity)
{
	if (DefaultHost) DefaultHost->TargetIntensity = FMath::Clamp(Intensity, 0.0f, 1.0f);
}

bool UDirLabSubsystem::IsUsingDefaultHost() const
{
	return DefaultHost && HostObject.Get() == DefaultHost;
}

void UDirLabSubsystem::RegisterDefaultHost()
{
	if (GetHost()) return;
	if (!DefaultHost) DefaultHost = NewObject<UDirLabDefaultHost>(this);
	HostObject = DefaultHost;
	HostInterface = DefaultHost;
	bHostDuplicateLogged = false;
	UE_LOG(LogDirLab, Log, TEXT("DirectorLab: no game host registered, using the default host"));
}

TArray<UDirLabConversation*> UDirLabSubsystem::GetLiveConversations() const
{
	TArray<UDirLabConversation*> Out;
	for (UDirLabConversation* Conversation : Conversations) if (Conversation && !Conversation->IsFinished()) Out.Add(Conversation);
	return Out;
}

void UDirLabSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
	PrepareRuntime(*Settings);
	if (Settings->bActivateOnRequest)
	{
		// Dormant until Activate; the state carried from the last level waits in the game instance.
		UE_LOG(LogDirLab, Log, TEXT("DirectorLab: dormant until activated (bActivateOnRequest)"));
		return;
	}
	if (bActivated) return;
	bActivated = true;
	TArray<FSoftObjectPath> ScriptPaths;
	GatherScriptPaths(*Settings, ScriptPaths);
	InstallFrom(Settings->DirectorConfig, ScriptPaths);
}

void UDirLabSubsystem::PrepareRuntime(const UDirLabSettings& Settings)
{
	if (!VoiceCache) VoiceCache = MakeShared<FDirLabVoiceCache>();
	VoiceCache->Policy = Settings.Preload;
	LoadVoiceRouting();
	SetTimeScale(Settings.TimeScale);
	MaxDeferredTriggers = FMath::Max(1, Settings.MaxDeferredTriggers);
}

void UDirLabSubsystem::InstallFrom(const TSoftObjectPtr<UDirLabDirectorAsset>& ConfigRef, const TArray<FSoftObjectPath>& ScriptPaths)
{
	const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
	bRuntimeEnabled = false;
	// The config loads first, then the scripts; nothing configured at all is not an error.
	UDirLabDirectorAsset* Config = ConfigRef.LoadSynchronous();
	TArray<UDirLabScriptAsset*> Scripts;
	bool bLoadFailed = false;
	for (const FSoftObjectPath& Path : ScriptPaths)
	{
		UDirLabScriptAsset* Asset = Cast<UDirLabScriptAsset>(Path.TryLoad());
		if (!Asset)
		{
			UE_LOG(LogDirLab, Error, TEXT("Configured DirectorLab script asset failed to load: %s"), *Path.ToString());
			bLoadFailed = true;
			break;
		}
		Scripts.Add(Asset);
	}
	if (!bLoadFailed && (Config || !Scripts.IsEmpty()))
	{
		InstallAssets(Config, Scripts, Settings->SubtitleRowPool);
	}
	bAssetsReady = true;
	if (Settings->bUseDefaultHost) RegisterDefaultHost();
	if (!bReadyBroadcast)
	{
		bReadyBroadcast = true;
		OnAssetsReady.Broadcast(bRuntimeEnabled);
	}
}

bool UDirLabSubsystem::Activate(const FDirLabActivation& Activation)
{
	if (bDeinitialized) return false;
	if (bActivated)
	{
		UE_LOG(LogDirLab, Warning, TEXT("DirectorLab: Activate ignored, already active (Deactivate first)"));
		return false;
	}
	const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
	PrepareRuntime(*Settings);
	bActivated = true;
	TArray<FSoftObjectPath> ScriptPaths;
	if (Activation.ScriptAssets.IsEmpty()) GatherScriptPaths(*Settings, ScriptPaths);
	else for (const TSoftObjectPtr<UDirLabScriptAsset>& Soft : Activation.ScriptAssets) if (!Soft.IsNull()) ScriptPaths.AddUnique(Soft.ToSoftObjectPath());
	const TSoftObjectPtr<UDirLabDirectorAsset>& ConfigRef = Activation.DirectorConfig.IsNull() ? Settings->DirectorConfig : Activation.DirectorConfig;
	UE_LOG(LogDirLab, Log, TEXT("DirectorLab: activated (%s, %d script(s))"), *ConfigRef.ToString(), ScriptPaths.Num());
	InstallFrom(ConfigRef, ScriptPaths);
	return bRuntimeEnabled;
}

void UDirLabSubsystem::Deactivate()
{
	if (!bActivated || bDeinitialized) return;
	if (IsBroadcasting()) { RunOrDefer([WeakThis = TWeakObjectPtr<UDirLabSubsystem>(this)] { if (UDirLabSubsystem* Self = WeakThis.Get()) Self->Deactivate(); }); return; }
	// What was played stays for the next Activate (applied by its install) and for the next level (Deinitialize
	// carries a pending save). Scenes still playing are captured as not played, as at a level change.
	if (bRuntimeEnabled && Director && Director->HasConfig() && GetDefault<UDirLabSettings>()->bCarryStateAcrossLevels)
	{
		PendingSave = CaptureSaveState();
		PendingSaveMode = EDirLabSaveApply::Lenient;
		bHasPendingSave = true;
		bPendingSaveIsRetained = true;
		const UDirLabPersistentState* Persistent = GetPersistentState();
		RetainedAtSerial = Persistent ? Persistent->GetExplicitSerial() : 0;
	}
	if (Director) Director->EndAll(EDirLabEndReason::WorldEnd);
	for (UDirLabConversation* Conversation : TArray<TObjectPtr<UDirLabConversation>>(Conversations)) if (Conversation && !Conversation->IsFinished()) Conversation->Finish(EDirLabEndReason::WorldEnd);
	Conversations.Reset();
	DropPendingTriggers();
	EndSkipHold();
	if (IsUsingDefaultHost())
	{
		HostObject = nullptr;
		HostInterface = nullptr;
	}
	if (SequencePreload) SequencePreload->ReleaseHandle();
	SequencePreload.Reset();
	LoadedAssets.Reset();
	SpeakerDisplays.Reset();
	if (Director) Director->ClearScripts();
	EnvironmentInfo = FDirLabEnvironmentInfo();
	bRuntimeEnabled = false;
	bAssetsReady = false;
	bReadyBroadcast = false;
	bActivated = false;
	UE_LOG(LogDirLab, Log, TEXT("DirectorLab: deactivated"));
	OnAssetsReady.Broadcast(false);
}

void UDirLabSubsystem::GatherScriptPaths(const UDirLabSettings& Settings, TArray<FSoftObjectPath>& Out)
{
	Out.Reset();
	for (const TSoftObjectPtr<UDirLabScriptAsset>& Soft : Settings.ScriptAssets) if (!Soft.IsNull()) Out.AddUnique(Soft.ToSoftObjectPath());
	FString Root = Settings.ContentRoot.Path;
	while (Root.EndsWith(TEXT("/"))) Root.LeftChopInline(1);
	if (!Settings.bCollectScriptsUnderRoot || Root.IsEmpty()) return;
	IAssetRegistry* Registry = IAssetRegistry::Get();
	if (!Registry) return;
#if WITH_EDITOR
	// An editor may still be gathering (early PIE), or not gather at all (-game): the root is small, scan it now.
	Registry->ScanPathsSynchronous({Root}, false);
#endif
	FARFilter Filter;
	Filter.PackagePaths.Add(FName(*Root));
	Filter.bRecursivePaths = true;
	Filter.ClassPaths.Add(UDirLabScriptAsset::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	TArray<FAssetData> Found;
	Registry->GetAssets(Filter, Found);
	TArray<FSoftObjectPath> Collected;
	for (const FAssetData& Asset : Found) Collected.Add(Asset.GetSoftObjectPath());
	// Rule order (ties, pools) follows script order: by path, never by registry order.
	Collected.Sort([](const FSoftObjectPath& A, const FSoftObjectPath& B) { return A.ToString() < B.ToString(); });
	for (const FSoftObjectPath& Path : Collected) Out.AddUnique(Path);
}

bool UDirLabSubsystem::CheckContent(const UDirLabDirectorAsset* Config, TConstArrayView<const UDirLabScriptAsset*> Scripts, TArray<FString>& OutProblems)
{
	OutProblems.Reset();
	if (!Config) { OutProblems.Add(TEXT("no director config")); return false; }
	TArray<FNodeLangDiagnostic> Diagnostics;
	FDirLabEnvironmentInfo Info;
	FString Detail;
	if (!DirLabAssetValidation::ValidateConfig(*Config, Info, Diagnostics, Detail)) OutProblems.Add(Config->GetPathName() + TEXT(": ") + Detail);
	for (const UDirLabScriptAsset* Script : Scripts)
	{
		if (!Script) continue;
		Detail.Reset();
		if (!DirLabAssetValidation::ValidateScript(*Script, Config->Config, Diagnostics, Detail)) OutProblems.Add(Script->GetPathName() + TEXT(": ") + Detail);
	}
	return OutProblems.IsEmpty();
}

bool UDirLabSubsystem::InstallAssets(UDirLabDirectorAsset* ConfigAsset, const TArray<UDirLabScriptAsset*>& Scripts, int32 SubtitleRowPool)
{
	BeginVoiceAssetReplacement();
	LoadedAssets.Reset();
	SpeakerDisplays.Reset();
	GetDirector()->ClearScripts();
	bRuntimeEnabled = false;
	if (!ConfigAsset)
	{
		UE_LOG(LogDirLab, Error, TEXT("DirectorLab has no valid director config; all triggers are disabled"));
		return false;
	}
	TArray<FNodeLangDiagnostic> Diagnostics;
	const FString ConfigName = ConfigAsset->GetPathName();
	auto FailVersion = [&](const FString& AssetName, const FString& Detail)
	{
		// NodeLang bytecode or environment hash, a function provider or the asset format changed since the import.
		UE_LOG(LogDirLab, Error, TEXT("DirectorLab asset %s is incompatible (%s); reimport required: UnrealEditor-Cmd <project> -run=DirLab -mode=import (the editor reimports stale content on startup)"), *AssetName, *Detail);
		OnAssetsReady.Broadcast(false);
		return false;
	};
	FDirLabEnvironmentInfo LiveConfigInfo;
	FString Detail;
	if (!DirLabAssetValidation::ValidateConfig(*ConfigAsset, LiveConfigInfo, Diagnostics, Detail)) return FailVersion(ConfigName, Detail);
	DirLabValidateSubtitleCapacity(ConfigAsset->Config, SubtitleRowPool, ConfigName, Diagnostics);
	for (const UDirLabScriptAsset* Script : Scripts)
	{
		if (!Script) continue;
		if (!DirLabAssetValidation::ValidateScript(*Script, ConfigAsset->Config, Diagnostics, Detail)) return FailVersion(Script->GetPathName(), Detail);
	}
	const bool bHasError = Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Severity == ENodeLangSeverity::Error; });
	if (bHasError)
	{
		TArray<FString> Lines;
		for (const FNodeLangDiagnostic& D : Diagnostics) if (Lines.Num() < 8) Lines.Add(D.ToString());
		UE_LOG(LogDirLab, Error, TEXT("DirectorLab config validation failed; all triggers are disabled:\n%s"), *FString::Join(Lines, TEXT("\n")));
		return false;
	}
	UDirLabDirector* Dir = GetDirector();
	Dir->SetConfig(ConfigAsset->Config);
	// Speaker names as the speaker String Table has them (FText from the table: they follow the culture).
	SpeakerDisplays.Reset();
	for (const FDirLabSpeakerDef& Speaker : ConfigAsset->Config.Speakers) SpeakerDisplays.Add(Speaker.Name, ConfigAsset->GetSpeakerDisplay(Speaker.Name));
	GetFactStore()->Configure(ConfigAsset->Config);
	EnvironmentInfo = LiveConfigInfo;
	MaxDeferredTriggers = FMath::Max(1, ConfigAsset->Config.Settings.MaxDeferredTriggers);
	for (UDirLabScriptAsset* Script : Scripts)
	{
		if (!Script) continue;
		LoadedAssets.Add(Script);
		// The script's String Table must be registered before the snapshot decides which lines read from it
		// (PostLoad ran before the soft reference was loaded). Small asset, loaded once per world.
		if (!Script->StringTable.IsNull() && !Script->StringTable.Get())
		{
			Script->StringTable.LoadSynchronous();
			Script->RebuildSnapshot();
		}
		Dir->RegisterScript(FSoftObjectPath(Script), Script->Script, Script);
		RegisterVoiceAsset(Script, VoiceCache->Policy == EDirLabVoicePreload::OnLoad);
	}
	// By default each scene loads its own sequences when it starts and releases them when it ends (the
	// conversation waits in Loading until they are resident). bPreloadAllSequences keeps the old behaviour: every
	// <<sequence>> of every script starts loading now and stays loaded while these assets are installed.
	SequencePreload.Reset();
	if (GetDefault<UDirLabSettings>()->bPreloadAllSequences)
	{
		TArray<FSoftObjectPath> SequencePaths;
		for (const UDirLabScriptAsset* Script : LoadedAssets)
		{
			if (!Script) continue;
			for (const TPair<FSoftObjectPath, TSoftObjectPtr<ULevelSequence>>& Pair : Script->Sequences) if (!Pair.Value.IsNull()) SequencePaths.AddUnique(Pair.Value.ToSoftObjectPath());
			for (const TPair<FString, TSoftObjectPtr<ULevelSequence>>& Pair : Script->SequenceRefs) if (!Pair.Value.IsNull()) SequencePaths.AddUnique(Pair.Value.ToSoftObjectPath());
		}
		if (!SequencePaths.IsEmpty()) SequencePreload = UAssetManager::GetStreamableManager().RequestAsyncLoad(SequencePaths, FStreamableDelegate(), FStreamableManager::DefaultAsyncLoadPriority);
	}
	bRuntimeEnabled = true;
	// A save applied before the install, or the state the previous level left, applies now that facts are declared.
	ApplyBufferedSaveState();
	return true;
}

void UDirLabSubsystem::Deinitialize()
{
	if (bDeinitialized) return;
	bDeinitialized = true;
	// The narrative state outlives the world (OpenLevel); scenes still playing are captured as not played.
	if (bRuntimeEnabled && Director && Director->HasConfig() && GetDefault<UDirLabSettings>()->bCarryStateAcrossLevels)
	{
		if (UDirLabPersistentState* Persistent = GetPersistentState()) Persistent->Carry(CaptureSaveState());
	}
	else if (bHasPendingSave && !IsRetainedSaveStale())
	{
		// Never installed: a save applied to this world still waits for the next one.
		if (UDirLabPersistentState* Persistent = GetPersistentState()) Persistent->Carry(PendingSave);
	}
	if (Director) Director->EndAll(EDirLabEndReason::WorldEnd);
	// Finishing runs host callbacks that may start or stop conversations: iterate a copy.
	for (UDirLabConversation* Conversation : TArray<TObjectPtr<UDirLabConversation>>(Conversations)) if (Conversation) Conversation->Finish(EDirLabEndReason::WorldEnd);
	ResetVoiceCache();
	Conversations.Reset();
	DropPendingTriggers();
	HostObject = nullptr;
	HostInterface = nullptr;
	if (SequencePreload) SequencePreload->ReleaseHandle();
	SequencePreload.Reset();
	LoadedAssets.Reset();
	EnvironmentInfo = FDirLabEnvironmentInfo();
	if (FactStore) FactStore->Reset();
	OnAssetsReady.Clear();
	OnLineStarted.Clear();
	OnLineEnded.Clear();
	OnConversationEnded.Clear();
	OnStagingBegan.Clear();
	OnStagingEnded.Clear();
	ActiveStagings.Reset();
	RadioSubmix = nullptr;
	BarkAttenuation = nullptr;
	VoiceConcurrency.Reset();
	bAssetsReady = false;
	bRuntimeEnabled = false;
	bActivated = false;
	Super::Deinitialize();
}

void UDirLabSubsystem::Tick(float DeltaTime)
{
	const UWorld* World = GetWorld();
	if (!World || World->IsPaused()) return;
	const float Sanitized = FMath::IsFinite(DeltaTime) ? FMath::Clamp(DeltaTime, 0.0f, 0.25f) : 0.0f;
	const float Real = static_cast<float>(FApp::GetDeltaTime());
	TGuardValue<float> RealDelta(RealDeltaSeconds, FMath::IsFinite(Real) ? FMath::Clamp(Real, 0.0f, 0.25f) : Sanitized);
	Advance(Sanitized * TimeScale);
}

TStatId UDirLabSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UDirLabSubsystem, STATGROUP_Tickables);
}

UDirLabFactStore* UDirLabSubsystem::GetFactStore()
{
	if (!FactStore) FactStore = NewObject<UDirLabFactStore>(this);
	return FactStore;
}

UDirLabDirector* UDirLabSubsystem::GetDirector()
{
	if (!Director)
	{
		GetFactStore();
		Director = NewObject<UDirLabDirector>(this);
		Director->Initialize(this);
		// Selection filters 7 (speaker available) and 8 (hearing) ask the registered host; tests may replace both.
		const TWeakObjectPtr<UDirLabSubsystem> WeakThis(this);
		Director->SpeakerAvailability = [WeakThis](FName SpeakerId, const AActor* Actor)
		{
			const UDirLabSubsystem* Self = WeakThis.Get();
			const IDirLabHost* InHost = Self ? Self->GetHost() : nullptr;
			return !InHost || InHost->IsSpeakerAvailable(SpeakerId, Actor);
		};
		Director->ListenerLocation = [WeakThis](FVector& OutLocation)
		{
			const UDirLabSubsystem* Self = WeakThis.Get();
			const IDirLabHost* InHost = Self ? Self->GetHost() : nullptr;
			const AActor* Listener = InHost ? InHost->GetListener() : nullptr;
			if (!Listener) return false;
			OutLocation = Listener->GetActorLocation();
			return true;
		};
	}
	return Director;
}

bool UDirLabSubsystem::IsSpeakerAvailable(FName SpeakerId, const AActor* Actor) const
{
	const IDirLabHost* CurrentHost = GetHost();
	return CurrentHost ? CurrentHost->IsSpeakerAvailable(SpeakerId, Actor) : (!Director || Director->IsSpeakerAvailable(SpeakerId, Actor));
}

bool UDirLabSubsystem::RegisterHost(const TScriptInterface<IDirLabHost>& InHost)
{
	if (!InHost.GetInterface() || !InHost.GetObject()) return false;
	if (IsUsingDefaultHost() && InHost.GetObject() != DefaultHost)
	{
		// A game host replaces the default one. Running conversations keep their staging handles with the host that issued
		// them (the conversation holds it weakly and releases there); events, listener and availability go to the new one.
		HostObject = nullptr;
		HostInterface = nullptr;
	}
	if (!GetHost())
	{
		// Also replaces a stale host whose object died without UnregisterHost.
		HostObject = InHost.GetObject();
		HostInterface = InHost.GetInterface();
		bHostDuplicateLogged = false;
		return true;
	}
	if (!bHostDuplicateLogged)
	{
		bHostDuplicateLogged = true;
		UE_LOG(LogDirLab, Warning, TEXT("DirectorLab rejected duplicate host registration"));
	}
	return false;
}

void UDirLabSubsystem::UnregisterHost(const TScriptInterface<IDirLabHost>& InHost)
{
	if (!HostObject.IsValid() || HostObject.Get() != InHost.GetObject()) return;
	if (Director) Director->EndAll(EDirLabEndReason::WorldEnd);
	for (UDirLabConversation* Conversation : TArray<TObjectPtr<UDirLabConversation>>(Conversations)) if (Conversation && !Conversation->IsFinished()) Conversation->Finish(EDirLabEndReason::WorldEnd);
	Conversations.RemoveAll([](const UDirLabConversation* Conversation) { return !Conversation || Conversation->IsFinished(); });
	HostObject = nullptr;
	HostInterface = nullptr;
}

bool UDirLabSubsystem::ResolveStagingRequest(const FDirLabRuleHeaders& Rules, const FDirLabTriggerRequest& Request, FDirLabStagingRequest& OutRequest) const
{
	OutRequest = FDirLabStagingRequest();
	if (Rules.Profile.IsNone()) return true;
	if (!Director) return false;
	const FDirLabProfileDef* Profile = Director->GetConfig().FindProfile(Rules.Profile);
	if (!Profile) return false;
	OutRequest.Input = static_cast<EDirLabInputStage>(Profile->Input);
	OutRequest.Hud = static_cast<EDirLabHudStage>(Profile->Hud);
	OutRequest.Camera = static_cast<EDirLabCameraStage>(Profile->Camera);
	OutRequest.Ai = Profile->Ai == EDirLabAiMode::Run ? EDirLabAiStage::Run : EDirLabAiStage::Hold;
	OutRequest.bDamageOff = Profile->bDamageOff;
	OutRequest.bHideOthers = Profile->Hide == TEXT("others");
	if (!OutRequest.bHideOthers && !Profile->Hide.IsEmpty())
	{
		TArray<FString> Roles;
		Profile->Hide.ParseIntoArray(Roles, TEXT(","), true);
		for (const FString& Role : Roles) if (const FString Trimmed = Role.TrimStartAndEnd(); !Trimmed.IsEmpty()) OutRequest.HideRoles.Add(FName(*Trimmed));
	}
	for (const TPair<FName, TWeakObjectPtr<AActor>>& Role : Request.Roles)
	{
		if (Request.OfferedRoles.Contains(Role.Key) && !Rules.Roles.Contains(Role.Key)) continue;
		OutRequest.Participants.Add(Role.Value);
		OutRequest.RoleActors.Add(Role.Key, Role.Value);
	}
	// The local players taking part: whose pawn (or controller) is a role actor of the scene; else the listener's
	// player, the one a <<sequence>> camera cut is shown to. Split-screen players outside the scene keep playing.
	TArray<APlayerController*> Local;
	DirLabGetLocalPlayers(GetWorld(), Local);
	for (APlayerController* Controller : Local)
	{
		const bool bTakesPart = OutRequest.Participants.ContainsByPredicate([Controller](const TWeakObjectPtr<AActor>& Actor)
		{
			return Actor.IsValid() && (Actor.Get() == Controller || Actor.Get() == Controller->GetPawn());
		});
		if (bTakesPart) OutRequest.LocalPlayers.Add(Controller);
	}
	if (OutRequest.LocalPlayers.IsEmpty() && !Local.IsEmpty())
	{
		const AActor* Listener = GetHost() ? GetHost()->GetListener() : nullptr;
		APlayerController* const* ListenerPlayer = Local.FindByPredicate([Listener](const APlayerController* Controller) { return Listener && (Controller == Listener || Controller->GetPawn() == Listener); });
		OutRequest.LocalPlayers.Add(ListenerPlayer ? *ListenerPlayer : Local[0]);
	}
	OutRequest.FadeIn = static_cast<float>(Profile->FadeIn);
	OutRequest.FadeOut = static_cast<float>(Profile->FadeOut);
	OutRequest.bSkippable = Profile->bSkippable;
	OutRequest.SkipHoldSeconds = static_cast<float>(Profile->SkipHold);
	OutRequest.BlendOut = static_cast<float>(Profile->BlendOut);
	return true;
}

void UDirLabSubsystem::BeginSkipHold()
{
	if (SkipConversation.IsValid()) return;
	// A skippable blocking scene that is playing. A scene suspended under an interruption is never fast-forwarded
	// behind the player's back (its events would fire, the camera would leave the interrupting scene).
	for (UDirLabConversation* Conversation : Conversations)
	{
		if (!Conversation || Conversation->IsFinished() || Conversation->IsSuspended() || !Conversation->IsBlockingScene()) continue;
		if (!Conversation->GetStagingRequest().bSkippable) continue;
		SkipConversation = Conversation;
		SkipHoldStartedAt = Now;
		return;
	}
}

void UDirLabSubsystem::EndSkipHold()
{
	SkipConversation.Reset();
	SkipHoldStartedAt = 0.0;
}

bool UDirLabSubsystem::IsBlockingSceneActive() const
{
	return Conversations.ContainsByPredicate([](const UDirLabConversation* Conversation) { return Conversation && !Conversation->IsFinished() && Conversation->IsBlockingScene(); });
}

void UDirLabSubsystem::CancelBlockingConversations()
{
	if (IsBroadcasting()) { RunOrDefer([WeakThis = TWeakObjectPtr<UDirLabSubsystem>(this)] { if (UDirLabSubsystem* Self = WeakThis.Get()) Self->CancelBlockingConversations(); }); return; }
	// A copy: Finish releases staging and may notify listeners that touch the live array.
	const TArray<TObjectPtr<UDirLabConversation>> Snapshot = Conversations;
	for (UDirLabConversation* Conversation : Snapshot)
	{
		if (Conversation && !Conversation->IsFinished() && Conversation->IsBlockingScene())
		{
			Conversation->Finish(EDirLabEndReason::Cancelled);
		}
	}
}

FDirLabLineTiming UDirLabSubsystem::GetLineTiming() const
{
	FDirLabLineTiming Timing;
	if (Director && Director->HasConfig())
	{
		const FDirLabDirectorSettings& C = Director->GetConfig().Settings;
		Timing.SecondsPerCharacter = static_cast<float>(C.SecondsPerCharacter);
		Timing.MinLineSeconds = static_cast<float>(C.MinLineSeconds);
		Timing.LinePadding = static_cast<float>(C.LinePadding);
		return Timing;
	}
	const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
	Timing.SecondsPerCharacter = Settings->SecondsPerCharacter;
	Timing.MinLineSeconds = Settings->MinLineSeconds;
	Timing.LinePadding = Settings->LinePadding;
	return Timing;
}

void UDirLabSubsystem::SetTimeScale(float Value)
{
	if (!FMath::IsFinite(Value) || Value <= 0.0f)
	{
		UE_LOG(LogDirLab, Warning, TEXT("Rejected invalid DirectorLab time scale"));
		TimeScale = 1.0f;
		return;
	}
	TimeScale = Value;
}

UDirLabConversation* UDirLabSubsystem::StartDialogue(UDirLabScriptAsset* Asset, FName Node)
{
	if (!Asset) return nullptr;
	UDirLabConversation* Conversation = NewObject<UDirLabConversation>(this);
	Conversation->Initialize(this, Asset, Node);
	if (Conversation->IsFinished()) return nullptr;
	Conversations.Add(Conversation);
	Conversation->Start();
	return Conversation;
}

bool UDirLabSubsystem::EnqueueTrigger(FName Concept)
{
	FDirLabTriggerRequest Request;
	Request.Concept = Concept;
	return EnqueueTrigger(Request);
}

bool UDirLabSubsystem::EnqueueTrigger(const FDirLabTriggerRequest& Request)
{
	if (DeferredTriggers.Num() >= MaxDeferredTriggers)
	{
		++DroppedTriggerCount;
		UE_LOG(LogDirLab, Warning, TEXT("Dropped deferred trigger '%s': FIFO is full"), *Request.Concept.ToString());
		return false;
	}
	FDirLabTriggerRequest& Added = DeferredTriggers.Add_GetRef(Request);
	Added.Sequence = NextTriggerSequence++;
	return true;
}

void UDirLabSubsystem::DrainTriggers()
{
	// A snapshot: anything enqueued while draining (follow-ups) waits for the next dispatch.
	TArray<FDirLabTriggerRequest> Pending = MoveTemp(DeferredTriggers);
	DeferredTriggers.Reset();
	const uint32 Generation = TriggerGeneration;
	for (const FDirLabTriggerRequest& Request : Pending)
	{
		if (Generation != TriggerGeneration) break;
		++ProcessedTriggerCount;
		if (bRuntimeEnabled) GetDirector()->HandleTrigger(Request);
	}
}

void UDirLabSubsystem::DropPendingTriggers()
{
	DeferredTriggers.Reset();
	++TriggerGeneration;
}

void UDirLabSubsystem::AdoptConversation(UDirLabConversation* Conversation)
{
	if (Conversation) Conversations.Add(Conversation);
}

void UDirLabSubsystem::Advance(float DeltaTime)
{
	if (!FMath::IsFinite(DeltaTime) || DeltaTime < 0.0f) return;
	Now += DeltaTime;
	if (!FMath::IsFinite(Now)) Now = 0.0;
	GetFactStore()->Expire(Now);
	const float Target = TargetIntensityOverride >= 0.0f ? TargetIntensityOverride : (GetHost() ? GetHost()->GetTargetIntensity() : 0.0f);
	GetDirector()->TickPacing(DeltaTime, Target);
	// Ends first (slots, gaps, resumes), then the triggers of this tick, then the rest of the director's phases.
	GetDirector()->SettleEnds();
	DrainTriggers();
	GetDirector()->Advance();
	// A line end or event can start a conversation (host callback): advance the ones live at the start of the tick.
	for (UDirLabConversation* Conversation : TArray<TObjectPtr<UDirLabConversation>>(Conversations)) if (Conversation) Conversation->Advance(DeltaTime);
	// A hold whose scene got interrupted (suspended) or ended meanwhile is dropped, not carried over to it later.
	if (SkipConversation.IsValid() && (SkipConversation->IsSuspended() || SkipConversation->IsFinished())) EndSkipHold();
	if (SkipConversation.IsValid() && Now - SkipHoldStartedAt >= SkipConversation->GetStagingRequest().SkipHoldSeconds)
	{
		SkipConversation->RequestSkip();
		EndSkipHold();
	}
	Conversations.RemoveAll([](const UDirLabConversation* Conversation) { return !Conversation || Conversation->IsFinished(); });
}

void UDirLabSubsystem::StopAll()
{
	if (IsBroadcasting()) { RunOrDefer([WeakThis = TWeakObjectPtr<UDirLabSubsystem>(this)] { if (UDirLabSubsystem* Self = WeakThis.Get()) Self->StopAll(); }); return; }
	if (Director) Director->EndAll(EDirLabEndReason::Cancelled);
	for (UDirLabConversation* Conversation : TArray<TObjectPtr<UDirLabConversation>>(Conversations)) if (Conversation) Conversation->Stop();
	Conversations.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS
void UDirLabSubsystem::AdvanceForTest(float FixedDt)
{
	const float Fixed = FMath::IsFinite(FixedDt) ? FMath::Clamp(FixedDt, 0.0f, 60.0f) : 0.0f;
	TGuardValue<float> RealDelta(RealDeltaSeconds, Fixed);
	Advance(Fixed * TimeScale);
}

void UDirLabSubsystem::ReleaseHostForTest()
{
	// A game-module world subsystem may have auto-registered its host; fixtures install their own.
	if (UObject* Object = HostObject.Get())
	{
		TScriptInterface<IDirLabHost> Current;
		Current.SetObject(Object);
		Current.SetInterface(HostInterface);
		UnregisterHost(Current);
	}
	HostObject = nullptr;
	HostInterface = nullptr;
}

void UDirLabSubsystem::ConfigureForTest(int32 InMaxDeferredTriggers)
{
	MaxDeferredTriggers = FMath::Max(1, InMaxDeferredTriggers);
	TimeScale = 1.0f;
	bActivated = true;
	bAssetsReady = true;
	bRuntimeEnabled = true;
	GetDirector();
	if (!VoiceCache) VoiceCache = MakeShared<FDirLabVoiceCache>();
}

UDirLabConversation* UDirLabSubsystem::StartScriptForTest(const FDirLabScript& Script, FName Node)
{
	UDirLabConversation* Conversation = NewObject<UDirLabConversation>(this);
	Conversation->InitializeForTest(this, Script, Node);
	if (Conversation->IsFinished()) return nullptr;
	Conversations.Add(Conversation);
	Conversation->Start();
	return Conversation;
}

UDirLabConversation* UDirLabSubsystem::StartScriptForTest(const FDirLabScript& Script, FName Node, const FDirLabTriggerRequest& Request)
{
	UDirLabConversation* Conversation = NewObject<UDirLabConversation>(this);
	Conversation->InitializeForTest(this, Script, Node);
	if (Conversation->IsFinished()) return nullptr;
	FDirLabRuleId RuleId;
	RuleId.Asset = FSoftObjectPath(TEXT("/Test/DirectorLabLifecycle.DirectorLabLifecycle"));
	RuleId.Node = Node;
	FName PrimarySpeaker;
	if (Script.Nodes.IsValidIndex(0) && !Script.Nodes[0].Rules.Roles.IsEmpty()) PrimarySpeaker = Script.Nodes[0].Rules.Roles[0];
	const FName Channel = Script.Nodes.IsValidIndex(0) && !Script.Nodes[0].Rules.Channel.IsNone() ? Script.Nodes[0].Rules.Channel : FName(TEXT("test"));
	Conversation->SetRuleContext(RuleId, Request, PrimarySpeaker, Channel);
	Conversations.Add(Conversation);
	Conversation->Start();
	return Conversation;
}
#endif
