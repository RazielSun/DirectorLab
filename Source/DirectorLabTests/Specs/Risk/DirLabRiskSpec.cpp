// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Blueprint/UserWidget.h"
#include "DirLabChoiceWidget.h"
#include "DirLabConversation.h"
#include "DirLabCore.h"
#include "DirLabDefaultHost.h"
#include "DirLabDirectorAsset.h"
#include "DirLabEnvironment.h"
#include "DirLabFunctionProvider.h"
#include "DirLabPersistentState.h"
#include "DirLabScriptAsset.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundSubmix.h"
#if WITH_EDITOR
#include "DirLabCook.h"
#endif
#include "DirLabSettings.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Engine/GameInstance.h"
#include "Features/IModularFeatures.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "LevelSequence.h"
#include "Lifecycle/DirLabFakeHost.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"
#include "MovieScene.h"
#include "MovieSceneMarkedFrame.h"
#include "Sound/SoundWave.h"
#include "Support/DirLabTestUtils.h"
#include "UObject/Package.h"
#include "Voice/DirLabFakeVoiceBackend.h"

/*
 * Regressions once found in a risk review: each spec reproduces one.
 * Network and split-screen modes run in DirectorLab.Net.*.
 */
namespace FDirLabRiskSpecPrivate
{
	class FRiskProvider final : public IDirLabFunctionProvider
	{
	public:
		bool bChangedSignature = false;
		virtual FName GetProviderId() const override { return TEXT("RiskTest"); }
		virtual int32 GetProviderVersion() const override { return 1; }
		virtual void GetEnums(TArray<TPair<FName, TArray<FName>>>& Out) const override {}
		virtual void GetFunctions(TArray<FDirLabFunctionSignature>& Out) const override
		{
			FDirLabFunctionSignature& Probe = Out.AddDefaulted_GetRef();
			Probe.Name = TEXT("probe");
			Probe.Result = FNodeLangTypeDesc::Of(bChangedSignature ? ENodeLangExprType::Number : ENodeLangExprType::Bool);
		}
	};

