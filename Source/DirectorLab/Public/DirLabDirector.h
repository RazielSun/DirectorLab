// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirectorConfig.h"
#include "DirLabEndReason.h"
#include "DirLabSaveState.h"
#include "DirLabTypes.h"
#include "Math/RandomStream.h"
#include "NodeLangExpr.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "DirLabDirector.generated.h"

class AActor;
class UDirLabConversation;
class UDirLabScriptAsset;
class UDirLabSubsystem;
struct FDirLabChannelState;
class FDirLabPhaseMachine;
class FDirLabBudgetLedger;

struct DIRECTORLAB_API FDirLabTriggerRequest
{
	FName Concept;
	TMap<FName, TWeakObjectPtr<AActor>> Roles;
	TMap<FName, FName> RoleSpeakerIds;
	/** Roles the host offers so a rule may name them (a story cast: every hero present). An offered role takes part in a
	 *  scene only when the rule lists it under roles:; otherwise it is neither waited for nor staged (no participant, no
	 *  damage-off, kept out of hide: others' keep list). */
	TSet<FName> OfferedRoles;
	FVector Origin = FVector::ZeroVector;
	/** The scene's facing: a <<sequence>> plays relative to Origin and this rotation. */
	FRotator OriginRotation = FRotator::ZeroRotator;
	/** Origin was given (also implied by a non-zero Origin). Without one, hearing is measured from the actor of the
	 *  rule's first speaker. */
	bool bHasOrigin = false;
	bool HasOrigin() const { return bHasOrigin || !Origin.IsZero(); }
	uint64 Sequence = 0;
};

/** Stable rule identity `AssetPath:NodeId` with a total order. */
struct DIRECTORLAB_API FDirLabRuleId
{
	FSoftObjectPath Asset;
	FName Node;
	FString ToString() const { return Asset.ToString() + TEXT(":") + Node.ToString(); }
	bool IsValid() const { return !Node.IsNone(); }
	bool operator==(const FDirLabRuleId& Other) const { return Asset == Other.Asset && Node == Other.Node; }
	bool operator<(const FDirLabRuleId& Other) const { return ToString() < Other.ToString(); }
};

enum class EDirLabTraceKind : uint8 { Seed, Reject, Start, Interrupt, Queue, Refresh, Resume, Expire, End, Warn };

struct DIRECTORLAB_API FDirLabTraceEntry
{
	double Time = 0.0;
	EDirLabTraceKind Kind = EDirLabTraceKind::Warn;
	FDirLabRuleId Rule;
	FName Reason;
	/** Start/Reject entries of a decision where some candidate authored criteria: true criteria of ScoreTotal. -1 = none. */
	int32 ScoreTrue = -1;
	int32 ScoreTotal = 0;
	/** Seed entries carry the seed here. */
	int32 Value = 0;
	/** Warn/ExprError entries carry the VM status and expression byte offset. */
	int32 Code = 0;
	int32 SpanOffset = INDEX_NONE;
};

/** Candidate filtering, selection, channel arbitration and the bounded decision trace. Game thread only. */
UCLASS()
class DIRECTORLAB_API UDirLabDirector : public UObject
{
	GENERATED_BODY()
public:
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	void Initialize(UDirLabSubsystem* InOwner);

	/** Reseeds the stream (seed 0 means 0) and restarts the trace with the seed as its first entry. */
	void SetConfig(const FDirLabDirectorConfig& InConfig);
	const FDirLabDirectorConfig& GetConfig() const { return Config; }
	bool HasConfig() const { return bHasConfig; }
	/** Scripts are registered in a fixed order; that order is the declaration order for pools and ties. */
	void RegisterScript(const FSoftObjectPath& Key, const FDirLabScript& Script, UDirLabScriptAsset* Asset);
	void ClearScripts();
	bool IsKnownRule(const FString& Identity) const;

