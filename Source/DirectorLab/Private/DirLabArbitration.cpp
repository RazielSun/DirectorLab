// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabChannelState.h"
#include "DirLabConversation.h"
#include "DirLabDirector.h"
#include "DirLabSubsystem.h"
#include "GameFramework/Actor.h"

namespace FDirLabArbitrationPrivate
{
	constexpr int32 GMaxQueuePerChannel = 64;

	FName ReasonName(EDirLabEndReason Reason)
	{
		return FName(*StaticEnum<EDirLabEndReason>()->GetNameStringByValue(static_cast<int64>(Reason)));
	}

	int32 CountSpeaker(const FDirLabChannelState& State, FName SpeakerId, const UDirLabConversation* Except)
	{
		int32 Count = 0;
		for (const UDirLabConversation* Conversation : State.Active) if (Conversation != Except && Conversation->GetPrimarySpeakerId() == SpeakerId) ++Count;
		return Count;
	}

	/** Lowest priority, then oldest start, then rule identity. */
	UDirLabConversation* PickVictim(const FDirLabChannelState& State)
	{
		UDirLabConversation* Victim = nullptr;
		for (UDirLabConversation* Conversation : State.Active)
		{
			if (!Conversation || Conversation->IsFinished()) continue;
			if (!Victim) { Victim = Conversation; continue; }
			const int32 P = Conversation->GetRules().Priority;
			const int32 VP = Victim->GetRules().Priority;
			if (P != VP) { if (P < VP) Victim = Conversation; continue; }
			if (Conversation->GetStartTime() != Victim->GetStartTime()) { if (Conversation->GetStartTime() < Victim->GetStartTime()) Victim = Conversation; continue; }
			if (Conversation->GetRuleId() < Victim->GetRuleId()) Victim = Conversation;
		}
		return Victim;
	}
}

using namespace FDirLabArbitrationPrivate;

bool UDirLabDirector::EvaluateHold(const FDirLabChannelDef& Def) const
{
	if (!Def.Hold.IsValid() || !Owner) return false;
	// During a tick a channel's hold is evaluated once (it was up to three times per channel per tick and once per
	// queued request); a fact changed within the tick is seen on the next one.
	if (bInTick)
	{
		if (const TPair<uint64, bool>* Cached = HoldCache.Find(Def.Name); Cached && Cached->Key == TickSerial) return Cached->Value;
	}
	FNodeLangExprValue Value;
	int32 ErrorOffset = INDEX_NONE;
	const bool bHeld = Owner->EvaluateExpression(Def.Hold, TConstArrayView<FName>(), nullptr, FDirLabRuleId(), Value, ErrorOffset)
		== ENodeLangEvalStatus::Ok && Value.Type == ENodeLangExprType::Bool && Value.B;
	if (bInTick) HoldCache.Add(Def.Name, TPair<uint64, bool>(TickSerial, bHeld));
	return bHeld;
}

bool UDirLabDirector::CouldStartNow(const FRule& Rule, const FDirLabTriggerRequest& Request) const
{
	const FDirLabRuleHeaders& H = HeadersOf(Rule);
	const FName Name = H.Channel.IsNone() ? ImplicitChannel.Name : H.Channel;
	const FDirLabChannelDef& Def = ChannelDef(H.Channel);
	const TSharedPtr<FDirLabChannelState>* Found = Channels.Find(Name);
	if (!Found) return !EvaluateHold(Def);
	const FDirLabChannelState& State = **Found;
	const FName Speaker = ResolveSpeakerId(Rule, Request);
	if (CanStart(State, Def, Speaker)) return true;
	if (State.Active.Num() < Def.Slots || Now() < State.GapUntil || EvaluateHold(Def)) return false;
	const UDirLabConversation* Victim = PickVictim(State);
	return Victim && H.Priority > Victim->GetRules().Priority && (Speaker.IsNone() || CountSpeaker(State, Speaker, Victim) < Def.PerSpeaker);
}

