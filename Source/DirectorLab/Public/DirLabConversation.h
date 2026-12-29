// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabCompiledScript.h"
#include "DirLabDirector.h"
#include "DirLabEndReason.h"
#include "DirLabLineView.h"
#include "DirLabStaging.h"
#include "DirLabTypes.h"
#include "Engine/EngineTypes.h"
#include "UObject/Object.h"
#include "DirLabConversation.generated.h"

class IDirLabHost;
class ULevelSequence;
class UDirLabScriptAsset;
class UDirLabSubsystem;
class UDirLabSequenceDriver;
class UDirLabVoicePlayer;
class IDirLabVoiceBackend;
class USoundWave;

UENUM(BlueprintType)
enum class EDirLabConversationState : uint8
{
	Loading, Delayed, Running, Line, Choice, Waiting, Sequence, Paused, Finished
};

/** Why a conversation is Paused (one value instead of two flags); it continues when no cause is left. */
enum class EDirLabPauseCause : uint8
{
	None = 0,
	/** Pause / Suspend (a pause menu, an interruption): until Resume. */
	Pause = 1 << 0,
	/** A channel hold reached at a line boundary: until the hold lifts. */
	Hold = 1 << 1,
};
ENUM_CLASS_FLAGS(EDirLabPauseCause);

/** What Resume does with the position an interruption left (one value instead of two flags). */
enum class EDirLabResumeMode : uint8
{
	/** Go on where it was. */
	Continue,
	/** Present the cut-off line again from its start. */
	ReplayLine,
	/** interrupt: restart - back to the node's entry (sets and events already run are not run again). */
	RestartNode,
};


DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDirLabConversationEnded, UDirLabConversation*, EDirLabEndReason);

