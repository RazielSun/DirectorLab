// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabSaveState.h"

#include "DirLabConversation.h"
#include "DirLabCore.h"
#include "DirLabDirector.h"
#include "DirLabPersistentState.h"
#include "DirLabSettings.h"
#include "DirLabSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace DirLabSave
{
	bool ValidateRemainders(const TArray<FDirLabCooldownRemainder>& Entries, const TCHAR* What, FString& OutError)
	{
		for (const FDirLabCooldownRemainder& Entry : Entries)
		{
			if (Entry.Key.IsEmpty()) { OutError = FString::Printf(TEXT("%s has an empty key"), What); return false; }
			if (!FMath::IsFinite(Entry.Remaining) || Entry.Remaining < 0.0) { OutError = FString::Printf(TEXT("%s '%s' has an invalid remainder"), What, *Entry.Key); return false; }
		}
		return true;
	}

	bool ValidateV2Shape(const FDirLabSaveState& State, FString& OutError)
	{
		const int32 Max = FDirLabSaveState::MaxEntries;
		if (State.Version < 3 && !State.CooldownSteps.IsEmpty()) { OutError = TEXT("cooldown steps need a version 3 save"); return false; }
		if (!State.Budgets.IsEmpty() || !State.Variants.IsEmpty())
		{
			if (State.Version < 2) { OutError = TEXT("a version 1 save cannot carry version 2 state"); return false; }
		}
		if (State.CooldownSteps.Num() > Max || State.Budgets.Num() > Max || State.Variants.Num() > Max)
		{
			OutError = TEXT("save state array exceeds the entry limit");
			return false;
		}
		for (const FDirLabCooldownStepSave& Entry : State.CooldownSteps)
		{
			if (Entry.RuleId.IsEmpty()) { OutError = TEXT("cooldown step entry has an empty rule id"); return false; }
			if (Entry.Starts < 0 || !FMath::IsFinite(Entry.ResetRemaining) || Entry.ResetRemaining < 0.0) { OutError = TEXT("cooldown step entry '") + Entry.RuleId + TEXT("' has an invalid value"); return false; }
		}
		for (const FDirLabBudgetSave& Budget : State.Budgets)
		{
			if (Budget.Name.IsNone()) { OutError = TEXT("budget entry has no name"); return false; }
			if (Budget.Entries.Num() > FDirLabSaveState::MaxBudgetEntries) { OutError = TEXT("budget '") + Budget.Name.ToString() + TEXT("' exceeds the entry limit"); return false; }
			for (const FDirLabBudgetEntrySave& Entry : Budget.Entries)
			{
				if (!FMath::IsFinite(Entry.Duration) || Entry.Duration < 0.0 || !FMath::IsFinite(Entry.Remaining) || Entry.Remaining < 0.0) { OutError = TEXT("budget '") + Budget.Name.ToString() + TEXT("' has an invalid entry"); return false; }
			}
		}
		for (const FDirLabVariantSave& Entry : State.Variants)
		{
			if (Entry.RuleId.IsEmpty() || Entry.Cursor < 0) { OutError = TEXT("variant entry is invalid"); return false; }
			if (Entry.History.Num() > FDirLabSaveState::MaxHistory) { OutError = TEXT("variant history exceeds the entry limit"); return false; }
			for (int32 Index : Entry.History) if (Index < 0) { OutError = TEXT("variant history has a negative index"); return false; }
		}
		return true;
	}

	bool ValidateShape(const FDirLabSaveState& State, FString& OutError)
	{
		if (State.Version < 1 || State.Version > FDirLabSaveState::CurrentVersion)
		{
			OutError = FString::Printf(TEXT("unsupported save state version %d (this build reads up to %d)"), State.Version, FDirLabSaveState::CurrentVersion);
			return false;
		}
		const int32 Max = FDirLabSaveState::MaxEntries;
		const bool bSizes = State.PersistentFacts.Num() <= Max && State.RuleCounters.Num() <= Max && State.PoolCursors.Num() <= Max
			&& State.PoolHistory.Num() <= Max && State.RuleCooldowns.Num() <= Max && State.SpeakerCooldowns.Num() <= Max
			&& State.TopicCooldowns.Num() <= Max && State.SeenStagedScenes.Num() <= Max;
		if (!bSizes) { OutError = TEXT("save state array exceeds the entry limit"); return false; }
		if (!ValidateV2Shape(State, OutError)) return false;
		for (const FDirLabFact& Fact : State.PersistentFacts)
		{
			if (!Fact.bPersist) { OutError = TEXT("persistent fact list contains a non-persistent fact"); return false; }
			if (!UDirLabFactStore::ValidateFact(Fact, OutError)) return false;
		}
		for (const FDirLabRuleCounter& Counter : State.RuleCounters)
		{
			if (Counter.Plays < 0) { OutError = TEXT("rule counter has negative plays"); return false; }
		}
		for (const FDirLabPoolCursor& Cursor : State.PoolCursors)
		{
			if (Cursor.Cursor < 0) { OutError = TEXT("pool cursor is negative"); return false; }
		}
		for (const FDirLabPoolHistory& History : State.PoolHistory)
		{
			if (History.Recent.Num() > Max) { OutError = TEXT("pool history exceeds the entry limit"); return false; }
		}
		if (!ValidateRemainders(State.RuleCooldowns, TEXT("rule cooldown"), OutError)) return false;
		if (!ValidateRemainders(State.SpeakerCooldowns, TEXT("speaker cooldown"), OutError)) return false;
		if (!ValidateRemainders(State.TopicCooldowns, TEXT("topic cooldown"), OutError)) return false;
		if (!FMath::IsFinite(State.GlobalCooldown) || State.GlobalCooldown < 0.0 || !FMath::IsFinite(State.StorySilenceCooldown) || State.StorySilenceCooldown < 0.0)
		{
			OutError = TEXT("global cooldown is invalid");
			return false;
		}
		return true;
	}
}

