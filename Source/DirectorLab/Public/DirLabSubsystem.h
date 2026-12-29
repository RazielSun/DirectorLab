// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirector.h"
#include "DirLabEndReason.h"
#include "DirLabEnvironment.h"
#include "DirLabFactStore.h"
#include "DirLabLineView.h"
#include "DirLabHost.h"
#include "DirLabPersistentState.h"
#include "DirLabSaveState.h"
#include "DirLabTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "DirLabSubsystem.generated.h"

class APlayerController;
class UDirLabConversation;
class UDirLabDirectorAsset;
class UDirLabScriptAsset;
class UDirLabSubsystem;
class IDirLabVoiceBackend;
class USoundAttenuation;
class USoundConcurrency;
class USoundSubmixBase;
class USoundWave;
struct FDirLabVoiceEntry;
enum class EDirLabVoicePreload : uint8;

DECLARE_MULTICAST_DELEGATE_OneParam(FDirLabAssetsReady, bool);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDirLabLineStarted, UDirLabConversation*, const FDirLabLineView&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnDirLabLineEnded, UDirLabConversation*, FName, EDirLabLineEndReason);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDirLabConversationEnded, UDirLabConversation*, EDirLabEndReason);
/** A choice opened; the views are the visible options in the order UDirLabConversation::Choose indexes them. */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDirLabChoiceStarted, UDirLabConversation*, const TArray<FDirLabLineView>&);
/** Pairs with every OnChoiceStarted: the choice closed (chosen, interrupted, or its conversation ended). */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDirLabChoiceEnded, UDirLabConversation*, EDirLabChoiceEndReason);
/** A conversation started (after staging, before its first step); pairs with OnConversationEnded. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnDirLabConversationStarted, UDirLabConversation*);

// Blueprint mirrors of the native events above (broadcast right after them).
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FDirLabLineStartedEvent, UDirLabConversation*, Conversation, const FDirLabLineView&, Line);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FDirLabLineEndedEvent, UDirLabConversation*, Conversation, FName, LineId, EDirLabLineEndReason, Reason);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FDirLabChoiceStartedEvent, UDirLabConversation*, Conversation, const TArray<FDirLabLineView>&, Options);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FDirLabChoiceEndedEvent, UDirLabConversation*, Conversation, EDirLabChoiceEndReason, Reason);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FDirLabConversationEndedEvent, UDirLabConversation*, Conversation, EDirLabEndReason, Reason);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDirLabConversationStartedEvent, UDirLabConversation*, Conversation);
/** <<event Name key=value>> from any script, for Blueprint (whatever host is registered). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FDirLabScriptEventEvent, FName, Event, const FDirLabEventArgs&, Args);
/** A scene's staging began or ended (see docs/lifecycle.md, "Staging contract"). */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnDirLabStaging, const FDirLabStagingInfo&);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDirLabStagingEvent, const FDirLabStagingInfo&, Staging);

/** Marks a DirectorLab broadcast; commands from its listeners run when the outermost one ends. */
class FDirLabBroadcastScope
{
public:
	explicit FDirLabBroadcastScope(class UDirLabSubsystem* InOwner);
	~FDirLabBroadcastScope();
	FDirLabBroadcastScope(const FDirLabBroadcastScope&) = delete;
	FDirLabBroadcastScope& operator=(const FDirLabBroadcastScope&) = delete;
private:
	TWeakObjectPtr<class UDirLabSubsystem> Owner;
};

/** What UDirLabSubsystem::Activate installs. An empty field takes the project's settings (DirectorConfig; ScriptAssets
 *  plus the scripts under ContentRoot, as at BeginPlay). A non-empty ScriptAssets is the whole list, in its order. */
USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabActivation
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DirectorLab") TSoftObjectPtr<UDirLabDirectorAsset> DirectorConfig;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DirectorLab") TArray<TSoftObjectPtr<UDirLabScriptAsset>> ScriptAssets;
};