bool UDirLabDirector::CanStart(const FDirLabChannelState& State, const FDirLabChannelDef& Def, FName SpeakerId) const
{
	if (State.Active.Num() >= Def.Slots) return false;
	if (!SpeakerId.IsNone() && CountSpeaker(State, SpeakerId, nullptr) >= Def.PerSpeaker) return false;
	if (Now() < State.GapUntil) return false;
	return !EvaluateHold(Def);
}

FString UDirLabDirector::DuplicateKey(const FRule& Rule, const FDirLabTriggerRequest& Request) const
{
	TArray<FString> Parts;
	for (const TPair<FName, TWeakObjectPtr<AActor>>& Pair : Request.Roles)
	{
		const AActor* Actor = Pair.Value.Get();
		Parts.Add(Pair.Key.ToString() + TEXT("@") + (Actor ? FString::FromInt(Actor->GetUniqueID()) : FString()));
	}
	for (const TPair<FName, FName>& Pair : Request.RoleSpeakerIds) Parts.Add(Pair.Key.ToString() + TEXT("#") + Pair.Value.ToString());
	Parts.Sort();
	return Rule.IdString + TEXT("|") + FString::Join(Parts, TEXT(","));
}

bool UDirLabDirector::IsQueued(const FRule& Rule, const FDirLabTriggerRequest& Request) const
{
	const FName Name = HeadersOf(Rule).Channel.IsNone() ? ImplicitChannel.Name : HeadersOf(Rule).Channel;
	const TSharedPtr<FDirLabChannelState>* State = Channels.Find(Name);
	if (!State) return false;
	const FString Key = DuplicateKey(Rule, Request);
	return (*State)->Queue.ContainsByPredicate([&Key](const FDirLabQueued& Entry) { return Entry.DuplicateKey == Key; });
}

bool UDirLabDirector::Enqueue(const FRule& Rule, const FDirLabTriggerRequest& Request, bool bChained)
{
	const FDirLabRuleHeaders& H = HeadersOf(Rule);
	const FName Name = H.Channel.IsNone() ? ImplicitChannel.Name : H.Channel;
	const FDirLabChannelDef& Def = ChannelDef(H.Channel);
	FDirLabChannelState& State = ChannelState(Name);
	const FString Key = DuplicateKey(Rule, Request);
	const double ExpireAt = H.Expire > 0.0 ? Now() + H.Expire : TNumericLimits<double>::Max();
	for (FDirLabQueued& Existing : State.Queue)
	{
		if (Existing.DuplicateKey != Key) continue;
		Existing.ExpireAt = ExpireAt;
		Trace(EDirLabTraceKind::Refresh, Rule.Id, NAME_None);
		return true;
	}
	if (!Def.bQueue && !bChained) { Trace(EDirLabTraceKind::Reject, Rule.Id, TEXT("busy")); return false; }
	if (State.Queue.Num() >= GMaxQueuePerChannel) { Trace(EDirLabTraceKind::Warn, Rule.Id, TEXT("queue_full")); return false; }
	FDirLabQueued Entry;
	Entry.Rule = Rule.Id;
	Entry.Request = Request;
	Entry.DuplicateKey = Key;
	Entry.Priority = H.Priority;
	Entry.EnqueueSeq = NextEnqueueSeq++;
	Entry.ExpireAt = ExpireAt;
	Entry.bChained = bChained;
	int32 Index = 0;
	while (Index < State.Queue.Num() && State.Queue[Index].Priority >= Entry.Priority) ++Index;
	State.Queue.Insert(MoveTemp(Entry), Index);
	Trace(EDirLabTraceKind::Queue, Rule.Id, NAME_None);
	return true;
}

bool UDirLabDirector::HasStarted(const UDirLabConversation* Conversation)
{
	return Conversation && !(Conversation->IsFinished() && !Conversation->IsCommitted());
}

