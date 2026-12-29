// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabChannelState.h"
#include "DirLabDirector.h"
#include "DirLabSettings.h"
#include "DirLabSubsystem.h"
#include "GameFramework/Actor.h"

bool UDirLabDirector::IsWaitReason(FName Reason)
{
	// Time-based blockers resolve by themselves, so a queued request waits through them.
	return Reason == TEXT("cooldown") || Reason == TEXT("speaker_cooldown") || Reason == TEXT("topic_cooldown")
		|| Reason == TEXT("global_gap") || Reason == TEXT("story_silence")
		|| Reason == TEXT("pending");
}

FName UDirLabDirector::CheckLimits(const FRule& Rule, const FDirLabTriggerRequest& Request) const
{
	const FDirLabRuleHeaders& H = HeadersOf(Rule);
	const double T = Now();
	// 1. once / max_plays
	if (const FDirLabRuleCounter* Counter = Counters.Find(Rule.IdString))
	{
		if (H.bOnce && Counter->bOnceConsumed) return TEXT("once");
		if (H.MaxPlays > 0 && Counter->Plays >= H.MaxPlays) return TEXT("max_plays");
	}
	// 1b. a limited rule whose conversation started but has not presented anything yet (loading, delayed) is not
	// started a second time; it commits (or not) on its own.
	if ((H.bOnce || H.MaxPlays > 0 || H.Cooldown > 0.0 || !H.CooldownSteps.IsEmpty() || (H.TopicCooldown > 0.0 && !H.Topic.IsNone())) && HasPendingCommit(Rule)) return TEXT("pending");
	// 2. rule cooldown
	if (const double* Until = RuleCooldownUntil.Find(Rule.IdString); Until && T < *Until) return TEXT("cooldown");
	// 3. speaker cooldown
	const FName Speaker = ResolveSpeakerId(Rule, Request);
	if (!Speaker.IsNone())
	{
		if (const double* Until = SpeakerCooldownUntil.Find(Speaker); Until && T < *Until) return TEXT("speaker_cooldown");
	}
	// 4. topic cooldown
	if (!H.Topic.IsNone())
	{
		if (const double* Until = TopicCooldownUntil.Find(H.Topic); Until && T < *Until) return TEXT("topic_cooldown");
	}
	// 5. global gap and story silence (story silence applies to category story)
	if (T < GlobalGapUntil) return TEXT("global_gap");
	if (H.Category == TEXT("story") && T < StorySilenceUntil) return TEXT("story_silence");
	return NAME_None;
}

FName UDirLabDirector::CheckPresence(const FRule& Rule, const FDirLabTriggerRequest& Request) const
{
	const FDirLabRuleHeaders& H = HeadersOf(Rule);
	// 5b. the pacing phase allows the rule's category
	if (H.PhaseMask != 0 && (H.PhaseMask & (1 << static_cast<int32>(GetPhase()))) == 0) return TEXT("phase");
	// 5c. the project turned the category off (DirLabSettings::CategoryEnablement).
	if (!H.Category.IsNone())
	{
		if (const bool* bEnabled = GetDefault<UDirLabSettings>()->CategoryEnablement.Find(H.Category); bEnabled && !*bEnabled) return TEXT("category_disabled");
	}
	// 6. required roles present
	for (const FName Role : H.Roles)
	{
		const TWeakObjectPtr<AActor>* Actor = Request.Roles.Find(Role);
		const bool bActor = Actor && Actor->IsValid();
		if (!bActor && !Request.RoleSpeakerIds.Contains(Role)) return TEXT("roles");
	}
	// 7. speaker available
	const FName Speaker = ResolveSpeakerId(Rule, Request);
	if (!Speaker.IsNone())
	{
		const TWeakObjectPtr<AActor>* Actor = Request.Roles.Find(Rule.PrimarySpeaker);
		// Bound to an actor that is gone = unavailable, never an actor-less (radio) speaker.
		if (Actor && !Actor->IsValid()) return TEXT("speaker_unavailable");
		if (!IsSpeakerAvailable(Speaker, Actor ? Actor->Get() : nullptr)) return TEXT("speaker_unavailable");
	}
	// 8. hearing; radio channels skip it
	const FDirLabChannelDef& Def = ChannelDef(H.Channel);
	if (Def.Kind != EDirLabChannelKind::Radio)
	{
		const double Hear = H.Hear > 0.0 ? H.Hear : Def.Hear;
		// Without an explicit origin the line comes from its speaker's actor; a speaker without an actor cannot be
		// out of earshot (never measured from the world origin).
		FVector Origin = Request.Origin;
		bool bLocated = Request.HasOrigin();
		if (!bLocated)
		{
			const TWeakObjectPtr<AActor>* SpeakerActor = Rule.PrimarySpeaker.IsNone() ? nullptr : Request.Roles.Find(Rule.PrimarySpeaker);
			if (SpeakerActor && SpeakerActor->IsValid()) { Origin = (*SpeakerActor)->GetActorLocation(); bLocated = true; }
		}
		FVector Listener;
		if (Hear > 0.0 && bLocated && ListenerLocation && ListenerLocation(Listener) && FVector::DistSquared(Listener, Origin) > Hear * Hear) return TEXT("hearing");
	}
	// 9. cached when (written but not runnable is a failure, not "no condition")
	if (H.When.IsSet())
	{
		FNodeLangExprValue Value;
		int32 ErrorOffset = INDEX_NONE;
		if (Owner->EvaluateExpression(H.When, EnvironmentRolesOf(Rule), &Request, Rule.Id, Value, ErrorOffset)
			!= ENodeLangEvalStatus::Ok || Value.Type != ENodeLangExprType::Bool || !Value.B) return TEXT("when");
	}
	return NAME_None;
}

