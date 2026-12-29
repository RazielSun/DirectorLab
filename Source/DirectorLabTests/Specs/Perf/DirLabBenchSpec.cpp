// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "HAL/PlatformTime.h"

/*
 * Benchmark: 50 / 300 / 1000 rules over 50 concepts, 60 facts (20 strings),
 * `when` on every rule, three criteria on every third, 50 bark triggers per second for 20 simulated seconds at 60 Hz.
 * Prints the director's cost per tick and per trigger. Not part of ^DirectorLab. (run it with -Filter ^Perf.DirectorLab.).
 */
namespace FDirLabBenchPrivate
{
	using F = FDirLabDirectorFixture;

	struct FResult
	{
		double TickMicros = 0.0;
		double TriggerMicros = 0.0;
		int32 Starts = 0;
		int32 Triggers = 0;
	};

	FResult Run(int32 RuleCount)
	{
		FString Config = TEXT("bark = channel(slots: 4, per_speaker: 1, hold: \"$hold\")\n");
		for (int32 I = 0; I < 40; ++I) Config += FString::Printf(TEXT("fact(name: f%d, type: number)\n"), I);
		for (int32 I = 0; I < 20; ++I) Config += FString::Printf(TEXT("fact(name: s%d, type: string)\n"), I);
		F Fx(Config, 11);
		check(Fx.IsValid());
		FString Nodes;
		for (int32 I = 0; I < RuleCount; ++I)
		{
			FString Args = FString::Printf(TEXT("trigger: C%d, channel: bark, cooldown: %d, when: \"$f%d > %d and $s%d != 'x%d'\""), I % 50, 2 + I % 5, I % 40, I % 3, I % 20, I % 3);
			if (I % 3 == 0) Args += FString::Printf(TEXT(", criteria: \"[$f%d > 2, $f%d < 5, $s%d == 'a']\""), (I + 1) % 40, (I + 2) % 40, (I + 3) % 20);
			Nodes += F::Node(FString::Printf(TEXT("r%d"), I), Args, FString::Printf(TEXT("S%d: Bark %d. #line:b%d\n"), I % 12, I, I));
		}
		check(Fx.AddScript(TEXT("bench"), Nodes));
		for (int32 I = 0; I < 40; ++I) Fx.Subsystem->SetNumberFact(*FString::Printf(TEXT("f%d"), I), I % 6);
		for (int32 I = 0; I < 20; ++I) Fx.Subsystem->SetStringFact(*FString::Printf(TEXT("s%d"), I), I % 2 ? TEXT("a") : TEXT("b"));
		FRandomStream Random(5);
		FResult Result;
		const float Dt = 1.0f / 60.0f;
		double Accumulator = 0.0;
		const double Start = FPlatformTime::Seconds();
		const int32 Ticks = 20 * 60;
		for (int32 Tick = 0; Tick < Ticks; ++Tick)
		{
			Accumulator += 50.0 * Dt;
			while (Accumulator >= 1.0)
			{
				Accumulator -= 1.0;
				FDirLabTriggerRequest Request;
				Request.Concept = FName(*FString::Printf(TEXT("C%d"), Random.RandRange(0, 49)));
				Fx.Subsystem->EnqueueTrigger(Request);
				++Result.Triggers;
			}
			// A fact changes now and then (as gameplay does).
			if (Tick % 10 == 0) Fx.Subsystem->SetNumberFact(*FString::Printf(TEXT("f%d"), Random.RandRange(0, 39)), Random.RandRange(0, 6));
			Fx.Subsystem->AdvanceForTest(Dt);
		}
		const double Seconds = FPlatformTime::Seconds() - Start;
		TArray<FDirLabTraceEntry> Trace;
		Fx.Director->GetTrace(Trace);
		for (const FDirLabTraceEntry& Entry : Trace) if (Entry.Kind == EDirLabTraceKind::Start) ++Result.Starts;
		Result.TickMicros = Seconds * 1.0e6 / Ticks;
		Result.TriggerMicros = Seconds * 1.0e6 / FMath::Max(1, Result.Triggers);
		return Result;
	}
}

using namespace FDirLabBenchPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabBenchSpec, "Perf.DirectorLab", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(Bench)
	{
		for (const int32 Rules : {50, 300, 1000})
		{
			Run(Rules);  // warm-up (allocators, FName table)
			FResult Best;
			Best.TickMicros = TNumericLimits<double>::Max();
			for (int32 Pass = 0; Pass < 3; ++Pass)
			{
				const FResult Result = Run(Rules);
				if (Result.TickMicros < Best.TickMicros) Best = Result;
			}
			const FString Line = FString::Printf(TEXT("DirLabBench rules=%d triggers=%d starts(trace window)=%d tick=%.1f us trigger=%.1f us"),
				Rules, Best.Triggers, Best.Starts, Best.TickMicros, Best.TriggerMicros);
			UE_LOG(LogTemp, Display, TEXT("%s"), *Line);
			AddInfo(Line);
		}
	}
};
#endif