struct FDirLabLineTiming
{
	float SecondsPerCharacter = 0.055f;
	float MinLineSeconds = 1.6f;
	float LinePadding = 0.25f;
};

UCLASS()
class DIRECTORLAB_API UDirLabSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableInEditor() const override { return false; }
	/** Evaluates against declaration-order fact slots and bounded weak role refs. OutText, when given, receives the text
	 *  of a string/name result (which may come from a fact rather than the program's own string table). */
	ENodeLangEvalStatus EvaluateExpression(const FNodeLangExpr& Expression, TConstArrayView<FName> EnvironmentRoles,
		const FDirLabTriggerRequest* Request, const FDirLabRuleId& Rule, FNodeLangExprValue& Out, int32& OutErrorOffset,
		FString* OutText = nullptr);
	/** ResolvedText: OutText of EvaluateExpression; required for a string/name result that is not in the program's table. */
	bool SetExpressionFact(FName Name, const FNodeLangExpr& Expression, const FNodeLangExprValue& Value, FString& OutError,
		const FString* ResolvedText = nullptr);
	/** Compatibility test seam; only declared global facts are accepted. */
	bool SetValue(FName Name, const FDirLabValue& Value, FString* OutError = nullptr);
	UDirLabConversation* StartDialogue(UDirLabScriptAsset* Asset, FName Node);
	/** False when the deferred FIFO is full and the trigger is dropped (counted, logged), so a once-only caller can retry. */
	bool EnqueueTrigger(FName Concept);
	bool EnqueueTrigger(const FDirLabTriggerRequest& Request);
	/** Takes ownership of a conversation the director created. */
	void AdoptConversation(UDirLabConversation* Conversation);
	UDirLabFactStore* GetFactStore();
	UDirLabDirector* GetDirector();
	/** A speaker's display name through the director asset's speaker String Table (follows the culture), cached
	 *  at install; null without an installed asset or speaker. */
	const FText* FindSpeakerDisplay(FName SpeakerId) const { return SpeakerDisplays.Find(SpeakerId); }
	/** The installed director config, or null while none is installed (presentation reads speakers from it). */
	const FDirLabDirectorConfig* GetDirectorConfig() const { return Director && Director->HasConfig() ? &Director->GetConfig() : nullptr; }
	bool SetFact(FName Key, FName Scope, const FDirLabFactValue& Value, float Ttl, bool bPersist, FString& OutError);
	/** Persistent facts and the director's state. A scene still playing is captured as not played yet. */
	FDirLabSaveState CaptureSaveState() const;
	/** Lenient (default): a malformed save is rejected, but entries for content that no longer exists are dropped with a
	 *  warning (listed in OutDropped) and the rest loads. Strict: any unknown entry rejects the whole save.
	 *  An accepted save ends every live conversation first with Reloaded (not played: no commit, no end facts).
	 *  Before the assets are installed (no director config yet) the save is only checked for shape and kept; the
	 *  install applies it (true is returned, OutDropped stays empty). */
	bool ApplySaveState(const FDirLabSaveState& State, FString& OutError, EDirLabSaveApply Mode = EDirLabSaveApply::Lenient,
		TArray<FString>* OutDropped = nullptr);
	/** A save state waits for InstallAssets. */
	bool HasPendingSaveState() const { return bHasPendingSave; }
	UFUNCTION(BlueprintCallable, Category = "DirectorLab|Save", meta = (DisplayName = "Capture Save State"))
	FDirLabSaveState CaptureSaveStateBP() const { return CaptureSaveState(); }
	/** Blueprint ApplySaveState (lenient unless bStrict). False with OutError for a malformed or (strict) unknown save. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab|Save", meta = (DisplayName = "Apply Save State"))
	bool ApplySaveStateBP(const FDirLabSaveState& State, bool bStrict, FString& OutError);
	/** False while a scene that already presented something still has a <<set>>, <<event>> or jump ahead (a save now
	 *  would keep only part of its consequences; it is captured as not played and replays after a load). OutRule names it. */
	UFUNCTION(BlueprintPure, Category = "DirectorLab|Save")
	bool IsSafeToSave(FString& OutRule) const;
	/** The scripts a world installs: Settings.ScriptAssets in their order, then (bCollectScriptsUnderRoot) every
	 *  script asset under Settings.ContentRoot by path, without duplicates. Also what the cook adds. */
	static void GatherScriptPaths(const class UDirLabSettings& Settings, TArray<FSoftObjectPath>& Out);
	/** Are these assets current for the live expression environment (NodeLang bytecode and environment hash,
	 *  function providers, asset format)? One line per stale asset in OutProblems; true when there is none. */
	static bool CheckContent(const UDirLabDirectorAsset* Config, TConstArrayView<const UDirLabScriptAsset*> Scripts, TArray<FString>& OutProblems);
	/** Config first, then scripts, then cross-reference validation. A missing or invalid config disables all triggers. */
	bool InstallAssets(UDirLabDirectorAsset* ConfigAsset, const TArray<UDirLabScriptAsset*>& Scripts, int32 SubtitleRowPool);
	/** With UDirLabSettings::bActivateOnRequest the world stays dormant after BeginPlay (no install, triggers
	 *  rejected as runtime_disabled, no default host) until the game calls this. Installs Activation (empty fields: the
	 *  settings') and does what BeginPlay does otherwise: the default host, OnAssetsReady, the carried state. One
	 *  activation at a time: false with a warning while active. True when the runtime is enabled afterwards. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool Activate(const FDirLabActivation& Activation);
	/** Ends every live conversation (WorldEnd: not played), uninstalls, drops the default host and broadcasts
	 *  OnAssetsReady(false). The state (persistent facts, once, plays, cooldowns) is kept for the next Activate and, with
	 *  bCarryStateAcrossLevels, for the next level. No-op while not active. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void Deactivate();
	/** Installed by BeginPlay (default) or by Activate, and not deactivated since. Says nothing about validity:
	 *  IsRuntimeEnabled does. */
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool IsActivated() const { return bActivated; }
	FDirLabLineTiming GetLineTiming() const;
	bool IsSpeakerAvailable(FName SpeakerId, const AActor* Actor) const;
	bool RegisterHost(const TScriptInterface<IDirLabHost>& InHost);
	void UnregisterHost(const TScriptInterface<IDirLabHost>& InHost);
	/** Null once the host object is gone, even without UnregisterHost. */
	IDirLabHost* GetHost() const { return HostObject.IsValid() ? HostInterface : nullptr; }
	UObject* GetHostObject() const { return HostObject.Get(); }
	bool ResolveStagingRequest(const FDirLabRuleHeaders& Rules, const FDirLabTriggerRequest& Request, FDirLabStagingRequest& OutRequest) const;
	/** Skip input held down: after the scene's skip_hold the skippable blocking scene on screen is skipped. A scene
	 *  suspended under an interruption is never the target; the hold is dropped if its scene gets suspended. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void BeginSkipHold();
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void EndSkipHold();
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool IsBlockingSceneActive() const;
	/** True while DirectorLab broadcasts an event (line, choice, conversation, staging, script event). Commands
	 *  that change a conversation (Stop, RequestSkip, SkipLine, Choose, StopAll, CancelBlockingConversations) called from a
	 *  listener then run right after the outermost broadcast, so every listener hears an event before what follows it. */
	bool IsBroadcasting() const { return BroadcastDepth > 0; }
	/** Runs Command now, or after the broadcast in progress (in call order). */
	void RunOrDefer(TFunction<void()> Command);
	void BeginBroadcast() { ++BroadcastDepth; }
	void EndBroadcast();
	/** Host seam (player death): finishes every blocking-scene conversation with Cancelled through the normal path. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void CancelBlockingConversations();
	int32 NumLiveConversations() const { return Conversations.Num(); }
	void StopAll();
	void SetTimeScale(float Value);
	float GetTimeScale() const { return TimeScale; }
	double GetNow() const { return Now; }
	/** The unscaled seconds of the tick being advanced (no dirlab.timescale, no world time dilation); < 0
	 *  outside a tick. Voice load timeouts and the sound watchdog count these. */
	float GetRealDeltaSeconds() const { return RealDeltaSeconds; }
	bool IsAssetsReady() const { return bAssetsReady; }
	bool IsRuntimeEnabled() const { return bRuntimeEnabled; }
	const FDirLabEnvironmentInfo& GetEnvironmentInfo() const { return EnvironmentInfo; }
	void GetActiveLineViews(TArray<FDirLabLineView>& Out) const;
	/** Cached voice request; callbacks are removed independently from shared/pinned loads. */
	uint32 RequestVoiceLoad(const TSoftObjectPtr<USoundWave>& Sound, TFunction<void(USoundWave*)> Done);
	void CancelVoiceLoad(uint32 Handle);
	/** Loads and pins the voice of Lines (all lines when empty) in the current culture only (OnTrigger policy); every
	 *  call is paired with ReleaseVoiceAsset when the scene ends, after which the entries fall into the LRU. */
	void PreloadVoiceAsset(const UDirLabScriptAsset* Asset, TConstArrayView<FName> Lines = {});
	void ReleaseVoiceAsset(const UDirLabScriptAsset* Asset, TConstArrayView<FName> Lines = {});
	/** The voice entry of LineId for the current culture, its parents next (ru-RU -> ru), in the engine's priority order. */
	static const FDirLabVoiceEntry* FindVoiceEntry(const UDirLabScriptAsset& Asset, FName LineId);
	/** The expression environment the installed config (+ these roles) builds now with the registered providers;
	 *  never the expression's own. Null when it cannot be built (no provider, a clash): every expression then fails.
	 *  NodeLang API 2.3: evaluation goes through it, so a call to an undeclared function or a provider value of another
	 *  type than declared fails (CallFailed) instead of running. */
	const FNodeLangEnvironment* GetLiveEnvironment(TConstArrayView<FName> Roles) const;
	/** The provider function of each environment function id (from DirLabProviderFunctionBase), for the live
	 *  config and providers. */
	const TArray<FDirLabFunctionBinding>& GetFunctionBindings() const;
	/** Logs (once per function) that a called function has no implementation. */
	void ReportUnevaluatedFunction(const FDirLabFunctionBinding& Binding, bool bHasHost) const;
	USoundSubmixBase* GetRadioSubmix() const { return RadioSubmix; }
	USoundAttenuation* GetBarkAttenuation() const { return BarkAttenuation; }
	USoundConcurrency* GetVoiceConcurrency(FName Channel) const;
	FDirLabAssetsReady OnAssetsReady;
	FOnDirLabLineStarted OnLineStarted;
	FOnDirLabLineEnded OnLineEnded;
	FOnDirLabConversationEnded OnConversationEnded;
	FOnDirLabChoiceStarted OnChoiceStarted;
	FOnDirLabChoiceEnded OnChoiceEnded;
	FOnDirLabConversationStarted OnConversationStarted;

	// ---- Blueprint surface: triggers, facts and presentation events without C++ ----
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabLineStartedEvent OnLineStartedEvent;
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabLineEndedEvent OnLineEndedEvent;
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabChoiceStartedEvent OnChoiceStartedEvent;
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabChoiceEndedEvent OnChoiceEndedEvent;
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabConversationEndedEvent OnConversationEndedEvent;
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabConversationStartedEvent OnConversationStartedEvent;
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabScriptEventEvent OnScriptEventEvent;

	// ---- Staging contract: what bridges (input blocking, camera and animation adoption) listen to ----
	/** A scene acquired its staging from the host (after its delay, before OnConversationStarted). */
	FOnDirLabStaging OnStagingBegan;
	/** Its staging was released (the scene ended: before OnConversationEnded). Pairs with OnStagingBegan by StagingId. */
	FOnDirLabStaging OnStagingEnded;
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabStagingEvent OnStagingBeganEvent;
	UPROPERTY(BlueprintAssignable, Category = "DirectorLab") FDirLabStagingEvent OnStagingEndedEvent;
	/** The stagings live now, oldest first (a scene suspended under an interruption keeps its staging). */
	UFUNCTION(BlueprintPure, Category = "DirectorLab") TArray<FDirLabStagingInfo> GetActiveStagings() const { return ActiveStagings; }
	/** Is Actor a role actor of a live staging, or a staged local player's pawn or controller? */
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool IsActorStaged(const AActor* Actor) const;
	/** The role actors of a staging (Blueprint view of Staging.Request.Participants). */
	UFUNCTION(BlueprintPure, Category = "DirectorLab") static TArray<AActor*> GetStagedActors(const FDirLabStagingInfo& Staging);
	/** The local players a staging applies to (Blueprint view of Staging.Request.LocalPlayers). */
	UFUNCTION(BlueprintPure, Category = "DirectorLab") static TArray<APlayerController*> GetStagedLocalPlayers(const FDirLabStagingInfo& Staging);
	/** Is this local player staged by a live scene (its input / HUD / camera may be taken)? */
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool IsLocalPlayerStaged(const APlayerController* Player) const;
	/** Conversation seam: records and announces a staging; OutStagingId identifies it for NotifyStagingEnded. */
	void NotifyStagingBegan(UDirLabConversation* Conversation, const FDirLabStagingRequest& Request, int32& OutStagingId);
	void NotifyStagingEnded(int32 StagingId);

	// ---- One path per event: native listeners, then presenters / performers, then the Blueprint mirror, all inside
	// one broadcast scope (commands from listeners run after it). Conversations call these, nothing else broadcasts. ----
	void DispatchConversationStarted(UDirLabConversation* Conversation);
	void DispatchLineStarted(UDirLabConversation* Conversation, const FDirLabLineView& Line);
	/** Line: the view of the line that ends (its actors reach the performers). */
	void DispatchLineEnded(UDirLabConversation* Conversation, const FDirLabLineView& Line, EDirLabLineEndReason Reason);
	void DispatchChoiceStarted(UDirLabConversation* Conversation, const TArray<FDirLabLineView>& Options);
	void DispatchChoiceEnded(UDirLabConversation* Conversation, EDirLabChoiceEndReason Reason);
	void DispatchConversationEnded(UDirLabConversation* Conversation, EDirLabEndReason Reason);
	/** <<event>>: the registered host, then OnScriptEventEvent. */
	void DispatchScriptEvent(FName Event, const FDirLabEventArgs& Args);
	/** Fires a concept with roles bound to actors; Origin places (and turns) the scene's sequences (left at identity:
	 *  no origin - hearing is measured from the speaker). RoleSpeakerIds names the speaker a role plays (its
	 *  speaker(...) entry, cooldowns, availability), e.g. {Unit: Rook}. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab", meta = (AutoCreateRefTerm = "Roles,RoleSpeakerIds"))
	void TriggerWithRoles(FName Concept, const TMap<FName, AActor*>& Roles, FTransform Origin, const TMap<FName, FName>& RoleSpeakerIds);
	/** Dry run: would a trigger of Concept with these roles start something now? Changes nothing (for prompts). */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab", meta = (AutoCreateRefTerm = "Roles"))
	bool QueryAvailable(FName Concept, const TMap<FName, AActor*>& Roles, FName& OutRejectReason) const;
	/** Presenter seam: Presenter implements IDirLabPresenter (a widget, a HUD, a Blueprint object). Held weakly. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool RegisterPresenter(UObject* Presenter);
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void UnregisterPresenter(UObject* Presenter);
	/** The default host's `$intensity` target (no effect with a game host). */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void SetDefaultHostIntensity(float Intensity);
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool IsUsingDefaultHost() const;
	/** The default host (DirLabSettings::bUseDefaultHost), registered when no game host is; replaced by one that registers. */
	void RegisterDefaultHost();
	/** Fires a concept with no roles (e.g. Strategy.Start); the director picks the best rule on its next tick. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void TriggerConcept(FName Concept) { EnqueueTrigger(Concept); }
	/** Sets a declared global fact (TTL and persistence come from its declaration). False when undeclared or mistyped. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool SetBoolFact(FName Name, bool bValue);
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool SetNumberFact(FName Name, double Value);
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool SetStringFact(FName Name, const FString& Value);
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool GetBoolFact(FName Name, bool& bOutValue) const;
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool GetNumberFact(FName Name, double& OutValue) const;
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool GetStringFact(FName Name, FString& OutValue) const;
	/** Subtitle rows: every conversation currently showing a line. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") TArray<FDirLabLineView> GetLineViews() const { TArray<FDirLabLineView> Out; GetActiveLineViews(Out); return Out; }
	/** The conversations alive now (presenting, choosing, waiting, delayed). */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") TArray<UDirLabConversation*> GetLiveConversations() const;
	UFUNCTION(BlueprintCallable, Category = "DirectorLab", meta = (DisplayName = "Stop All Conversations")) void StopAllBP() { StopAll(); }
	const TArray<TObjectPtr<UDirLabConversation>>& GetConversations() const { return Conversations; }
	int32 GetProcessedTriggerCountForTest() const { return ProcessedTriggerCount; }
	int32 GetDroppedTriggerCountForTest() const { return DroppedTriggerCount; }
