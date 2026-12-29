// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabDirectorAsset.h"
#include "DirLabEnvironment.h"
#include "DirLabScriptAsset.h"
#include "DirLabSubsystem.h"
#include "UObject/Package.h"
#include "Support/DirLabTestUtils.h"

TEST_CLASS_WITH_FLAGS(FDirLabAssetCompatSpec, "DirectorLab.Save", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(V1FailsClosed)
	{
		UDirLabDirectorAsset* Asset = NewObject<UDirLabDirectorAsset>();
		Asset->AssetFormatVersion = 1;
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		TestRunner->AddExpectedError(TEXT("reimport required"), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(Subsystem->InstallAssets(Asset, {}, 4)));
		ASSERT_THAT(IsFalse(Subsystem->IsRuntimeEnabled()));
	}

	/** A saved asset always names its version: it differs from the class default, so property serialization writes it. A
	 *  file saved while the default was the current version names none and must read as old. */
	TEST_METHOD(TheVersionIsNeverTheDefault)
	{
		ASSERT_THAT(AreEqual(0, GetDefault<UDirLabScriptAsset>()->AssetFormatVersion));
		ASSERT_THAT(AreEqual(0, GetDefault<UDirLabDirectorAsset>()->AssetFormatVersion));
		ASSERT_THAT(AreEqual(UDirLabScriptAsset::CurrentAssetFormatVersion, NewObject<UDirLabScriptAsset>()->AssetFormatVersion));
		ASSERT_THAT(AreEqual(UDirLabDirectorAsset::CurrentAssetFormatVersion, NewObject<UDirLabDirectorAsset>()->AssetFormatVersion));
	}

	TEST_METHOD(CurrentVersionRoundTrips)
	{
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("A: Line. #line:a\n"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabScriptAsset* Source = NewObject<UDirLabScriptAsset>();
		Source->AssetFormatVersion = UDirLabScriptAsset::CurrentAssetFormatVersion;
		Source->EnvironmentInfo = Compiled.EnvironmentInfo;
		Source->Script = Compiled.Script;
		Source->RebuildSnapshot();
		UDirLabScriptAsset* Loaded = DuplicateObject<UDirLabScriptAsset>(Source, GetTransientPackage());
		Loaded->RebuildSnapshot();
		ASSERT_THAT(AreEqual(UDirLabScriptAsset::CurrentAssetFormatVersion, Loaded->AssetFormatVersion));
		ASSERT_THAT(IsTrue(Loaded->EnvironmentInfo.Hash == Source->EnvironmentInfo.Hash));
		ASSERT_THAT(AreEqual(Source->Script.Lines[0].Text, Loaded->Script.Lines[0].Text));
		ASSERT_THAT(IsNotNull(Loaded->GetCompiledSnapshot().Get()));
	}
};
#endif
