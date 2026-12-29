// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "DirLabDirectorAsset.h"
#include "DirLabScriptAsset.h"
#include "DirLabSubsystem.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabConfigSpecPrivate
{
	FDirLabConfigCompileResult CompileFixture(const FString& Name)
	{
		const FString Path = IPluginManager::Get().FindPlugin(TEXT("DirectorLab"))->GetBaseDir() / TEXT("Fixtures/Config") / (Name + TEXT(".director.ng"));
		TArray<uint8> Bytes;
		FFileHelper::LoadFileToArray(Bytes, *Path);
		return DirLabCompileDirectorConfig(Bytes, Name + TEXT(".director.ng"));
	}

	FDirLabDirectorConfig InlineConfig()
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\nch = channel(slots: 1)\npl = pool(select: random)\npf = profile(input: none)\nseq = profile(camera: sequence)\nCommander = speaker(display: \"Commander\")\n");
		return DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("inline.director.ng")).Config;
	}

	/** Validates `start = node(Args)` over `Body`; the node header is file line 2 and the body starts on line 3. */
	TArray<FNodeLangDiagnostic> Validate(const FString& Args, const FString& Body, bool& bValid)
	{
		const FDirLabCompileResult Compiled = DirLabTest::Compile(Body, Args);
		TArray<FNodeLangDiagnostic> Diagnostics;
		bValid = DirLabValidateScript(Compiled.Script, InlineConfig(), TEXT("test.dlg.ng"), Diagnostics);
		return Diagnostics;
	}

	bool HasError(const TArray<FNodeLangDiagnostic>& Diagnostics, int32 Line, const TCHAR* Text)
	{
		return Diagnostics.ContainsByPredicate([&](const FNodeLangDiagnostic& D) { return D.Line == Line && D.File == TEXT("test.dlg.ng") && D.Message.Contains(Text); });
	}

	void Prepare(UDirLabDirectorAsset* Asset)
	{
		FNodeLangEnvironment Environment; TArray<FNodeLangDiagnostic> Diagnostics;
		DirLabBuildEnvironment(Asset->Config, Environment, Asset->EnvironmentInfo, Diagnostics);
	}

	void Prepare(UDirLabScriptAsset* Asset, const FDirLabDirectorConfig& Config)
	{
		TArray<FName> Roles; DirLabCollectRoles(Asset->Script, Roles);
		FNodeLangEnvironment Environment; TArray<FNodeLangDiagnostic> Diagnostics;
		DirLabBuildEnvironment(Config, Roles, Environment, Asset->EnvironmentInfo, Diagnostics);
		Asset->RebuildSnapshot();
	}
}

