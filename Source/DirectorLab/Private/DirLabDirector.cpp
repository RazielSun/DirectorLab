// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabDirector.h"

#include "DirLabChannelState.h"
#include "DirLabConversation.h"
#include "DirLabCore.h"
#include "DirLabEnvironment.h"
#include "DirLabPacing.h"
#include "DirLabScriptAsset.h"
#include "DirLabSubsystem.h"
#include "Misc/ScopeExit.h"

void UDirLabDirector::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UDirLabDirector* This = CastChecked<UDirLabDirector>(InThis);
	for (FRegisteredScript& Script : This->Scripts) Collector.AddReferencedObject(Script.Asset);
	for (FEnded& Ended : This->PendingEnds) Collector.AddReferencedObject(Ended.Conversation);
	for (TPair<FName, TSharedPtr<FDirLabChannelState>>& Pair : This->Channels)
	{
		Collector.AddReferencedObjects(Pair.Value->Active);
		Collector.AddReferencedObjects(Pair.Value->InterruptedStack);
	}
	Super::AddReferencedObjects(InThis, Collector);
}

void UDirLabDirector::Initialize(UDirLabSubsystem* InOwner)
{
	Owner = InOwner;
	Phases = MakeShared<FDirLabPhaseMachine>();
	Budgets = MakeShared<FDirLabBudgetLedger>();
	ImplicitChannel.Name = TEXT("default");
	SetConfig(FDirLabDirectorConfig());
	bHasConfig = false;
}

double UDirLabDirector::Now() const
{
	return Owner ? Owner->GetNow() : 0.0;
}

void UDirLabDirector::SetConfig(const FDirLabDirectorConfig& InConfig)
{
	Config = InConfig;
	bHasConfig = true;
	++ConfigGeneration;
	Stream.Initialize(Config.Settings.Seed);
	Phases->Configure(Config.Pacing);
	Budgets->Configure(Config.Budgets);
	Reservations.Reset();
	Ring.Reset();
	RingHead = 0;
	HoldCache.Reset();
	LastExpressionError.Reset();
	SeedEntry = FDirLabTraceEntry();
	SeedEntry.Time = Now();
	SeedEntry.Kind = EDirLabTraceKind::Seed;
	SeedEntry.Reason = TEXT("Seed");
	SeedEntry.Value = Config.Settings.Seed;
}

void UDirLabDirector::RegisterScript(const FSoftObjectPath& Key, const FDirLabScript& Script, UDirLabScriptAsset* Asset)
{
	const int32 ScriptIndex = Scripts.Num();
	FRegisteredScript& Registered = Scripts.AddDefaulted_GetRef();
	Registered.Key = Key;
	Registered.Script = Script;
	DirLabCollectRoles(Registered.Script, Registered.EnvironmentRoles);
	Registered.Asset = Asset;
	for (int32 NodeIndex = 0; NodeIndex < Registered.Script.Nodes.Num(); ++NodeIndex)
	{
		const FDirLabNodeEntry& Node = Registered.Script.Nodes[NodeIndex];
		RuleIndexById.Add(FDirLabRuleId{Key, Node.Title}.ToString(), Rules.Num());
		if (!Node.Rules.Trigger.IsNone()) RulesByConcept.FindOrAdd(Node.Rules.Trigger).Add(Rules.Num());
		FRule& Rule = Rules.AddDefaulted_GetRef();
		Rule.Id.Asset = Key;
		Rule.Id.Node = Node.Title;
		Rule.IdString = Rule.Id.ToString();
		Rule.ScriptIndex = ScriptIndex;
		Rule.NodeIndex = NodeIndex;
		const int32 Last = Registered.Script.Nodes.IsValidIndex(NodeIndex + 1) ? Registered.Script.Nodes[NodeIndex + 1].FirstStep : Registered.Script.Steps.Num();
		for (int32 Step = Node.FirstStep; Step < Last && Registered.Script.Steps.IsValidIndex(Step); ++Step)
		{
			const FDirLabStep& S = Registered.Script.Steps[Step];
			if (S.Type != EDirLabStepType::Line) continue;
			if (Registered.Script.Lines.IsValidIndex(S.Index)) Rule.PrimarySpeaker = Registered.Script.Lines[S.Index].Speaker;
			break;
		}
	}
}

void UDirLabDirector::ClearScripts()
{
	EndAll(EDirLabEndReason::Cancelled);
	++ScriptsGeneration;
	Scripts.Reset();
	Rules.Reset();
	RuleIndexById.Reset();
	RulesByConcept.Reset();
}

TConstArrayView<int32> UDirLabDirector::RulesOf(FName Concept) const
{
	const TArray<int32>* Found = Concept.IsNone() ? nullptr : RulesByConcept.Find(Concept);
	return Found ? TConstArrayView<int32>(*Found) : TConstArrayView<int32>();
}

bool UDirLabDirector::IsKnownRule(const FString& Identity) const
{
	return RuleIndexById.Contains(Identity);
}

const UDirLabDirector::FRule* UDirLabDirector::FindRuleByIdentity(const FString& Identity) const
{
	const int32* Index = RuleIndexById.Find(Identity);
	return Index && Rules.IsValidIndex(*Index) ? &Rules[*Index] : nullptr;
}

