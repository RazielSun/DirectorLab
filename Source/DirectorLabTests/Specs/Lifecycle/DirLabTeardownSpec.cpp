// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"

namespace FDirLabTeardownSpecPrivate
{
	bool IsClean(FDirLabLifecycleTestFixture& Fixture, const UDirLabConversation& Conversation)
	{
		return Fixture.Host->NumLiveHandles() == 0 && Fixture.Host->IsAtBase()
			&& Fixture.Subsystem->NumLiveConversations() == 0 && Fixture.NumLineViews() == 0
			&& Fixture.Subsystem->GetDeferredTriggerCountForTest() == 0
			&& !Conversation.HasBoundDelegatesForTest() && Fixture.NumSequenceActors() == 0;
	}
}

using namespace FDirLabTeardownSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabTeardownSpec, "DirectorLab.Lifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(WorldEnd)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start();
		ASSERT_THAT(IsNotNull(Conversation));
		Fixture.Subsystem->EnqueueTrigger(TEXT("deferred"));
		Fixture.Subsystem->Deinitialize();
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::WorldEnd));
		ASSERT_THAT(IsTrue(IsClean(Fixture, *Conversation)));
		ASSERT_THAT(IsNull(Fixture.Subsystem->GetHost()));
	}

	TEST_METHOD(FinishIdempotent)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start();
		ASSERT_THAT(IsNotNull(Conversation));
		int32 Broadcasts = 0;
		Conversation->OnEnded.AddLambda([&Broadcasts](UDirLabConversation*, EDirLabEndReason) { ++Broadcasts; });
		Conversation->Finish(EDirLabEndReason::Cancelled);
		Conversation->Finish(EDirLabEndReason::Error);
		Fixture.DrainFinished();
		ASSERT_THAT(AreEqual(1, Broadcasts));
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Cancelled));
		ASSERT_THAT(IsTrue(IsClean(Fixture, *Conversation)));
	}

	TEST_METHOD(DuplicateHostRejected)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabFakeHost* Duplicate = NewObject<UDirLabFakeHost>(Fixture.Subsystem);
		ASSERT_THAT(IsFalse(Fixture.Subsystem->RegisterHost(Duplicate->AsInterface())));
		ASSERT_THAT(IsTrue(Fixture.Subsystem->GetHost() == Cast<IDirLabHost>(Fixture.Host)));
	}

	TEST_METHOD(NoHostNonEmptyProfileErrors)
	{
		FDirLabLifecycleTestFixture Fixture;
		Fixture.Subsystem->UnregisterHost(Fixture.HostInterface);
		UDirLabConversation* Conversation = Fixture.Start();
		ASSERT_THAT(IsNotNull(Conversation));
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Error));
		Fixture.DrainFinished();
		ASSERT_THAT(AreEqual(0, Fixture.Subsystem->NumLiveConversations()));
		ASSERT_THAT(AreEqual(0, Fixture.Host->NumLiveHandles()));
	}

	TEST_METHOD(EmptyProfileNoHostRuns)
	{
		FDirLabLifecycleTestFixture Fixture;
		Fixture.Subsystem->UnregisterHost(Fixture.HostInterface);
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("A: Plain. #line:plain\n"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabConversation* Conversation = Fixture.Subsystem->StartScriptForTest(Compiled.Script, TEXT("start"));
		ASSERT_THAT(IsNotNull(Conversation));
		Fixture.Subsystem->AdvanceForTest(3.0f);
		Fixture.DrainFinished();
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Completed));
		ASSERT_THAT(AreEqual(0, Fixture.Subsystem->NumLiveConversations()));
	}

	TEST_METHOD(HostUnregisterForcesWorldEnd)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start();
		ASSERT_THAT(IsNotNull(Conversation));
		Fixture.Subsystem->UnregisterHost(Fixture.HostInterface);
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::WorldEnd));
		ASSERT_THAT(IsTrue(IsClean(Fixture, *Conversation)));
		ASSERT_THAT(IsNull(Fixture.Subsystem->GetHost()));
	}
};
#endif
