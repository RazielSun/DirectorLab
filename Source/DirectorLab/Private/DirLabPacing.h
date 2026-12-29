// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirectorConfig.h"

/** Asymmetric exponential smoothing of the host's target intensity plus the fixed calm/tense/combat/post phase machine.
 *  Driven only by the director's fixed-delta tick; no wall clock. */
class FDirLabPhaseMachine
{
public:
	void Configure(const FDirLabPacingDef& InDef);
	void Reset();
	void Tick(double Dt, double Target);
	double GetIntensity() const { return Intensity; }
	EDirLabPhase GetPhase() const { return Phase; }
	double GetPostRemaining() const { return PostRemaining; }

private:
	EDirLabPhase Classify() const;
	FDirLabPacingDef Def;
	double Intensity = 0.0;
	EDirLabPhase Phase = EDirLabPhase::Calm;
	/** Time the desired phase has stayed below the current one. */
	double HoldElapsed = 0.0;
	double PostRemaining = 0.0;
};

struct FDirLabScript;

/** Expected airtime of one rule: the visible text of every line on its main path, the longest variant for a variant block. */
double DirLabExpectedDuration(const FDirLabScript& Script, int32 NodeIndex, double MinLineSeconds, double SecondsPerCharacter, double LinePadding);

/** Reservation-based airtime windows, one per declared budget. Entries age only through Age(). */
class FDirLabBudgetLedger
{
public:
	struct FEntry
	{
		double Duration = 0.0;
		double Remaining = 0.0;
	};
	/** Hard bound on live entries per budget; the oldest are merged into the next one. */
	static constexpr int32 MaxEntries = 256;

	void Configure(const TArray<FDirLabBudgetDef>& InDefs);
	void Reset();
	void Age(double Dt);
	double Used(int32 Budget) const;
	double Reserved(int32 Budget) const;
	bool Fits(int32 Budget, double Expected) const;
	/** Returns a handle for Settle. */
	int32 Reserve(TConstArrayView<int32> Budgets, double Expected);
	/** Replaces the reservation with the actual elapsed duration. A zero duration records nothing. */
	void Settle(int32 Handle, double Actual);
	/** Used entries followed by one conservative entry per live reservation (the expected duration). */
	void Capture(int32 Budget, TArray<FEntry>& Out) const;
	void Restore(int32 Budget, const TArray<FEntry>& In);
	int32 IndexOf(FName Name) const;
	const FDirLabBudgetDef& Def(int32 Budget) const { return Defs[Budget]; }
	int32 Num() const { return Defs.Num(); }

private:
	struct FReservation
	{
		int32 Handle = 0;
		TArray<int32> Budgets;
		double Expected = 0.0;
	};
	TArray<FDirLabBudgetDef> Defs;
	TArray<TArray<FEntry>> Used_;
	TArray<FReservation> Reservations;
	int32 NextHandle = 1;
};