bool UDirLabDirector::WaitsOutPacing(const FRule& Rule, const FDirLabTriggerRequest& Request, FName Reason) const
{
	// A fresh story request held back only by the pacing after the last line (global gap, story silence) on a
	// queueing channel waits in the queue like a request for a busy channel, so a one-shot story line is not lost. The
	// pacing filters are the last limits, so every rule-specific limit already passed; the presence filters must pass too.
	if (Reason != TEXT("global_gap") && Reason != TEXT("story_silence")) return false;
	const FDirLabRuleHeaders& H = HeadersOf(Rule);
	return H.Category == TEXT("story") && ChannelDef(H.Channel).bQueue && CheckPresence(Rule, Request).IsNone();
}

FName UDirLabDirector::CheckFilters(const FRule& Rule, const FDirLabTriggerRequest& Request) const
{
	const FName Limit = CheckLimits(Rule, Request);
	return Limit.IsNone() ? CheckPresence(Rule, Request) : Limit;
}

int32 UDirLabDirector::ScoreCriteria(const FRule& Rule, const FDirLabTriggerRequest& Request)
{
	int32 Score = 0;
	for (const FNodeLangExpr& Criterion : HeadersOf(Rule).Criteria)
	{
		FNodeLangExprValue Value;
		int32 ErrorOffset = INDEX_NONE;
		// A criterion that fails to evaluate counts as false.
		if (Owner->EvaluateExpression(Criterion, EnvironmentRolesOf(Rule), &Request, Rule.Id, Value, ErrorOffset) == ENodeLangEvalStatus::Ok
			&& Value.Type == ENodeLangExprType::Bool && Value.B) ++Score;
	}
	return Score;
}

bool UDirLabDirector::RollChance(const FRule& Rule, const FDirLabTriggerRequest& Request)
{
	const double Chance = HeadersOf(Rule).Chance;
	if (Chance >= 1.0) return true;
	// A request already pending for this rule rolled once; it is never rerolled.
	if (IsQueued(Rule, Request)) return true;
	if (Chance <= 0.0) return false;
	return Stream.FRand() < Chance;
}

double UDirLabDirector::LastStarted(const FRule& Rule) const
{
	const double* Time = LastStartTime.Find(Rule.IdString);
	return Time ? *Time : TNumericLimits<double>::Lowest();
}

