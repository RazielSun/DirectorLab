// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"

namespace FDirLabNotificationSpecPrivate
{
	EDirLabLineEndReason Expected(EDirLabEndReason Reason)
	{
		if (Reason == EDirLabEndReason::Completed) return EDirLabLineEndReason::Completed;
		if (Reason == EDirLabEndReason::Skipped) return EDirLabLineEndReason::Skipped;
		if (Reason == EDirLabEndReason::Error || Reason == EDirLabEndReason::WorldEnd) return EDirLabLineEndReason::Terminated;
		return EDirLabLineEndReason::Interrupted;
	}
}

using namespace FDirLabNotificationSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabNotificationSpec, "DirectorLab.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(LineEndOncePerReason)
	{
		const EDirLabEndReason Reasons[] = {EDirLabEndReason::Completed, EDirLabEndReason::Skipped, EDirLabEndReason::Cancelled,
			EDirLabEndReason::Dropped, EDirLabEndReason::Stale, EDirLabEndReason::SpeakerLost, EDirLabEndReason::Error, EDirLabEndReason::WorldEnd};
		for (EDirLabEndReason Reason : Reasons)
		{
			FDirLabLifecycleTestFixture Fixture;
			int32 Ends = 0;
			EDirLabLineEndReason Observed = EDirLabLineEndReason::Completed;
			Fixture.Subsystem->OnLineEnded.AddLambda([&](UDirLabConversation*, FName, EDirLabLineEndReason LineReason)
			{
				++Ends; Observed = LineReason;
			});
			UDirLabConversation* Conversation = Fixture.Start();
			ASSERT_THAT(IsNotNull(Conversation));
			Conversation->Finish(Reason);
			Conversation->Finish(EDirLabEndReason::Error);
			ASSERT_THAT(AreEqual(1, Ends));
			ASSERT_THAT(IsTrue(Observed == Expected(Reason)));
		}
	}

	TEST_METHOD(NotificationOrder)
	{
		FDirLabLifecycleTestFixture Fixture;
		TArray<FString> Order;
		Fixture.Subsystem->OnLineEnded.AddLambda([&](UDirLabConversation*, FName, EDirLabLineEndReason)
		{
			Order.Add(FString::Printf(TEXT("line:%d"), Fixture.Host->NumLiveHandles()));
		});
		Fixture.Subsystem->OnConversationEnded.AddLambda([&](UDirLabConversation*, EDirLabEndReason)
		{
			Order.Add(FString::Printf(TEXT("conversation:%d"), Fixture.Host->NumLiveHandles()));
		});
		UDirLabConversation* Conversation = Fixture.Start();
		Conversation->Finish(EDirLabEndReason::Cancelled);
		ASSERT_THAT(AreEqual(FString(TEXT("line:1|conversation:0")), FString::Join(Order, TEXT("|"))));
	}

	TEST_METHOD(WorldEndNotifies)
	{
		FDirLabLifecycleTestFixture Fixture;
		int32 Lines = 0;
		int32 Conversations = 0;
		Fixture.Subsystem->OnLineEnded.AddLambda([&](UDirLabConversation*, FName, EDirLabLineEndReason Reason)
		{
			if (Reason == EDirLabLineEndReason::Terminated) ++Lines;
		});
		Fixture.Subsystem->OnConversationEnded.AddLambda([&](UDirLabConversation*, EDirLabEndReason Reason)
		{
			if (Reason == EDirLabEndReason::WorldEnd) ++Conversations;
		});
		ASSERT_THAT(IsNotNull(Fixture.Start()));
		Fixture.Subsystem->Deinitialize();
		ASSERT_THAT(AreEqual(1, Lines));
		ASSERT_THAT(AreEqual(1, Conversations));
	}
};
#endif