const FDirLabRuleHeaders& UDirLabDirector::HeadersOf(const FRule& Rule) const
{
	return Scripts[Rule.ScriptIndex].Script.Nodes[Rule.NodeIndex].Rules;
}

TConstArrayView<FName> UDirLabDirector::EnvironmentRolesOf(const FRule& Rule) const
{
	return Scripts[Rule.ScriptIndex].EnvironmentRoles;
}

const UDirLabDirector::FRule* UDirLabDirector::FindRule(const FDirLabRuleId& Id) const
{
	return FindRuleByIdentity(Id.ToString());
}

FDirLabChannelState& UDirLabDirector::ChannelState(FName Name)
{
	TSharedPtr<FDirLabChannelState>* Found = Channels.Find(Name);
	if (Found) return **Found;
	ChannelOrder.Add(Name);
	return *Channels.Add(Name, MakeShared<FDirLabChannelState>());
}

const FDirLabChannelDef& UDirLabDirector::ChannelDef(FName Name) const
{
	const FDirLabChannelDef* Def = Name.IsNone() ? nullptr : Config.FindChannel(Name);
	return Def ? *Def : ImplicitChannel;
}

FName UDirLabDirector::ResolveSpeakerId(const FRule& Rule, const FDirLabTriggerRequest& Request) const
{
	if (Rule.PrimarySpeaker.IsNone()) return NAME_None;
	const FName* Bound = Request.RoleSpeakerIds.Find(Rule.PrimarySpeaker);
	return Bound ? *Bound : Rule.PrimarySpeaker;
}

bool UDirLabDirector::IsSpeakerAvailable(FName SpeakerId, const AActor* Actor) const
{
	return !SpeakerAvailability || SpeakerAvailability(SpeakerId, Actor);
}

void UDirLabDirector::NotifyConversationEnded(UDirLabConversation* Conversation, EDirLabEndReason Reason)
{
	// Never presented (Stale, Dropped or Cancelled while Delayed, a failed start): nothing to commit.
	PendingCommits.Remove(Conversation);
	FLiveCommit Live;
	if (LiveCommitted.RemoveAndCopyValue(Conversation, Live) && !DirLabCountsAsPlayed(Reason))
	{
		// A scene counts as played only when it Completed or was Skipped to its end. Cut off any
		// other way (player death -> Cancelled, SpeakerLost, Dropped, Error, the world or its host going away, a load)
		// it is not played: its once flag and play are rolled back, so it plays again and its remaining sets run.
		// Cooldowns stay (they only space scenes out).
		RollbackCommit(Live);
		UE_LOG(LogDirLab, Verbose, TEXT("DirectorLab: %s ended %s before its end: not counted as played"), *Live.Identity,
			*StaticEnum<EDirLabEndReason>()->GetNameStringByValue(static_cast<int64>(Reason)));
	}
	SettleBudgets(Conversation);
	FEnded& Ended = PendingEnds.AddDefaulted_GetRef();
	Ended.Conversation = Conversation;
	Ended.Reason = Reason;
}

void UDirLabDirector::RollbackCommit(const FLiveCommit& Live)
{
	if (FDirLabRuleCounter* Counter = Counters.Find(Live.Identity))
	{
		Counter->Plays = FMath::Max(0, Counter->Plays - 1);
		Counter->bOnceConsumed = false;
		if (Counter->Plays == 0) Counters.Remove(Live.Identity);
	}
	// A sequential pool steps back to this member, unless another member moved the cursor since.
	if (int32* Cursor = Live.Pool.IsNone() ? nullptr : PoolCursors.Find(Live.Pool); Cursor && *Cursor == Live.PoolCursorAfter)
	{
		*Cursor = FMath::Max(0, *Cursor - 1);
	}
}

void UDirLabDirector::MarkSceneSeen(FName Scene)
{
	if (!Scene.IsNone()) SeenScenes.AddUnique(Scene);
}

void UDirLabDirector::TraceVoiceFallback(const FDirLabRuleId& Rule, FName Cause)
{
	Trace(EDirLabTraceKind::Warn, Rule, FName(TEXT("VoiceFallback:") + Cause.ToString()));
}

int32 UDirLabDirector::GetQueuedCount(FName Channel) const
{
	const TSharedPtr<FDirLabChannelState>* State = Channels.Find(Channel);
	return State ? (*State)->Queue.Num() : 0;
}

int32 UDirLabDirector::GetInterruptedCount(FName Channel) const
{
	const TSharedPtr<FDirLabChannelState>* State = Channels.Find(Channel);
	return State ? (*State)->InterruptedStack.Num() : 0;
}

void UDirLabDirector::GetActiveConversations(FName Channel, TArray<UDirLabConversation*>& Out) const
{
	Out.Reset();
	if (const TSharedPtr<FDirLabChannelState>* State = Channels.Find(Channel)) for (UDirLabConversation* C : (*State)->Active) Out.Add(C);
}

int32 UDirLabDirector::GetPlays(const FString& Identity) const
{
	const FDirLabRuleCounter* Counter = Counters.Find(Identity);
	return Counter ? Counter->Plays : 0;
}

