// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Lifecycle/DirLabFakeHost.h"

namespace FDirLabSkipChoiceSpecPrivate
{
	const TCHAR* Config = TEXT("staged = profile(input: none, skippable: true)\nfact(name: done, type: bool)\nfact(name: picked, type: bool)\n");
}

using namespace FDirLabSkipChoiceSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabSkipChoiceSpec, "DirectorLab.Runtime.SkipChoice", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** Skipping fast-forwards the script: <<set>> and <<event>> after the current line still run; the end is Skipped. */
	TEST_METHOD(SkipRunsRemainingSetsAndEvents)
	{
		FDirLabDirectorFixture Fixture(Config);
		ASSERT_THAT(IsTrue(Fixture.IsValid()));
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fixture.Subsystem);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterHost(Host->AsInterface())));
		const FString Body = TEXT("A: One. #line:a1\n<<set $done = true>>\n<<event Test.Fired>>\nA: Two. #line:a2\n");
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("skip"), FDirLabDirectorFixture::Node(TEXT("s"), TEXT("trigger: S, profile: staged"), Body))));
		Fixture.Trigger(TEXT("S"));
		Fixture.Tick();
		ASSERT_THAT(AreEqual(1, Fixture.Subsystem->GetConversations().Num()));
		UDirLabConversation* Conversation = Fixture.Subsystem->GetConversations()[0];
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Line));
		Conversation->RequestSkip();
		ASSERT_THAT(IsTrue(Conversation->IsFinished() && Conversation->GetEndReason() == EDirLabEndReason::Skipped));
		bool bDone = false;
		ASSERT_THAT(IsTrue(Fixture.Subsystem->GetBoolFact(TEXT("done"), bDone) && bDone, TEXT("<<set>> after the skipped line ran")));
		ASSERT_THAT(IsTrue(Host->Events.Contains(FName(TEXT("Test.Fired"))), TEXT("<<event>> after the skipped line reached the host")));
		ASSERT_THAT(IsTrue(Conversation->GetShownLines().Contains(FName(TEXT("a2")))));
	}

	/** A skip stops at a choice, which is announced with its options; choosing continues normally. */
	TEST_METHOD(SkipStopsAtChoiceAndChoiceIsAnnounced)
	{
		FDirLabDirectorFixture Fixture(Config);
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fixture.Subsystem);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterHost(Host->AsInterface())));
		const FString Body = TEXT("A: Pick. #line:p\n-> Left. #line:l\n    <<set $picked = true>>\n-> Right. #line:r\nA: After. #line:z\n");
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("choice"), FDirLabDirectorFixture::Node(TEXT("c"), TEXT("trigger: C, profile: staged"), Body))));
		TArray<FString> Announced;
		Fixture.Subsystem->OnChoiceStarted.AddLambda([&Announced](UDirLabConversation*, const TArray<FDirLabLineView>& Options)
		{
			for (const FDirLabLineView& Option : Options) Announced.Add(Option.Text.ToString());
		});
		Fixture.Trigger(TEXT("C"));
		Fixture.Tick();
		UDirLabConversation* Conversation = Fixture.Subsystem->GetConversations()[0];
		Conversation->RequestSkip();
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Choice, TEXT("the skip stops at the choice")));
		ASSERT_THAT(AreEqual(FString(TEXT("Left.|Right.")), FString::Join(Announced, TEXT("|"))));
		ASSERT_THAT(IsTrue(Conversation->Choose(0)));
		bool bPicked = false;
		ASSERT_THAT(IsTrue(Fixture.Subsystem->GetBoolFact(TEXT("picked"), bPicked) && bPicked));
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Line && Conversation->GetLineView().LineId == TEXT("z")));
	}

	/** DL-03: SkipLine ends one line only. */
	TEST_METHOD(SkipLineEndsOneLine)
	{
		FDirLabDirectorFixture Fixture(Config);
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("one"), FDirLabDirectorFixture::Node(TEXT("o"), TEXT("trigger: O"), FDirLabDirectorFixture::Lines(TEXT("A"), 2, TEXT("o"))))));
		Fixture.Trigger(TEXT("O"));
		Fixture.Tick();
		UDirLabConversation* Conversation = Fixture.Subsystem->GetConversations()[0];
		const FName First = Conversation->GetLineView().LineId;
		Conversation->SkipLine();
		ASSERT_THAT(IsFalse(Conversation->IsFinished()));
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Line && Conversation->GetLineView().LineId != First));
	}
};
#endif