#if WITH_DEV_AUTOMATION_TESTS
	void AdvanceForTest(float FixedDt);
	/** Replaces the host's target intensity until cleared (pass a negative value). */
	void SetTargetIntensityForTest(float Target) { TargetIntensityOverride = Target; }
	void ReleaseHostForTest();
	void ConfigureForTest(int32 InMaxDeferredTriggers = 64);
	UDirLabConversation* StartScriptForTest(const FDirLabScript& Script, FName Node);
	UDirLabConversation* StartScriptForTest(const FDirLabScript& Script, FName Node, const FDirLabTriggerRequest& Request);
	int32 GetDeferredTriggerCountForTest() const { return DeferredTriggers.Num(); }
	const TArray<FDirLabTriggerRequest>& GetDeferredTriggersForTest() const { return DeferredTriggers; }
	void SetVoiceLoadBackendForTest(IDirLabVoiceBackend* Backend);
	void SetVoicePreloadForTest(EDirLabVoicePreload Policy);
	void InstallVoiceAssetForTest(const UDirLabScriptAsset* Asset);
	int32 GetVoicePendingLoadCountForTest() const;
	int32 GetVoiceStrongEntryCountForTest() const;
	int32 GetVoicePinnedCountForTest() const;
	/** The game instance state this world uses (tests have no game instance). */
	void SetPersistentStateForTest(class UDirLabPersistentState* State) { PersistentStateOverride = State; }
	bool HasSequencePreloadForTest() const { return SequencePreload.IsValid(); }
