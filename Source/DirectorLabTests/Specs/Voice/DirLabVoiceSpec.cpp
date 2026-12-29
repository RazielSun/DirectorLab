// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Components/ActorTestSpawner.h"
#include "DirLabConversation.h"
#include "DirLabScriptAsset.h"
#include "DirLabSettings.h"
#include "DirLabSubsystem.h"
#include "GameFramework/Actor.h"
#include "Lifecycle/DirLabFakeHost.h"
#include "Support/DirLabTestUtils.h"
#include "Voice/DirLabFakeVoiceBackend.h"
#include "Sound/SoundWave.h"

namespace FDirLabVoiceSpecPrivate
{
	class FFixture
	{
	public:
		FFixture(bool bRadio = false, bool bEnabled = true, bool bWithSound = true, bool bBindSpeaker = false, bool bSpeakerGoneBeforeStart = false)
		{
			Subsystem = Spawner.GetWorld().GetSubsystem<UDirLabSubsystem>();
			Subsystem->ReleaseHostForTest();
			Subsystem->ConfigureForTest();
			FDirLabDirectorConfig Config;
			FDirLabChannelDef& Channel = Config.Channels.AddDefaulted_GetRef();
			Channel.Name = TEXT("test"); Channel.Kind = bRadio ? EDirLabChannelKind::Radio : EDirLabChannelKind::Spatial;
			FDirLabSpeakerDef& Speaker = Config.Speakers.AddDefaulted_GetRef();
			Speaker.Name = TEXT("A"); Speaker.bRadio = bRadio;
			FDirLabProfileDef& Profile = Config.Profiles.AddDefaulted_GetRef();
			Profile.Name = TEXT("staged"); Profile.bSkippable = true;
			Subsystem->GetDirector()->SetConfig(Config);
			Host = NewObject<UDirLabFakeHost>(Subsystem);
			check(Subsystem->RegisterHost(Host->AsInterface()));
			Wave = NewObject<USoundWave>(Subsystem, TEXT("VoiceTestWave"));
			if (bBindSpeaker)
			{
				SpeakerActor = &Spawner.SpawnActor<AActor>();
				Request.Roles.Add(TEXT("A"), SpeakerActor);
				Request.RoleSpeakerIds.Add(TEXT("A"), TEXT("A"));
			}
			const FString Args = TEXT("channel: test, profile: staged") + FString(bBindSpeaker ? TEXT(", roles: \"A\"") : TEXT(""));
			const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("A: One. #line:a\n"), Args);
			Conversation = NewObject<UDirLabConversation>(Subsystem);
			Conversation->InitializeForTest(Subsystem, Compiled.Script, TEXT("start"));
			FDirLabRuleId Rule; Rule.Asset = FSoftObjectPath(TEXT("/Test/Voice.Voice")); Rule.Node = TEXT("start");
			Conversation->SetRuleContext(Rule, Request, NAME_None, TEXT("test"));
			Conversation->ConfigureVoiceForTest(&Backend, bWithSound ? TSoftObjectPtr<USoundWave>(Wave) : TSoftObjectPtr<USoundWave>(), bEnabled, 0.25f);
			Subsystem->AdoptConversation(Conversation);
			// The role stays bound in the request, but its actor is gone (unloaded) before the line.
			if (bSpeakerGoneBeforeStart && SpeakerActor) SpeakerActor->Destroy();
			Conversation->Start();
		}

		int32 Fallbacks(FName Cause) const
		{
			TArray<FDirLabTraceEntry> Trace; Subsystem->GetDirector()->GetTrace(Trace);
			const FName Expected(TEXT("VoiceFallback:") + Cause.ToString());
			int32 Count = 0;
			for (const FDirLabTraceEntry& Entry : Trace) if (Entry.Reason == Expected) ++Count;
			return Count;
		}

		void StartSound() { Backend.CompleteLoad(Wave); }
		bool IsClean() const { return Backend.NumLiveLoads() == 0 && Backend.NumLiveSounds() == 0; }
		FActorTestSpawner Spawner;
		UDirLabSubsystem* Subsystem = nullptr;
		UDirLabConversation* Conversation = nullptr;
		UDirLabFakeHost* Host = nullptr;
		AActor* SpeakerActor = nullptr;
		USoundWave* Wave = nullptr;
		FDirLabFakeVoiceBackend Backend;
		FDirLabTriggerRequest Request;
	};

	void StopWith(EDirLabEndReason Reason)
	{
		FFixture Fixture;
		Fixture.StartSound();
		check(Fixture.Backend.NumLiveSounds() == 1);
		Fixture.Conversation->Finish(Reason);
		check(Fixture.IsClean());
	}
}

