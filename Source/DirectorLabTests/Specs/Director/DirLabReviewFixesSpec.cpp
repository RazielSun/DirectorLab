// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Components/ActorTestSpawner.h"
#include "DirLabConversation.h"
#include "DirLabDirectorAsset.h"
#include "DirLabEnvironment.h"
#include "DirLabPersistentState.h"
#include "DirLabScriptAsset.h"
#include "DirLabSettings.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Character.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Lifecycle/DirLabFakeHost.h"
#include "Support/DirLabTestUtils.h"
#include "UObject/Package.h"

/*
 * Origin from the speaker, RoleSpeakerIds through TriggerWithRoles, localized
 * speaker names, save size, new game, category switch, QueryAvailable asks the channel.
 */
namespace FDirLabReviewFixesPrivate
{
	using F = FDirLabDirectorFixture;

	bool HasReject(F& Fx, const TCHAR* Node, const TCHAR* Reason)
	{
		return Fx.TraceKinds().Contains(FString::Printf(TEXT("Reject:%s:%s"), Node, Reason));
	}
}

using namespace FDirLabReviewFixesPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabReviewFixesSpec, "DirectorLab.Director.ReviewFixes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** A trigger without an origin is heard from its speaker's actor, never from the world origin. */
	TEST_METHOD(HearingFromTheSpeaker)
	{
		FActorTestSpawner Spawner;
		ACharacter& Near = Spawner.SpawnActor<ACharacter>();
		ACharacter& Far = Spawner.SpawnActor<ACharacter>();
		Near.SetActorLocation(FVector(950.0, 0.0, 0.0));
		Far.SetActorLocation(FVector(5000.0, 0.0, 0.0));
		F Fx(TEXT("ch = channel(slots: 2, hear: 200)\n"));
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fx.Subsystem);
		ASSERT_THAT(IsTrue(Fx.Subsystem->RegisterHost(Host->AsInterface())));
		Fx.Director->ListenerLocation = [](FVector& Out) { Out = FVector(1000.0, 0.0, 0.0); return true; };
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("bark"), TEXT("trigger: T, roles: \"Unit\", channel: ch"), TEXT("Unit: Here. #line:h\n")))));
		for (ACharacter* Unit : {&Near, &Far})
		{
			FDirLabTriggerRequest Request;
			Request.Concept = TEXT("T");
			Request.Roles.Add(TEXT("Unit"), Unit);
			Fx.Subsystem->EnqueueTrigger(Request);
			Fx.Tick(0.1f);
		}
		const TArray<FString> Trace = Fx.TraceKinds();
		ASSERT_THAT(IsTrue(Trace.Num() >= 2 && Trace[0] == TEXT("Start:bark") && Trace[1] == TEXT("Reject:bark:hearing"), *F::Join(Trace)));
	}

	/** TriggerWithRoles passes RoleSpeakerIds: the role speaks as the named speaker (its cooldown applies to it). */
	TEST_METHOD(TriggerWithRolesSpeakerIds)
	{
		F Fx(TEXT("Rook = speaker(display: \"Rook\")\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("bark"), TEXT("trigger: T, roles: \"Unit\", speaker_cooldown: 30"), TEXT("Unit: Here. #line:h\n")))));
		TMap<FName, AActor*> NoActors;
		Fx.Subsystem->TriggerWithRoles(TEXT("T"), NoActors, FTransform::Identity, {{TEXT("Unit"), TEXT("Rook")}});
		Fx.RunToIdle();
		Fx.Subsystem->TriggerWithRoles(TEXT("T"), NoActors, FTransform::Identity, {{TEXT("Unit"), TEXT("Rook")}});
		Fx.Tick();
		ASSERT_THAT(IsTrue(HasReject(Fx, TEXT("bark"), TEXT("speaker_cooldown")), *F::Join(Fx.TraceKinds())));
	}

	/** A category switched off in the settings is never started. */
	TEST_METHOD(CategorySwitchedOff)
	{
		UDirLabSettings* Settings = GetMutableDefault<UDirLabSettings>();
		const TMap<FName, bool> Saved = Settings->CategoryEnablement;
		Settings->CategoryEnablement.Add(TEXT("ambient"), false);
		F Fx(TEXT(""));
		const bool bAdded = Fx.AddScript(TEXT("s"), F::Node(TEXT("idle"), TEXT("trigger: T, category: ambient"), TEXT("A: Hm. #line:a\n")));
		Fx.Trigger(TEXT("T"));
		Fx.Tick();
		const bool bRejected = HasReject(Fx, TEXT("idle"), TEXT("category_disabled"));
		Settings->CategoryEnablement = Saved;
		ASSERT_THAT(IsTrue(bAdded));
		ASSERT_THAT(IsTrue(bRejected, *F::Join(Fx.TraceKinds())));
	}

	/** "available" means it would start now: a busy channel without a lower-priority victim says busy. */
	TEST_METHOD(QueryAvailableAsksTheChannel)
	{
		F Fx(TEXT("ch = channel(slots: 1)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("long"), TEXT("trigger: L, channel: ch, priority: 5"), F::Lines(TEXT("A"), 4, TEXT("l")))
			+ F::Node(TEXT("talk"), TEXT("trigger: Talk, channel: ch, priority: 1"), TEXT("B: Hi. #line:t\n"))
			+ F::Node(TEXT("urgent"), TEXT("trigger: Urgent, channel: ch, priority: 9"), TEXT("C: Now. #line:u\n")))));
		FName Reason;
		ASSERT_THAT(IsTrue(Fx.Subsystem->QueryAvailable(TEXT("Talk"), {}, Reason)));
		Fx.Trigger(TEXT("L"));
		Fx.Tick();
		ASSERT_THAT(IsFalse(Fx.Subsystem->QueryAvailable(TEXT("Talk"), {}, Reason)));
		ASSERT_THAT(AreEqual(FName(TEXT("busy")), Reason));
		ASSERT_THAT(IsTrue(Fx.Subsystem->QueryAvailable(TEXT("Urgent"), {}, Reason), TEXT("would interrupt the lower-priority scene")));
	}

	/** Plays of rules without once / max_plays are not saved, and a capture never exceeds the entry limit. */
	TEST_METHOD(SaveKeepsOnlyCountersThatMatter)
	{
		F Fx(TEXT(""));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("bark"), TEXT("trigger: B"), TEXT("A: Bark. #line:b\n"))
			+ F::Node(TEXT("story"), TEXT("trigger: S, once: true"), TEXT("A: Story. #line:s\n")))));
		Fx.Trigger(TEXT("B"));
		Fx.RunToIdle();
		Fx.Trigger(TEXT("S"));
		Fx.RunToIdle();
		ASSERT_THAT(AreEqual(1, Fx.Director->GetPlays(Fx.RuleId(TEXT("s"), TEXT("bark"))), TEXT("still counted in the game")));
		const FDirLabSaveState Saved = Fx.Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(1, Saved.RuleCounters.Num()));
		ASSERT_THAT(IsTrue(Saved.RuleCounters[0].Identity == Fx.RuleId(TEXT("s"), TEXT("story")) && Saved.RuleCounters[0].bOnceConsumed));
		FString Error;
		ASSERT_THAT(IsTrue(Fx.Subsystem->ApplySaveState(Saved, Error), *Error));
	}

	/** "New Game" forgets the carried state and resets the live world: a once scene plays again. */
	TEST_METHOD(ResetForNewGame)
	{
		F Fx(TEXT("fact(name: flag, type: bool, persist: true)\n"));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), F::Node(TEXT("story"), TEXT("trigger: S, once: true"), TEXT("A: Story. #line:s\n<<set $flag = true>>\n")))));
		Fx.Trigger(TEXT("S"));
		Fx.RunToIdle();
		bool bFlag = false;
		ASSERT_THAT(IsTrue(Fx.Subsystem->GetBoolFact(TEXT("flag"), bFlag) && bFlag));
		UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
		UDirLabPersistentState* Persistent = NewObject<UDirLabPersistentState>(GameInstance);
		Persistent->Carry(Fx.Subsystem->CaptureSaveState());
		ASSERT_THAT(IsTrue(Persistent->HasPendingState()));
		Persistent->ResetForNewGame();
		ASSERT_THAT(IsFalse(Persistent->HasPendingState()));
		// The fixture's world-less subsystem is reset the way ResetForNewGame resets a live one.
		FString Error;
		ASSERT_THAT(IsTrue(Fx.Subsystem->ApplySaveState(FDirLabSaveState(), Error), *Error));
		ASSERT_THAT(IsFalse(Fx.Subsystem->GetBoolFact(TEXT("flag"), bFlag) && bFlag));
		const int32 Mark = Fx.Mark();
		Fx.Trigger(TEXT("S"));
		Fx.RunToIdle();
		ASSERT_THAT(IsTrue(Fx.TraceKinds(Mark).Contains(TEXT("Start:story")), *F::Join(Fx.TraceKinds(Mark))));
	}

	/** The cached fact slots follow every change, and equal texts (fact or literal) still compare equal. */
	TEST_METHOD(SlotCacheFollowsFactChanges)
	{
		F Fx(TEXT("fact(name: s0, type: string)\nfact(name: s1, type: string)\nfact(name: who, type: name)\n"));
		const FDirLabCompileResult Literal = DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), TEXT("when: \"$s0 == 'a'\""), TEXT("start"), Fx.Config);
		const FDirLabCompileResult Pair = DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), TEXT("when: \"$s0 == $s1\""), TEXT("start"), Fx.Config);
		const FDirLabCompileResult Name = DirLabTest::Compile(TEXT("A: Hi. #line:a\n"), TEXT("when: \"$who == 'rook'\""), TEXT("start"), Fx.Config);
		ASSERT_THAT(IsTrue(Literal.bOk && Pair.bOk && Name.bOk));
		auto Is = [&Fx](const FDirLabCompileResult& Compiled)
		{
			FNodeLangExprValue Value;
			int32 ErrorOffset = INDEX_NONE;
			return Fx.Subsystem->EvaluateExpression(Compiled.Script.Nodes[0].Rules.When, Compiled.EnvironmentRoles, nullptr, FDirLabRuleId(), Value, ErrorOffset) == ENodeLangEvalStatus::Ok
				&& Value.Type == ENodeLangExprType::Bool && Value.B;
		};
		ASSERT_THAT(IsTrue(Fx.Subsystem->SetStringFact(TEXT("s0"), TEXT("a"))));
		ASSERT_THAT(IsTrue(Is(Literal)));
		ASSERT_THAT(IsFalse(Is(Pair)));
		ASSERT_THAT(IsTrue(Fx.Subsystem->SetStringFact(TEXT("s1"), TEXT("a"))));
		ASSERT_THAT(IsTrue(Is(Pair), TEXT("two facts with the same text")));
		ASSERT_THAT(IsTrue(Fx.Subsystem->SetStringFact(TEXT("s0"), TEXT("b"))));
		ASSERT_THAT(IsFalse(Is(Literal), TEXT("a changed fact is seen at once")));
		ASSERT_THAT(IsFalse(Is(Pair)));
		ASSERT_THAT(IsTrue(Fx.Subsystem->SetStringFact(TEXT("who"), TEXT("Rook"))));
		ASSERT_THAT(IsTrue(Is(Name), TEXT("names compare ignoring case")));
	}

	/** The decision trace is a ring: the newest entries, oldest first, after the seed. */
	TEST_METHOD(TraceRingKeepsTheNewest)
	{
		F Fx(TEXT(""));
		FString Nodes;
		for (int32 I = 1; I <= 5; ++I) Nodes += F::Node(FString::Printf(TEXT("r%d"), I), FString::Printf(TEXT("trigger: T%d, when: \"$never\""), I), FString::Printf(TEXT("A: %d. #line:l%d\n"), I, I));
		ASSERT_THAT(IsTrue(Fx.AddScript(TEXT("s"), Nodes)));
		Fx.Director->SetTraceCapacity(4);
		for (int32 I = 1; I <= 5; ++I) { Fx.Trigger(FName(*FString::Printf(TEXT("T%d"), I))); Fx.Tick(); }
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:r3:when|Reject:r4:when|Reject:r5:when")), F::Join(Fx.TraceKinds())));
		Fx.Director->SetTraceCapacity(3);
		ASSERT_THAT(AreEqual(FString(TEXT("Reject:r4:when|Reject:r5:when")), F::Join(Fx.TraceKinds())));
	}

	/** The subtitle shows the speaker's name from the director asset's speaker String Table, not the raw display. */
	TEST_METHOD(SpeakerNameFromTheStringTable)
	{
		UPackage* Package = GetTransientPackage();
		const FDirLabDirectorConfig Config = DirLabCompileDirectorConfig(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab.config\nA = speaker(display: \"Alpha\")\n")), TEXT("loc.director.ng")).Config;
		UStringTable* Table = NewObject<UStringTable>(Package, MakeUniqueObjectName(Package, UStringTable::StaticClass(), TEXT("ST_DirLabSpeakersTest")));
		#if WITH_EDITORONLY_DATA
		Table->GetMutableStringTable()->SetSourceString(TEXT("A"), TEXT("Alpha (table)"), FString());
