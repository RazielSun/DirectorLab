// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabPacing.h"

#include "DirLabTypes.h"

double DirLabExpectedDuration(const FDirLabScript& Script, int32 NodeIndex, double MinLineSeconds, double SecondsPerCharacter, double LinePadding)
{
	auto Duration = [&](int32 LineIndex)
	{
		if (!Script.Lines.IsValidIndex(LineIndex)) return 0.0;
		int32 Visible = 0;
		bool bMarkup = false;
		for (TCHAR Character : Script.Lines[LineIndex].Text)
		{
			if (Character == TEXT('<')) { bMarkup = true; continue; }
			if (Character == TEXT('>') && bMarkup) { bMarkup = false; continue; }
			if (!bMarkup) ++Visible;
		}
		return FMath::Max(MinLineSeconds, Visible * SecondsPerCharacter) + LinePadding;
	};
	const int32 First = Script.Nodes[NodeIndex].FirstStep;
	const int32 Last = Script.Nodes.IsValidIndex(NodeIndex + 1) ? Script.Nodes[NodeIndex + 1].FirstStep : Script.Steps.Num();
	double Total = 0.0;
	for (int32 Step = First; Step < Last && Script.Steps.IsValidIndex(Step); ++Step)
	{
		const FDirLabStep& S = Script.Steps[Step];
		if (S.Type == EDirLabStepType::Line && Script.Lines.IsValidIndex(S.Index) && !Script.Lines[S.Index].bIsOption) Total += Duration(S.Index);
		else if (S.Type == EDirLabStepType::VariantSelect)
		{
			// One variant plays: reserve the longest and skip the variant block.
			double Longest = 0.0;
			for (int32 V = 0; V < S.Count && Script.Variants.IsValidIndex(S.Index + V); ++V) Longest = FMath::Max(Longest, Duration(Script.Variants[S.Index + V].LineIndex));
			Total += Longest;
			if (S.Exit > Step) Step = S.Exit - 1;
		}
	}
	return Total;
}

void FDirLabPhaseMachine::Configure(const FDirLabPacingDef& InDef)
{
	Def = InDef;
	Reset();
}

void FDirLabPhaseMachine::Reset()
{
	Intensity = 0.0;
	Phase = EDirLabPhase::Calm;
	HoldElapsed = 0.0;
	PostRemaining = 0.0;
}

EDirLabPhase FDirLabPhaseMachine::Classify() const
{
	if (Intensity >= Def.High) return EDirLabPhase::Combat;
	if (Intensity >= Def.Low) return EDirLabPhase::Tense;
	return EDirLabPhase::Calm;
}

void FDirLabPhaseMachine::Tick(double Dt, double Target)
{
	if (!FMath::IsFinite(Dt) || Dt < 0.0) return;
	const double Goal = FMath::IsFinite(Target) ? FMath::Clamp(Target, 0.0, 1.0) : 0.0;
	const double HalfLife = Goal > Intensity ? Def.RiseHalfLife : Def.FallHalfLife;
	const double Alpha = HalfLife > 0.0 ? 1.0 - FMath::Pow(2.0, -Dt / HalfLife) : 1.0;
	Intensity = FMath::Clamp(Intensity + Alpha * (Goal - Intensity), 0.0, 1.0);
	const EDirLabPhase Desired = Classify();
	if (Phase == EDirLabPhase::Post)
	{
		PostRemaining -= Dt;
		// Only a renewed fight interrupts the cool-down; otherwise normal evaluation resumes when it ends.
		if (Desired == EDirLabPhase::Combat) { Phase = Desired; HoldElapsed = 0.0; PostRemaining = 0.0; }
		else if (PostRemaining <= 0.0) { Phase = Desired; HoldElapsed = 0.0; PostRemaining = 0.0; }
		return;
	}
	if (static_cast<int32>(Desired) > static_cast<int32>(Phase)) { Phase = Desired; HoldElapsed = 0.0; return; }
	if (Desired == Phase) { HoldElapsed = 0.0; return; }
	HoldElapsed += Dt;
	if (HoldElapsed < Def.HoldDown) return;
	HoldElapsed = 0.0;
	if (Phase == EDirLabPhase::Combat && Def.Post > 0.0) { Phase = EDirLabPhase::Post; PostRemaining = Def.Post; }
	else Phase = Desired;
}