	/** Replaces the registered function providers for one spec and puts the originals back. */
	class FProviderScope
	{
	public:
		FProviderScope()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			Saved = Features.GetModularFeatureImplementations<IDirLabFunctionProvider>(IDirLabFunctionProvider::GetModularFeatureName());
			for (IDirLabFunctionProvider* Provider : Saved) Features.UnregisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
		}
		~FProviderScope()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			for (IDirLabFunctionProvider* Provider : Registered) Features.UnregisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
			for (IDirLabFunctionProvider* Provider : Saved) Features.RegisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
		}
		void Register(IDirLabFunctionProvider& Provider) { IModularFeatures::Get().RegisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), &Provider); Registered.Add(&Provider); }
		void Unregister(IDirLabFunctionProvider& Provider) { IModularFeatures::Get().UnregisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), &Provider); Registered.Remove(&Provider); }
	private:
		TArray<IDirLabFunctionProvider*> Saved;
		TArray<IDirLabFunctionProvider*> Registered;
	};

	FDirLabDirectorConfig Config(const FString& Body)
	{
		return DirLabCompileDirectorConfig(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab.config\n") + Body), TEXT("risk.director.ng")).Config;
	}

	FDirLabCompileResult Screenplay(const FDirLabDirectorConfig& InConfig, const FString& Nodes)
	{
		return DirLabCompileScreenplay(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab\n") + Nodes), TEXT("risk.dlg.ng"), InConfig);
	}

	/** Installed content as a game gets it: a director asset and one script asset, checked by InstallAssets. */
	struct FInstalled
	{
		UDirLabDirectorAsset* Director = nullptr;
		UDirLabScriptAsset* Script = nullptr;
		bool bOk = false;
	};

	FInstalled MakeAssets(UObject* Outer, const FDirLabDirectorConfig& InConfig, const FString& Nodes)
	{
		FInstalled Out;
		const FDirLabCompileResult Compiled = Screenplay(InConfig, Nodes);
		if (!Compiled.bOk) return Out;
		Out.Director = NewObject<UDirLabDirectorAsset>(Outer);
		Out.Director->Config = InConfig;
		FNodeLangEnvironment Environment;
		TArray<FNodeLangDiagnostic> Diagnostics;
		if (!DirLabBuildEnvironment(InConfig, Environment, Out.Director->EnvironmentInfo, Diagnostics)) return Out;
		Out.Script = NewObject<UDirLabScriptAsset>(Outer, TEXT("RiskScript"));
		Out.Script->Script = Compiled.Script;
		Out.Script->EnvironmentInfo = Compiled.EnvironmentInfo;
		Out.Script->RebuildSnapshot();
		Out.bOk = true;
		return Out;
	}

	ULevelSequence* MakeSequence()
	{
		ULevelSequence* Sequence = NewObject<ULevelSequence>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), ULevelSequence::StaticClass(), TEXT("DirLabRiskSequence")));
		Sequence->Initialize();
		UMovieScene* MovieScene = Sequence->GetMovieScene();
		MovieScene->SetDisplayRate(FFrameRate(30, 1));
		const FFrameRate Tick = MovieScene->GetTickResolution();
		MovieScene->SetPlaybackRange(FFrameNumber(0), Tick.AsFrameNumber(3.0).Value);
		const TCHAR* Labels[] = { TEXT("A"), TEXT("B"), TEXT("C") };
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Labels); ++Index)
		{
			FMovieSceneMarkedFrame Mark(Tick.AsFrameNumber(static_cast<double>(Index)));
			Mark.Label = Labels[Index];
			MovieScene->AddMarkedFrame(Mark);
		}
		return Sequence;
	}

	bool HasTrace(const UDirLabDirector* Director, EDirLabTraceKind Kind, FName Node, FName Reason)
	{
		TArray<FDirLabTraceEntry> Trace;
		Director->GetTrace(Trace);
		return Trace.ContainsByPredicate([&](const FDirLabTraceEntry& E) { return E.Kind == Kind && E.Rule.Node == Node && (Reason.IsNone() || E.Reason == Reason); });
	}
}