using namespace FDirLabVoiceSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabVoiceTimingSpec, "DirectorLab.Voice.Timing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(CompletesOnFinishPlusPadding)
	{
		FFixture F; F.StartSound(); F.Backend.FinishSound();
		F.Subsystem->AdvanceForTest(0.24f); ASSERT_THAT(IsFalse(F.Conversation->IsFinished()));
		F.Subsystem->AdvanceForTest(0.01f); ASSERT_THAT(IsTrue(F.Conversation->IsFinished())); ASSERT_THAT(IsTrue(F.IsClean()));
	}
	TEST_METHOD(LateLoadIgnored)
	{
		FFixture F; F.Conversation->Finish(EDirLabEndReason::Cancelled); F.Backend.FireCancelled(F.Wave);
		ASSERT_THAT(AreEqual(0, F.Backend.StartCalls)); ASSERT_THAT(IsTrue(F.IsClean()));
	}
	TEST_METHOD(PauseResumeMirrors)
	{
		FFixture F; F.Conversation->Pause(); F.StartSound(); ASSERT_THAT(AreEqual(0, F.Backend.StartCalls));
		F.Conversation->Resume(); F.Conversation->Pause(); F.Conversation->Pause(); F.Conversation->Resume();
		ASSERT_THAT(AreEqual(2, F.Backend.PauseEdges.Num()));
		ASSERT_THAT(IsTrue(F.Backend.PauseEdges[0] && !F.Backend.PauseEdges[1]));
		F.Conversation->Finish(EDirLabEndReason::Cancelled); ASSERT_THAT(IsTrue(F.IsClean()));
	}
};

TEST_CLASS_WITH_FLAGS(FDirLabVoiceFallbackSpec, "DirectorLab.Voice.Fallback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(FallbackMissing) { FFixture F(false, true, false); ASSERT_THAT(AreEqual(1, F.Fallbacks(TEXT("missing")))); }
	TEST_METHOD(FallbackZeroDuration)
	{
		FFixture F; F.Backend.Duration = 0.0f; F.StartSound(); ASSERT_THAT(AreEqual(1, F.Fallbacks(TEXT("zero_duration"))));
	}
	TEST_METHOD(FallbackIndefinite)
	{
		FFixture F; F.Backend.Duration = 10000.0f; F.StartSound(); ASSERT_THAT(AreEqual(1, F.Fallbacks(TEXT("indefinite"))));
	}
	TEST_METHOD(FallbackDisabled) { FFixture F(false, false); ASSERT_THAT(AreEqual(1, F.Fallbacks(TEXT("disabled")))); }
};

TEST_CLASS_WITH_FLAGS(FDirLabVoiceStopSpecA, "DirectorLab.Voice.Stops", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(StopsOnCompleted) { StopWith(EDirLabEndReason::Completed); }
	TEST_METHOD(StopsOnSkipped) { StopWith(EDirLabEndReason::Skipped); }
	TEST_METHOD(StopsOnCancelled) { StopWith(EDirLabEndReason::Cancelled); }
	TEST_METHOD(StopsOnDropped) { StopWith(EDirLabEndReason::Dropped); }
	TEST_METHOD(StopsOnStale) { StopWith(EDirLabEndReason::Stale); }
	TEST_METHOD(StopsOnSpeakerLost)
	{
		FFixture F(false, true, true, true); F.StartSound(); F.SpeakerActor->Destroy(); ASSERT_THAT(IsTrue(F.IsClean()));
	}
};

TEST_CLASS_WITH_FLAGS(FDirLabVoiceStopSpecB, "DirectorLab.Voice.Stops", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(StopsOnError) { StopWith(EDirLabEndReason::Error); }
	TEST_METHOD(StopsOnWorldEnd)
	{
		FFixture F; F.StartSound(); F.Subsystem->Deinitialize(); ASSERT_THAT(IsTrue(F.IsClean()));
	}
	TEST_METHOD(StopsOnSkip)
	{
		FFixture F; F.StartSound(); F.Conversation->RequestSkip(); ASSERT_THAT(IsTrue(F.IsClean()));
	}
	TEST_METHOD(StopsOnRestart)
	{
		FFixture F; F.StartSound(); F.Conversation->Suspend(true); F.Conversation->Resume();
		F.Conversation->Finish(EDirLabEndReason::Cancelled); ASSERT_THAT(IsTrue(F.IsClean()));
	}
	TEST_METHOD(LineEndOnce)
	{
		FFixture F; int32 Ends = 0; F.Subsystem->OnLineEnded.AddLambda([&](UDirLabConversation*, FName, EDirLabLineEndReason) { ++Ends; });
		F.Conversation->Finish(EDirLabEndReason::Cancelled); F.Conversation->Finish(EDirLabEndReason::Error); ASSERT_THAT(AreEqual(1, Ends));
	}
};