void UDirLabDirector::Commit(const FRule& Rule, const FDirLabTriggerRequest& Request, FLiveCommit* OutLive)
{
	const FDirLabRuleHeaders& H = HeadersOf(Rule);
	const double T = Now();
	FDirLabRuleCounter& Counter = Counters.FindOrAdd(Rule.IdString);
	Counter.Identity = Rule.IdString;
	++Counter.Plays;
	if (H.bOnce) Counter.bOnceConsumed = true;
	LastStartTime.Add(Rule.IdString, T);
	double Cooldown = H.Cooldown;
	if (!H.CooldownSteps.IsEmpty())
	{
		FCooldownStep& Step = CooldownStepStates.FindOrAdd(Rule.IdString);
		if (H.CooldownReset > 0.0 && T >= Step.ResetAt) Step.Starts = 0;
		// Clamped before the addition: a saved count may be larger than this script's list, up to the integer's limit.
		Step.Starts = FMath::Clamp(Step.Starts, 0, H.CooldownSteps.Num() - 1) + 1;
		Step.ResetAt = T + H.CooldownReset;
		Cooldown = H.CooldownSteps[Step.Starts - 1];
	}
	if (Cooldown > 0.0) RuleCooldownUntil.Add(Rule.IdString, T + Cooldown);
	const FName Speaker = ResolveSpeakerId(Rule, Request);
	if (H.SpeakerCooldown > 0.0 && !Speaker.IsNone()) SpeakerCooldownUntil.Add(Speaker, T + H.SpeakerCooldown);
	if (H.TopicCooldown > 0.0 && !H.Topic.IsNone()) TopicCooldownUntil.Add(H.Topic, T + H.TopicCooldown);
	if (!H.Pool.IsNone() && Config.FindPool(H.Pool))
	{
		TArray<FString>& History = PoolHistory.FindOrAdd(H.Pool);
		History.Add(Rule.IdString);
		while (History.Num() > 64) History.RemoveAt(0);
		const FDirLabPoolDef* Pool = Config.FindPool(H.Pool);
		if (Pool->Select == EDirLabPoolSelect::Sequential)
		{
			const int32 After = ++PoolCursors.FindOrAdd(H.Pool);
			if (OutLive) { OutLive->Pool = H.Pool; OutLive->PoolCursorAfter = After; }
		}
	}
}

int32 UDirLabDirector::PickVariant(const FDirLabRuleId& Rule, const FDirLabRuleHeaders& Headers, TConstArrayView<FDirLabVariant> Variants)
{
	if (Variants.IsEmpty()) return INDEX_NONE;
	const FString Identity = Rule.ToString();
	if (Headers.VariantSelect == EDirLabVariantSelect::Sequential)
	{
		return FMath::Max(0, VariantCursors.FindRef(Identity)) % Variants.Num();
	}
	const TArray<int32>* History = VariantHistory.Find(Identity);
	TArray<int32> Eligible;
	for (int32 Index = 0; Index < Variants.Num(); ++Index)
	{
		bool bRecent = false;
		if (History && Headers.VariantRepeatAfter > 0)
		{
			for (int32 I = FMath::Max(0, History->Num() - Headers.VariantRepeatAfter); I < History->Num(); ++I) bRecent = bRecent || (*History)[I] == Index;
		}
		if (!bRecent) Eligible.Add(Index);
	}
	if (Eligible.IsEmpty()) for (int32 Index = 0; Index < Variants.Num(); ++Index) Eligible.Add(Index);
	double Total = 0.0;
	for (int32 Index : Eligible) Total += Variants[Index].Weight;
	double Pick = static_cast<double>(Stream.FRand()) * Total;
	for (int32 Index : Eligible)
	{
		Pick -= Variants[Index].Weight;
		if (Pick < 0.0) return Index;
	}
	return Eligible.Last();
}

void UDirLabDirector::CommitVariant(const FDirLabRuleId& Rule, const FDirLabRuleHeaders& Headers, int32 Variant)
{
	const FString Identity = Rule.ToString();
	if (Headers.VariantSelect == EDirLabVariantSelect::Sequential) ++VariantCursors.FindOrAdd(Identity);
	TArray<int32>& History = VariantHistory.FindOrAdd(Identity);
	History.Add(Variant);
	while (History.Num() > 64) History.RemoveAt(0);
}

UDirLabConversation* UDirLabDirector::StartRule(const FRule& Rule, const FDirLabTriggerRequest& Request)
{
	const FRegisteredScript& Registered = Scripts[Rule.ScriptIndex];
	UDirLabConversation* Conversation = NewObject<UDirLabConversation>(Owner);
	if (Registered.Asset) Conversation->Initialize(Owner, Registered.Asset, Rule.Id.Node);
	else Conversation->InitializeForTest(Owner, Registered.Script, Rule.Id.Node);
	if (Conversation->IsFinished())
	{
		Trace(EDirLabTraceKind::Warn, Rule.Id, TEXT("node_missing"));
		return nullptr;
	}
	const FDirLabRuleHeaders& H = HeadersOf(Rule);
	Conversation->SetRuleContext(Rule.Id, Request, Rule.PrimarySpeaker, H.Channel.IsNone() ? ImplicitChannel.Name : H.Channel);
	Conversation->OnEnded.AddUObject(this, &UDirLabDirector::NotifyConversationEnded);
	Owner->AdoptConversation(Conversation);
	ChannelState(Conversation->GetChannel()).Active.Add(Conversation);
	ReserveBudgets(Rule, Conversation);
	Trace(EDirLabTraceKind::Start, Rule.Id, NAME_None);
	// Plays, once, cooldowns, topics and pool cursors count only scenes that presented something: the
	// conversation commits on its first line or choice (CommitConversation), possibly inside Start. A start that failed
	// (no host, staging refused) or a scene that goes stale while delayed never burns a one-shot story scene.
	PendingCommits.Add(Conversation, Request);
	Conversation->Start();
	if (Conversation->IsFinished() && Conversation->GetEndReason() == EDirLabEndReason::Error && !Conversation->IsCommitted())
	{
		Trace(EDirLabTraceKind::Warn, Rule.Id, TEXT("start_failed"));
	}
	return Conversation;
}

