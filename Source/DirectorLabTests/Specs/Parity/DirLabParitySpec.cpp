// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS && WITH_EDITOR
#include "CQTest.h"
#include "DirLabCanonicalDump.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Support/DirLabTestUtils.h"

TEST_CLASS_WITH_FLAGS(FDirLabParitySpec, "DirectorLab.Parity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(Synthetic) { CheckGolden(TEXT("synthetic")); }
	TEST_METHOD(StrategyBriefing) { CheckGolden(TEXT("strategy_briefing")); }
	TEST_METHOD(StrategyChatter) { CheckGolden(TEXT("strategy_chatter")); }

	void CheckGolden(const FString& Name)
	{
		const FString Root = IPluginManager::Get().FindPlugin(TEXT("DirectorLab"))->GetBaseDir() / TEXT("Fixtures/Parity");
		TArray<uint8> Bytes;
		TArray<uint8> ConfigBytes;
		ASSERT_THAT(IsTrue(FFileHelper::LoadFileToArray(Bytes, *(Root / (Name + TEXT(".dlg.ng"))))));
		ASSERT_THAT(IsTrue(FFileHelper::LoadFileToArray(ConfigBytes, *(Root / TEXT("parity.director.ng")))));
		const FDirLabConfigCompileResult Config = DirLabCompileDirectorConfig(ConfigBytes, TEXT("parity.director.ng"));
		ASSERT_THAT(IsTrue(Config.bOk));
		const FDirLabCompileResult Compiled = DirLabCompileScreenplay(Bytes, Name + TEXT(".dlg.ng"), Config.Config);
		ASSERT_THAT(IsTrue(Compiled.bOk));
		FString Golden;
		ASSERT_THAT(IsTrue(FFileHelper::LoadFileToString(Golden, *(Root / (Name + TEXT(".golden.json"))))));
		ASSERT_THAT(AreEqual(Golden, DirLabCanonicalDump(Compiled.Script)));
	}
};
#endif
