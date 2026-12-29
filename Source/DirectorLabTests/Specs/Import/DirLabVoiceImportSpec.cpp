// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS && WITH_EDITOR
#include "CQTest.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "DirLabImporter.h"
#include "DirLabScriptAsset.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"

namespace FDirLabVoiceImportSpecPrivate
{
	USoundWave* Voice(const TCHAR* PackageName, const TCHAR* AssetName)
	{
		UPackage* Package = CreatePackage(PackageName);
		USoundWave* Wave = NewObject<USoundWave>(Package, AssetName, RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Wave);
		return Wave;
	}

	FString Entries(const UDirLabScriptAsset& Asset)
	{
		TArray<FString> Rows;
		for (const FDirLabVoiceEntry& Entry : Asset.Voice)
			Rows.Add(Entry.Culture + TEXT("|") + Entry.LineId.ToString() + TEXT("|") + Entry.Sound.ToString());
		return FString::Join(Rows, TEXT("\n"));
	}
}

using namespace FDirLabVoiceImportSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabVoiceImportSpec, "DirectorLab.Import",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(VoiceEntriesDeterministic)
	{
		Voice(TEXT("/Engine/Transient/DirectorLabVoice/fr/b"), TEXT("b"));
		Voice(TEXT("/Engine/Transient/DirectorLabVoice/en/a"), TEXT("a"));
		Voice(TEXT("/Engine/Transient/DirectorLabVoice/fr/a"), TEXT("a"));
		const FString Root = FPaths::ProjectSavedDir() / TEXT("DirectorLabTests"); IFileManager::Get().MakeDirectory(*Root, true);
		const FString File = Root / TEXT("voice_entries.dlg.ng");
		FFileHelper::SaveStringToFile(TEXT("#! nodelang 0.4 directorlab\nstart = node() \"\"\"\nA: One. #line:a\nA: Two. #line:b\n\"\"\"\n"), *File);
		FDirLabImportOptions Options; Options.bValidateSequences = false; Options.bUseProjectConfig = false; Options.bCheckIdsAcrossFiles = false;
		Options.bOverrideVoiceRoot = true; Options.VoiceRootOverride = TEXT("/Engine/Transient/DirectorLabVoice");
		const FDirLabImportResult First = DirLabImporter::ImportFile(File, TEXT("/Engine/Transient/DirectorLabVoiceTests"), Options);
		ASSERT_THAT(IsNotNull(First.Asset)); const FString FirstBytes = Entries(*First.Asset);
		const FDirLabImportResult Second = DirLabImporter::ImportFile(File, TEXT("/Engine/Transient/DirectorLabVoiceTests"), Options, First.Asset);
		ASSERT_THAT(IsNotNull(Second.Asset)); ASSERT_THAT(AreEqual(FirstBytes, Entries(*Second.Asset)));
		ASSERT_THAT(AreEqual(FString(TEXT("en|a|/Engine/Transient/DirectorLabVoice/en/a.a\nfr|a|/Engine/Transient/DirectorLabVoice/fr/a.a\nfr|b|/Engine/Transient/DirectorLabVoice/fr/b.b")), FirstBytes));
	}
};
#endif
