// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabDirectorAsset.h"

#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"

void UDirLabDirectorAsset::PostInitProperties()
{
	Super::PostInitProperties();
	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject | RF_NeedLoad)) AssetFormatVersion = CurrentAssetFormatVersion;
}

FText UDirLabDirectorAsset::GetSpeakerDisplay(FName Speaker) const
{
	const FDirLabSpeakerDef* Def = Config.FindSpeaker(Speaker);
	const FString Fallback = Def && !Def->Display.IsEmpty() ? Def->Display : Speaker.ToString();
	if (const UStringTable* Table = SpeakerTable.LoadSynchronous())
	{
		FString Source;
		if (Table->GetStringTable()->GetSourceString(Speaker.ToString(), Source))
		{
			return FText::FromStringTable(Table->GetStringTableId(), Speaker.ToString());
		}
	}
	return FText::AsCultureInvariant(Fallback);
}