#endif
private:
	void Advance(float DeltaTime);
	void DrainTriggers();
	void ResetVoiceCache();
	void BeginVoiceAssetReplacement();
	void RegisterVoiceAsset(const UDirLabScriptAsset* Asset, bool bPreload);
	void LoadVoiceRouting();
	void StartVoiceCacheEntry(const FSoftObjectPath& Path);
	void CompleteVoiceLoad(const FSoftObjectPath& Path, USoundWave* Wave);
	UPROPERTY() TArray<TObjectPtr<UDirLabScriptAsset>> LoadedAssets;
	UPROPERTY() TArray<TObjectPtr<UDirLabConversation>> Conversations;
	UPROPERTY() TObjectPtr<UDirLabFactStore> FactStore;
	UPROPERTY() TObjectPtr<UDirLabDirector> Director;
	TArray<FDirLabTriggerRequest> DeferredTriggers;
	// Bumped when queued triggers are dropped: a drain in progress stops too.
	uint32 TriggerGeneration = 0;
	uint64 NextTriggerSequence = 0;
	TMap<FName, FText> SpeakerDisplays;
	TArray<FDirLabStagingInfo> ActiveStagings;
	int32 LastStagingId = 0;
	int32 BroadcastDepth = 0;
	TArray<TFunction<void()>> DeferredCommands;
	FDirLabEnvironmentInfo EnvironmentInfo;
	double Now = 0.0;
	float TimeScale = 1.0f;
	float RealDeltaSeconds = -1.0f;
	int32 MaxDeferredTriggers = 64;
	int32 ProcessedTriggerCount = 0;
	int32 DroppedTriggerCount = 0;
	bool bAssetsReady = false;
	bool bRuntimeEnabled = false;
	bool bReadyBroadcast = false;
	bool bActivated = false;
	/** Voice routing, time scale and trigger capacity from the settings; BeginPlay and Activate. */
	void PrepareRuntime(const class UDirLabSettings& Settings);
	/** Loads ConfigRef and ScriptPaths, installs them, registers the default host and broadcasts OnAssetsReady. */
	void InstallFrom(const TSoftObjectPtr<UDirLabDirectorAsset>& ConfigRef, const TArray<FSoftObjectPath>& ScriptPaths);
	bool bDeinitialized = false;
	/** Weak: a destroyed host (GameMode/PlayerController change, hot reload) must not leave a dangling pointer. */
	TWeakObjectPtr<UObject> HostObject;
	IDirLabHost* HostInterface = nullptr;
	bool bHostDuplicateLogged = false;
	UPROPERTY(Transient) TObjectPtr<class UDirLabDefaultHost> DefaultHost;
	TArray<TWeakObjectPtr<UObject>> Presenters;
	void ForEachPresenter(TFunctionRef<void(UObject*)> Visit);
	float TargetIntensityOverride = -1.0f;
	TWeakObjectPtr<UDirLabConversation> SkipConversation;
	double SkipHoldStartedAt = 0.0;
	TSharedPtr<struct FDirLabVoiceCache> VoiceCache;
	/** Async preload of every sequence the installed scripts reference. */
	TSharedPtr<struct FStreamableHandle> SequencePreload;
	/** ApplySaveState before the install, applied by InstallAssets. */
	FDirLabSaveState PendingSave;
	EDirLabSaveApply PendingSaveMode = EDirLabSaveApply::Lenient;
	bool bHasPendingSave = false;
	/** PendingSave is this world's own snapshot from Deactivate, taken at the persistent state's RetainedAtSerial. */
	bool bPendingSaveIsRetained = false;
	uint32 RetainedAtSerial = 0;
	/** A retained snapshot older than a later explicit load or new game; dropped instead of applied. */
	bool IsRetainedSaveStale() const;
	void ApplyBufferedSaveState();
	/** Finishes every live conversation (director-owned and direct) with Reason. */
	void EndLiveConversations(EDirLabEndReason Reason);
	void DropPendingTriggers();
	bool IsSaveSchemaReady() const;
	class UDirLabPersistentState* GetPersistentState() const;
	TWeakObjectPtr<class UDirLabPersistentState> PersistentStateOverride;
	/** Live environments by roles, for one config generation and provider generation (null = cannot be built). */
	mutable TMap<uint32, TSharedPtr<FNodeLangEnvironment>> LiveEnvironments;
	mutable uint64 EnvironmentHashStamp = 0;
	mutable bool bEnvironmentErrorLogged = false;
	mutable TArray<FDirLabFunctionBinding> FunctionBindings;
	mutable TSet<FName> ReportedFunctions;
	void RefreshEnvironmentCache(const FDirLabDirectorConfig& Config) const;
	UPROPERTY(Transient) TObjectPtr<USoundSubmixBase> RadioSubmix;
	UPROPERTY(Transient) TObjectPtr<USoundAttenuation> BarkAttenuation;
	UPROPERTY(Transient) TMap<FName, TObjectPtr<USoundConcurrency>> VoiceConcurrency;
};