void UDirLabDirector::CommitConversation(UDirLabConversation* Conversation)
{
	FDirLabTriggerRequest Request;
	if (!Conversation || !PendingCommits.RemoveAndCopyValue(Conversation, Request)) return;
	const FRule* Rule = FindRule(Conversation->GetRuleId());
	if (!Rule) return;
	FLiveCommit Live;
	Live.Identity = Rule->IdString;
	Commit(*Rule, Request, &Live);
	if (!Conversation->IsFinished()) LiveCommitted.Add(Conversation, MoveTemp(Live));
}

bool UDirLabDirector::HasPendingCommit(const FRule& Rule) const
{
	for (const TPair<TWeakObjectPtr<UDirLabConversation>, FDirLabTriggerRequest>& Pair : PendingCommits)
	{
		const UDirLabConversation* Conversation = Pair.Key.Get();
		if (Conversation && !Conversation->IsFinished() && Conversation->GetRuleId() == Rule.Id) return true;
	}
	return false;
}

void UDirLabDirector::EndAll(EDirLabEndReason Reason)
{
	for (TPair<FName, TSharedPtr<FDirLabChannelState>>& Pair : Channels)
	{
		FDirLabChannelState& State = *Pair.Value;
		State.Queue.Reset();
		TArray<TObjectPtr<UDirLabConversation>> Live = State.Active;
		Live.Append(State.InterruptedStack);
		State.Active.Reset();
		State.InterruptedStack.Reset();
		for (UDirLabConversation* Conversation : Live) if (Conversation) Conversation->Finish(Reason);
	}
	PendingEnds.Reset();
}

void UDirLabDirector::CaptureState(FDirLabSaveState& Out) const
{
	const double T = Now();
	auto Remainder = [T](double Until) { return FMath::Max(0.0, Until - T); };
	Out.Version = FDirLabSaveState::CurrentVersion;
	// A scene still playing is saved as not played yet (its play and its once flag are left out), so a load replays
	// it instead of keeping a consumed scene whose remaining sets and events never ran. Cooldowns are kept as they are.
	TMap<FString, FDirLabRuleCounter> SavedCounters = Counters;
	TMap<FName, int32> SavedPoolCursors = PoolCursors;
	for (const TPair<TWeakObjectPtr<UDirLabConversation>, FLiveCommit>& Live : LiveCommitted)
	{
		const UDirLabConversation* Conversation = Live.Key.Get();
		if (!Conversation || Conversation->IsFinished()) continue;
		if (FDirLabRuleCounter* Counter = SavedCounters.Find(Live.Value.Identity))
		{
			Counter->Plays = FMath::Max(0, Counter->Plays - 1);
			Counter->bOnceConsumed = false;
			if (Counter->Plays == 0) SavedCounters.Remove(Live.Value.Identity);
		}
		if (int32* Cursor = Live.Value.Pool.IsNone() ? nullptr : SavedPoolCursors.Find(Live.Value.Pool); Cursor && *Cursor == Live.Value.PoolCursorAfter)
		{
			*Cursor = FMath::Max(0, *Cursor - 1);
		}
	}
	Out.RuleCounters.Reset();
	for (const TPair<FString, FDirLabRuleCounter>& Pair : SavedCounters)
	{
		// Only plays that decide something are saved (once, max_plays); a bark played 500 times needs no entry.
		const FRule* Rule = FindRuleByIdentity(Pair.Key);
		if (Rule && !HeadersOf(*Rule).bOnce && HeadersOf(*Rule).MaxPlays <= 0) continue;
		Out.RuleCounters.Add(Pair.Value);
	}
	Out.RuleCounters.Sort([](const FDirLabRuleCounter& A, const FDirLabRuleCounter& B) { return A.Identity < B.Identity; });
	Out.PoolCursors.Reset();
	for (const TPair<FName, int32>& Pair : SavedPoolCursors) { FDirLabPoolCursor& C = Out.PoolCursors.AddDefaulted_GetRef(); C.Pool = Pair.Key; C.Cursor = Pair.Value; }
	Out.PoolCursors.Sort([](const FDirLabPoolCursor& A, const FDirLabPoolCursor& B) { return A.Pool.Compare(B.Pool) < 0; });
	Out.PoolHistory.Reset();
	for (const TPair<FName, TArray<FString>>& Pair : PoolHistory) { FDirLabPoolHistory& H = Out.PoolHistory.AddDefaulted_GetRef(); H.Pool = Pair.Key; H.Recent = Pair.Value; }
	Out.PoolHistory.Sort([](const FDirLabPoolHistory& A, const FDirLabPoolHistory& B) { return A.Pool.Compare(B.Pool) < 0; });
	auto Fill = [&](auto& Source, TArray<FDirLabCooldownRemainder>& Dest, auto KeyToString)
	{
		Dest.Reset();
		for (const auto& Pair : Source)
		{
			const double R = Remainder(Pair.Value);
			if (R <= 0.0) continue;
			FDirLabCooldownRemainder& E = Dest.AddDefaulted_GetRef();
			E.Key = KeyToString(Pair.Key);
			E.Remaining = R;
		}
		Dest.Sort([](const FDirLabCooldownRemainder& A, const FDirLabCooldownRemainder& B) { return A.Key < B.Key; });
	};
	Fill(RuleCooldownUntil, Out.RuleCooldowns, [](const FString& K) { return K; });
	Fill(SpeakerCooldownUntil, Out.SpeakerCooldowns, [](FName K) { return K.ToString(); });
	Fill(TopicCooldownUntil, Out.TopicCooldowns, [](FName K) { return K.ToString(); });
	Out.GlobalCooldown = Remainder(GlobalGapUntil);
	Out.StorySilenceCooldown = Remainder(StorySilenceUntil);
	Out.SeenStagedScenes = SeenScenes;
	Out.SeenStagedScenes.Sort([](const FName& A, const FName& B) { return A.Compare(B) < 0; });
	Out.bHasRandomStreamState = true;
	Out.RandomStreamState = Stream.GetCurrentSeed();
	CaptureV2State(Out);
	CaptureBudgetAndVariantState(Out);
	EnforceSaveLimits(Out);
}

