// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabCompiledScript.h"
#include "DirLabScriptAsset.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Internationalization/StringTableRegistry.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

/** Line text comes from the script's String Table as a live FText (translations show); lines without a key fall back. */
TEST_CLASS_WITH_FLAGS(FDirLabLocalizationSpec, "DirectorLab.Localization", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(LineTextReadsTheStringTable)
	{
		UStringTable* Table = NewObject<UStringTable>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UStringTable::StaticClass(), TEXT("ST_DirLabLocTest")));
#if WITH_EDITORONLY_DATA
		Table->GetMutableStringTable()->SetSourceString(TEXT("l1"), TEXT("From the table"), FString());
#else
		Table->GetMutableStringTable()->SetSourceString(TEXT("l1"), TEXT("From the table"));
#endif
		UDirLabScriptAsset* Asset = NewObject<UDirLabScriptAsset>(GetTransientPackage());
		FDirLabLine& InTable = Asset->Script.Lines.AddDefaulted_GetRef();
		InTable.Id = TEXT("l1");
		InTable.Text = TEXT("Source one");
		FDirLabLine& NotInTable = Asset->Script.Lines.AddDefaulted_GetRef();
		NotInTable.Id = TEXT("l2");
		NotInTable.Text = TEXT("Source two");
		Asset->StringTable = Table;
		Asset->EnvironmentInfo.Hash = 1;
		// Only asset string tables auto-register; a transient test table is registered by hand, as a loaded asset would be.
		FStringTableRegistry::Get().RegisterStringTable(Table->GetStringTableId(), Table->GetMutableStringTable());
		ON_SCOPE_EXIT { FStringTableRegistry::Get().UnregisterStringTable(Table->GetStringTableId()); };
		Asset->RebuildSnapshot();
		const TSharedPtr<const FDirLabCompiledScript> Snapshot = Asset->GetCompiledSnapshot();
		ASSERT_THAT(IsTrue(Snapshot.IsValid()));
		const FText First = Snapshot->GetLineText(Asset->Script.Lines[0]);
		ASSERT_THAT(AreEqual(FString(TEXT("From the table")), First.ToString()));
		ASSERT_THAT(IsTrue(First.IsFromStringTable(), TEXT("a live string-table FText, so a culture switch re-resolves it")));
		ASSERT_THAT(AreEqual(FString(TEXT("Source two")), Snapshot->GetLineText(Asset->Script.Lines[1]).ToString()));
	}
};
#endif
