// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"

TEST_CLASS_WITH_FLAGS(FDirLabNestedStagingSpec, "DirectorLab.Staging", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(NestedReleaseAB)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* First = Fixture.StartProfile(TEXT("staged"), TEXT("A: First. #line:first\n"), TEXT("channel: a"));
		UDirLabConversation* Second = Fixture.StartProfile(TEXT("overlay"), TEXT("B: Second. #line:second\n"), TEXT("channel: b"));
		ASSERT_THAT(IsNotNull(First));
		ASSERT_THAT(IsNotNull(Second));
		ASSERT_THAT(AreEqual(2, Fixture.Host->NumLiveHandles()));
		ASSERT_THAT(IsTrue(Fixture.Host->Input == EDirLabInputStage::Look));
		First->Finish(EDirLabEndReason::Cancelled);
		ASSERT_THAT(AreEqual(1, Fixture.Host->NumLiveHandles()));
		ASSERT_THAT(IsTrue(Fixture.Host->Input == EDirLabInputStage::Look));
		Second->Finish(EDirLabEndReason::Cancelled);
		Fixture.DrainFinished();
		ASSERT_THAT(AreEqual(0, Fixture.Host->NumLiveHandles()));
		ASSERT_THAT(IsTrue(Fixture.Host->IsAtBase()));
		ASSERT_THAT(AreEqual(0, Fixture.Subsystem->NumLiveConversations()));
	}

	TEST_METHOD(NestedReleaseBA)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* First = Fixture.StartProfile(TEXT("staged"), TEXT("A: First. #line:first\n"), TEXT("channel: a"));
		UDirLabConversation* Second = Fixture.StartProfile(TEXT("overlay"), TEXT("B: Second. #line:second\n"), TEXT("channel: b"));
		ASSERT_THAT(IsNotNull(First));
		ASSERT_THAT(IsNotNull(Second));
		Second->Finish(EDirLabEndReason::Cancelled);
		ASSERT_THAT(AreEqual(1, Fixture.Host->NumLiveHandles()));
		ASSERT_THAT(IsTrue(Fixture.Host->Input == EDirLabInputStage::None));
		ASSERT_THAT(IsTrue(Fixture.Host->Hud == EDirLabHudStage::Subtitles));
		First->Finish(EDirLabEndReason::Cancelled);
		Fixture.DrainFinished();
		ASSERT_THAT(AreEqual(0, Fixture.Host->NumLiveHandles()));
		ASSERT_THAT(IsTrue(Fixture.Host->IsAtBase()));
		ASSERT_THAT(AreEqual(0, Fixture.Subsystem->NumLiveConversations()));
	}

	TEST_METHOD(ErrorAfterApplyReleases)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabConversation* Conversation = Fixture.Start(
			TEXT("<<sequence /Engine/Transient/MissingAfterApply.MissingAfterApply marker=Start to=End wait=true>>\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		ASSERT_THAT(IsTrue(Conversation->GetEndReason() == EDirLabEndReason::Error));
		Fixture.DrainFinished();
		ASSERT_THAT(AreEqual(1, Fixture.Host->ApplyCalls));
		ASSERT_THAT(AreEqual(1, Fixture.Host->ReleaseCalls));
		ASSERT_THAT(AreEqual(0, Fixture.Host->NumLiveHandles()));
		ASSERT_THAT(IsTrue(Fixture.Host->IsAtBase()));
		ASSERT_THAT(AreEqual(0, Fixture.NumSequenceActors()));
	}
};
#endif