	/** Called by the subsystem while it drains the trigger FIFO. */
	void HandleTrigger(const FDirLabTriggerRequest& Request);
	/** Dry run of a trigger: true when some rule of the concept passes every filter now (chance aside). Changes nothing.
	 *  OutReason: the first rule's reject reason when none passes. */
	bool QueryAvailable(const FDirLabTriggerRequest& Request, FName* OutReason = nullptr) const;
	/** Expire queues, evaluate holds, process ends and resumes, service queues. VMs tick afterwards in the subsystem. */
	void Advance();
	/** The first phase of a tick, before the trigger FIFO drains: expired queue entries go, conversations that
	 *  ended since the last tick leave their channels (gaps start, follow-ups are enqueued) and interrupted ones resume,
	 *  so a trigger fired from OnConversationEnded sees the freed slot and the gap. */
	void SettleEnds();
	/** Finishes every live conversation and drops queued work. */
	void EndAll(EDirLabEndReason Reason);

	/** Set by the subsystem from its host. Unset means available / listener always in range. */
	TFunction<bool(FName SpeakerId, const AActor* Actor)> SpeakerAvailability;
	TFunction<bool(FVector& OutLocation)> ListenerLocation;
	bool IsSpeakerAvailable(FName SpeakerId, const AActor* Actor) const;

	void NotifyConversationEnded(UDirLabConversation* Conversation, EDirLabEndReason Reason);
	/** A conversation this director started presented its first line or choice (or completed): once, plays, cooldowns,
	 *  topics and pool cursors count it now, never at the trigger. */
	void CommitConversation(UDirLabConversation* Conversation);
	/** Bumped by SetConfig: the subsystem's cached environment hashes belong to one config. */
	uint32 GetConfigGeneration() const { return ConfigGeneration; }
	void MarkSceneSeen(FName Scene);
	void TraceExpressionError(const FDirLabRuleId& Rule, const FNodeLangExpr& Expression,
		ENodeLangEvalStatus Status, int32 SpanOffset);
	void TraceVoiceFallback(const FDirLabRuleId& Rule, FName Cause);

	void SetTraceCapacity(int32 Capacity);
	void GetTrace(TArray<FDirLabTraceEntry>& Out) const;
	int32 GetSeed() const { return Config.Settings.Seed; }
	int32 GetRandomStreamState() const { return Stream.GetCurrentSeed(); }
	int32 GetQueuedCount(FName Channel) const;
	int32 GetInterruptedCount(FName Channel) const;
	void GetActiveConversations(FName Channel, TArray<UDirLabConversation*>& Out) const;
	int32 GetPlays(const FString& Identity) const;

	/** Pacing: advances the smoothed intensity, the phase machine and the budget windows by one fixed delta. */
	void TickPacing(double DeltaTime, double TargetIntensity);
	EDirLabPhase GetPhase() const;
	double GetIntensity() const;
	/** Used airtime plus live reservations for a declared budget; 0 for an unknown name. */
	double GetBudgetUsed(FName Budget) const;
	double GetBudgetReserved(FName Budget) const;

	void CaptureState(FDirLabSaveState& Out) const;
	/** Cooldown steps, budget entries and variant state. */
	void CaptureV2State(FDirLabSaveState& Out) const;
	void CaptureBudgetAndVariantState(FDirLabSaveState& Out) const;
	/** DL1: picks the variant to play (random draws from the director stream). Does not change cursor or history. */
	int32 PickVariant(const FDirLabRuleId& Rule, const FDirLabRuleHeaders& Headers, TConstArrayView<FDirLabVariant> Variants);
	/** DL1: records a variant that actually started, so a sequential cursor advances only on a successful start. */
	void CommitVariant(const FDirLabRuleId& Rule, const FDirLabRuleHeaders& Headers, int32 Variant);
	bool ValidateState(const FDirLabSaveState& State, FString& OutError) const;
	/** Removes entries for rules, pools, topics and budgets the installed content no longer has. */
	void SanitizeState(FDirLabSaveState& State, TArray<FString>& OutDropped) const;
	void ApplyState(const FDirLabSaveState& State);

private:
	struct FRegisteredScript
	{
		FSoftObjectPath Key;
		FDirLabScript Script;
		TArray<FName> EnvironmentRoles;
		TObjectPtr<UDirLabScriptAsset> Asset;
	};
	struct FRule
	{
		FDirLabRuleId Id;
		FString IdString;
		int32 ScriptIndex = INDEX_NONE;
		int32 NodeIndex = INDEX_NONE;
		FName PrimarySpeaker;
	};
	struct FEnded
	{
		TObjectPtr<UDirLabConversation> Conversation;
		EDirLabEndReason Reason = EDirLabEndReason::Completed;
	};
	/** What one commit changed that an abort undoes. */
	struct FLiveCommit
	{
		FString Identity;
		/** Sequential pool whose cursor this commit advanced, and the cursor value right after it. */
		FName Pool;
		int32 PoolCursorAfter = INDEX_NONE;
	};