FDirLabSaveState UDirLabSubsystem::CaptureSaveState() const
{
	// Before the install, the state that is waiting is the state.
	if (bHasPendingSave && !IsSaveSchemaReady()) return PendingSave;
	FDirLabSaveState State;
	if (FactStore) FactStore->GetPersistentSorted(State.PersistentFacts);
	if (State.PersistentFacts.Num() > FDirLabSaveState::MaxEntries)
	{
		// ValidateShape rejects a save above the limit on load: a capture that kept them all could never be loaded back.
		UE_LOG(LogDirLab, Error, TEXT("DirectorLab save: %d persistent facts, only the first %d (by key) are kept"), State.PersistentFacts.Num(), FDirLabSaveState::MaxEntries);
		State.PersistentFacts.SetNum(FDirLabSaveState::MaxEntries);
	}
	if (Director) Director->CaptureState(State);
	return State;
}

bool UDirLabSubsystem::IsSaveSchemaReady() const
{
	// Something is declared: an installed director config, or facts configured directly (tests, tools).
	return (Director && Director->HasConfig()) || (FactStore && FactStore->NumDefinitions() > 0);
}

bool UDirLabSubsystem::ApplySaveStateBP(const FDirLabSaveState& State, bool bStrict, FString& OutError)
{
	return ApplySaveState(State, OutError, bStrict ? EDirLabSaveApply::Strict : EDirLabSaveApply::Lenient);
}

bool UDirLabSubsystem::IsSafeToSave(FString& OutRule) const
{
	OutRule.Reset();
	for (const UDirLabConversation* Conversation : Conversations)
	{
		if (!Conversation || !Conversation->HasPendingConsequences()) continue;
		OutRule = Conversation->GetRuleId().IsValid() ? Conversation->GetRuleId().ToString() : GetNameSafe(Conversation);
		return false;
	}
	return true;
}

UDirLabPersistentState* UDirLabSubsystem::GetPersistentState() const
{
	if (UDirLabPersistentState* Override = PersistentStateOverride.Get()) return Override;
	const UWorld* World = GetWorld();
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UDirLabPersistentState>() : nullptr;
}

bool UDirLabSubsystem::IsRetainedSaveStale() const
{
	const UDirLabPersistentState* Persistent = bPendingSaveIsRetained ? GetPersistentState() : nullptr;
	return Persistent && Persistent->GetExplicitSerial() != RetainedAtSerial;
}

