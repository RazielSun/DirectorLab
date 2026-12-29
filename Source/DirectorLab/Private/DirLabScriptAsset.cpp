// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabScriptAsset.h"

#include "DirLabCompiledScript.h"
#include "DirLabEnvironment.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Internationalization/StringTableRegistry.h"

FText FDirLabCompiledScript::GetLineText(const FDirLabLine& Line) const
{
	const FString* Captured = LineTexts.Find(Line.Id);
	if (Captured && !StringTableId.IsNone() && TableLines.Contains(Line.Id))
	{
		// A live string-table FText, so the current culture's translation shows. Only while the registered table
		// still has the source text this snapshot captured: an in-place edit (reimport) must not change a running
		// conversation, and an unregistered (transient) table has nothing to resolve against.
		const FString Key = Line.Id.ToString();
		FString LiveSource;
		const FStringTableConstPtr Live = FStringTableRegistry::Get().FindStringTable(StringTableId);
		if (Live.IsValid() && Live->GetSourceString(FTextKey(Key), LiveSource) && LiveSource.Equals(*Captured, ESearchCase::CaseSensitive))
		{
			return FText::FromStringTable(StringTableId, Key);
		}
	}
	if (Captured) return FText::AsCultureInvariant(*Captured);
	return FText::AsCultureInvariant(Line.Text);
}

FText UDirLabScriptAsset::GetLineText(const FDirLabLine& Line) const
{
	if (const UStringTable* Table = StringTable.Get())
	{
		return FText::FromStringTable(Table->GetStringTableId(), Line.Id.ToString());
	}
	return FText::AsCultureInvariant(Line.Text);
}

void UDirLabScriptAsset::PostInitProperties()
{
	Super::PostInitProperties();
	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject | RF_NeedLoad)) AssetFormatVersion = CurrentAssetFormatVersion;
}

void UDirLabScriptAsset::PostLoad()
{
	Super::PostLoad();
	RebuildSnapshot();
}

void UDirLabScriptAsset::RebuildSnapshot()
{
	check(IsInGameThread());
	if (AssetFormatVersion != CurrentAssetFormatVersion || EnvironmentInfo.Hash == 0)
	{
		CompiledSnapshot.Reset();
		return;
	}
	TSharedRef<FDirLabCompiledScript> NewSnapshot = MakeShared<FDirLabCompiledScript>();
	NewSnapshot->Script = Script;
	NewSnapshot->StringTable = StringTable;
	const UStringTable* Table = StringTable.Get();
	if (Table) NewSnapshot->StringTableId = Table->GetStringTableId();
	for (const FDirLabLine& Line : Script.Lines)
	{
		FString Text;
		if (Table && Table->GetStringTable()->GetSourceString(FTextKey(Line.Id.ToString()), Text)) NewSnapshot->TableLines.Add(Line.Id);
		else Text = Line.Text;
		NewSnapshot->LineTexts.Add(Line.Id, MoveTemp(Text));
	}
	NewSnapshot->Sequences = Sequences;
	NewSnapshot->SequenceRefs = SequenceRefs;
	NewSnapshot->EnvironmentInfo = EnvironmentInfo;
	DirLabCollectRoles(NewSnapshot->Script, NewSnapshot->EnvironmentRoles);
	CompiledSnapshot = NewSnapshot;
}