void UDirLabDirector::EnforceSaveLimits(FDirLabSaveState& Out) const
{
	// A capture never produces a state ApplySaveState would reject for its size. Past the limit the entries that
	// matter least go (with a warning): played-once flags stay first, then the longest cooldowns.
	const int32 Max = FDirLabSaveState::MaxEntries;
	auto Trim = [Max](auto& Array, const TCHAR* What, auto&& Better)
	{
		if (Array.Num() <= Max) return;
		UE_LOG(LogDirLab, Warning, TEXT("DirectorLab save: %d %s entries, only %d are kept"), Array.Num(), What, Max);
		Array.StableSort(Better);
		Array.SetNum(Max);
	};
	Trim(Out.RuleCounters, TEXT("rule counter"), [](const FDirLabRuleCounter& A, const FDirLabRuleCounter& B) { return A.bOnceConsumed && !B.bOnceConsumed; });
	auto Longest = [](const FDirLabCooldownRemainder& A, const FDirLabCooldownRemainder& B) { return A.Remaining > B.Remaining; };
	Trim(Out.RuleCooldowns, TEXT("rule cooldown"), Longest);
	Trim(Out.SpeakerCooldowns, TEXT("speaker cooldown"), Longest);
	Trim(Out.TopicCooldowns, TEXT("topic cooldown"), Longest);
	Trim(Out.PoolCursors, TEXT("pool cursor"), [](const FDirLabPoolCursor&, const FDirLabPoolCursor&) { return false; });
	Trim(Out.PoolHistory, TEXT("pool history"), [](const FDirLabPoolHistory&, const FDirLabPoolHistory&) { return false; });
	Trim(Out.SeenStagedScenes, TEXT("seen scene"), [](const FName&, const FName&) { return false; });
	Trim(Out.CooldownSteps, TEXT("cooldown step"), [](const FDirLabCooldownStepSave& A, const FDirLabCooldownStepSave& B) { return A.ResetRemaining > B.ResetRemaining; });
	Trim(Out.Variants, TEXT("variant"), [](const FDirLabVariantSave&, const FDirLabVariantSave&) { return false; });
	Trim(Out.Budgets, TEXT("budget"), [](const FDirLabBudgetSave&, const FDirLabBudgetSave&) { return false; });
	// Keep every array sorted by key again (saves stay byte-stable).
	Out.RuleCounters.Sort([](const FDirLabRuleCounter& A, const FDirLabRuleCounter& B) { return A.Identity < B.Identity; });
	auto ByKey = [](const FDirLabCooldownRemainder& A, const FDirLabCooldownRemainder& B) { return A.Key < B.Key; };
	Out.RuleCooldowns.Sort(ByKey);
	Out.SpeakerCooldowns.Sort(ByKey);
	Out.TopicCooldowns.Sort(ByKey);
	Out.CooldownSteps.Sort([](const FDirLabCooldownStepSave& A, const FDirLabCooldownStepSave& B) { return A.RuleId < B.RuleId; });
}

void UDirLabDirector::CaptureV2State(FDirLabSaveState& Out) const
{
	const double T = Now();
	auto Remainder = [T](double Until) { return FMath::Max(0.0, Until - T); };
	Out.CooldownSteps.Reset();
	for (const TPair<FString, FCooldownStep>& Pair : CooldownStepStates)
	{
		const FRule* Rule = FindRuleByIdentity(Pair.Key);
		const double Reset = Rule ? HeadersOf(*Rule).CooldownReset : 0.0;
		if (Pair.Value.Starts <= 0 || (Reset > 0.0 && T >= Pair.Value.ResetAt)) continue;
		FDirLabCooldownStepSave& E = Out.CooldownSteps.AddDefaulted_GetRef();
		E.RuleId = Pair.Key;
		E.Starts = Pair.Value.Starts;
		E.ResetRemaining = Remainder(Pair.Value.ResetAt);
	}
	Out.CooldownSteps.Sort([](const FDirLabCooldownStepSave& A, const FDirLabCooldownStepSave& B) { return A.RuleId < B.RuleId; });
}