UCLASS(BlueprintType)
class DIRECTORLAB_API UDirLabConversation : public UObject
{
	GENERATED_BODY()
public:
	void Initialize(UDirLabSubsystem* InOwner, UDirLabScriptAsset* InAsset, FName Node);
	void InitializeForTest(UDirLabSubsystem* InOwner, const FDirLabScript& InScript, FName Node);
#if WITH_DEV_AUTOMATION_TESTS
	void ConfigureVoiceForTest(IDirLabVoiceBackend* Backend, const TSoftObjectPtr<USoundWave>& Sound, bool bEnabled = true, float Padding = 0.25f);
#endif
	/** Identity and role bindings from the director; call before Start. */
	void SetRuleContext(const FDirLabRuleId& InRuleId, const FDirLabTriggerRequest& InRequest, FName InPrimarySpeaker, FName InChannel);
	void Start();
	void Advance(float DeltaSeconds);
	/** Suspends at the current position (interrupt or generic pause); a line in progress keeps its elapsed time. */
	void Pause();
	/** bRestart resets to node entry when resumed. */
	void Suspend(bool bRestart);
	void Resume();
	/** Channel hold: the line in progress completes, then the VM pauses before the next line. */
	void SetHeld(bool bInHeld);
	/** The one terminal path. Idempotent; broadcasts OnEnded once. */
	void Finish(EDirLabEndReason Reason);
	/** Finish(Cancelled); from an event listener it runs after the broadcast. */
	void Stop();
	/** Skips the scene: fast-forwards to the next choice or the end, running every <<set>> and <<event>>. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void RequestSkip();
	/** Ends only the line on screen; the script continues (DL-03). A scene with a profile allows it only when the profile
	 *  is `skippable`; a conversation without a profile (barks, plain dialogue) always does. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void SkipLine();
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool Choose(int32 VisibleIndex);
	/** Chooses by the option's stable id (its LineId, `#line:`), independent of which options are visible. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool ChooseById(FName OptionId);
	/** A presenter that cannot show the open choice yet holds its timeout; releasing restarts the full window. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void HoldChoiceTimeout(bool bHold);
	/** In the Choice state: one view per visible option (LineId = option id, text, tags), in the order Choose indexes.
	 *  Empty otherwise. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void GetVisibleOptions(TArray<FDirLabLineView>& Out) const;
	/** The open choice (options with stable OptionId, short text, tags, seen) and the line before it. False outside a choice. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool GetChoiceView(FDirLabChoiceView& Out) const;
	UFUNCTION(BlueprintPure, Category = "DirectorLab") EDirLabConversationState GetState() const { return State; }
	UFUNCTION(BlueprintPure, Category = "DirectorLab", meta = (DisplayName = "Get Line View")) FDirLabLineView GetLineViewBP() const { return LineView; }
	bool IsFinished() const { return State == EDirLabConversationState::Finished; }
	bool IsSuspended() const { return EnumHasAnyFlags(PauseCauses, EDirLabPauseCause::Pause); }
	/** Between this line's OnLineStarted and its OnLineEnded (also while paused). */
	bool IsLineActive() const { return bLineActive; }
	bool IsHoldPaused() const { return EnumHasAnyFlags(PauseCauses, EDirLabPauseCause::Hold); }
	EDirLabEndReason GetEndReason() const { return EndReason; }
	double GetStartTime() const { return StartTime; }
	double GetEndTime() const { return EndTime; }
	int32 GetProgramCounter() const { return ProgramCounter; }
	const FDirLabRuleId& GetRuleId() const { return RuleId; }
	const FDirLabTriggerRequest& GetRequest() const { return Request; }
	FName GetPrimarySpeakerId() const { return PrimarySpeakerId; }
	FName GetChannel() const { return Channel; }
	const FDirLabRuleHeaders& GetRules() const;
	const FDirLabLineView& GetLineView() const { return LineView; }
	const TArray<FName>& GetShownLines() const { return ShownLines; }
	const FDirLabStagingRequest& GetStagingRequest() const { return StagingRequest; }
	bool IsBlockingScene() const { return StagingRequest.Input != EDirLabInputStage::Full; }
	/** The conversation presented something (a line, also one passed over by a skip, or a choice) or ended Completed /
	 *  Skipped. Only then do once, plays and cooldowns count it (a Delayed -> Stale or failed start never does). */
	bool IsCommitted() const { return bCommitted; }
	/** Save query: presented and not finished, with a <<set>>, <<event>> or jump still ahead in its node, so a save
	 *  taken now would keep only part of the scene's consequences. */
	bool HasPendingConsequences() const;
	/** Why an Error end happened (also logged as a Warning with the rule and the step). */
	const FString& GetErrorCause() const { return ErrorCause; }
#if WITH_DEV_AUTOMATION_TESTS
	bool HasBoundDelegatesForTest() const;
	UDirLabSequenceDriver* GetSequenceDriverForTest() const { return SequenceDriver; }
	int32 GetSequenceDriversCreatedForTest() const { return SequenceDriversCreated; }
	/** Sequences this scene holds loaded (its own shots, released when it ends). */
	int32 GetHeldSequenceCountForTest() const { return HeldSequences.Num(); }
	bool IsWaitingForPreloadForTest() const { return PreloadHandle.IsValid(); }
#endif
	FOnDirLabConversationEnded OnEnded;
private:
	/** Start continues here once the node's sequences are resident: delay, staging, first step. */
	void BeginAfterLoad();
	/** The sequences and voiced lines of this conversation's node (its step range). */
	void CollectNodeAssets(TArray<TSoftObjectPtr<ULevelSequence>>& OutSequences, TArray<FName>& OutLines) const;
	/** A <<sequence>> path as written resolves through the script's sequence table (soft references that follow
	 *  renames and the cook), then as a plain path. */
	TSoftObjectPtr<ULevelSequence> ResolveSequenceRef(const FString& PathText, bool& bOutInTable) const;
	void ReleaseSceneAssets();
	void TakePreloaded();
	bool bStartRequested = false;
	/** First presentation commits the rule (once, plays, cooldowns) with the director. */
	void MarkCommitted();
	/** Finish(Error) with a cause that is logged. */
	void FinishError(const FString& Cause);
	void RunUntilBlocked();
	bool ExecuteStep();
	bool ExecuteLine(const FDirLabStep& Step);
	void ExecuteSet(const FDirLabStep& Step);
	bool ExecuteChoice(const FDirLabStep& Step);
	bool ExecuteVariantSelect(const FDirLabStep& Step);
	bool ExecuteCommand(const FDirLabStep& Step);
	void PresentLine(int32 LineIndex, bool bReplay = false);
	FText SubstituteFacts(const FText& Text) const;
	void FinishLine(EDirLabLineEndReason Reason = EDirLabLineEndReason::Completed);
	void EndActiveLine(EDirLabLineEndReason Reason);
	void BeginVoiceLine();
	void VoiceFallback(FName Cause);
	void ContinueFromPause();
	bool CheckSpeaker(FName SpeakerName);
	bool EnterRunning();
	void AttachRoleDelegates();
	void DetachDelegates();
	void WriteEndFacts(EDirLabEndReason Reason);
	void HandleSequenceFinished();
	/** Plays (or, while skipping, only shows the end of) one shot; reuses the driver of the same sequence asset. */
	bool RunShot(ULevelSequence* Sequence, FName From, FName To, bool bSeekOnly);
	void AnnounceChoice();
	/** OnConversationStarted, once, when the conversation enters Running (after its delay and staging). */
	void AnnounceStarted();
	void EndChoice(EDirLabChoiceEndReason Reason);
	/** EndPlay (destroyed or unloaded by streaming) of a role actor ends the conversation with SpeakerLost. */
	UFUNCTION() void HandleRoleEndPlay(AActor* Actor, EEndPlayReason::Type Reason);
	UFUNCTION() void HandleRoleDestroyed(AActor* Actor);
	FName ResolveSpeakerId(FName SpeakerName) const;
	bool Evaluate(const FNodeLangExpr& Expression) const;
	UPROPERTY() TObjectPtr<UDirLabSubsystem> Owner;
	UPROPERTY(Transient) TObjectPtr<UDirLabScriptAsset> SourceAsset;
	TSharedPtr<const FDirLabCompiledScript> Snapshot;
	FDirLabRuleId RuleId;
	FDirLabTriggerRequest Request;
	// Authored role (actor lookup) and its resolved id (speaker policy).
	FName PrimarySpeaker;
	FName PrimarySpeakerId;
	FName Channel;
	int32 NodeIndex = INDEX_NONE;
	int32 EntryPc = INDEX_NONE;
	int32 ProgramCounter = INDEX_NONE;
	int32 ChoiceStep = INDEX_NONE;
	/** DL1: the variant picked but not yet presented; committed by the first presented line. */
	int32 PendingVariant = INDEX_NONE;
	float WaitRemaining = 0.0f;
	float DelayRemaining = 0.0f;
	float DelayElapsed = 0.0f;
	double StartTime = 0.0;
	double EndTime = 0.0;
	EDirLabEndReason EndReason = EDirLabEndReason::Completed;
	EDirLabConversationState State = EDirLabConversationState::Loading;
	EDirLabConversationState StateBeforePause = EDirLabConversationState::Running;
	EDirLabPauseCause PauseCauses = EDirLabPauseCause::None;
	EDirLabResumeMode ResumeMode = EDirLabResumeMode::Continue;
	/** The channel holds this conversation (lines stop at the next boundary while it does). */
	bool bHeld = false;
	bool bFinished = false;
	/** RequestSkip is fast-forwarding: lines are passed over, sequences do not start, End finishes as Skipped. */
	bool bSkipping = false;
	int32 CurrentLineIndex = INDEX_NONE;
	bool bStagingAcquired = false;
	bool bLineActive = false;
	bool bCommitted = false;
	/** Bumped per presented line and per announced choice, so a deferred SkipLine / Choose applies only to the
	 *  line or choice it was meant for. */
	uint32 LineSerial = 0;
	uint32 ChoiceSerial = 0;
	/** Seconds the open choice has been shown; with ChoiceTimeout > 0 DefaultOptionId is chosen when it runs out. */
	float ChoiceElapsed = 0.0f;
	float ChoiceTimeout = 0.0f;
	bool bChoiceTimeoutHeld = false;
	FName DefaultOptionId;
	/** Every step this conversation has run; after a restart it replays without running sets and events again
	 *  until it reaches a step it has not run. */
	TSet<int32> VisitedSteps;
	// Restart replay runs until this step (where the scene was cut); INDEX_NONE when not replaying.
	int32 ReplayEndPc = INDEX_NONE;
	FString ErrorCause;
	FDirLabStagingRequest StagingRequest;
	FDirLabStagingHandle StagingHandle;
	/** This scene's entry in the subsystem's active stagings (0: none). */
	int32 StagingId = 0;
	/** The host that issued StagingHandle (held weakly); the handle is released on it even after a host change. */
	TWeakObjectPtr<UObject> StagingHostObject;
	IDirLabHost* StagingHostInterface = nullptr;
	/** The node's sequences, loading (Loading state) or held loaded until the conversation ends. */
	TSharedPtr<struct FStreamableHandle> PreloadHandle;
	UPROPERTY(Transient) TArray<TObjectPtr<ULevelSequence>> HeldSequences;
	TArray<FName> PinnedVoiceLines;
	bool bVoicePinned = false;
	UPROPERTY() TObjectPtr<UDirLabSequenceDriver> SequenceDriver;
	int32 SequenceDriversCreated = 0;
	/** A choice is announced and not yet ended (OnChoiceEnded pairs with every OnChoiceStarted). */
	bool bChoiceOpen = false;
	bool bStartAnnounced = false;
	UPROPERTY(Transient) TObjectPtr<UDirLabVoicePlayer> VoicePlayer;
	IDirLabVoiceBackend* TestVoiceBackend = nullptr;
	TSoftObjectPtr<USoundWave> TestVoiceSound;
	bool bTestVoiceConfigured = false;
	bool bTestVoiceEnabled = true;
	float TestVoicePadding = 0.25f;
	TArray<TWeakObjectPtr<AActor>> BoundRoleActors;
	FDirLabLineView LineView;
	/** The last presented line (the prompt of a following choice). */
	FDirLabLineView LastLineView;
	/** Speaker of the last line, for the next line's default listener. */
	FName PreviousSpeaker;
	TArray<int32> VisibleOptions;
	TArray<FName> ShownLines;
};
