// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabSettings.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"
#include "UObject/Package.h"

namespace FDirLabEndReasonSpecPrivate
{
	bool HasZeroResidue(FDirLabLifecycleTestFixture& Fixture, const UDirLabConversation& Conversation)
	{
		return Fixture.Host->NumLiveHandles() == 0 && Fixture.Host->IsAtBase()
			&& Fixture.Subsystem->NumLiveConversations() == 0 && Fixture.NumLineViews() == 0
			&& Fixture.Subsystem->GetDeferredTriggerCountForTest() == 0
			&& !Conversation.HasBoundDelegatesForTest() && Fixture.NumSequenceActors() == 0;
	}

	void Complete(FDirLabLifecycleTestFixture& Fixture, UDirLabConversation& Conversation)
	{
		Fixture.Subsystem->AdvanceForTest(3.0f);
		Fixture.DrainFinished();
		check(Conversation.IsFinished());
	}

	bool HasSeenScene(const UDirLabSubsystem& Subsystem, FName Scene)
	{
		const FDirLabSaveState State = Subsystem.CaptureSaveState();
		return State.SeenStagedScenes.Contains(Scene);
	}
}

using namespace FDirLabEndReasonSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabEndReasonSpec, "DirectorLab.Lifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(Completed)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start();
		ASSERT_THAT(IsNotNull(Conversation));
		Complete(Fixture, *Conversation);
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Completed));
		ASSERT_THAT(IsTrue(HasZeroResidue(Fixture, *Conversation)));
	}

	TEST_METHOD(Skipped)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start();
		ASSERT_THAT(IsNotNull(Conversation));
		Conversation->RequestSkip();
		Fixture.DrainFinished();
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Skipped));
		ASSERT_THAT(IsTrue(HasZeroResidue(Fixture, *Conversation)));
	}

	TEST_METHOD(Cancelled)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start();
		ASSERT_THAT(IsNotNull(Conversation));
		Conversation->Stop();
		Fixture.DrainFinished();
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Cancelled));
		ASSERT_THAT(IsTrue(HasZeroResidue(Fixture, *Conversation)));
	}

	TEST_METHOD(Dropped)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start();
		ASSERT_THAT(IsNotNull(Conversation));
		Conversation->Finish(EDirLabEndReason::Dropped);
		Fixture.DrainFinished();
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Dropped));
		ASSERT_THAT(IsTrue(HasZeroResidue(Fixture, *Conversation)));
	}

	TEST_METHOD(Stale)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start(TEXT("A: Late. #line:late\n"), TEXT("delay: 2, expire: 0.5"));
		ASSERT_THAT(IsNotNull(Conversation));
		Fixture.Subsystem->AdvanceForTest(0.5f);
		Fixture.DrainFinished();
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Stale));
		ASSERT_THAT(IsTrue(HasZeroResidue(Fixture, *Conversation)));
	}

	TEST_METHOD(SpeakerLost)
	{
		FDirLabLifecycleTestFixture Fixture;
		AActor& Speaker = Fixture.Spawner.SpawnActor<AActor>();
		FDirLabTriggerRequest Request;
		Request.Roles.Add(TEXT("Speaker"), &Speaker);
		Request.RoleSpeakerIds.Add(TEXT("Speaker"), TEXT("Speaker1"));
		UDirLabConversation* Conversation = Fixture.Start(TEXT("Speaker: Present. #line:present\n"), TEXT("roles: \"Speaker\""), Request);
		ASSERT_THAT(IsNotNull(Conversation));
		Speaker.Destroy();
		Fixture.DrainFinished();
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::SpeakerLost));
		ASSERT_THAT(IsTrue(HasZeroResidue(Fixture, *Conversation)));
	}

	TEST_METHOD(DelayedSceneChecksTheBoundSpeakerByRole)
	{
		// The delayed check looks the actor up by role, not by the resolved speaker id.
		FDirLabLifecycleTestFixture Fixture;
		AActor& Speaker = Fixture.Spawner.SpawnActor<AActor>();
		FDirLabTriggerRequest Request;
		Request.Roles.Add(TEXT("Speaker"), &Speaker);
		Request.RoleSpeakerIds.Add(TEXT("Speaker"), TEXT("Speaker1"));
		UDirLabConversation* Conversation = Fixture.Start(TEXT("Speaker: Later. #line:later\n"), TEXT("roles: \"Speaker\", delay: 2, speaker_lost: end"), Request);
		ASSERT_THAT(IsNotNull(Conversation));
		ASSERT_THAT(AreEqual(FName(TEXT("Speaker1")), Conversation->GetPrimarySpeakerId()));
		Speaker.Destroy();
		Fixture.Subsystem->AdvanceForTest(0.5f);
		Fixture.DrainFinished();
		ASSERT_THAT(IsTrue(Conversation->IsFinished()));
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::SpeakerLost));
	}

	TEST_METHOD(DelayedSceneStopsWaitingForAnAbsentSpeaker)
	{
		TGuardValue<float> Wait(GetMutableDefault<UDirLabSettings>()->SpeakerWaitSeconds, 3.0f);
		FDirLabLifecycleTestFixture Fixture;
		AActor& Speaker = Fixture.Spawner.SpawnActor<AActor>();
		FDirLabTriggerRequest Request;
		Request.Roles.Add(TEXT("Speaker"), &Speaker);
		UDirLabConversation* Conversation = Fixture.Start(TEXT("Speaker: Later. #line:later\n"), TEXT("roles: [Speaker], delay: 1"), Request);
		ASSERT_THAT(IsNotNull(Conversation));
		// Alive but unavailable (a destroyed role actor ends the scene at once).
		Fixture.Host->bSpeakersAvailable = false;
		// 1 s of delay, then the wait: still pending at 3.5 s, ended at 4 s.
		for (int32 Step = 0; Step < 7; ++Step) Fixture.Subsystem->AdvanceForTest(0.5f);
		ASSERT_THAT(IsFalse(Conversation->IsFinished()));
		Fixture.Subsystem->AdvanceForTest(0.5f);
		Fixture.DrainFinished();
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::SpeakerLost));
	}

	TEST_METHOD(ZeroSpeakerWaitHasNoLimit)
	{
		TGuardValue<float> Wait(GetMutableDefault<UDirLabSettings>()->SpeakerWaitSeconds, 0.0f);
		FDirLabLifecycleTestFixture Fixture;
		AActor& Speaker = Fixture.Spawner.SpawnActor<AActor>();
		FDirLabTriggerRequest Request;
		Request.Roles.Add(TEXT("Speaker"), &Speaker);
		UDirLabConversation* Conversation = Fixture.Start(TEXT("Speaker: Later. #line:later\n"), TEXT("roles: [Speaker], delay: 1"), Request);
		ASSERT_THAT(IsNotNull(Conversation));
		// Alive but unavailable (a destroyed role actor ends the scene at once).
		Fixture.Host->bSpeakersAvailable = false;
		for (int32 Step = 0; Step < 100; ++Step) Fixture.Subsystem->AdvanceForTest(0.5f);
		ASSERT_THAT(IsFalse(Conversation->IsFinished()));
	}

	TEST_METHOD(Error)
	{
		FDirLabLifecycleTestFixture LoadFailure;
		UDirLabConversation* Missing = LoadFailure.Start(TEXT("<<sequence /Engine/Transient/MissingSequence.MissingSequence marker=Start to=End wait=true>>\n"));
		ASSERT_THAT(IsNotNull(Missing));
		LoadFailure.DrainFinished();
		ASSERT_THAT(IsTrue(Missing->GetEndReason() == EDirLabEndReason::Error));
		ASSERT_THAT(IsTrue(HasZeroResidue(LoadFailure, *Missing)));

		FDirLabLifecycleTestFixture StartFailure;
		ULevelSequence* Sequence = NewObject<ULevelSequence>(GetTransientPackage(), NAME_None);
		Sequence->Initialize();
		const FString Command = FString::Printf(TEXT("<<sequence %s marker=Start to=End wait=true>>\n"), *Sequence->GetPathName());
		UDirLabConversation* InvalidRange = StartFailure.Start(Command);
		ASSERT_THAT(IsNotNull(InvalidRange));
		StartFailure.DrainFinished();
		ASSERT_THAT(IsTrue(InvalidRange->GetEndReason() == EDirLabEndReason::Error));
		ASSERT_THAT(IsTrue(HasZeroResidue(StartFailure, *InvalidRange)));
	}

	TEST_METHOD(EndFactsPerReason)
	{
		FDirLabLifecycleTestFixture CompletedFixture;
		UDirLabConversation* CompletedConversation = CompletedFixture.Start();
		Complete(CompletedFixture, *CompletedConversation);
		ASSERT_THAT(IsTrue(HasSeenScene(*CompletedFixture.Subsystem, TEXT("start"))));

		FDirLabLifecycleTestFixture ErrorFixture;
		UDirLabConversation* ErrorConversation = ErrorFixture.Start(TEXT("<<sequence /Engine/Transient/MissingSequence.MissingSequence marker=A to=B wait=true>>\n"));
		ASSERT_THAT(IsTrue(ErrorConversation->GetEndReason() == EDirLabEndReason::Error));
		ASSERT_THAT(IsFalse(HasSeenScene(*ErrorFixture.Subsystem, TEXT("start"))));

		FDirLabLifecycleTestFixture WorldEndFixture;
		UDirLabConversation* WorldEndConversation = WorldEndFixture.Start();
		WorldEndFixture.Subsystem->Deinitialize();
		ASSERT_THAT(IsTrue(WorldEndConversation->GetEndReason() == EDirLabEndReason::WorldEnd));
		ASSERT_THAT(IsFalse(HasSeenScene(*WorldEndFixture.Subsystem, TEXT("start"))));
	}

	/** A skip is a fast-forward, so the follow_up still runs. */
	TEST_METHOD(FollowUpAfterSkip)
	{
		FDirLabDirectorFixture Fixture(TEXT("ch = channel(slots: 1, queue: true)\nstaged = profile(input: none, skippable: true)\n"));
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fixture.Subsystem);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterHost(Host->AsInterface())));
		const FString First = FDirLabDirectorFixture::Node(TEXT("a"), TEXT("trigger: A, channel: ch, profile: staged, follow_up: B"),
			FDirLabDirectorFixture::Lines(TEXT("A"), 1, TEXT("a")));
		const FString Second = FDirLabDirectorFixture::Node(TEXT("b"), TEXT("trigger: B, channel: ch"),
			FDirLabDirectorFixture::Lines(TEXT("B"), 1, TEXT("b")));
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("follow"), First + Second)));
		Fixture.Trigger(TEXT("A"));
		Fixture.Tick();
		ASSERT_THAT(AreEqual(1, Fixture.Subsystem->GetConversations().Num()));
		Fixture.Subsystem->GetConversations()[0]->RequestSkip();
		Fixture.Tick(0.5f, 8);
		ASSERT_THAT(AreEqual(FString(TEXT("Start:a|End:a:Skipped|Start:b|End:b:Completed")), FDirLabDirectorFixture::Join(Fixture.TraceKinds())));
	}
};
#endif