void UDirLabDirector::CaptureBudgetAndVariantState(FDirLabSaveState& Out) const
{
	Out.Budgets.Reset();
	for (int32 Index = 0; Index < Budgets->Num(); ++Index)
	{
		TArray<FDirLabBudgetLedger::FEntry> Entries;
		Budgets->Capture(Index, Entries);
		if (Entries.IsEmpty()) continue;
		FDirLabBudgetSave& E = Out.Budgets.AddDefaulted_GetRef();
		E.Name = Budgets->Def(Index).Name;
		for (const FDirLabBudgetLedger::FEntry& Entry : Entries)
		{
			FDirLabBudgetEntrySave& Saved = E.Entries.AddDefaulted_GetRef();
			Saved.Duration = Entry.Duration;
			Saved.Remaining = Entry.Remaining;
		}
	}
	Out.Budgets.Sort([](const FDirLabBudgetSave& A, const FDirLabBudgetSave& B) { return A.Name.Compare(B.Name) < 0; });
	Out.Variants.Reset();
	TSet<FString> VariantKeys;
	for (const TPair<FString, int32>& Pair : VariantCursors) VariantKeys.Add(Pair.Key);
	for (const TPair<FString, TArray<int32>>& Pair : VariantHistory) VariantKeys.Add(Pair.Key);
	for (const FString& Key : VariantKeys)
	{
		FDirLabVariantSave& E = Out.Variants.AddDefaulted_GetRef();
		E.RuleId = Key;
		E.Cursor = VariantCursors.FindRef(Key);
		if (const TArray<int32>* History = VariantHistory.Find(Key)) E.History = *History;
	}
	Out.Variants.Sort([](const FDirLabVariantSave& A, const FDirLabVariantSave& B) { return A.RuleId < B.RuleId; });
}

bool UDirLabDirector::ValidateState(const FDirLabSaveState& State, FString& OutError) const
{
	for (const FDirLabRuleCounter& C : State.RuleCounters)
		if (!IsKnownRule(C.Identity)) { OutError = TEXT("unknown rule identity in counters: ") + C.Identity; return false; }
	for (const FDirLabCooldownRemainder& C : State.RuleCooldowns)
		if (!IsKnownRule(C.Key)) { OutError = TEXT("unknown rule identity in cooldowns: ") + C.Key; return false; }
	for (const FDirLabPoolHistory& H : State.PoolHistory)
	{
		if (!Config.FindPool(H.Pool)) { OutError = TEXT("unknown pool in history: ") + H.Pool.ToString(); return false; }
		for (const FString& Identity : H.Recent) if (!IsKnownRule(Identity)) { OutError = TEXT("unknown rule identity in pool history: ") + Identity; return false; }
	}
	for (const FDirLabPoolCursor& C : State.PoolCursors)
		if (!Config.FindPool(C.Pool)) { OutError = TEXT("unknown pool cursor: ") + C.Pool.ToString(); return false; }
	for (const FDirLabCooldownStepSave& E : State.CooldownSteps)
		if (!IsKnownRule(E.RuleId)) { OutError = TEXT("unknown rule identity in cooldown steps: ") + E.RuleId; return false; }
	for (const FDirLabBudgetSave& E : State.Budgets)
		if (Budgets->IndexOf(E.Name) == INDEX_NONE) { OutError = TEXT("unknown budget: ") + E.Name.ToString(); return false; }
	for (const FDirLabVariantSave& E : State.Variants)
		if (!IsKnownRule(E.RuleId)) { OutError = TEXT("unknown rule identity in variant state: ") + E.RuleId; return false; }
	return true;
}

void UDirLabDirector::SanitizeState(FDirLabSaveState& State, TArray<FString>& OutDropped) const
{
	// Content that the current scripts/config no longer have (a deleted node, a renamed asset, a removed pool)
	// is dropped entry by entry; everything else still loads.
	auto DropRules = [&](auto& Array, auto KeyOf, const TCHAR* What)
	{
		Array.RemoveAll([&](const auto& Entry)
		{
			const FString Key = KeyOf(Entry);
			if (IsKnownRule(Key)) return false;
			OutDropped.Add(FString::Printf(TEXT("%s: unknown rule %s"), What, *Key));
			return true;
		});
	};
	DropRules(State.RuleCounters, [](const FDirLabRuleCounter& C) { return C.Identity; }, TEXT("counter"));
	DropRules(State.RuleCooldowns, [](const FDirLabCooldownRemainder& C) { return C.Key; }, TEXT("cooldown"));
	DropRules(State.CooldownSteps, [](const FDirLabCooldownStepSave& E) { return E.RuleId; }, TEXT("cooldown step"));
	DropRules(State.Variants, [](const FDirLabVariantSave& E) { return E.RuleId; }, TEXT("variants"));
	State.PoolHistory.RemoveAll([&](FDirLabPoolHistory& H)
	{
		if (!Config.FindPool(H.Pool)) { OutDropped.Add(TEXT("pool history: unknown pool ") + H.Pool.ToString()); return true; }
		H.Recent.RemoveAll([&](const FString& Identity)
		{
			if (IsKnownRule(Identity)) return false;
			OutDropped.Add(TEXT("pool history: unknown rule ") + Identity);
			return true;
		});
		return false;
	});
	State.PoolCursors.RemoveAll([&](const FDirLabPoolCursor& C)
	{
		if (Config.FindPool(C.Pool)) return false;
		OutDropped.Add(TEXT("pool cursor: unknown pool ") + C.Pool.ToString());
		return true;
	});
	State.Budgets.RemoveAll([&](const FDirLabBudgetSave& E)
	{
		if (Budgets->IndexOf(E.Name) != INDEX_NONE) return false;
		OutDropped.Add(TEXT("budget: unknown ") + E.Name.ToString());
		return true;
	});
}