using namespace FDirLabConfigSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabConfigSpec, "DirectorLab.Config", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(ValidSample)
	{
		const FDirLabConfigCompileResult R = CompileFixture(TEXT("valid_sample"));
		ASSERT_THAT(IsTrue(R.bOk));
		const FDirLabDirectorConfig& C = R.Config;
		ASSERT_THAT(AreEqual(2, C.Channels.Num()));
		ASSERT_THAT(IsNear(0.8, C.Settings.GlobalGap, 0.0001));
		ASSERT_THAT(AreEqual(64, C.Settings.MaxDeferredTriggers));
		const FDirLabChannelDef* Radio = C.FindChannel(TEXT("radio"));
		ASSERT_THAT(IsTrue(Radio && Radio->Kind == EDirLabChannelKind::Radio && Radio->bQueue && Radio->Hold.IsValid()));
		const FDirLabChannelDef* Squad = C.FindChannel(TEXT("squad"));
		ASSERT_THAT(IsTrue(Squad && Squad->PerSpeaker == 1 && Squad->Gap == 2.0 && Squad->Hear == 3500.0 && Squad->Kind == EDirLabChannelKind::Spatial));
		const FDirLabPoolDef* Pool = C.FindPool(TEXT("downed"));
		ASSERT_THAT(IsTrue(Pool && Pool->Select == EDirLabPoolSelect::Random && Pool->RepeatAfter == 2));
		const FDirLabProfileDef* Scene = C.FindProfile(TEXT("keep_scene"));
		ASSERT_THAT(IsNotNull(Scene));
		ASSERT_THAT(IsTrue(Scene->Input == EDirLabInputMode::None && Scene->Hud == EDirLabHudMode::Subtitles && Scene->Camera == EDirLabCameraMode::Sequence));
		ASSERT_THAT(IsTrue(Scene->Ai == EDirLabAiMode::Hold && Scene->bDamageOff && Scene->Hide == TEXT("others") && Scene->bSkippable && Scene->SkipHold == 0.5));
		const FDirLabSpeakerDef* Speaker = C.FindSpeaker(TEXT("Commander"));
		ASSERT_THAT(IsTrue(Speaker && Speaker->bRadio && Speaker->Color == FColor(0x66, 0xCC, 0xFF) && Speaker->Icon == TEXT("command")));
		TArray<FNodeLangDiagnostic> Capacity;
		ASSERT_THAT(IsTrue(DirLabValidateSubtitleCapacity(C, 4, TEXT("valid"), Capacity)));
	}

	TEST_METHOD(FocusRejected)
	{
		const FDirLabConfigCompileResult R = CompileFixture(TEXT("focus_rejected"));
		ASSERT_THAT(IsFalse(R.bOk));
		ASSERT_THAT(IsTrue(R.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Line == 4 && D.Message.Contains(TEXT("focus")); })));
	}

	TEST_METHOD(FreezeWarns)
	{
		const FDirLabConfigCompileResult R = CompileFixture(TEXT("freeze_warns"));
		ASSERT_THAT(IsTrue(R.bOk));
		ASSERT_THAT(AreEqual(1, R.Diagnostics.Num()));
		ASSERT_THAT(IsTrue(R.Diagnostics[0].Severity == ENodeLangSeverity::Warning && R.Diagnostics[0].Line == 3));
		ASSERT_THAT(IsTrue(R.Config.Profiles[0].Ai == EDirLabAiMode::Hold && R.Config.Profiles[0].bAiFreezeAlias));
	}

	TEST_METHOD(BadEnum)
	{
		const FDirLabConfigCompileResult R = CompileFixture(TEXT("bad_enum"));
		ASSERT_THAT(IsFalse(R.bOk));
		ASSERT_THAT(IsTrue(R.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Line == 4 && D.Message.Contains(TEXT("input")); })));
	}

	TEST_METHOD(NegativeTime)
	{
		const FDirLabConfigCompileResult R = CompileFixture(TEXT("negative_time"));
		ASSERT_THAT(IsFalse(R.bOk));
		ASSERT_THAT(IsTrue(R.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Line == 3; })));
	}

	TEST_METHOD(DuplicateName)
	{
		const FDirLabConfigCompileResult R = CompileFixture(TEXT("duplicate_name"));
		ASSERT_THAT(IsFalse(R.bOk));
		ASSERT_THAT(IsTrue(R.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Line == 4; })));
	}

	TEST_METHOD(UnknownArgument)
	{
		const FDirLabConfigCompileResult R = CompileFixture(TEXT("unknown_argument"));
		ASSERT_THAT(IsFalse(R.bOk));
		ASSERT_THAT(IsTrue(R.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Line == 3 && D.Message.Contains(TEXT("volume")); })));
	}

	TEST_METHOD(DuplicateFact)
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\nfact(name: alert, type: bool)\nfact(name: alert, type: bool)\n");
		const FDirLabConfigCompileResult R = DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("facts.director.ng"));
		ASSERT_THAT(IsFalse(R.bOk));
		ASSERT_THAT(IsTrue(R.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D)
		{
			return D.File == TEXT("facts.director.ng") && D.Line == 3 && D.Message.Contains(TEXT("duplicate fact"));
		})));
	}

	TEST_METHOD(IncompatibleFact)
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\nfact(name: alert, type: bool)\nfact(name: alert, type: number)\n");
		const FDirLabConfigCompileResult R = DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("facts.director.ng"));
		ASSERT_THAT(IsFalse(R.bOk));
		ASSERT_THAT(IsTrue(R.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D)
		{
			return D.Line == 3 && D.Message.Contains(TEXT("incompatible fact"));
		})));
	}

	TEST_METHOD(PersistentFactCannotExpire)
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\nfact(name: alert, type: bool, persist: true, ttl: 3)\n");
		const FDirLabConfigCompileResult R = DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("facts.director.ng"));
		ASSERT_THAT(IsFalse(R.bOk));
		ASSERT_THAT(IsTrue(R.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D)
		{
			return D.Line == 2 && D.Message.Contains(TEXT("persist")) && D.Message.Contains(TEXT("ttl"));
		})));
	}

	TEST_METHOD(OptionalFact)
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\nfact(name: alert, type: bool, optional: true)\n");
		const FDirLabConfigCompileResult R = DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("facts.director.ng"));
		ASSERT_THAT(IsTrue(R.bOk));
		ASSERT_THAT(AreEqual(1, R.Config.Facts.Num()));
		ASSERT_THAT(IsTrue(R.Config.Facts[0].bOptional));
	}

	TEST_METHOD(SlotsExceedRowPool)
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\na = channel(slots: 1)\nb = channel(slots: 3)\n");
		const FDirLabConfigCompileResult R = DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("slots.director.ng"));
		ASSERT_THAT(IsTrue(R.bOk));
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabValidateSubtitleCapacity(R.Config, 4, TEXT("slots.director.ng"), Diagnostics)));
		ASSERT_THAT(IsFalse(DirLabValidateSubtitleCapacity(R.Config, 3, TEXT("slots.director.ng"), Diagnostics)));
		ASSERT_THAT(IsTrue(Diagnostics.Num() == 1 && Diagnostics[0].Line == 3));
	}

	TEST_METHOD(UnknownChannelInScript)
	{
		bool bValid = true;
		const TArray<FNodeLangDiagnostic> D = Validate(TEXT("channel: nope"), TEXT("Commander: Hi. #line:a\n"), bValid);
		ASSERT_THAT(IsFalse(bValid)); ASSERT_THAT(IsTrue(HasError(D, 2, TEXT("channel 'nope'"))));
		const TArray<FNodeLangDiagnostic> Known = Validate(TEXT("channel: ch"), TEXT("Commander: Hi. #line:a\n"), bValid);
		ASSERT_THAT(IsTrue(bValid)); ASSERT_THAT(IsTrue(Known.IsEmpty()));
	}

	TEST_METHOD(UnknownPool)
	{
		bool bValid = true;
		ASSERT_THAT(IsTrue(HasError(Validate(TEXT("pool: nope"), TEXT("Commander: Hi. #line:a\n"), bValid), 2, TEXT("pool 'nope'"))));
		ASSERT_THAT(IsFalse(bValid));
	}

	TEST_METHOD(UnknownProfile)
	{
		bool bValid = true;
		ASSERT_THAT(IsTrue(HasError(Validate(TEXT("profile: nope"), TEXT("Commander: Hi. #line:a\n"), bValid), 2, TEXT("profile 'nope'"))));
		ASSERT_THAT(IsFalse(bValid));
	}

	TEST_METHOD(UnknownCategory)
	{
		bool bValid = true;
		ASSERT_THAT(IsTrue(HasError(Validate(TEXT("category: loud"), TEXT("Commander: Hi. #line:a\n"), bValid), 2, TEXT("category 'loud'"))));
		ASSERT_THAT(IsFalse(bValid));
		Validate(TEXT("category: ambient"), TEXT("Commander: Hi. #line:a\n"), bValid);
		ASSERT_THAT(IsTrue(bValid));
	}

	TEST_METHOD(UnknownSpeaker)
	{
		bool bValid = true;
		ASSERT_THAT(IsTrue(HasError(Validate(TEXT("channel: ch"), TEXT("Commander: Hi. #line:a\nStranger: Who? #line:b\n"), bValid), 4, TEXT("speaker 'Stranger'"))));
		ASSERT_THAT(IsFalse(bValid));
		Validate(TEXT("roles: \"Speaker\""), TEXT("Speaker: A role is not a declared speaker. #line:a\n"), bValid);
		ASSERT_THAT(IsTrue(bValid));
	}

	TEST_METHOD(SequenceProfileNeedsSequence)
	{
		bool bValid = true;
		ASSERT_THAT(IsTrue(HasError(Validate(TEXT("profile: seq"), TEXT("Commander: Hi. #line:a\n"), bValid), 2, TEXT("<<sequence>>"))));
		ASSERT_THAT(IsFalse(bValid));
		Validate(TEXT("profile: seq"), TEXT("<<sequence /Game/Seq.Seq marker=Start to=End wait=true>>\nCommander: Hi. #line:a\n"), bValid);
		ASSERT_THAT(IsTrue(bValid));
	}

	TEST_METHOD(MissingConfigDisablesTriggers)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		UDirLabScriptAsset* Script = NewObject<UDirLabScriptAsset>();
		Script->Script = DirLabTest::Compile(TEXT("Commander: Hi. #line:a\n"), TEXT("trigger: T")).Script;
		TestRunner->AddExpectedError(TEXT("no valid director config"), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(Subsystem->InstallAssets(nullptr, {Script}, 4)));
		ASSERT_THAT(IsFalse(Subsystem->IsRuntimeEnabled()));
		Subsystem->EnqueueTrigger(TEXT("T"));
		Subsystem->AdvanceForTest(0.5f);
		TArray<FDirLabTraceEntry> Trace;
		Subsystem->GetDirector()->GetTrace(Trace);
		ASSERT_THAT(AreEqual(1, Trace.Num()));
		ASSERT_THAT(AreEqual(0, Subsystem->GetConversations().Num()));
		UDirLabDirectorAsset* Config = NewObject<UDirLabDirectorAsset>();
		Config->Config = InlineConfig();
		Prepare(Config);
		Prepare(Script, Config->Config);
		ASSERT_THAT(IsTrue(Subsystem->InstallAssets(Config, {Script}, 4)));
		Subsystem->EnqueueTrigger(TEXT("T"));
		Subsystem->AdvanceForTest(0.5f);
		ASSERT_THAT(AreEqual(1, Subsystem->GetConversations().Num()));
		TestRunner->AddExpectedError(TEXT("config validation failed"), EAutomationExpectedErrorFlags::Contains, 1);
		UDirLabScriptAsset* Bad = NewObject<UDirLabScriptAsset>();
		Bad->Script = DirLabTest::Compile(TEXT("Commander: Hi. #line:a\n"), TEXT("trigger: T, channel: nope")).Script;
		Prepare(Bad, Config->Config);
		ASSERT_THAT(IsFalse(Subsystem->InstallAssets(Config, {Bad}, 4)));
		ASSERT_THAT(IsFalse(Subsystem->IsRuntimeEnabled()));
	}
};
#endif