	// DirLabDirector.cpp
	const FDirLabRuleHeaders& HeadersOf(const FRule& Rule) const;
	TConstArrayView<FName> EnvironmentRolesOf(const FRule& Rule) const;
	const FRule* FindRule(const FDirLabRuleId& Id) const;
	const FRule* FindRuleByIdentity(const FString& Identity) const;
	/** Trims a captured state to FDirLabSaveState::MaxEntries per array (warning). */
	void EnforceSaveLimits(FDirLabSaveState& Out) const;
	FDirLabChannelState& ChannelState(FName Name);
	const FDirLabChannelDef& ChannelDef(FName Name) const;
	FName ResolveSpeakerId(const FRule& Rule, const FDirLabTriggerRequest& Request) const;
	double Now() const;
	void Trace(EDirLabTraceKind Kind, const FDirLabRuleId& Rule, FName Reason, int32 Value = 0,
		int32 Code = 0, int32 SpanOffset = INDEX_NONE);
	void Commit(const FRule& Rule, const FDirLabTriggerRequest& Request, FLiveCommit* OutLive = nullptr);
	UDirLabConversation* StartRule(const FRule& Rule, const FDirLabTriggerRequest& Request);
	void ReserveBudgets(const FRule& Rule, UDirLabConversation* Conversation);
	void SettleBudgets(UDirLabConversation* Conversation);
	void GetApplicableBudgets(const FRule& Rule, TArray<int32>& Out) const;
	double ExpectedDuration(const FRule& Rule) const;
	bool BudgetAllows(const FRule& Rule) const;
	// DirLabSelection.cpp
	FName CheckFilters(const FRule& Rule, const FDirLabTriggerRequest& Request) const;
	FName CheckLimits(const FRule& Rule, const FDirLabTriggerRequest& Request) const;
	FName CheckPresence(const FRule& Rule, const FDirLabTriggerRequest& Request) const;
	/** A fresh request rejected for Reason waits in its channel queue instead (a story rule held only by pacing). */
	bool WaitsOutPacing(const FRule& Rule, const FDirLabTriggerRequest& Request, FName Reason) const;
	const FRule* PickRandomMember(const FDirLabPoolDef& Pool, const TArray<const FRule*>& Members);
	const FRule* PickSequentialMember(const FDirLabPoolDef& Pool, const TArray<const FRule*>& Members);
	static bool IsWaitReason(FName Reason);
	bool RollChance(const FRule& Rule, const FDirLabTriggerRequest& Request);
	const FRule* Select(const TArray<const FRule*>& Survivors, const TMap<const FRule*, int32>& Scores, TArray<const FRule*>& OutChain);
	int32 ScoreCriteria(const FRule& Rule, const FDirLabTriggerRequest& Request);
	double LastStarted(const FRule& Rule) const;
	// DirLabArbitration.cpp
	bool EvaluateHold(const FDirLabChannelDef& Def) const;
	bool CanStart(const FDirLabChannelState& State, const FDirLabChannelDef& Def, FName SpeakerId) const;
	/** Would Arbitrate start Rule now (a free slot or a victim to interrupt)? */
	bool CouldStartNow(const FRule& Rule, const FDirLabTriggerRequest& Request) const;
	/** True when the rule started or waits in its channel's queue (it will play); false when it was rejected. */
	bool Arbitrate(const FRule& Rule, const FDirLabTriggerRequest& Request, bool bChained);
	/** True when the rule is in the queue (new or refreshed). */
	bool Enqueue(const FRule& Rule, const FDirLabTriggerRequest& Request, bool bChained);
	/** A conversation StartRule returned that is live (not null, not a start that failed before presenting anything). */
	static bool HasStarted(const UDirLabConversation* Conversation);
	bool Interrupt(UDirLabConversation& Victim, struct FDirLabChannelState& State, const FRule& Rule, const FDirLabTriggerRequest& Request);
	FString DuplicateKey(const FRule& Rule, const FDirLabTriggerRequest& Request) const;
	bool IsQueued(const FRule& Rule, const FDirLabTriggerRequest& Request) const;
	void ExpireQueues();
	void EvaluateHolds();
	void ProcessEnds();
	void ResumeInterrupted();
	void ServiceQueues();

