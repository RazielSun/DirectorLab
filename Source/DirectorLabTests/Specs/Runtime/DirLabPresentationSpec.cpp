// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "DirLabCore.h"
#include "DirLabDefaultHost.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"
#include "Support/DirLabTestPresenter.h"
#include "Support/DirLabTestUtils.h"

/*
 * The line contract (speaker display, colour, listener), the choice view (option ids, short text,
 * seen), the presenter and performer seams, QueryAvailable, the tag vocabulary, script events for Blueprint and the
 * default host's stager.
 */
TEST_CLASS_WITH_FLAGS(FDirLabPresentationSpec, "DirectorLab.Runtime.Presentation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** SpeakerDisplay / SpeakerColor from speaker(...), Listener from [to=...] and from the previous other speaker. */
	TEST_METHOD(LineContract)
	{
		FDirLabDirectorFixture Fixture(TEXT("A = speaker(display: \"Alpha\", color: \"#FF0000\")\nB = speaker(display: \"Bravo\")\n"));
		ASSERT_THAT(IsTrue(Fixture.IsValid()));
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("talk"), FDirLabDirectorFixture::Node(TEXT("t"), TEXT("trigger: T"),
			TEXT("A: One. #line:l1\nB: Two. #line:l2\nA [to=C]: Three. #line:l3\n")))));
		TArray<FDirLabLineView> Views;
		Fixture.Subsystem->OnLineStarted.AddLambda([&Views](UDirLabConversation*, const FDirLabLineView& V) { Views.Add(V); });
		Fixture.Trigger(TEXT("T"));
		Fixture.RunToIdle();
		ASSERT_THAT(AreEqual(3, Views.Num()));
		ASSERT_THAT(AreEqual(FString(TEXT("Alpha")), Views[0].SpeakerDisplay.ToString()));
		ASSERT_THAT(IsTrue(Views[0].SpeakerColor.Equals(FLinearColor(FColor(255, 0, 0)), 0.01f)));
		ASSERT_THAT(IsTrue(Views[0].Listener.IsNone(), TEXT("the first line has no previous speaker")));
		ASSERT_THAT(AreEqual(FName(TEXT("A")), Views[1].Listener, TEXT("B answers A")));
		ASSERT_THAT(AreEqual(FName(TEXT("C")), Views[2].Listener, TEXT("[to=C] wins")));
	}

	/** Presenters see start, lines, choice and end in order; option ids, short text and seen in the choice view. */
	TEST_METHOD(PresenterSeamAndChoiceView)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabTestPresenter* Presenter = NewObject<UDirLabTestPresenter>(Fixture.Subsystem);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterPresenter(Presenter)));
		ASSERT_THAT(IsFalse(Fixture.Subsystem->RegisterPresenter(NewObject<UDirLabFakeHost>(Fixture.Subsystem)), TEXT("only presenters")));
		Fixture.Subsystem->OnScriptEventEvent.AddDynamic(Presenter, &UDirLabTestPresenter::OnScriptEvent);
		UDirLabConversation* Conversation = Fixture.Start(TEXT("A: Question? #line:q\n-> Again. [short=Again] #line:o1\n    <<event Test.Again>>\n    <<jump start>>\n-> Leave. #line:o2\n"));
		ASSERT_THAT(IsNotNull(Conversation));
		Conversation->SkipLine();
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Choice));
		FDirLabChoiceView View;
		ASSERT_THAT(IsTrue(Conversation->GetChoiceView(View)));
		ASSERT_THAT(AreEqual(2, View.Options.Num()));
		ASSERT_THAT(AreEqual(FName(TEXT("o1")), View.Options[0].OptionId));
		ASSERT_THAT(AreEqual(FString(TEXT("Again")), View.Options[0].ShortText.ToString()));
		ASSERT_THAT(IsFalse(View.Options[0].bSeen));
		ASSERT_THAT(AreEqual(FName(TEXT("q")), View.Prompt.LineId, TEXT("the question is the prompt")));
		ASSERT_THAT(IsTrue(Conversation->ChooseById(TEXT("o1"))));
		Conversation->SkipLine();
		ASSERT_THAT(IsTrue(Conversation->GetChoiceView(View)));
		ASSERT_THAT(IsTrue(View.Options[0].bSeen, TEXT("chosen before in this conversation")));
		ASSERT_THAT(IsTrue(Conversation->ChooseById(TEXT("o2"))));
		const FString Calls = FString::Join(Presenter->Calls, TEXT(" "));
		ASSERT_THAT(IsTrue(Calls.StartsWith(TEXT("Started Line:q LineEnded:q Choice:2 ChoiceEnded Event:Test.Again Line:q")), *Calls));
		ASSERT_THAT(IsTrue(Calls.EndsWith(TEXT("ChoiceEnded Ended")), *Calls));
	}

	/** The speaking actor's performer components perform; the listener's listen; both stop when the line ends. */
	TEST_METHOD(PerformerSeam)
	{
		FDirLabLifecycleTestFixture Fixture;
		ACharacter& Speaker = Fixture.Spawner.SpawnActor<ACharacter>();
		ACharacter& Listener = Fixture.Spawner.SpawnActor<ACharacter>();
		UDirLabTestPerformer* Says = NewObject<UDirLabTestPerformer>(&Speaker);
		Says->RegisterComponent();
		UDirLabTestPerformer* Hears = NewObject<UDirLabTestPerformer>(&Listener);
		Hears->RegisterComponent();
		FDirLabTriggerRequest Request;
		Request.Roles.Add(TEXT("A"), &Speaker);
		Request.Roles.Add(TEXT("B"), &Listener);
		UDirLabConversation* Conversation = Fixture.Start(TEXT("A [to=B]: Hello. #line:h\n"), TEXT("roles: \"A, B\""), Request);
		ASSERT_THAT(IsNotNull(Conversation));
		Conversation->SkipLine();
		ASSERT_THAT(AreEqual(FString(TEXT("Perform:h Stop:h")), FString::Join(Says->Calls, TEXT(" "))));
		ASSERT_THAT(AreEqual(FString(TEXT("Listen:h Stop:h")), FString::Join(Hears->Calls, TEXT(" "))));
	}

	/** QueryAvailable is a dry run - right answer, no conversation, no trace. */
	TEST_METHOD(QueryAvailableIsADryRun)
	{
		FDirLabDirectorFixture Fixture(TEXT(""));
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("q"), FDirLabDirectorFixture::Node(TEXT("gated"), TEXT("trigger: Talk, when: \"$ok\""), TEXT("A: Hi. #line:g\n")))));
		const int32 Mark = Fixture.Mark();
		FName Reason;
		ASSERT_THAT(IsFalse(Fixture.Subsystem->QueryAvailable(TEXT("Talk"), {}, Reason)));
		ASSERT_THAT(AreEqual(FName(TEXT("when")), Reason));
		Fixture.SetFlag(TEXT("ok"), true);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->QueryAvailable(TEXT("Talk"), {}, Reason)));
		ASSERT_THAT(IsFalse(Fixture.Subsystem->QueryAvailable(TEXT("Nothing"), {}, Reason)));
		ASSERT_THAT(AreEqual(0, Fixture.TraceKinds(Mark).Num(), TEXT("no trace")));
		ASSERT_THAT(AreEqual(0, Fixture.Subsystem->NumLiveConversations()));
	}

	/** With meta(...) declared, tag keys and values are checked at import; without, tags are free. */
	TEST_METHOD(TagVocabulary)
	{
		const FDirLabConfigCompileResult Config = DirLabCompileDirectorConfig(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab.config\nmeta(name: emotion, values: \"calm, nervous\")\nmeta(name: gesture)\n")), TEXT("meta.director.ng"));
		ASSERT_THAT(IsTrue(Config.bOk));
		ASSERT_THAT(AreEqual(2, Config.Config.Metas.Num()));
		ASSERT_THAT(IsTrue(DirLabTest::Compile(TEXT("A [emotion=calm gesture=wave to=B]: Hi. #line:a\n-> Ok [short=Ok] #line:b\n"), FString(), TEXT("start"), Config.Config).bOk));
		const FDirLabCompileResult BadValue = DirLabTest::Compile(TEXT("A [emotion=angry]: Hi. #line:a\n"), FString(), TEXT("start"), Config.Config);
		ASSERT_THAT(IsFalse(BadValue.bOk));
		const FDirLabCompileResult Unknown = DirLabTest::Compile(TEXT("-> Ok [mood=x] #line:b\n"), FString(), TEXT("start"), Config.Config);
		ASSERT_THAT(IsFalse(Unknown.bOk, TEXT("option tags are checked too")));
		ASSERT_THAT(IsTrue(DirLabTest::Compile(TEXT("A [mood=x]: Hi. #line:a\n")).bOk, TEXT("no vocabulary: free tags")));
	}

	/** The default host's stager changes the player's input, damage and other pawns, and every handle undoes its own. */
	TEST_METHOD(DefaultStagerLayers)
	{
		FDirLabLifecycleTestFixture Fixture;
		APlayerController& Controller = Fixture.Spawner.SpawnActor<APlayerController>();
		ACharacter& Player = Fixture.Spawner.SpawnActor<ACharacter>();
		ACharacter& Other = Fixture.Spawner.SpawnActor<ACharacter>();
		Controller.Possess(&Player);
		ASSERT_THAT(IsTrue(Fixture.Spawner.GetWorld().GetFirstPlayerController() == &Controller));
		UDirLabDefaultHost* Host = NewObject<UDirLabDefaultHost>(Fixture.Subsystem);
		ASSERT_THAT(IsTrue(Host->GetListener() == &Player));
		FDirLabStagingRequest Scene;
		Scene.Input = EDirLabInputStage::None;
		Scene.bDamageOff = true;
		Scene.bHideOthers = true;
		FDirLabStagingRequest Overlay;
		Overlay.Input = EDirLabInputStage::Look;
		FDirLabStagingHandle A, B;
		ASSERT_THAT(IsTrue(Host->ApplyStaging(Scene, A) && Host->ApplyStaging(Overlay, B)));
		ASSERT_THAT(IsTrue(Controller.IsMoveInputIgnored() && Controller.IsLookInputIgnored()));
		ASSERT_THAT(IsFalse(Player.CanBeDamaged()));
		ASSERT_THAT(IsTrue(Other.IsHidden() && !Player.IsHidden()));
		Host->ReleaseStaging(A);
		ASSERT_THAT(IsTrue(Controller.IsMoveInputIgnored() && !Controller.IsLookInputIgnored(), TEXT("the overlay still holds move input")));
		ASSERT_THAT(IsTrue(Player.CanBeDamaged() && !Other.IsHidden()));
		Host->ReleaseStaging(B);
		ASSERT_THAT(IsFalse(Controller.IsMoveInputIgnored()));
		ASSERT_THAT(AreEqual(0, Host->NumLiveStagingForTest()));
	}

	/** A game host replaces the default host; the default host comes only when nobody registered. */
	TEST_METHOD(DefaultHostIsReplacedByAGameHost)
	{
		FDirLabLifecycleTestFixture Fixture;
		Fixture.Subsystem->ReleaseHostForTest();
		Fixture.Subsystem->RegisterDefaultHost();
		ASSERT_THAT(IsTrue(Fixture.Subsystem->IsUsingDefaultHost()));
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterHost(Fixture.HostInterface)));
		ASSERT_THAT(IsFalse(Fixture.Subsystem->IsUsingDefaultHost()));
		Fixture.Subsystem->RegisterDefaultHost();
		ASSERT_THAT(IsTrue(Fixture.Subsystem->GetHost() == Fixture.HostInterface.GetInterface(), TEXT("a registered game host stays")));
	}
};
#endif