bool UDirLabDirector::Arbitrate(const FRule& Rule, const FDirLabTriggerRequest& Request, bool bChained)
{
	const FDirLabRuleHeaders& H = HeadersOf(Rule);
	const FName Name = H.Channel.IsNone() ? ImplicitChannel.Name : H.Channel;
	const FDirLabChannelDef& Def = ChannelDef(H.Channel);
	FDirLabChannelState& State = ChannelState(Name);
	const FName Speaker = ResolveSpeakerId(Rule, Request);
	// Reservations change after selection, so the budget is decided here and never earlier.
	if (!BudgetAllows(Rule)) { Trace(EDirLabTraceKind::Reject, Rule.Id, TEXT("budget")); return false; }
	if (CanStart(State, Def, Speaker)) return HasStarted(StartRule(Rule, Request));
	if (State.Active.Num() >= Def.Slots && Now() >= State.GapUntil && !EvaluateHold(Def))
	{
		UDirLabConversation* Victim = PickVictim(State);
		const bool bSpeakerOk = Speaker.IsNone() || CountSpeaker(State, Speaker, Victim) < Def.PerSpeaker;
		if (Victim && bSpeakerOk && H.Priority > Victim->GetRules().Priority) return Interrupt(*Victim, State, Rule, Request);
	}
	return Enqueue(Rule, Request, bChained);
}

bool UDirLabDirector::Interrupt(UDirLabConversation& Victim, FDirLabChannelState& State, const FRule& Rule, const FDirLabTriggerRequest& Request)
{
	// The victim is set aside first and dropped only once the interrupter has started; if the
	// interrupter fails, the victim resumes where it was.
	const EDirLabInterruptPolicy Policy = Victim.GetRules().Interrupt;
	const bool bRestart = Policy == EDirLabInterruptPolicy::Restart;
	State.Active.Remove(&Victim);
	const bool bDrop = Policy == EDirLabInterruptPolicy::Drop;
	Trace(EDirLabTraceKind::Interrupt, Victim.GetRuleId(), bDrop ? TEXT("drop") : bRestart ? TEXT("restart") : TEXT("resume"));
	Victim.Suspend(bRestart);
	const uint32 Generation = ScriptsGeneration;
	const bool bStarted = HasStarted(StartRule(Rule, Request));
	// A start that ended at once ran end listeners; one that clears the scripts takes Rule (and its script) with it.
	if (Generation != ScriptsGeneration) return bStarted;
	if (!bStarted)
	{
		Trace(EDirLabTraceKind::Resume, Victim.GetRuleId(), TEXT("interrupter_failed"));
		State.Active.Add(&Victim);
		Victim.Resume();
		return false;
	}
	if (bDrop) Victim.Finish(EDirLabEndReason::Dropped);
	else State.InterruptedStack.Add(&Victim);
	return true;
}

void UDirLabDirector::ExpireQueues()
{
	const double T = Now();
	for (const FName Name : ChannelOrder)
	{
		FDirLabChannelState& State = ChannelState(Name);
		for (int32 Index = 0; Index < State.Queue.Num();)
		{
			if (State.Queue[Index].ExpireAt > T) { ++Index; continue; }
			// No conversation exists yet: nothing is finished, broadcast or committed.
			Trace(EDirLabTraceKind::Expire, State.Queue[Index].Rule, TEXT("Dropped"));
			State.Queue.RemoveAt(Index);
		}
	}
}

void UDirLabDirector::EvaluateHolds()
{
	for (const FName Name : ChannelOrder)
	{
		FDirLabChannelState& State = ChannelState(Name);
		State.bHeld = EvaluateHold(ChannelDef(Name));
		const TArray<TObjectPtr<UDirLabConversation>> Active = State.Active;
		for (UDirLabConversation* Conversation : Active) if (Conversation) Conversation->SetHeld(State.bHeld);
	}
}

