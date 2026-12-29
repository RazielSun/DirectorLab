// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"
#include "Support/DirLabTestPresenter.h"
#include "Support/DirLabTestUtils.h"

/*
 * Interrupting a running scene:
 * - the matrix state x (pause, suspend + resume, suspend + restart, skip); every cell runs the node's <<set>> and
 *   <<event>> exactly once, stages once and announces the start once, and finishes cleanly;
 * - an interruption ends the line on screen for presenters and the line views alike;
 * - a listener that chooses, stops or skips from inside an event does not reorder the events other listeners hear;
 * - a choice's default option is chosen when its time runs out.
 */
namespace FDirLabInterruptMatrixPrivate
{
	enum class EStop : uint8 { Delayed, Line, Choice, Waiting };
	enum class EOp : uint8 { Pause, SuspendResume, SuspendRestart, Skip };

	const TCHAR* StopName(EStop S) { static const TCHAR* N[] = {TEXT("Delayed"), TEXT("Line"), TEXT("Choice"), TEXT("Waiting")}; return N[static_cast<int32>(S)]; }
	const TCHAR* OpName(EOp O) { static const TCHAR* N[] = {TEXT("Pause"), TEXT("SuspendResume"), TEXT("SuspendRestart"), TEXT("Skip")}; return N[static_cast<int32>(O)]; }

	const TCHAR* Body = TEXT("<<set $n = $n + 1>>\n<<event E>>\nA: One. #line:a\n-> Go. #line:g\n    A: Two. #line:b\n<<wait 0.5>>\nA: Three. #line:c\n");

	/** A world subsystem (presenters are bound) with a FakeHost, the fact `n` (number) and the profile `cut`. */
	struct FWorld
	{
		FWorld()
		{
			Config = DirLabCompileDirectorConfig(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab.config\n")
				TEXT("director(min_line_seconds: 1, seconds_per_character: 0, line_padding: 0)\n")
				TEXT("fact(name: n, type: number)\ncut = profile(input: none, skippable: true)\n")), TEXT("matrix.director.ng")).Config;
			Fixture.Subsystem->GetDirector()->SetConfig(Config);
			Fixture.Subsystem->GetFactStore()->Configure(Config);
		}
		UDirLabConversation* Start(const FString& InBody, const FString& Args)
		{
			const FDirLabCompileResult Compiled = DirLabTest::Compile(InBody, Args, TEXT("start"), Config);
			return Compiled.bOk ? Fixture.Subsystem->StartScriptForTest(Compiled.Script, TEXT("start"), FDirLabTriggerRequest()) : nullptr;
		}
		void Tick(float Dt) { Fixture.Subsystem->AdvanceForTest(Dt); }
		FDirLabLifecycleTestFixture Fixture;
		FDirLabDirectorConfig Config;
	};

	struct FCell
	{
		explicit FCell(EStop InStop)
		{
			Host = Fx.Fixture.Host;
			Fx.Fixture.Subsystem->OnConversationStarted.AddLambda([this](UDirLabConversation*) { ++Started; });
			Conversation = Fx.Start(Body, InStop == EStop::Delayed ? TEXT("profile: cut, delay: 1") : TEXT("profile: cut"));
			if (!Conversation) return;
			if (InStop == EStop::Choice || InStop == EStop::Waiting) Fx.Tick(1.1f);
			if (InStop == EStop::Waiting) { Conversation->Choose(0); Fx.Tick(1.1f); }
		}

		void Apply(EOp Op)
		{
			switch (Op)
			{
			case EOp::Pause: Conversation->Pause(); Fx.Tick(0.3f); Conversation->Resume(); break;
			case EOp::SuspendResume: Conversation->Suspend(false); Fx.Tick(0.3f); Conversation->Resume(); break;
			case EOp::SuspendRestart: Conversation->Suspend(true); Fx.Tick(0.3f); Conversation->Resume(); break;
			case EOp::Skip: Conversation->RequestSkip(); break;
			}
		}

		void RunToEnd()
		{
			for (int32 Guard = 0; Guard < 200 && !Conversation->IsFinished(); ++Guard)
			{
				if (Conversation->GetState() == EDirLabConversationState::Choice) Conversation->Choose(0);
				Fx.Tick(0.25f);
			}
		}

		double N() { double Value = 0.0; Fx.Fixture.Subsystem->GetNumberFact(TEXT("n"), Value); return Value; }

		FWorld Fx;
		UDirLabFakeHost* Host = nullptr;
		UDirLabConversation* Conversation = nullptr;
		int32 Started = 0;
	};
}

using namespace FDirLabInterruptMatrixPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabInterruptMatrixSpec, "DirectorLab.Runtime.InterruptMatrix", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** Every state x operation runs the effects once, stages once, starts once and ends cleanly. */
	TEST_METHOD(EveryCellRunsEffectsOnce)
	{
		for (const EStop Stop : {EStop::Delayed, EStop::Line, EStop::Choice, EStop::Waiting})
		{
			for (const EOp Op : {EOp::Pause, EOp::SuspendResume, EOp::SuspendRestart, EOp::Skip})
			{
				const FString Cell = FString::Printf(TEXT("%s x %s"), StopName(Stop), OpName(Op));
				FCell C(Stop);
				ASSERT_THAT(IsTrue(C.Conversation != nullptr, *Cell));
				C.Apply(Op);
				C.RunToEnd();
				ASSERT_THAT(IsTrue(C.Conversation->IsFinished(), *(Cell + TEXT(": finished"))));
				const EDirLabEndReason Reason = C.Conversation->GetEndReason();
				ASSERT_THAT(IsTrue(Reason == EDirLabEndReason::Completed || Reason == EDirLabEndReason::Skipped, *(Cell + TEXT(": completed or skipped"))));
				ASSERT_THAT(IsNear(1.0, C.N(), 0.0001, *(Cell + TEXT(": <<set>> ran once"))));
				ASSERT_THAT(AreEqual(1, C.Host->Events.Num(), *(Cell + TEXT(": <<event>> ran once"))));
				ASSERT_THAT(AreEqual(1, C.Host->ApplyCalls, *(Cell + TEXT(": staged once"))));
				ASSERT_THAT(AreEqual(1, C.Started, *(Cell + TEXT(": started once"))));
				ASSERT_THAT(IsTrue(C.Host->IsAtBase() && C.Host->NumLiveHandles() == 0, *(Cell + TEXT(": staging released"))));
			}
		}
	}

	/** An interruption ends the line for presenters and line views together; a plain pause keeps it for both. */
	TEST_METHOD(InterruptionEndsTheLineEverywhere)
	{
		FCell C(EStop::Line);
		ASSERT_THAT(IsNotNull(C.Conversation));
		UDirLabSubsystem* Subsystem = C.Fx.Fixture.Subsystem;
		UDirLabTestPresenter* Presenter = NewObject<UDirLabTestPresenter>(Subsystem);
		ASSERT_THAT(IsTrue(Subsystem->RegisterPresenter(Presenter)));
		TArray<FDirLabLineView> Views;
		C.Conversation->Pause();
		Subsystem->GetActiveLineViews(Views);
		ASSERT_THAT(IsTrue(Views.Num() == 1 && !Presenter->Calls.Contains(TEXT("LineEnded:a")), TEXT("a paused line is still shown by both")));
		C.Conversation->Resume();
		C.Conversation->Suspend(false);
		Subsystem->GetActiveLineViews(Views);
		ASSERT_THAT(IsTrue(Views.IsEmpty() && Presenter->Calls.Contains(TEXT("LineEnded:a")), *FString::Join(Presenter->Calls, TEXT("|"))));
		C.Conversation->Resume();
		ASSERT_THAT(IsTrue(!Presenter->Calls.IsEmpty() && Presenter->Calls.Last() == TEXT("Line:a"), TEXT("presented again from its start")));
	}

	/** A listener that answers the choice inside the choice event: every listener hears it open before it closes. */
	TEST_METHOD(ChooseInsideTheChoiceEvent)
	{
		FCell C(EStop::Line);
		ASSERT_THAT(IsNotNull(C.Conversation));
		UDirLabSubsystem* Subsystem = C.Fx.Fixture.Subsystem;
		UDirLabTestPresenter* Presenter = NewObject<UDirLabTestPresenter>(Subsystem);
		ASSERT_THAT(IsTrue(Subsystem->RegisterPresenter(Presenter)));
		// Bound after the presenters: native listeners bound later hear first (the auto-advancing game code).
		Subsystem->OnChoiceStarted.AddLambda([](UDirLabConversation* Conversation, const TArray<FDirLabLineView>&) { Conversation->Choose(0); });
		C.Fx.Tick(1.1f);
		const int32 Opened = Presenter->Calls.IndexOfByKey(TEXT("Choice:1"));
		const int32 Closed = Presenter->Calls.IndexOfByKey(TEXT("ChoiceEnded"));
		ASSERT_THAT(IsTrue(Opened != INDEX_NONE && Closed != INDEX_NONE && Opened < Closed, *FString::Join(Presenter->Calls, TEXT("|"))));
		ASSERT_THAT(IsTrue(Presenter->Calls.Contains(TEXT("Line:b")), TEXT("the choice was made")));
	}

	/** The host stops a bark from OnLineStarted: the presenter hears the line before the conversation's end. */
	TEST_METHOD(StopInsideTheLineEvent)
	{
		FWorld Fx;
		UDirLabSubsystem* Subsystem = Fx.Fixture.Subsystem;
		UDirLabTestPresenter* Presenter = NewObject<UDirLabTestPresenter>(Subsystem);
		ASSERT_THAT(IsTrue(Subsystem->RegisterPresenter(Presenter)));
		Subsystem->OnLineStarted.AddLambda([](UDirLabConversation* Conversation, const FDirLabLineView&) { Conversation->Stop(); });
		UDirLabConversation* Bark = Fx.Start(TEXT("A: Bark. #line:a\n"), FString());
		ASSERT_THAT(IsTrue(Bark && Bark->IsFinished() && Bark->GetEndReason() == EDirLabEndReason::Cancelled));
		ASSERT_THAT(AreEqual(FString(TEXT("Started|Line:a|LineEnded:a|Ended")), FString::Join(Presenter->Calls, TEXT("|"))));
	}

	/** A line-end listener stops the scene: nothing after the line runs. */
	TEST_METHOD(StopInsideTheLineEndEvent)
	{
		FWorld Fx;
		Fx.Fixture.Subsystem->OnLineEnded.AddLambda([](UDirLabConversation* Conversation, FName, EDirLabLineEndReason) { Conversation->Stop(); });
		UDirLabConversation* Talk = Fx.Start(TEXT("A: One. #line:a\n<<event E>>\nA: Two. #line:b\n"), FString());
		ASSERT_THAT(IsNotNull(Talk));
		Fx.Tick(1.1f);
		ASSERT_THAT(IsTrue(Talk->IsFinished() && Talk->GetEndReason() == EDirLabEndReason::Cancelled));
		ASSERT_THAT(AreEqual(0, Fx.Fixture.Host->Events.Num()));
	}

	/** A restart that takes the other branch still skips the shared effect that already ran. */
	TEST_METHOD(RestartOnAnotherBranchRunsTheSharedEffectOnce)
	{
		FWorld Fx;
		auto N = [&Fx] { double Value = 0.0; Fx.Fixture.Subsystem->GetNumberFact(TEXT("n"), Value); return Value; };
		UDirLabConversation* Talk = Fx.Start(TEXT("A: Pick. #line:q\n-> Left. #line:l\n    A: L. #line:la\n-> Right. #line:r\n    A: R. #line:ra\n<<set $n = $n + 1>>\nA: After. #line:after\nA: End. #line:end\n"), TEXT("profile: cut"));
		ASSERT_THAT(IsNotNull(Talk));
		Fx.Tick(1.1f);
		ASSERT_THAT(IsTrue(Talk->Choose(0)));
		Fx.Tick(1.1f);
		ASSERT_THAT(IsTrue(Talk->GetLineView().LineId == FName(TEXT("after")), *Talk->GetLineView().LineId.ToString()));
		ASSERT_THAT(IsNear(1.0, N(), 0.0001));
		Talk->Suspend(true); Fx.Tick(0.3f); Talk->Resume();
		for (int32 Guard = 0; Guard < 200 && !Talk->IsFinished(); ++Guard)
		{
			if (Talk->GetState() == EDirLabConversationState::Choice) Talk->Choose(1);
			Fx.Tick(0.25f);
		}
		ASSERT_THAT(IsTrue(Talk->IsFinished() && Talk->GetEndReason() == EDirLabEndReason::Completed));
		ASSERT_THAT(IsNear(1.0, N(), 0.0001, TEXT("<<set>> ran once")));
	}

	/** `-> Text [default timeout=2]` - nobody chooses, the default option is taken after 2 seconds. */
	TEST_METHOD(ChoiceTimeoutTakesTheDefault)
	{
		FWorld Fx;
		UDirLabConversation* Talk = Fx.Start(TEXT("A: Well? #line:q\n-> Attack. #line:o1\n    A: Charge. #line:r1\n-> Wait. [default timeout=2] #line:o2\n    A: Hold. #line:r2\n"), FString());
		ASSERT_THAT(IsNotNull(Talk));
		Fx.Tick(1.1f);
		FDirLabChoiceView View;
		ASSERT_THAT(IsTrue(Talk->GetChoiceView(View)));
		ASSERT_THAT(IsTrue(View.DefaultOptionId == FName(TEXT("o2")) && FMath::IsNearlyEqual(View.TimeoutSeconds, 2.0f)));
		Fx.Tick(1.5f);
		ASSERT_THAT(IsTrue(Talk->GetState() == EDirLabConversationState::Choice, TEXT("still choosing")));
		Fx.Tick(0.6f);
		ASSERT_THAT(IsTrue(Talk->GetLineView().LineId == FName(TEXT("r2")), *Talk->GetLineView().LineId.ToString()));
	}

	/** A held timeout waits; released, the player gets the full window. */
	TEST_METHOD(HeldChoiceTimeoutGivesTheFullWindow)
	{
		FWorld Fx;
		UDirLabConversation* Talk = Fx.Start(TEXT("A: Well? #line:q\n-> Attack. #line:o1\n    A: Charge. #line:r1\n-> Wait. [default timeout=2] #line:o2\n    A: Hold. #line:r2\n"), FString());
		ASSERT_THAT(IsNotNull(Talk));
		Fx.Tick(1.1f);
		Talk->HoldChoiceTimeout(true);
		Fx.Tick(3.0f);
		ASSERT_THAT(IsTrue(Talk->GetState() == EDirLabConversationState::Choice, TEXT("held")));
		Talk->HoldChoiceTimeout(false);
		Fx.Tick(1.5f);
		ASSERT_THAT(IsTrue(Talk->GetState() == EDirLabConversationState::Choice, TEXT("a full window after the release")));
		Fx.Tick(0.6f);
		ASSERT_THAT(IsTrue(Talk->GetLineView().LineId == FName(TEXT("r2")), *Talk->GetLineView().LineId.ToString()));
	}

	/** A presenter registered while a choice is open is shown it. */
	TEST_METHOD(LatePresenterSeesTheOpenChoice)
	{
		FCell C(EStop::Choice);
		ASSERT_THAT(IsNotNull(C.Conversation));
		UDirLabSubsystem* Subsystem = C.Fx.Fixture.Subsystem;
		UDirLabTestPresenter* Presenter = NewObject<UDirLabTestPresenter>(Subsystem);
		ASSERT_THAT(IsTrue(Subsystem->RegisterPresenter(Presenter)));
		ASSERT_THAT(IsTrue(Presenter->Calls.Contains(TEXT("Choice:1")), *FString::Join(Presenter->Calls, TEXT("|"))));
	}
};
#endif