using namespace FDirLabRiskSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabRiskSpec, "DirectorLab.Risk", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** A game host that registers mid-scene must not inherit the default host's staging handle. */
	TEST_METHOD(R1_HostSwapReleasesOnTheHostThatStaged)
	{
		FDirLabLifecycleTestFixture Fixture;
		APlayerController& Controller = Fixture.Spawner.SpawnActor<APlayerController>();
		ACharacter& Player = Fixture.Spawner.SpawnActor<ACharacter>();
		Controller.Possess(&Player);
		Fixture.Subsystem->ReleaseHostForTest();
		Fixture.Subsystem->RegisterDefaultHost();
		UDirLabConversation* Scene = Fixture.Start(TEXT("A: One. #line:a\nA: Two. #line:b\n"));
		ASSERT_THAT(IsNotNull(Scene));
		ASSERT_THAT(IsTrue(Controller.IsMoveInputIgnored(), TEXT("the default host staged the scene")));
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterHost(Fixture.HostInterface)));
		Scene->Stop();
		ASSERT_THAT(IsFalse(Controller.IsMoveInputIgnored(), TEXT("released on the default host that staged it")));
		ASSERT_THAT(AreEqual(0, Fixture.Host->UnknownReleaseCalls, TEXT("the game host never gets a handle it did not issue")));
	}

	/** Two conversations open a choice at once; the second is shown when the first closes. */
	TEST_METHOD(R2_SecondChoiceIsShownWhenTheFirstCloses)
	{
		FDirLabLifecycleTestFixture Fixture;
		UDirLabChoiceWidget* Widget = CreateWidget<UDirLabChoiceWidget>(&Fixture.Spawner.GetWorld());
		ASSERT_THAT(IsNotNull(Widget));
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterPresenter(Widget)));
		const FString Body = TEXT("-> Yes. #line:y\n-> No. #line:n\n");
		UDirLabConversation* First = Fixture.Start(Body);
		UDirLabConversation* Second = Fixture.Start(Body);
		ASSERT_THAT(IsTrue(First && Second && First->GetState() == EDirLabConversationState::Choice && Second->GetState() == EDirLabConversationState::Choice));
		ASSERT_THAT(IsTrue(Widget->GetChoice().Conversation.Get() == First, TEXT("the first open choice owns the widget")));
		ASSERT_THAT(IsTrue(Widget->ChooseNumber(1)));
		ASSERT_THAT(IsTrue(Widget->IsChoiceOpen(), TEXT("the waiting choice opens when the first closes")));
		ASSERT_THAT(IsTrue(Widget->GetChoice().Conversation.Get() == Second));
		ASSERT_THAT(IsTrue(Widget->ChooseNumber(2)));
		ASSERT_THAT(IsFalse(Widget->IsChoiceOpen()));
		ASSERT_THAT(IsTrue(Second->IsFinished()));
	}

	/** A once-scene that went Delayed -> Stale never presented anything; it must not be consumed. */
	TEST_METHOD(R3_StaleSceneDoesNotBurnOnce)
	{
		FDirLabDirectorFixture Fixture(TEXT(""));
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("o"), FDirLabDirectorFixture::Node(TEXT("late"), TEXT("trigger: T, once: true, delay: 5, expire: 1"), TEXT("A: Hi. #line:h\n")))));
		Fixture.Trigger(TEXT("T"));
		Fixture.Tick(0.5f, 4);
		ASSERT_THAT(IsTrue(HasTrace(Fixture.Director, EDirLabTraceKind::End, TEXT("late"), TEXT("Stale")), TEXT("the delayed scene went stale")));
		ASSERT_THAT(AreEqual(0, Fixture.Director->GetPlays(Fixture.RuleId(TEXT("o"), TEXT("late"))), TEXT("nothing was presented: not a play")));
		Fixture.Tick(0.5f, 20);
		FName Reason;
		ASSERT_THAT(IsTrue(Fixture.Subsystem->QueryAvailable(TEXT("T"), {}, Reason), *(TEXT("available again, rejected by: ") + Reason.ToString())));
	}

	/** A save taken while a once-scene is still playing does not record it as consumed (it replays after a load). */
	TEST_METHOD(R3_SaveMidSceneDoesNotConsumeOnce)
	{
		FDirLabDirectorFixture Fixture(TEXT(""));
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("o"), FDirLabDirectorFixture::Node(TEXT("story"), TEXT("trigger: T, once: true"), TEXT("A: One. #line:a\nA: Two. #line:b\n")))));
		Fixture.Trigger(TEXT("T"));
		Fixture.Tick(0.5f, 1);
		ASSERT_THAT(AreEqual(1, Fixture.Subsystem->NumLiveConversations()));
		const FString Identity = Fixture.RuleId(TEXT("o"), TEXT("story"));
		const FDirLabSaveState Mid = Fixture.Subsystem->CaptureSaveState();
		const FDirLabRuleCounter* MidCounter = Mid.RuleCounters.FindByPredicate([&Identity](const FDirLabRuleCounter& C) { return C.Identity == Identity; });
		ASSERT_THAT(IsTrue(!MidCounter || !MidCounter->bOnceConsumed, TEXT("a scene still playing is not consumed in a save")));
		Fixture.RunToIdle();
		const FDirLabSaveState After = Fixture.Subsystem->CaptureSaveState();
		const FDirLabRuleCounter* AfterCounter = After.RuleCounters.FindByPredicate([&Identity](const FDirLabRuleCounter& C) { return C.Identity == Identity; });
		ASSERT_THAT(IsTrue(AfterCounter && AfterCounter->bOnceConsumed, TEXT("a finished scene is consumed")));
	}

	/** A limited scene waiting for its delay is not started a second time ("pending"), and nothing is consumed yet. */
	TEST_METHOD(R3_DelayedOnceSceneIsNotStartedTwice)
	{
		FDirLabDirectorFixture Fixture(TEXT(""));
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("o"), FDirLabDirectorFixture::Node(TEXT("late"), TEXT("trigger: T, once: true, delay: 2"), TEXT("A: Hi. #line:h\n")))));
		Fixture.Trigger(TEXT("T"));
		Fixture.Tick(0.5f);
		Fixture.Trigger(TEXT("T"));
		Fixture.Tick(0.5f);
		ASSERT_THAT(AreEqual(1, Fixture.Subsystem->NumLiveConversations()));
		ASSERT_THAT(IsTrue(HasTrace(Fixture.Director, EDirLabTraceKind::Reject, TEXT("late"), TEXT("pending"))));
		ASSERT_THAT(AreEqual(0, Fixture.Director->GetPlays(Fixture.RuleId(TEXT("o"), TEXT("late")))));
		Fixture.Tick(0.5f, 4);
		ASSERT_THAT(AreEqual(1, Fixture.Director->GetPlays(Fixture.RuleId(TEXT("o"), TEXT("late"))), TEXT("committed by its first line")));
	}

	/** "is it safe to save" - not while a presented scene still has sets or events ahead; yes before and after. */
	TEST_METHOD(R3_IsSafeToSave)
	{
		FDirLabDirectorFixture Fixture(TEXT(""));
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fixture.Subsystem);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterHost(Host->AsInterface())));
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("o"), FDirLabDirectorFixture::Node(TEXT("story"), TEXT("trigger: T, once: true"),
			TEXT("A: One. #line:a\n<<set $ok = true>>\n<<event Story.Done>>\nA: Two. #line:b\n")))));
		FString Rule;
		ASSERT_THAT(IsTrue(Fixture.Subsystem->IsSafeToSave(Rule)));
		Fixture.Trigger(TEXT("T"));
		Fixture.Tick(0.5f);
		ASSERT_THAT(IsFalse(Fixture.Subsystem->IsSafeToSave(Rule), TEXT("the scene's set and event are still ahead")));
		ASSERT_THAT(IsTrue(Rule.EndsWith(TEXT(":story")), *Rule));
		Fixture.Tick(0.5f, 2);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->IsSafeToSave(Rule), TEXT("only lines are left")));
		Fixture.RunToIdle();
		ASSERT_THAT(IsTrue(Fixture.Subsystem->IsSafeToSave(Rule)));
	}

	/** Persistent facts survive the world (OpenLevel) through the game instance state and come back on install. */
	TEST_METHOD(R4_PersistentFactsCarryToTheNextWorld)
	{
		const FDirLabDirectorConfig C = Config(TEXT("fact(name: flag, type: bool, persist: true)\nA = speaker(display: \"A\")\n"));
		UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
		UDirLabPersistentState* Persistent = NewObject<UDirLabPersistentState>(GameInstance);
		const FString Nodes = TEXT("start = node(trigger: T) \"\"\"\nA: Hi. #line:a\n\"\"\"\n");
		{
			FActorTestSpawner First;
			UDirLabSubsystem* Subsystem = First.GetWorld().GetSubsystem<UDirLabSubsystem>();
			Subsystem->ReleaseHostForTest();
			Subsystem->SetPersistentStateForTest(Persistent);
			const FInstalled Assets = MakeAssets(Subsystem, C, Nodes);
			ASSERT_THAT(IsTrue(Assets.bOk && Subsystem->InstallAssets(Assets.Director, {Assets.Script}, 4)));
			ASSERT_THAT(IsTrue(Subsystem->SetBoolFact(TEXT("flag"), true)));
			Subsystem->Deinitialize();  // what OpenLevel does to the old world
		}
		ASSERT_THAT(IsTrue(Persistent->HasPendingState(), TEXT("the old world left its state")));
		FActorTestSpawner Second;
		UDirLabSubsystem* Next = Second.GetWorld().GetSubsystem<UDirLabSubsystem>();
		Next->ReleaseHostForTest();
		Next->SetPersistentStateForTest(Persistent);
		const FInstalled Assets = MakeAssets(Next, C, Nodes);
		ASSERT_THAT(IsTrue(Assets.bOk && Next->InstallAssets(Assets.Director, {Assets.Script}, 4)));
		bool bFlag = false;
		ASSERT_THAT(IsTrue(Next->GetBoolFact(TEXT("flag"), bFlag) && bFlag, TEXT("the persistent fact is back")));
		ASSERT_THAT(IsFalse(Persistent->HasPendingState()));
		Next->Deinitialize();
	}

	/** ApplySaveState before the assets are installed is kept and applied by InstallAssets (it used to drop everything). */
	TEST_METHOD(R4_EarlyApplyIsBufferedUntilInstall)
	{
		const FDirLabDirectorConfig C = Config(TEXT("fact(name: flag, type: bool, persist: true)\nA = speaker(display: \"A\")\n"));
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		const FInstalled Assets = MakeAssets(Subsystem, C, TEXT("start = node(trigger: T) \"\"\"\nA: Hi. #line:a\n\"\"\"\n"));
		ASSERT_THAT(IsTrue(Assets.bOk));
		FDirLabSaveState Saved;
		FDirLabFact& Fact = Saved.PersistentFacts.AddDefaulted_GetRef();
		Fact.Key = TEXT("flag");
		Fact.Value = FDirLabFactValue::MakeBool(true);
		Fact.bPersist = true;
		FString Error;
		ASSERT_THAT(IsTrue(Subsystem->ApplySaveState(Saved, Error), *Error));
		ASSERT_THAT(IsTrue(Subsystem->InstallAssets(Assets.Director, {Assets.Script}, 4)));
		bool bFlag = false;
		ASSERT_THAT(IsTrue(Subsystem->GetBoolFact(TEXT("flag"), bFlag) && bFlag, TEXT("the early save is applied once the assets are installed")));
	}

	/** The runtime checks expressions against the environment it runs now, not against their own hash. */
	TEST_METHOD(R10_ProviderChangeIsDetectedAtRuntime)
	{
		FProviderScope Scope;
		FRiskProvider Before;
		Scope.Register(Before);
		const FDirLabDirectorConfig C = Config(TEXT("fact(name: ok, type: bool)\n"));
		const FDirLabCompileResult Compiled = Screenplay(C, TEXT("start = node(when: \"$ok == false\") \"\"\"\nA: Hi. #line:a\n\"\"\"\n"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		Subsystem->GetDirector()->SetConfig(C);
		Subsystem->GetFactStore()->Configure(C);
		FNodeLangExprValue Value;
		int32 ErrorOffset = INDEX_NONE;
		const FNodeLangExpr& When = Compiled.Script.Nodes[0].Rules.When;
		ASSERT_THAT(IsTrue(Subsystem->EvaluateExpression(When, Compiled.EnvironmentRoles, nullptr, FDirLabRuleId(), Value, ErrorOffset) == ENodeLangEvalStatus::Ok));
		Scope.Unregister(Before);
		FRiskProvider After;
		After.bChangedSignature = true;
		Scope.Register(After);
		ASSERT_THAT(IsTrue(Subsystem->EvaluateExpression(When, Compiled.EnvironmentRoles, nullptr, FDirLabRuleId(), Value, ErrorOffset) == ENodeLangEvalStatus::BadProgram,
			TEXT("compiled for the old provider: refused")));
	}

	/** An expression that is written but not runnable is an error, never "always true". */
	TEST_METHOD(R10_InvalidExpressionIsNotTrue)
	{
		FDirLabDirectorFixture Fixture(TEXT(""));
		FNodeLangExpr Broken;
		Broken.Source = TEXT("$ok");
		FNodeLangExprValue Value;
		int32 ErrorOffset = INDEX_NONE;
		const ENodeLangEvalStatus Status = Fixture.Subsystem->EvaluateExpression(Broken, {}, nullptr, FDirLabRuleId(), Value, ErrorOffset);
		ASSERT_THAT(IsFalse(Status == ENodeLangEvalStatus::Ok && Value.Type == ENodeLangExprType::Bool && Value.B));
		const FDirLabCompileResult Compiled = Screenplay(Fixture.Config, FDirLabDirectorFixture::Node(TEXT("gated"), TEXT("trigger: T, when: \"$ok\""), TEXT("A: Hi. #line:g\n")));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		FDirLabScript Script = Compiled.Script;
		Script.Nodes[0].Rules.When = Broken;
		Fixture.Director->RegisterScript(FSoftObjectPath(TEXT("/Test/broken.broken")), Script, nullptr);
		Fixture.Trigger(TEXT("T"));
		Fixture.Tick();
		ASSERT_THAT(AreEqual(0, Fixture.Subsystem->NumLiveConversations(), TEXT("a broken `when` does not let the rule through")));
	}

	/** Holding skip skips the scene on screen, never one suspended under an interruption. */
	TEST_METHOD(R11_SkipHoldIgnoresASuspendedScene)
	{
		FDirLabDirectorFixture Fixture(TEXT("blocking = profile(input: none, skippable: true, skip_hold: 0.25)\n"));
		ASSERT_THAT(IsTrue(Fixture.IsValid()));
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fixture.Subsystem);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterHost(Host->AsInterface())));
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("s"),
			FDirLabDirectorFixture::Node(TEXT("low"), TEXT("trigger: Low, priority: 1, interrupt: resume, profile: blocking"), TEXT("A: Low one. #line:l1\n<<event Low.Done>>\nA: Low two. #line:l2\n"))
			+ FDirLabDirectorFixture::Node(TEXT("high"), TEXT("trigger: High, priority: 10"), TEXT("B: High one. #line:h1\nB: High two. #line:h2\n")))));
		Fixture.Trigger(TEXT("Low"));
		Fixture.Tick(0.25f);
		Fixture.Trigger(TEXT("High"));
		Fixture.Tick(0.25f);
		ASSERT_THAT(IsTrue(HasTrace(Fixture.Director, EDirLabTraceKind::Interrupt, TEXT("low"), NAME_None), TEXT("the high scene interrupted the low one")));
		Fixture.Subsystem->BeginSkipHold();
		Fixture.Tick(0.25f, 2);
		Fixture.Subsystem->EndSkipHold();
		ASSERT_THAT(IsFalse(Host->Events.Contains(TEXT("Low.Done")), TEXT("the suspended scene was not fast-forwarded")));
		ASSERT_THAT(AreEqual(2, Fixture.Subsystem->NumLiveConversations(), TEXT("both scenes are still alive")));
	}

	/** <<sequence>> resolves through the script's sequence table (a renamed asset keeps working). */
	TEST_METHOD(R12_SequenceResolvesThroughTheScriptTable)
	{
		FDirLabLifecycleTestFixture Fixture;
		ULevelSequence* Sequence = MakeSequence();
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("<<sequence /Game/Renamed/LS_Old.LS_Old marker=A to=B wait=true>>\nA: After. #line:a\n"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabScriptAsset* Asset = NewObject<UDirLabScriptAsset>(Fixture.Subsystem);
		Asset->Script = Compiled.Script;
		Asset->EnvironmentInfo = Compiled.EnvironmentInfo;
		Asset->Sequences.Add(FSoftObjectPath(TEXT("/Game/Renamed/LS_Old.LS_Old")), Sequence);
		Asset->RebuildSnapshot();
		UDirLabConversation* Conversation = Fixture.Subsystem->StartDialogue(Asset, TEXT("start"));
		ASSERT_THAT(IsNotNull(Conversation));
		ASSERT_THAT(IsTrue(Conversation->GetState() == EDirLabConversationState::Sequence, TEXT("the shot plays from the table's reference")));
		// The scene holds its own shot while it plays and lets it go when it ends.
		ASSERT_THAT(AreEqual(1, Conversation->GetHeldSequenceCountForTest()));
		Conversation->Stop();
		ASSERT_THAT(AreEqual(0, Conversation->GetHeldSequenceCountForTest()));
		ASSERT_THAT(IsFalse(Fixture.Subsystem->HasSequencePreloadForTest(), TEXT("nothing is preloaded for the whole world")));
	}

	/** The importer's text-keyed table wins (a rename or the cook rewrites path keys, never the text). */
	TEST_METHOD(R12_SequenceResolvesByTheTextAsWritten)
	{
		FDirLabLifecycleTestFixture Fixture;
		ULevelSequence* Sequence = MakeSequence();
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("<<sequence /Game/Old/LS_Shot.LS_Shot marker=A to=B wait=true>>\nA: After. #line:a\n"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabScriptAsset* Asset = NewObject<UDirLabScriptAsset>(Fixture.Subsystem);
		Asset->Script = Compiled.Script;
		Asset->EnvironmentInfo = Compiled.EnvironmentInfo;
		Asset->SequenceRefs.Add(TEXT("/Game/Old/LS_Shot.LS_Shot"), Sequence);
		Asset->RebuildSnapshot();
		UDirLabConversation* Conversation = Fixture.Subsystem->StartDialogue(Asset, TEXT("start"));
		ASSERT_THAT(IsTrue(Conversation && Conversation->GetState() == EDirLabConversationState::Sequence));
		Conversation->Stop();
	}

#if WITH_EDITOR
	/** The cook delegate adds the voice routing assets of DirLabSettings (only soft references reach them). */
	TEST_METHOD(R12_CookAddsVoiceRouting)
	{
		UDirLabSettings* Settings = NewObject<UDirLabSettings>(GetTransientPackage());
		Settings->RadioSubmix = TSoftObjectPtr<USoundSubmixBase>(FSoftObjectPath(TEXT("/Game/Audio/SM_Radio.SM_Radio")));
		Settings->BarkAttenuation = TSoftObjectPtr<USoundAttenuation>(FSoftObjectPath(TEXT("/Game/Audio/SA_Bark.SA_Bark")));
		Settings->ChannelConcurrency.Add(TEXT("bark"), TSoftObjectPtr<USoundConcurrency>(FSoftObjectPath(TEXT("/Game/Audio/SC_Bark.SC_Bark"))));
		TArray<FName> Packages;
		DirLabCollectCookPackages(*Settings, Packages);
		ASSERT_THAT(IsTrue(Packages.Contains(FName(TEXT("/Game/Audio/SM_Radio")))));
		ASSERT_THAT(IsTrue(Packages.Contains(FName(TEXT("/Game/Audio/SA_Bark")))));
		ASSERT_THAT(IsTrue(Packages.Contains(FName(TEXT("/Game/Audio/SC_Bark")))));
	}
#endif

	/** A scene's voice is pinned while it plays and released (into the LRU) when it ends. */
	TEST_METHOD(R15_SceneVoiceIsReleasedAtTheEnd)
	{
		FActorTestSpawner Spawner;
		UDirLabSubsystem* Subsystem = Spawner.GetWorld().GetSubsystem<UDirLabSubsystem>();
		Subsystem->ReleaseHostForTest();
		Subsystem->ConfigureForTest();
		FDirLabFakeVoiceBackend Backend;
		Subsystem->SetVoiceLoadBackendForTest(&Backend);
		Subsystem->SetVoicePreloadForTest(EDirLabVoicePreload::OnTrigger);
		UDirLabScriptAsset* Asset = NewObject<UDirLabScriptAsset>(Subsystem);
		for (const TCHAR* Line : { TEXT("a"), TEXT("b") })
		{
			FDirLabVoiceEntry& Entry = Asset->Voice.AddDefaulted_GetRef();
			Entry.LineId = Line;
			Entry.Culture = FInternationalization::Get().GetCurrentCulture()->GetName();
			Entry.Sound = NewObject<USoundWave>(Subsystem, *(FString(TEXT("RiskPin_")) + Line));
		}
		Subsystem->InstallVoiceAssetForTest(Asset);
		const FName Lines[] = { TEXT("a") };
		Subsystem->PreloadVoiceAsset(Asset, Lines);
		ASSERT_THAT(AreEqual(1, Backend.NumLiveLoads(), TEXT("only the scene's line")));
		ASSERT_THAT(AreEqual(1, Subsystem->GetVoicePinnedCountForTest()));
		Subsystem->ReleaseVoiceAsset(Asset, Lines);
		ASSERT_THAT(AreEqual(0, Subsystem->GetVoicePinnedCountForTest()));
		ASSERT_THAT(AreEqual(0, Backend.NumLiveLoads(), TEXT("a load nobody waits for any more is cancelled")));
		Subsystem->Deinitialize();
	}

	/** Every Error end is logged with the rule and the step (not only traced). */
	TEST_METHOD(R13_ErrorEndIsLogged)
	{
		FDirLabLifecycleTestFixture Fixture;
		TestRunner->AddExpectedMessage(TEXT("ended with Error"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
		UDirLabConversation* Conversation = Fixture.Start(TEXT("<<sequence /Game/Missing/LS_None.LS_None marker=A to=B>>\nA: Never. #line:a\n"));
		ASSERT_THAT(IsTrue(!Conversation || (Conversation->IsFinished() && Conversation->GetEndReason() == EDirLabEndReason::Error)));
	}

	/** A role actor unloaded by streaming (EndPlay without Destroyed) ends the scene like a destroyed one. */
	TEST_METHOD(R14_EndPlayEndsTheScene)
	{
		FDirLabLifecycleTestFixture Fixture;
		AActor& Speaker = Fixture.Spawner.SpawnActor<AActor>();
		if (!Speaker.HasActorBegunPlay()) Speaker.DispatchBeginPlay();  // a streamed-in level's actor has begun play
		ASSERT_THAT(IsTrue(Speaker.HasActorBegunPlay()));
		FDirLabTriggerRequest Request;
		Request.Roles.Add(TEXT("A"), &Speaker);
		UDirLabConversation* Conversation = Fixture.Start(TEXT("A: One. #line:a\nA: Two. #line:b\n"), TEXT("roles: \"A\""), Request);
		ASSERT_THAT(IsNotNull(Conversation));
		Speaker.RouteEndPlay(EEndPlayReason::RemovedFromWorld);
		ASSERT_THAT(IsTrue(Conversation->IsFinished() && Conversation->GetEndReason() == EDirLabEndReason::SpeakerLost));
	}

	/** Voice preload loads the current culture only. */
	TEST_METHOD(R15_VoicePreloadIsCurrentCultureOnly)
	{
		FActorTestSpawner Spawner;
		UDirLabSubsystem* Subsystem = Spawner.GetWorld().GetSubsystem<UDirLabSubsystem>();
		Subsystem->ReleaseHostForTest();
		Subsystem->ConfigureForTest();
		FDirLabFakeVoiceBackend Backend;
		Subsystem->SetVoiceLoadBackendForTest(&Backend);
		UDirLabScriptAsset* Asset = NewObject<UDirLabScriptAsset>(Subsystem);
		const FString Current = FInternationalization::Get().GetCurrentCulture()->GetName();
		for (const FString& Culture : { Current, FString(TEXT("zz-ZZ")) })
		{
			FDirLabVoiceEntry& Entry = Asset->Voice.AddDefaulted_GetRef();
			Entry.LineId = TEXT("a");
			Entry.Culture = Culture;
			Entry.Sound = NewObject<USoundWave>(Subsystem, *(TEXT("RiskWave_") + Culture.Replace(TEXT("-"), TEXT("_"))));
		}
		Subsystem->SetVoicePreloadForTest(EDirLabVoicePreload::OnTrigger);
		Subsystem->InstallVoiceAssetForTest(Asset);
		Subsystem->PreloadVoiceAsset(Asset);
		ASSERT_THAT(AreEqual(1, Backend.NumLiveLoads(), *FString::Printf(TEXT("only %s is loaded"), *Current)));
		Subsystem->Deinitialize();
	}
};
#endif
