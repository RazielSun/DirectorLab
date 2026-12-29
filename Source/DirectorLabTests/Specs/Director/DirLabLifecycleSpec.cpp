// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "DirLabConversation.h"
#include "DirLabSettings.h"

namespace FDirLabLifecyclePrivate
{
	using F = FDirLabDirectorFixture;
	const TCHAR* Cfg() { return TEXT("ch = channel(slots: 1, queue: true)\n"); }
	FString Rule(const TCHAR* Id, const FString& Args, const TCHAR* Speaker = TEXT("A"), int32 Lines = 1)
	{
		return F::Node(Id, FString::Printf(TEXT("channel: ch, %s"), *Args), F::Lines(Speaker, Lines, Id));
	}
}

using namespace FDirLabLifecyclePrivate;

TEST_CLASS_WITH_FLAGS(FDirLabLifecycleSpec, "DirectorLab.Director", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(Smoke)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("r"), TEXT("trigger: T")))));
		Fx.Trigger(TEXT("T")); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:r")), F::Join(Fx.TraceKinds())));
		TArray<FDirLabTraceEntry> Trace;
		Fx.Director->GetTrace(Trace);
		ASSERT_THAT(IsTrue(Trace[0].Kind == EDirLabTraceKind::Seed && Trace[0].Value == 7));
	}

	TEST_METHOD(SpeakerLossEndsOrContinues)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("r"), TEXT("trigger: T, channel: ch, roles: \"Speaker\", speaker_lost: end"), F::Lines(TEXT("Speaker"), 2, TEXT("r"))) + F::Node(TEXT("k"), TEXT("trigger: U, channel: ch, roles: \"Speaker\""), F::Lines(TEXT("Speaker"), 2, TEXT("k"))))));
		bool bAlive = true;
		Fx.Director->SpeakerAvailability = [&bAlive](FName Id, const AActor*) { return Id != FName(TEXT("S1")) || bAlive; };
		TMap<FName, FName> Roles; Roles.Add(TEXT("Speaker"), TEXT("S1"));
		Fx.Trigger(TEXT("T"), Roles); Fx.Tick();
		bAlive = false;
		Fx.Tick(0.5f, 4);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:r|End:r:SpeakerLost")), F::Join(Fx.TraceKinds())));
		Fx.Trigger(TEXT("U"), Roles); Fx.Tick();
		ASSERT_THAT(AreEqual(FString(TEXT("Start:r|End:r:SpeakerLost|Reject:k:speaker_unavailable")), F::Join(Fx.TraceKinds())));
		bAlive = true;
		Fx.Trigger(TEXT("U"), Roles); Fx.Tick();
		bAlive = false;
		Fx.Tick(0.5f, 6);
		TArray<UDirLabConversation*> Active;
		ASSERT_THAT(AreEqual(FString(TEXT("Start:r|End:r:SpeakerLost|Reject:k:speaker_unavailable|Start:k|End:k:Completed")), F::Join(Fx.TraceKinds())));
	}

	/** A delayed scene that gives up on an absent speaker frees its channel for the next one. */
	TEST_METHOD(SpeakerWaitFreesTheChannel)
	{
		TGuardValue<float> Wait(GetMutableDefault<UDirLabSettings>()->SpeakerWaitSeconds, 2.0f);
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("d"), TEXT("trigger: T, channel: ch, roles: [Speaker], delay: 1"), F::Lines(TEXT("Speaker"), 1, TEXT("d")))
			+ Rule(TEXT("n"), TEXT("trigger: N"), TEXT("B")))));
		bool bHere = true;
		Fx.Director->SpeakerAvailability = [&bHere](FName Id, const AActor*) { return Id != FName(TEXT("S1")) || bHere; };
		TMap<FName, FName> Roles; Roles.Add(TEXT("Speaker"), TEXT("S1"));
		Fx.Trigger(TEXT("T"), Roles); Fx.Tick();
		bHere = false;
		Fx.Trigger(TEXT("N")); Fx.Tick(0.5f, 2);
		ASSERT_THAT(AreEqual(0, Fx.TraceKinds().FilterByPredicate([](const FString& E) { return E.StartsWith(TEXT("Start:n")); }).Num()));
		Fx.Tick(0.5f, 8);
		const FString Trace = F::Join(Fx.TraceKinds());
		ASSERT_THAT(IsTrue(Trace.Contains(TEXT("End:d:SpeakerLost")) && Trace.Contains(TEXT("Start:n")), *Trace));
	}

	TEST_METHOD(FollowUpOnlyOnCompleted)
	{
		F Fx(Cfg());
		const FString Nodes = Rule(TEXT("a"), TEXT("trigger: Ta, follow_up: Tb")) + Rule(TEXT("b"), TEXT("trigger: Tb"), TEXT("B"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes)));
		Fx.Trigger(TEXT("Ta")); Fx.Tick(0.5f, 10);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|End:a:Completed|Start:b|End:b:Completed")), F::Join(Fx.TraceKinds())));
		F Cancelled(Cfg());
		ASSERT_THAT(IsTrue(Cancelled.AddScript(TEXT("s"), Nodes)));
		Cancelled.Trigger(TEXT("Ta")); Cancelled.Tick();
		Cancelled.Subsystem->GetConversations()[0]->Stop();
		Cancelled.Tick(0.5f, 10);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|End:a:Cancelled")), F::Join(Cancelled.TraceKinds())));
	}

	TEST_METHOD(FollowUpCycleBounded)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("a"), TEXT("trigger: TA, follow_up: TB")) + Rule(TEXT("b"), TEXT("trigger: TB, follow_up: TA"), TEXT("B")))));
		Fx.Trigger(TEXT("TA"));
		int32 MaxPerTick = 0;
		for (int32 Tick = 0; Tick < 1000; ++Tick)
		{
			const int32 Before = Fx.Subsystem->GetProcessedTriggerCountForTest();
			Fx.Tick();
			MaxPerTick = FMath::Max(MaxPerTick, Fx.Subsystem->GetProcessedTriggerCountForTest() - Before);
		}
		ASSERT_THAT(IsTrue(MaxPerTick <= 64));
		ASSERT_THAT(IsTrue(Fx.Subsystem->GetProcessedTriggerCountForTest() > 100));
		TArray<FDirLabTraceEntry> Trace;
		Fx.Director->GetTrace(Trace);
		ASSERT_THAT(IsTrue(Trace.Num() <= 512));
	}

	TEST_METHOD(TraceBounded)
	{
		F Fx(Cfg());
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Rule(TEXT("r"), TEXT("trigger: T, when: \"$never\"")))));
		for (int32 I = 0; I < 600; ++I) { Fx.Trigger(TEXT("T")); Fx.Tick(0.0f); }
		TArray<FDirLabTraceEntry> Trace;
		Fx.Director->GetTrace(Trace);
		ASSERT_THAT(AreEqual(512, Trace.Num()));
		ASSERT_THAT(IsTrue(Trace[0].Kind == EDirLabTraceKind::Seed));
		Fx.Director->SetTraceCapacity(8);
		Fx.Trigger(TEXT("T")); Fx.Tick(0.0f);
		Fx.Director->GetTrace(Trace);
		ASSERT_THAT(AreEqual(8, Trace.Num()));
		ASSERT_THAT(IsTrue(Trace[0].Kind == EDirLabTraceKind::Seed && Trace.Last().Kind == EDirLabTraceKind::Reject));
	}
};
#endif