void UDirLabDirector::ProcessEnds()
{
	TArray<FEnded> Ends = MoveTemp(PendingEnds);
	PendingEnds.Reset();
	for (const FEnded& Ended : Ends)
	{
		UDirLabConversation* Conversation = Ended.Conversation;
		if (!Conversation) continue;
		FDirLabChannelState& State = ChannelState(Conversation->GetChannel());
		State.Active.Remove(Conversation);
		State.InterruptedStack.Remove(Conversation);
		const double EndTime = Conversation->GetEndTime();
		// A scene that ended before presenting anything (start_failed, stale or dropped while delayed) leaves no
		// silence behind it; a retry of the same trigger right away must not be rejected by a gap nobody heard.
		const bool bSaidNothing = !Conversation->IsCommitted();
		if (!bSaidNothing)
		{
			State.GapUntil = FMath::Max(State.GapUntil, EndTime + ChannelDef(Conversation->GetChannel()).Gap);
			GlobalGapUntil = FMath::Max(GlobalGapUntil, EndTime + Config.Settings.GlobalGap);
			if (Conversation->GetRules().Category == TEXT("story")) StorySilenceUntil = FMath::Max(StorySilenceUntil, EndTime + Config.Settings.StorySilence);
		}
		Trace(EDirLabTraceKind::End, Conversation->GetRuleId(), ReasonName(Ended.Reason));
		const FName FollowUp = Conversation->GetRules().FollowUp;
		// A skip is a fast-forward, so its follow_up runs like a completed scene's.
		if (DirLabCountsAsPlayed(Ended.Reason) && !FollowUp.IsNone() && Owner)
		{
			FDirLabTriggerRequest Next = Conversation->GetRequest();
			Next.Concept = FollowUp;
			Owner->EnqueueTrigger(Next);
		}
	}
}

void UDirLabDirector::ResumeInterrupted()
{
	for (const FName Name : ChannelOrder)
	{
		FDirLabChannelState& State = ChannelState(Name);
		const FDirLabChannelDef& Def = ChannelDef(Name);
		while (!State.InterruptedStack.IsEmpty())
		{
			UDirLabConversation* Conversation = State.InterruptedStack.Last();
			if (!Conversation || Conversation->IsFinished()) { State.InterruptedStack.Pop(); continue; }
			if (!CanStart(State, Def, Conversation->GetPrimarySpeakerId())) break;
			State.InterruptedStack.Pop();
			State.Active.Add(Conversation);
			Trace(EDirLabTraceKind::Resume, Conversation->GetRuleId(), NAME_None);
			Conversation->Resume();
		}
	}
}

void UDirLabDirector::ServiceQueues()
{
	for (const FName Name : ChannelOrder)
	{
		FDirLabChannelState& State = ChannelState(Name);
		const FDirLabChannelDef& Def = ChannelDef(Name);
		for (bool bProgress = true; bProgress;)
		{
			bProgress = false;
			if (State.Active.Num() >= Def.Slots || Now() < State.GapUntil || EvaluateHold(Def)) break;
			for (int32 Index = 0; Index < State.Queue.Num(); ++Index)
			{
				const FRule* Rule = FindRule(State.Queue[Index].Rule);
				if (!Rule) { State.Queue.RemoveAt(Index--); continue; }
				const FDirLabTriggerRequest& Request = State.Queue[Index].Request;
				const FName Speaker = ResolveSpeakerId(*Rule, Request);
				if (!Speaker.IsNone() && CountSpeaker(State, Speaker, nullptr) >= Def.PerSpeaker) continue;
				// Filters 1-9 again; the chance roll is never repeated.
				const FName Reason = CheckFilters(*Rule, Request);
				if (!Reason.IsNone())
				{
					if (IsWaitReason(Reason)) continue;
					Trace(EDirLabTraceKind::Reject, Rule->Id, Reason);
					State.Queue.RemoveAt(Index--);
					continue;
				}
				if (!BudgetAllows(*Rule)) continue;
				const FDirLabTriggerRequest Started = Request;
				State.Queue.RemoveAt(Index);
				StartRule(*Rule, Started);
				bProgress = true;
				break;
			}
		}
	}
}