void FDirLabBudgetLedger::Configure(const TArray<FDirLabBudgetDef>& InDefs)
{
	Defs = InDefs;
	Reset();
}

void FDirLabBudgetLedger::Reset()
{
	Used_.Reset();
	Used_.SetNum(Defs.Num());
	Reservations.Reset();
}

int32 FDirLabBudgetLedger::IndexOf(FName Name) const
{
	return Defs.IndexOfByPredicate([Name](const FDirLabBudgetDef& D) { return D.Name == Name; });
}

void FDirLabBudgetLedger::Age(double Dt)
{
	if (!FMath::IsFinite(Dt) || Dt <= 0.0) return;
	for (TArray<FEntry>& Entries : Used_)
	{
		for (FEntry& Entry : Entries) Entry.Remaining -= Dt;
		Entries.RemoveAll([](const FEntry& Entry) { return Entry.Remaining <= 0.0; });
	}
}

double FDirLabBudgetLedger::Used(int32 Budget) const
{
	double Total = 0.0;
	if (Used_.IsValidIndex(Budget)) for (const FEntry& Entry : Used_[Budget]) Total += Entry.Duration;
	return Total;
}

double FDirLabBudgetLedger::Reserved(int32 Budget) const
{
	double Total = 0.0;
	for (const FReservation& Reservation : Reservations) if (Reservation.Budgets.Contains(Budget)) Total += Reservation.Expected;
	return Total;
}

bool FDirLabBudgetLedger::Fits(int32 Budget, double Expected) const
{
	return Defs.IsValidIndex(Budget) && Reserved(Budget) + Used(Budget) + Expected <= Defs[Budget].Seconds + 1e-9;
}

int32 FDirLabBudgetLedger::Reserve(TConstArrayView<int32> Budgets, double Expected)
{
	FReservation& Reservation = Reservations.AddDefaulted_GetRef();
	Reservation.Handle = NextHandle++;
	Reservation.Budgets = TArray<int32>(Budgets);
	Reservation.Expected = FMath::Max(0.0, Expected);
	return Reservation.Handle;
}

void FDirLabBudgetLedger::Settle(int32 Handle, double Actual)
{
	const int32 Index = Reservations.IndexOfByPredicate([Handle](const FReservation& R) { return R.Handle == Handle; });
	if (Index == INDEX_NONE) return;
	const FReservation Reservation = Reservations[Index];
	Reservations.RemoveAtSwap(Index);
	if (!FMath::IsFinite(Actual) || Actual <= 0.0) return;
	for (int32 Budget : Reservation.Budgets)
	{
		if (!Used_.IsValidIndex(Budget)) continue;
		TArray<FEntry>& Entries = Used_[Budget];
		FEntry& Added = Entries.AddDefaulted_GetRef();
		Added.Duration = Actual;
		Added.Remaining = Defs[Budget].Window;
		while (Entries.Num() > MaxEntries)
		{
			// Merge the oldest into its neighbour; the window of the younger entry is kept (conservative for the total).
			Entries[1].Duration += Entries[0].Duration;
			Entries.RemoveAt(0);
		}
	}
}

void FDirLabBudgetLedger::Capture(int32 Budget, TArray<FEntry>& Out) const
{
	Out.Reset();
	if (!Used_.IsValidIndex(Budget)) return;
	Out = Used_[Budget];
	for (const FReservation& Reservation : Reservations)
	{
		if (!Reservation.Budgets.Contains(Budget) || Reservation.Expected <= 0.0) continue;
		FEntry& Entry = Out.AddDefaulted_GetRef();
		Entry.Duration = Reservation.Expected;
		Entry.Remaining = Defs[Budget].Window;
	}
	while (Out.Num() > MaxEntries)
	{
		Out[1].Duration += Out[0].Duration;
		Out.RemoveAt(0);
	}
}

void FDirLabBudgetLedger::Restore(int32 Budget, const TArray<FEntry>& In)
{
	if (Used_.IsValidIndex(Budget)) Used_[Budget] = In;
}