void UDirLabDirector::ApplyState(const FDirLabSaveState& State)
{
	const double T = Now();
	Counters.Reset();
	for (const FDirLabRuleCounter& C : State.RuleCounters) Counters.Add(C.Identity, C);
	PoolCursors.Reset();
	for (const FDirLabPoolCursor& C : State.PoolCursors) PoolCursors.Add(C.Pool, C.Cursor);
	PoolHistory.Reset();
	for (const FDirLabPoolHistory& H : State.PoolHistory) PoolHistory.Add(H.Pool, H.Recent);
	RuleCooldownUntil.Reset();
	for (const FDirLabCooldownRemainder& C : State.RuleCooldowns) RuleCooldownUntil.Add(C.Key, T + C.Remaining);
	SpeakerCooldownUntil.Reset();
	for (const FDirLabCooldownRemainder& C : State.SpeakerCooldowns) SpeakerCooldownUntil.Add(FName(*C.Key), T + C.Remaining);
	TopicCooldownUntil.Reset();
	for (const FDirLabCooldownRemainder& C : State.TopicCooldowns) TopicCooldownUntil.Add(FName(*C.Key), T + C.Remaining);
	GlobalGapUntil = T + State.GlobalCooldown;
	StorySilenceUntil = T + State.StorySilenceCooldown;
	SeenScenes = State.SeenStagedScenes;
	Stream.Initialize(State.bHasRandomStreamState ? State.RandomStreamState : Config.Settings.Seed);
	CooldownStepStates.Reset();
	for (const FDirLabCooldownStepSave& E : State.CooldownSteps)
	{
		FCooldownStep& Step = CooldownStepStates.Add(E.RuleId);
		Step.Starts = E.Starts;
		Step.ResetAt = T + E.ResetRemaining;
	}
	for (int32 Index = 0; Index < Budgets->Num(); ++Index)
	{
		TArray<FDirLabBudgetLedger::FEntry> Entries;
		if (const FDirLabBudgetSave* Saved = State.Budgets.FindByPredicate([&](const FDirLabBudgetSave& B) { return B.Name == Budgets->Def(Index).Name; }))
		{
			for (const FDirLabBudgetEntrySave& E : Saved->Entries) Entries.Add({E.Duration, E.Remaining});
		}
		Budgets->Restore(Index, Entries);
	}
	VariantCursors.Reset();
	VariantHistory.Reset();
	for (const FDirLabVariantSave& E : State.Variants)
	{
		if (E.Cursor != 0) VariantCursors.Add(E.RuleId, E.Cursor);
		if (!E.History.IsEmpty()) VariantHistory.Add(E.RuleId, E.History);
	}
}

void UDirLabDirector::TickPacing(double DeltaTime, double TargetIntensity)
{
	if (!Config.Pacing.bDeclared) return;
	Phases->Tick(DeltaTime, TargetIntensity);
	Budgets->Age(DeltaTime);
	FString Ignored;
	if (Owner) Owner->GetFactStore()->Set(TEXT("intensity"), NAME_None, FDirLabFactValue::MakeNumber(Phases->GetIntensity()), Owner->GetNow(), -1.0f, false, Ignored);
}

EDirLabPhase UDirLabDirector::GetPhase() const { return Phases->GetPhase(); }
double UDirLabDirector::GetIntensity() const { return Phases->GetIntensity(); }

double UDirLabDirector::GetBudgetUsed(FName Budget) const
{
	const int32 Index = Budgets->IndexOf(Budget);
	return Index == INDEX_NONE ? 0.0 : Budgets->Used(Index);
}

double UDirLabDirector::GetBudgetReserved(FName Budget) const
{
	const int32 Index = Budgets->IndexOf(Budget);
	return Index == INDEX_NONE ? 0.0 : Budgets->Reserved(Index);
}

void UDirLabDirector::GetApplicableBudgets(const FRule& Rule, TArray<int32>& Out) const
{
	Out.Reset();
	const FName Category = HeadersOf(Rule).Category;
	if (Category.IsNone()) return;
	for (int32 Index = 0; Index < Budgets->Num(); ++Index)
	{
		const FDirLabBudgetDef& Def = Budgets->Def(Index);
		if (Def.Category == Category && Def.Phase == Phases->GetPhase()) Out.Add(Index);
	}
}

double UDirLabDirector::ExpectedDuration(const FRule& Rule) const
{
	const FDirLabLineTiming Timing = Owner ? Owner->GetLineTiming() : FDirLabLineTiming();
	return DirLabExpectedDuration(Scripts[Rule.ScriptIndex].Script, Rule.NodeIndex, Timing.MinLineSeconds, Timing.SecondsPerCharacter, Timing.LinePadding);
}