TEST_CLASS_WITH_FLAGS(FDirLabVoiceWatchdogSpec, "DirectorLab.Voice.Watchdog", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** A voice load that never completes falls back to the subtitle timing instead of holding the line forever. */
	TEST_METHOD(StuckLoadFallsBackToTimedLine)
	{
		FFixture F;
		for (int32 Index = 0; Index < 40 && !F.Conversation->IsFinished(); ++Index) F.Subsystem->AdvanceForTest(0.25f);
		ASSERT_THAT(IsTrue(F.Conversation->IsFinished(), TEXT("the line ended on its subtitle timing")));
		ASSERT_THAT(AreEqual(1, F.Fallbacks(TEXT("load_timeout"))));
		ASSERT_THAT(IsTrue(F.IsClean()));
	}
	/** The "sound never ended" watchdog counts real seconds: at dirlab.timescale 4 a 10 s line is not cut after
	 *  3 real seconds (12 scaled ones). */
	TEST_METHOD(WatchdogCountsRealTime)
	{
		FFixture F;
		F.Backend.Duration = 10.0f;
		F.StartSound();
		ASSERT_THAT(AreEqual(1, F.Backend.NumLiveSounds()));
		F.Subsystem->SetTimeScale(4.0f);
		for (int32 Index = 0; Index < 12; ++Index) F.Subsystem->AdvanceForTest(0.25f);
		F.Subsystem->SetTimeScale(1.0f);
		ASSERT_THAT(IsFalse(F.Conversation->IsFinished(), TEXT("the sound is still playing in real time")));
		ASSERT_THAT(AreEqual(1, F.Backend.NumLiveSounds()));
		F.Backend.FinishSound();
		F.Subsystem->AdvanceForTest(0.5f);
		ASSERT_THAT(IsTrue(F.Conversation->IsFinished()));
	}
	/** A positional speaker whose actor is gone gets no voice at all (never 2D at full volume). */
	TEST_METHOD(GoneSpeakerHasNoVoice)
	{
		FFixture F(false, true, true, true, true);
		F.StartSound();
		ASSERT_THAT(AreEqual(0, F.Backend.StartCalls, TEXT("no sound for a positional speaker without an actor")));
		ASSERT_THAT(AreEqual(1, F.Fallbacks(TEXT("speaker_gone"))));
		F.Conversation->Finish(EDirLabEndReason::Cancelled);
	}
};

TEST_CLASS_WITH_FLAGS(FDirLabVoiceRoutingSpec, "DirectorLab.Voice.Routing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(RadioRoutesToSubmix)
	{
		FFixture F(true); F.StartSound(); ASSERT_THAT(IsTrue(F.Backend.bLastRadio)); ASSERT_THAT(AreEqual(FName(TEXT("test")), F.Backend.LastChannel));
		F.Conversation->Finish(EDirLabEndReason::Cancelled);
	}
	TEST_METHOD(PreloadPolicy)
	{
		FActorTestSpawner Spawner; UDirLabSubsystem* S = Spawner.GetWorld().GetSubsystem<UDirLabSubsystem>();
		S->ReleaseHostForTest(); S->ConfigureForTest(); FDirLabFakeVoiceBackend B; S->SetVoiceLoadBackendForTest(&B);
		USoundWave* Wave = NewObject<USoundWave>(S, TEXT("PreloadWave")); UDirLabScriptAsset* Asset = NewObject<UDirLabScriptAsset>(S);
		FDirLabVoiceEntry& Entry = Asset->Voice.AddDefaulted_GetRef(); Entry.LineId = TEXT("a"); Entry.Culture = TEXT("en"); Entry.Sound = Wave;
		S->SetVoicePreloadForTest(EDirLabVoicePreload::None); S->InstallVoiceAssetForTest(Asset); ASSERT_THAT(AreEqual(0, B.NumLiveLoads()));
		const uint32 Request = S->RequestVoiceLoad(Entry.Sound, [](USoundWave*) {}); ASSERT_THAT(AreEqual(1, B.NumLiveLoads())); S->CancelVoiceLoad(Request);
		S->SetVoicePreloadForTest(EDirLabVoicePreload::OnTrigger); S->InstallVoiceAssetForTest(Asset); ASSERT_THAT(AreEqual(0, B.NumLiveLoads())); S->PreloadVoiceAsset(Asset); ASSERT_THAT(AreEqual(1, B.NumLiveLoads()));
		B.CompleteLoad(Wave); ASSERT_THAT(AreEqual(1, S->GetVoiceStrongEntryCountForTest())); UDirLabScriptAsset* Empty = NewObject<UDirLabScriptAsset>(S); S->InstallVoiceAssetForTest(Empty); ASSERT_THAT(AreEqual(0, S->GetVoiceStrongEntryCountForTest()));
		S->SetVoicePreloadForTest(EDirLabVoicePreload::OnLoad); S->InstallVoiceAssetForTest(Asset); ASSERT_THAT(AreEqual(1, B.NumLiveLoads())); S->Deinitialize(); ASSERT_THAT(AreEqual(0, B.NumLiveLoads()));
	}
};
#endif
