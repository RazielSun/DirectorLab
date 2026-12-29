// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabDirector.h"

#include "DirLabCore.h"
#include "DirLabSubsystem.h"
#include "HAL/IConsoleManager.h"

namespace DirLabTracePrivate
{
	/** The decision trace costs a copy per decision; a shipping game keeps it only on request. */
	TAutoConsoleVariable<int32> CVarTrace(TEXT("dirlab.TraceEnabled"), UE_BUILD_SHIPPING ? 0 : 1,
		TEXT("DirectorLab decision trace (dirlab.trace, tests): 1 on (default outside Shipping), 0 off."));
}

bool UDirLabDirector::IsTraceEnabled()
{
	return DirLabTracePrivate::CVarTrace.GetValueOnGameThread() != 0;
}

void UDirLabDirector::Trace(EDirLabTraceKind Kind, const FDirLabRuleId& Rule, FName Reason, int32 Value,
	int32 Code, int32 SpanOffset)
{
	if (!IsTraceEnabled()) return;
	FDirLabTraceEntry Entry;
	Entry.Time = Now();
	Entry.Kind = Kind;
	Entry.Rule = Rule;
	Entry.Reason = Reason;
	Entry.Value = Value;
	Entry.Code = Code;
	Entry.SpanOffset = SpanOffset;
	if (bScoreTrace && (Kind == EDirLabTraceKind::Start || Kind == EDirLabTraceKind::Reject))
	{
		if (const FIntPoint* Score = DecisionScores.Find(Rule.ToString())) { Entry.ScoreTrue = Score->X; Entry.ScoreTotal = Score->Y; }
	}
	// A real ring: once full, the oldest entry is overwritten in place (no shifting of ~500 entries).
	const int32 Capacity = FMath::Max(1, TraceCapacity - 1);
	if (Ring.Num() < Capacity) { Ring.Add(MoveTemp(Entry)); return; }
	Ring[RingHead] = MoveTemp(Entry);
	RingHead = (RingHead + 1) % Capacity;
}

void UDirLabDirector::TraceExpressionError(const FDirLabRuleId& Rule, const FNodeLangExpr& Expression,
	ENodeLangEvalStatus Status, int32 SpanOffset)
{
	// Source is empty in a cooked game: the rule and the failing span keep keys apart there.
	const FString Key = FString::Printf(TEXT("%s:%d:%llu:%s"), *Rule.ToString(), SpanOffset, Expression.EnvironmentHash, *Expression.Source);
	const double Time = Now();
	if (const double* Last = LastExpressionError.Find(Key); Last && Time - *Last < 5.0) return;
	// The first failure of each rule's expression is a log warning too (a condition that cannot run is false, which
	// is otherwise invisible); repeats stay in the trace (dirlab.trace).
	if (!LastExpressionError.Contains(Key))
	{
		static const TCHAR* StatusNames[] = {TEXT("Ok"), TEXT("DivZero"), TEXT("CallFailed"), TEXT("StackOverflow"), TEXT("BadProgram"), TEXT("NotFinite")};
		const int32 StatusIndex = static_cast<int32>(Status);
		UE_LOG(LogDirLab, Warning, TEXT("DirectorLab: %s: expression %s at byte %d (%s): the condition counts as false"),
			Rule.IsValid() ? *Rule.ToString() : TEXT("<channel hold>"), StatusIndex < UE_ARRAY_COUNT(StatusNames) ? StatusNames[StatusIndex] : TEXT("?"),
			SpanOffset, Expression.Source.IsEmpty() ? TEXT("source not cooked") : *Expression.Source);
	}
	LastExpressionError.Add(Key, Time);
	Trace(EDirLabTraceKind::Warn, Rule, TEXT("ExprError"), 0, static_cast<int32>(Status), SpanOffset);
}

void UDirLabDirector::SetTraceCapacity(int32 Capacity)
{
	TArray<FDirLabTraceEntry> Ordered;
	GetTrace(Ordered);
	Ordered.RemoveAt(0);  // the seed
	TraceCapacity = FMath::Max(2, Capacity);
	const int32 Keep = FMath::Min(Ordered.Num(), TraceCapacity - 1);
	Ring.Reset();
	Ring.Append(Ordered.GetData() + Ordered.Num() - Keep, Keep);
	RingHead = 0;
}

void UDirLabDirector::GetTrace(TArray<FDirLabTraceEntry>& Out) const
{
	Out.Reset(Ring.Num() + 1);
	Out.Add(SeedEntry);
	// Oldest first: from the write head to the end, then from the start to the head.
	for (int32 Index = RingHead; Index < Ring.Num(); ++Index) Out.Add(Ring[Index]);
	for (int32 Index = 0; Index < RingHead && Index < Ring.Num(); ++Index) Out.Add(Ring[Index]);
}