bool UDirLabDirector::BudgetAllows(const FRule& Rule) const
{
	TArray<int32> Applicable;
	GetApplicableBudgets(Rule, Applicable);
	if (Applicable.IsEmpty()) return true;
	const double Expected = ExpectedDuration(Rule);
	for (int32 Index : Applicable) if (!Budgets->Fits(Index, Expected)) return false;
	return true;
}

void UDirLabDirector::ReserveBudgets(const FRule& Rule, UDirLabConversation* Conversation)
{
	TArray<int32> Applicable;
	GetApplicableBudgets(Rule, Applicable);
	if (Applicable.IsEmpty()) return;
	FReservation& Reservation = Reservations.Add(Conversation);
	Reservation.Handle = Budgets->Reserve(Applicable, ExpectedDuration(Rule));
	Reservation.StartedAt = Now();
}

void UDirLabDirector::SettleBudgets(UDirLabConversation* Conversation)
{
	FReservation Reservation;
	if (!Reservations.RemoveAndCopyValue(Conversation, Reservation)) return;
	// Completion replaces the reservation with the elapsed time; a cancel keeps only what was actually spent.
	Budgets->Settle(Reservation.Handle, FMath::Max(0.0, Conversation->GetEndTime() - Reservation.StartedAt));
}

bool UDirLabDirector::QueryAvailable(const FDirLabTriggerRequest& Request, FName* OutReason) const
{
	FName First;
	for (const int32 RuleIndex : RulesOf(Request.Concept))
	{
		const FRule& Rule = Rules[RuleIndex];
		FName Reason = CheckFilters(Rule, Request);
		// "available" means it would start now: its budget and its channel (a free slot, or a lower-priority scene
		// it interrupts) are asked too, never the chance roll.
		if (Reason.IsNone() && !BudgetAllows(Rule)) Reason = TEXT("budget");
		if (Reason.IsNone() && !CouldStartNow(Rule, Request)) Reason = TEXT("busy");
		if (Reason.IsNone()) return true;
		if (First.IsNone()) First = Reason;
	}
	if (OutReason) *OutReason = First.IsNone() ? FName(TEXT("no_rule")) : First;
	return false;
}

void UDirLabDirector::HandleTrigger(const FDirLabTriggerRequest& Request)
{
	TArray<const FRule*> Survivors;
	TMap<const FRule*, int32> Scores;
	DecisionScores.Reset();
	bScoreTrace = false;
	ON_SCOPE_EXIT { bScoreTrace = false; DecisionScores.Reset(); };
	// Only the rules of this concept (an index built at registration), in registration order as before.
	const TConstArrayView<int32> Candidates = RulesOf(Request.Concept);
	for (const int32 RuleIndex : Candidates)
	{
		if (!HeadersOf(Rules[RuleIndex]).Criteria.IsEmpty()) { bScoreTrace = true; break; }
	}
	if (bScoreTrace && IsTraceEnabled())
	{
		for (const int32 RuleIndex : Candidates) DecisionScores.Add(Rules[RuleIndex].IdString, FIntPoint(0, HeadersOf(Rules[RuleIndex]).Criteria.Num()));
	}
	TArray<const FRule*> Waiting;
	for (const int32 RuleIndex : Candidates)
	{
		const FRule& Rule = Rules[RuleIndex];
		const FName Reason = CheckFilters(Rule, Request);
		const bool bWaits = !Reason.IsNone() && WaitsOutPacing(Rule, Request, Reason);
		if (!Reason.IsNone() && !bWaits) { Trace(EDirLabTraceKind::Reject, Rule.Id, Reason); continue; }
		const int32 Score = ScoreCriteria(Rule, Request);
		if (bScoreTrace && IsTraceEnabled()) DecisionScores.FindOrAdd(Rule.IdString).X = Score;
		if (!RollChance(Rule, Request)) { Trace(EDirLabTraceKind::Reject, Rule.Id, TEXT("chance")); continue; }
		(bWaits ? Waiting : Survivors).Add(&Rule);
		Scores.Add(&Rule, Score);
	}
	// A rule that can play now wins over one that has to wait out the pacing.
	const bool bQueueWinner = Survivors.IsEmpty();
	if (bQueueWinner && Waiting.IsEmpty()) return;
	TArray<const FRule*> Chain;
	const FRule* Winner = Select(bQueueWinner ? Waiting : Survivors, Scores, Chain);
	if (!Winner) return;
	const uint32 Generation = ScriptsGeneration;
	// The chain follows only a winner that started or waits in the queue, never a rejected one.
	const bool bWinnerPlays = bQueueWinner ? Enqueue(*Winner, Request, false) : Arbitrate(*Winner, Request, false);
	// An end listener inside Arbitrate may have cleared the scripts: the chain's rule pointers are gone with them.
	if (Generation != ScriptsGeneration || !bWinnerPlays) return;
	for (const FRule* Member : Chain) Enqueue(*Member, Request, true);
}

void UDirLabDirector::SettleEnds()
{
	// A new tick: channel holds are evaluated again (once per channel for the whole tick).
	++TickSerial;
	bInTick = true;
	ExpireQueues();
	ProcessEnds();
	ResumeInterrupted();
}

void UDirLabDirector::Advance()
{
	ExpireQueues();
	EvaluateHolds();
	ProcessEnds();
	ResumeInterrupted();
	ServiceQueues();
	bInTick = false;
}