#else
		Table->GetMutableStringTable()->SetSourceString(TEXT("A"), TEXT("Alpha (table)"));
#endif
		UDirLabDirectorAsset* Director = NewObject<UDirLabDirectorAsset>(Package, MakeUniqueObjectName(Package, UDirLabDirectorAsset::StaticClass(), TEXT("DirLabLocDirector")));
		Director->Config = Config;
		Director->SpeakerTable = Table;
		FNodeLangEnvironment Environment;
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(Config, Environment, Director->EnvironmentInfo, Diagnostics)));
		const FDirLabCompileResult Compiled = DirLabCompileScreenplay(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab\nstart = node() \"\"\"\nA: Hello. #line:h\n\"\"\"\n")), TEXT("loc.dlg.ng"), Config);
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabScriptAsset* Script = NewObject<UDirLabScriptAsset>(Package, MakeUniqueObjectName(Package, UDirLabScriptAsset::StaticClass(), TEXT("DirLabLocScript")));
		Script->Script = Compiled.Script;
		Script->EnvironmentInfo = Compiled.EnvironmentInfo;
		Script->RebuildSnapshot();
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		ASSERT_THAT(IsTrue(Subsystem->InstallAssets(Director, {Script}, 4)));
		UDirLabConversation* Conversation = Subsystem->StartDialogue(Script, TEXT("start"));
		ASSERT_THAT(IsNotNull(Conversation));
		// The name is the table's entry (it follows the culture), never the config's literal display text.
		FName TableId;
		FString Key;
		ASSERT_THAT(IsTrue(FTextInspector::GetTableIdAndKey(Conversation->GetLineView().SpeakerDisplay, TableId, Key), TEXT("a String Table text")));
		ASSERT_THAT(IsTrue(TableId == Table->GetStringTableId() && Key == TEXT("A"), *(TableId.ToString() + TEXT(" / ") + Key)));
	}
};
#endif