const UDirLabDirector::FRule* UDirLabDirector::PickRandomMember(const FDirLabPoolDef& Pool, const TArray<const FRule*>& Members)
{
	const TArray<FString>* History = PoolHistory.Find(Pool.Name);
	TArray<const FRule*> Eligible;
	for (const FRule* Member : Members)
	{
		bool bRecent = false;
		if (History && Pool.RepeatAfter > 0)
		{
			for (int32 I = FMath::Max(0, History->Num() - Pool.RepeatAfter); I < History->Num(); ++I) bRecent = bRecent || (*History)[I] == Member->IdString;
		}
		if (!bRecent) Eligible.Add(Member);
	}
	if (Eligible.IsEmpty())
	{
		for (const FRule* Member : Members) Trace(EDirLabTraceKind::Reject, Member->Id, TEXT("pool_repeat"));
		return nullptr;
	}
	double Total = 0.0;
	for (const FRule* Member : Eligible) Total += HeadersOf(*Member).Weight;
	double Pick = static_cast<double>(Stream.FRand()) * Total;
	for (const FRule* Member : Eligible)
	{
		Pick -= HeadersOf(*Member).Weight;
		if (Pick < 0.0) return Member;
	}
	return Eligible.Last();
}

const UDirLabDirector::FRule* UDirLabDirector::PickSequentialMember(const FDirLabPoolDef& Pool, const TArray<const FRule*>& Members)
{
	TArray<const FRule*> All;
	for (const FRule& Rule : Rules) if (HeadersOf(Rule).Pool == Pool.Name) All.Add(&Rule);
	int32 Cursor = PoolCursors.FindRef(Pool.Name);
	if (Cursor >= All.Num())
	{
		if (!Pool.bLoop || All.IsEmpty())
		{
			for (const FRule* Member : Members) Trace(EDirLabTraceKind::Reject, Member->Id, TEXT("pool_exhausted"));
			return nullptr;
		}
		Cursor %= All.Num();
	}
	if (Members.Contains(All[Cursor])) return All[Cursor];
	// The member at the cursor did not pass its filters; the pool waits for it, and the trace says so.
	for (const FRule* Member : Members) Trace(EDirLabTraceKind::Reject, Member->Id, TEXT("pool_waits_for_cursor"));
	return nullptr;
}

const UDirLabDirector::FRule* UDirLabDirector::Select(const TArray<const FRule*>& Survivors, const TMap<const FRule*, int32>& Scores, TArray<const FRule*>& OutChain)
{
	OutChain.Reset();
	int32 Top = MIN_int32;
	for (const FRule* Rule : Survivors) Top = FMath::Max(Top, HeadersOf(*Rule).Priority);
	// Priority tier first, then the highest count of true criteria inside it.
	int32 TopScore = 0;
	for (const FRule* Rule : Survivors) if (HeadersOf(*Rule).Priority == Top) TopScore = FMath::Max(TopScore, Scores.FindRef(Rule));
	TArray<const FRule*> Candidates;
	TArray<const FRule*> Tier;
	for (const FRule* Rule : Survivors)
	{
		if (HeadersOf(*Rule).Priority != Top || Scores.FindRef(Rule) != TopScore) continue;
		Tier.Add(Rule);
		const FName Pool = HeadersOf(*Rule).Pool;
		if (Pool.IsNone() || !Config.FindPool(Pool)) Candidates.Add(Rule);
	}
	TMap<const FRule*, TArray<const FRule*>> Chains;
	for (const FDirLabPoolDef& Pool : Config.Pools)
	{
		TArray<const FRule*> Members;
		for (const FRule* Rule : Tier) if (HeadersOf(*Rule).Pool == Pool.Name) Members.Add(Rule);
		if (Members.IsEmpty()) continue;
		const FRule* Picked = nullptr;
		if (Pool.Select == EDirLabPoolSelect::Random) Picked = PickRandomMember(Pool, Members);
		else if (Pool.Select == EDirLabPoolSelect::Sequential) Picked = PickSequentialMember(Pool, Members);
		else
		{
			Picked = Members[0];
			Chains.Add(Picked, TArray<const FRule*>(Members.GetData() + 1, Members.Num() - 1));
		}
		if (Picked) Candidates.Add(Picked);
	}
	if (Candidates.IsEmpty()) return nullptr;
	const FRule* Best = Candidates[0];
	for (const FRule* Rule : Candidates)
	{
		const double A = LastStarted(*Rule);
		const double B = LastStarted(*Best);
		if (A < B || (A == B && Rule->Id < Best->Id)) Best = Rule;
	}
	if (const TArray<const FRule*>* Chain = Chains.Find(Best)) OutChain = *Chain;
	return Best;
}