	UPROPERTY() TObjectPtr<UDirLabSubsystem> Owner;
	FDirLabDirectorConfig Config;
	FDirLabChannelDef ImplicitChannel;
	bool bHasConfig = false;
	TArray<FRegisteredScript> Scripts;
	TArray<FRule> Rules;
	/** Rule identity -> index in Rules. */
	TMap<FString, int32> RuleIndexById;
	/** Trigger concept -> indices in Rules, in registration order. */
	TMap<FName, TArray<int32>> RulesByConcept;
	TConstArrayView<int32> RulesOf(FName Concept) const;
	/** One hold evaluation per channel per tick (TickSerial bumps in SettleEnds; bInTick until Advance ends). */
	uint64 TickSerial = 0;
	bool bInTick = false;
	mutable TMap<FName, TPair<uint64, bool>> HoldCache;
	/** The decision trace is a ring (no shifting); off in Shipping unless dirlab.TraceEnabled 1. */
	static bool IsTraceEnabled();
	int32 RingHead = 0;
	TMap<FName, TSharedPtr<FDirLabChannelState>> Channels;
	TArray<FName> ChannelOrder;
	TArray<FEnded> PendingEnds;
	/** Started by this director, not presented yet (Loading, Delayed, a failed start): committed on first presentation. */
	TMap<TWeakObjectPtr<UDirLabConversation>, FDirLabTriggerRequest> PendingCommits;
	/** Committed and still running; a save taken now does not count them (they replay after a load), and an end that
	 *  is not Completed / Skipped rolls them back. */
	TMap<TWeakObjectPtr<UDirLabConversation>, FLiveCommit> LiveCommitted;
	void RollbackCommit(const FLiveCommit& Live);
	bool HasPendingCommit(const FRule& Rule) const;
	uint32 ConfigGeneration = 0;
	/** Bumped by ClearScripts: a rule reference held across a callback is stale once it changes. */
	uint32 ScriptsGeneration = 0;

	FRandomStream Stream;
	TMap<FString, FDirLabRuleCounter> Counters;
	TMap<FString, double> RuleCooldownUntil;
	TMap<FName, double> SpeakerCooldownUntil;
	TMap<FName, double> TopicCooldownUntil;
	TMap<FString, double> LastStartTime;
	TMap<FName, int32> PoolCursors;
	struct FCooldownStep
	{
		/** Starts in a row, counting the last one. */
		int32 Starts = 0;
		/** Absolute time at which the steps begin again (cooldown_reset). */
		double ResetAt = 0.0;
	};
	TMap<FString, FCooldownStep> CooldownStepStates;
	TSharedPtr<FDirLabPhaseMachine> Phases;
	TSharedPtr<FDirLabBudgetLedger> Budgets;
	/** Live conversation -> ledger handle. Weak: a collected conversation can no longer settle. */
	struct FReservation
	{
		int32 Handle = 0;
		double StartedAt = 0.0;
	};
	TMap<TWeakObjectPtr<UDirLabConversation>, FReservation> Reservations;
	/** Set while one trigger decision is traced and any candidate authored criteria: rule identity -> true/total. */
	TMap<FString, FIntPoint> DecisionScores;
	bool bScoreTrace = false;
	/** DL1 per-rule variant state, keyed by rule identity. Saved by the v2 state. */
	TMap<FString, int32> VariantCursors;
	TMap<FString, TArray<int32>> VariantHistory;
	TMap<FName, TArray<FString>> PoolHistory;
	TArray<FName> SeenScenes;
	TMap<FString, double> LastExpressionError;
	double GlobalGapUntil = 0.0;
	double StorySilenceUntil = 0.0;
	uint64 NextEnqueueSeq = 0;

	FDirLabTraceEntry SeedEntry;
	TArray<FDirLabTraceEntry> Ring;
	int32 TraceCapacity = 512;
};
