// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS && WITH_EDITOR
#include "CQTest.h"
#include "DirLabConversation.h"
#include "DirLabScriptAsset.h"
#include "DirLabSubsystem.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Support/DirLabTestUtils.h"

TEST_CLASS_WITH_FLAGS(FDirLabSnapshotSpec, "DirectorLab.Lifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(SnapshotSurvivesReplace)
	{
		const FDirLabDirectorConfig Config;
		auto Compile = [&Config](const TCHAR* First, const TCHAR* Second)
		{
			const FString Body = FString::Printf(TEXT("A: %s #line:a\nA: %s #line:b\n"), First, Second);
			return DirLabTest::Compile(Body, FString(), TEXT("start"), Config);
		};
		const FDirLabCompileResult Old = Compile(TEXT("Old one."), TEXT("Old two."));
		const FDirLabCompileResult New = Compile(TEXT("New one."), TEXT("New two."));
		ASSERT_THAT(IsTrue(Old.bOk && New.bOk));

		UDirLabScriptAsset* Asset = NewObject<UDirLabScriptAsset>();
		Asset->Script = Old.Script;
		Asset->EnvironmentInfo = Old.EnvironmentInfo;
		UStringTable* Table = NewObject<UStringTable>();
		Table->GetMutableStringTable()->SetSourceString(TEXT("a"), TEXT("Old localized one."), FString());
		Table->GetMutableStringTable()->SetSourceString(TEXT("b"), TEXT("Old localized two."), FString());
		Asset->StringTable = Table;
		Asset->RebuildSnapshot();
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		Subsystem->GetDirector()->SetConfig(Config);
		Subsystem->GetFactStore()->Configure(Config);
		UDirLabConversation* Running = Subsystem->StartDialogue(Asset, TEXT("start"));
		ASSERT_THAT(IsNotNull(Running));
		ASSERT_THAT(AreEqual(FString(TEXT("Old localized one.")), Running->GetLineView().Text.ToString()));

		Asset->Script = New.Script;
		Asset->EnvironmentInfo = New.EnvironmentInfo;
		Table->GetMutableStringTable()->SetSourceString(TEXT("a"), TEXT("New localized one."), FString());
		Table->GetMutableStringTable()->SetSourceString(TEXT("b"), TEXT("New localized two."), FString());
		Asset->RebuildSnapshot();
		Running->Advance(3.0f);
		ASSERT_THAT(AreEqual(FString(TEXT("Old localized two.")), Running->GetLineView().Text.ToString()));
		UDirLabConversation* Next = Subsystem->StartDialogue(Asset, TEXT("start"));
		ASSERT_THAT(IsNotNull(Next));
		ASSERT_THAT(AreEqual(FString(TEXT("New localized one.")), Next->GetLineView().Text.ToString()));
	}
};
#endif
