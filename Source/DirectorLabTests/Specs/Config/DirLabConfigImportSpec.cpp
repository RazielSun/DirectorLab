// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS && WITH_EDITOR
#include "CQTest.h"
#include "DirLabDirectorAsset.h"
#include "DirLabDirectorFactory.h"
#include "DirLabImporter.h"
#include "DirLabScriptAsset.h"
#include "HAL/FileManager.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabConfigImportPrivate
{
	FString Write(const FString& Name, const FString& Source)
	{
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("DirectorLabTests");
		IFileManager::Get().MakeDirectory(*Dir, true);
		const FString File = Dir / Name;
		FFileHelper::SaveArrayToFile(DirLabTest::Utf8(Source), *File);
		return File;
	}

	const TCHAR* GoodConfig() { return TEXT("#! nodelang 0.4 directorlab.config\nch = channel(slots: 1)\nCommander = speaker(display: \"Commander\")\nMedic = speaker(display: \"Doc\")\n"); }
	const TCHAR* Package() { return TEXT("/Engine/Transient/DirectorLabConfigTests"); }
}

using namespace FDirLabConfigImportPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabConfigImportSpec, "DirectorLab.Config", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(SpeakerDisplayStringTable)
	{
		const FDirLabDirectorImportResult Result = DirLabDirectorImporter::ImportFile(Write(TEXT("speakers.director.ng"), GoodConfig()), Package(), false, 4);
		ASSERT_THAT(IsNotNull(Result.Asset));
		UStringTable* Table = Result.Asset->SpeakerTable.LoadSynchronous();
		ASSERT_THAT(IsNotNull(Table));
		ASSERT_THAT(AreEqual(FString(TEXT("DirectorLab.speakers.Speakers")), Table->GetStringTable()->GetNamespace()));
		ASSERT_THAT(AreEqual(FString(TEXT("Doc")), Result.Asset->GetSpeakerDisplay(TEXT("Medic")).ToString()));
		Table->GetMutableStringTable()->SetSourceString(TEXT("Medic"), TEXT("Localized Doc"), FString());
		ASSERT_THAT(AreEqual(FString(TEXT("Localized Doc")), Result.Asset->GetSpeakerDisplay(TEXT("Medic")).ToString()));
		ASSERT_THAT(AreEqual(FString(TEXT("Unknown")), Result.Asset->GetSpeakerDisplay(TEXT("Unknown")).ToString()));
	}

	TEST_METHOD(FailedImportPreservesPrevious)
	{
		FDirLabDirectorImportResult First = DirLabDirectorImporter::ImportFile(Write(TEXT("keep.director.ng"), GoodConfig()), Package(), false, 4);
		ASSERT_THAT(IsNotNull(First.Asset));
		UStringTable* Table = First.Asset->SpeakerTable.LoadSynchronous();
		const FString Bad = FString(GoodConfig()) + TEXT("broken = profile(camera: focus)\n");
		const FDirLabDirectorImportResult Failed = DirLabDirectorImporter::ImportFile(Write(TEXT("keep.director.ng"), Bad), Package(), false, 4, First.Asset);
		ASSERT_THAT(IsNull(Failed.Asset));
		ASSERT_THAT(IsTrue(Failed.Report().Contains(TEXT("keep.director.ng:"))));
		ASSERT_THAT(AreEqual(2, First.Asset->Config.Speakers.Num()));
		ASSERT_THAT(AreEqual(FString(TEXT("Doc")), First.Asset->GetSpeakerDisplay(TEXT("Medic")).ToString()));
		ASSERT_THAT(AreEqual(FString(TEXT("DirectorLab.keep.Speakers")), Table->GetStringTable()->GetNamespace()));
		const FDirLabDirectorImportResult TooWide = DirLabDirectorImporter::ImportFile(Write(TEXT("wide.director.ng"), TEXT("#! nodelang 0.4 directorlab.config\nch = channel(slots: 5)\n")), Package(), false, 4);
		ASSERT_THAT(IsNull(TooWide.Asset));
		ASSERT_THAT(IsTrue(TooWide.Report().Contains(TEXT("subtitle row pool"))));
	}

	TEST_METHOD(ScreenplayImportChecksReferences)
	{
		const FString PackagePath = TEXT("/Engine/Transient/DirectorLabConfigReferenceTests");
		const FDirLabDirectorImportResult Config = DirLabDirectorImporter::ImportFile(Write(TEXT("refs.director.ng"), GoodConfig()), PackagePath, false, 4);
		ASSERT_THAT(IsNotNull(Config.Asset));
		FDirLabImportOptions Options; Options.bCheckIdsAcrossFiles = false;  // shared Saved/DirectorLabTests folder: isolated ids
		Options.bValidateSequences = false;
		Options.Config = &Config.Asset->Config;
		const FString Bad = TEXT("#! nodelang 0.4 directorlab\nstart = node(channel: missing) \"\"\"\nCommander: Hi.\n\"\"\"\n");
		const FDirLabImportResult Failed = DirLabImporter::ImportFile(Write(TEXT("refs_bad.dlg.ng"), Bad), PackagePath, Options);
		ASSERT_THAT(IsNull(Failed.Asset));
		ASSERT_THAT(IsTrue(Failed.Report().Contains(TEXT("refs_bad.dlg.ng:2"))));
		const FString Good = TEXT("#! nodelang 0.4 directorlab\nstart = node(channel: ch) \"\"\"\nCommander: Hi.\n\"\"\"\n");
		ASSERT_THAT(IsNotNull(DirLabImporter::ImportFile(Write(TEXT("refs_good.dlg.ng"), Good), PackagePath, Options).Asset));
		Options.Config = nullptr;
		Options.bUseProjectConfig = false;
		const FDirLabImportResult Unchecked = DirLabImporter::ImportFile(Write(TEXT("refs_free.dlg.ng"), Bad), PackagePath, Options);
		ASSERT_THAT(IsNotNull(Unchecked.Asset));
		ASSERT_THAT(IsTrue(Unchecked.Report().Contains(TEXT("unchecked"))));
	}

	TEST_METHOD(ConfigFailureKeepsAssets)
	{
		const FString PackagePath = TEXT("/Engine/Transient/DirectorLabConfigFailureTransaction");
		const FString Good = TEXT("#! nodelang 0.4 directorlab.config\nfact(name: flag, type: bool)\nch = channel(slots: 1)\nCommander = speaker(display: \"Commander\")\n");
		FDirLabDirectorImportResult Config = DirLabDirectorImporter::ImportFile(Write(TEXT("transaction_failure.director.ng"), Good), PackagePath, false, 4);
		ASSERT_THAT(IsNotNull(Config.Asset));
		FDirLabImportOptions Options; Options.bCheckIdsAcrossFiles = false;  // shared Saved/DirectorLabTests folder: isolated ids
		Options.bValidateSequences = false;
		Options.Config = &Config.Asset->Config;
		const FString ScriptSource = TEXT("#! nodelang 0.4 directorlab\nstart = node(channel: ch, when: \"$flag\") \"\"\"\nCommander: Hi. #line:a\n\"\"\"\n");
		FDirLabImportResult Script = DirLabImporter::ImportFile(Write(TEXT("transaction_failure_script.dlg.ng"), ScriptSource), PackagePath, Options);
		ASSERT_THAT(IsNotNull(Script.Asset));
		const uint64 PreviousHash = Script.Asset->EnvironmentInfo.Hash;
		const FString Bad = Good.Replace(TEXT("type: bool"), TEXT("type: number"));
		const FDirLabDirectorImportResult Failed = DirLabDirectorImporter::ImportFile(Write(TEXT("transaction_failure.director.ng"), Bad), PackagePath, false, 4, Config.Asset);
		ASSERT_THAT(IsNull(Failed.Asset));
		ASSERT_THAT(IsTrue(Failed.HasErrors()));
		ASSERT_THAT(IsTrue(Config.Asset->Config.Facts[0].Type == EDirLabFactType::Bool));
		ASSERT_THAT(IsTrue(Script.Asset->EnvironmentInfo.Hash == PreviousHash));
	}

	TEST_METHOD(ConfigReimportRecompilesScripts)
	{
		const FString PackagePath = TEXT("/Engine/Transient/DirectorLabConfigSuccessTransaction");
		const FString FirstSource = TEXT("#! nodelang 0.4 directorlab.config\nfact(name: flag, type: bool)\nch = channel(slots: 1)\nCommander = speaker(display: \"Commander\")\n");
		FDirLabDirectorImportResult Config = DirLabDirectorImporter::ImportFile(Write(TEXT("transaction_success.director.ng"), FirstSource), PackagePath, false, 4);
		ASSERT_THAT(IsNotNull(Config.Asset));
		FDirLabImportOptions Options; Options.bCheckIdsAcrossFiles = false;  // shared Saved/DirectorLabTests folder: isolated ids
		Options.bValidateSequences = false;
		Options.Config = &Config.Asset->Config;
		const FString ScriptSource = TEXT("#! nodelang 0.4 directorlab\nstart = node(channel: ch, when: \"true\") \"\"\"\nCommander: Hi. #line:a\n\"\"\"\n");
		FDirLabImportResult Script = DirLabImporter::ImportFile(Write(TEXT("transaction_success_script.dlg.ng"), ScriptSource), PackagePath, Options);
		ASSERT_THAT(IsNotNull(Script.Asset));
		const uint64 PreviousHash = Script.Asset->EnvironmentInfo.Hash;
		const FString SecondSource = FirstSource + TEXT("fact(name: added, type: number)\n");
		const FDirLabDirectorImportResult Reimported = DirLabDirectorImporter::ImportFile(Write(TEXT("transaction_success.director.ng"), SecondSource), PackagePath, false, 4, Config.Asset);
		ASSERT_THAT(IsNotNull(Reimported.Asset));
		ASSERT_THAT(IsTrue(Script.Asset->EnvironmentInfo.Hash != PreviousHash));
		ASSERT_THAT(IsTrue(Script.Asset->EnvironmentInfo.Hash == Script.Asset->Script.Nodes[0].Rules.When.EnvironmentHash));
		ASSERT_THAT(IsNotNull(Script.Asset->GetCompiledSnapshot().Get()));
	}
};
#endif