void UDirLabSubsystem::ApplyBufferedSaveState()
{
	FDirLabSaveState State;
	EDirLabSaveApply Mode = EDirLabSaveApply::Lenient;
	bool bHave = false;
	if (bHasPendingSave && IsRetainedSaveStale())
	{
		UE_LOG(LogDirLab, Log, TEXT("DirectorLab: the snapshot kept at deactivation is older than a later load or new game; dropped"));
		bHasPendingSave = false;
		bPendingSaveIsRetained = false;
		PendingSave = FDirLabSaveState();
	}
	if (bHasPendingSave)
	{
		// Applied to this world before its install: it wins over the state of the previous level.
		State = MoveTemp(PendingSave);
		Mode = PendingSaveMode;
		bHasPendingSave = false;
		PendingSave = FDirLabSaveState();
		bHave = true;
		if (UDirLabPersistentState* Persistent = GetPersistentState()) { FDirLabSaveState Ignored; EDirLabSaveApply IgnoredMode; Persistent->Take(Ignored, IgnoredMode); }
	}
	else if (UDirLabPersistentState* Persistent = GetPersistentState(); Persistent && GetDefault<UDirLabSettings>()->bCarryStateAcrossLevels)
	{
		bHave = Persistent->Take(State, Mode);
	}
	if (!bHave) return;
	FString Error;
	TArray<FString> Dropped;
	if (!ApplySaveState(State, Error, Mode, &Dropped))
	{
		UE_LOG(LogDirLab, Warning, TEXT("DirectorLab: the buffered save state was rejected: %s"), *Error);
	}
	else
	{
		UE_LOG(LogDirLab, Log, TEXT("DirectorLab: buffered save state applied (%d persistent fact(s), %d dropped)"), State.PersistentFacts.Num(), Dropped.Num());
	}
}

void UDirLabSubsystem::EndLiveConversations(EDirLabEndReason Reason)
{
	// A conversation that runs on into the loaded state would write its remaining sets over the loaded facts and
	// its commit would be subtracted from the loaded counters at the next capture. It ends now (its listeners hear Reason)
	// and its commit is rolled back before the loaded state replaces the counters.
	if (Director) Director->EndAll(Reason);
	for (UDirLabConversation* Conversation : TArray<TObjectPtr<UDirLabConversation>>(Conversations))
	{
		if (Conversation && !Conversation->IsFinished()) Conversation->Finish(Reason);
	}
	Conversations.RemoveAll([](const UDirLabConversation* Conversation) { return !Conversation || Conversation->IsFinished(); });
	// Requests queued before the load would act on the loaded state.
	DropPendingTriggers();
	EndSkipHold();
}

bool UDirLabSubsystem::ApplySaveState(const FDirLabSaveState& InState, FString& OutError, EDirLabSaveApply Mode, TArray<FString>* OutDropped)
{
	// The shape (version, limits, finite values) is always strict: a corrupt save never loads.
	if (!DirLabSave::ValidateShape(InState, OutError)) return false;
	if (!IsSaveSchemaReady())
	{
		// Nothing is declared yet (assets not installed), so a lenient apply would drop every entry and Configure would
		// then reset the store. Keep the save; InstallAssets applies it.
		PendingSave = InState;
		PendingSaveMode = Mode;
		bHasPendingSave = true;
		bPendingSaveIsRetained = false;
		if (OutDropped) OutDropped->Reset();
		UE_LOG(LogDirLab, Log, TEXT("DirectorLab: save state kept until the assets are installed"));
		return true;
	}
	if (Mode == EDirLabSaveApply::Strict)
	{
		for (const FDirLabFact& Fact : InState.PersistentFacts)
		{
			if (!GetFactStore()->ValidateDeclaredFact(Fact, OutError)) return false;
		}
		if (!GetDirector()->ValidateState(InState, OutError)) return false;
		EndLiveConversations(EDirLabEndReason::Reloaded);
		GetFactStore()->ReplacePersistent(InState.PersistentFacts);
		GetDirector()->ApplyState(InState);
		return true;
	}
	// Lenient: content the game no longer declares (a removed fact, a deleted node, a renamed script) is dropped
	// entry by entry with a warning; story flags and everything else still load.
	FDirLabSaveState State = InState;
	TArray<FString> Dropped;
	State.PersistentFacts.RemoveAll([&](const FDirLabFact& Fact)
	{
		FString Why;
		if (GetFactStore()->ValidateDeclaredFact(Fact, Why)) return false;
		Dropped.Add(TEXT("fact ") + Fact.Key.ToString() + TEXT(": ") + Why);
		return true;
	});
	GetDirector()->SanitizeState(State, Dropped);
	FString Remaining;
	if (!GetDirector()->ValidateState(State, Remaining)) { OutError = Remaining; return false; }  // defensive: sanitize covers every check
	for (const FString& Entry : Dropped) UE_LOG(LogDirLab, Warning, TEXT("DirectorLab save: dropped %s"), *Entry);
	if (OutDropped) *OutDropped = Dropped;
	EndLiveConversations(EDirLabEndReason::Reloaded);
	GetFactStore()->ReplacePersistent(State.PersistentFacts);
	GetDirector()->ApplyState(State);
	return true;
}
