// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS && WITH_EDITOR
#include "CQTest.h"
#include "DirLabCommandlet.h"
#include "DirLabImporter.h"
#include "DirLabScriptAsset.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "LevelSequence.h"
#include "GameFramework/Actor.h"
#include "MovieScene.h"
#include "MovieSceneObjectBindingID.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabImportSpecPrivate
{
	FString Root() { const FString Path = FPaths::ProjectSavedDir() / TEXT("DirectorLabTests"); IFileManager::Get().MakeDirectory(*Path, true); return Path; }
	FString Write(const FString& Name, const FString& Source, bool bBom = false)
	{
		const FString File = Root() / (Name + TEXT(".dlg.ng"));
		FFileHelper::SaveArrayToFile(DirLabTest::Utf8(Source, bBom), *File);
		return File;
	}
	FString Source(const FString& Body = TEXT("A: One.\nA: Two.\n")) { return TEXT("#! nodelang 0.4 directorlab\nstart = node() \"\"\"\n") + Body + TEXT("\"\"\"\n"); }
	FString SourceWithArgs(const FString& Args, const FString& Body)
	{
		return TEXT("#! nodelang 0.4 directorlab\nstart = node(") + Args + TEXT(") \"\"\"\n") + Body + TEXT("\"\"\"\n");
	}
	ULevelSequence* SequenceFixture(FName BindingTag = NAME_None)
	{
		ULevelSequence* Sequence = NewObject<ULevelSequence>(GetTransientPackage(), NAME_None);
		Sequence->Initialize();
		FMovieSceneMarkedFrame Start(FFrameNumber(0)); Start.Label = TEXT("Start");
		FMovieSceneMarkedFrame End(FFrameNumber(10)); End.Label = TEXT("End");
		UMovieScene* MovieScene = Sequence->GetMovieScene();
		MovieScene->AddMarkedFrame(Start);
		MovieScene->AddMarkedFrame(End);
		if (!BindingTag.IsNone())
		{
			const FGuid Binding = MovieScene->AddPossessable(BindingTag.ToString(), AActor::StaticClass());
			MovieScene->TagBinding(BindingTag, UE::MovieScene::FFixedObjectBindingID(Binding, MovieSceneSequenceID::Root));
		}
		return Sequence;
	}
	FDirLabImportResult Import(const FString& File, UDirLabScriptAsset* Existing = nullptr, bool bSequences = false)
	{
		FDirLabImportOptions Options; Options.bValidateSequences = bSequences; Options.bUseProjectConfig = false; Options.bCheckIdsAcrossFiles = false;
		return DirLabImporter::ImportFile(File, TEXT("/Engine/Transient/DirectorLabTests"), Options, Existing);
	}
}

using namespace FDirLabImportSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabImportSpec, "DirectorLab.Import", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(SecondRunByteIdentical)
	{
		const FString File = Write(TEXT("second"), Source());
		ASSERT_THAT(IsNotNull(Import(File).Asset));
		TArray<uint8> First; FFileHelper::LoadFileToArray(First, *File);
		const FDirLabImportResult Again = Import(File);
		TArray<uint8> Second; FFileHelper::LoadFileToArray(Second, *File);
		ASSERT_THAT(IsNotNull(Again.Asset)); ASSERT_THAT(AreEqual(0, Again.NewIds)); ASSERT_THAT(IsTrue(First == Second));
	}

	TEST_METHOD(AFolderImportFindsTheAssetsWhoseSourceIsGone)
	{
		const FString Kept = Write(TEXT("orphan_kept"), Source());
		const FString Gone = Write(TEXT("orphan_gone"), Source());
		UDirLabScriptAsset* KeptAsset = Import(Kept).Asset;
		UDirLabScriptAsset* GoneAsset = Import(Gone).Asset;
		ASSERT_THAT(IsNotNull(KeptAsset)); ASSERT_THAT(IsNotNull(GoneAsset));
		IFileManager::Get().Delete(*Gone);
		UDirLabScriptAsset* Outside = NewObject<UDirLabScriptAsset>(GetTransientPackage());
		Outside->SourceFile = TEXT("Elsewhere/never_there.dlg.ng");  // gone too, but not under the imported folder
		const TArray<UDirLabScriptAsset*> Orphans = FDirLabCommandlet::FindOrphans({KeptAsset, GoneAsset, Outside}, Root());
		ASSERT_THAT(AreEqual(1, Orphans.Num()));
		ASSERT_THAT(IsTrue(Orphans[0] == GoneAsset));
		IFileManager::Get().Delete(*Kept);
	}

	TEST_METHOD(ScriptFailureKeepsAsset)
	{
		const FString Bad = Source(TEXT("A: One. #line:x\nA: Two. #line:x\n"));
		const FString File = Write(TEXT("failure"), Bad);
		UDirLabScriptAsset* Prior = NewObject<UDirLabScriptAsset>(); Prior->Script.Name = TEXT("prior");
		const FDirLabImportResult Result = Import(File, Prior);
		FString After; FFileHelper::LoadFileToString(After, *File);
		ASSERT_THAT(IsNull(Result.Asset)); ASSERT_THAT(AreEqual(Bad, After)); ASSERT_THAT(AreEqual(FName(TEXT("prior")), Prior->Script.Name));
	}

	TEST_METHOD(ReadOnlyIsError)
	{
		const FString File = Write(TEXT("readonly"), Source()); FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, true);
		const FDirLabImportResult Result = Import(File); FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false);
		ASSERT_THAT(IsNull(Result.Asset)); ASSERT_THAT(IsTrue(Result.Report().Contains(TEXT("read-only"))));
	}

	/** A read-only source whose lines all have ids (a synced, not checked-out file) imports: nothing is written. */
	TEST_METHOD(ReadOnlyWithIdsImports)
	{
		const FString File = Write(TEXT("readonly_ids"), Source(TEXT("A: One. #line:ro1\nA: Two. #line:ro2\n"))); FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, true);
		const FDirLabImportResult Result = Import(File); FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false);
		ASSERT_THAT(IsNotNull(Result.Asset, *Result.Report())); ASSERT_THAT(IsFalse(Result.bWroteBack));
	}

	TEST_METHOD(DuplicateLineIdIsError)
	{
		ASSERT_THAT(IsNull(Import(Write(TEXT("duplicate"), Source(TEXT("A: One. #line:x\nA: Two. #line:x\n")))).Asset));
	}

	TEST_METHOD(PoContextFromGraph)
	{
		const FDirLabImportResult Result = Import(Write(TEXT("context"), Source(TEXT("A: One. #line:a\nA: Two. #line:b\n"))));
		UStringTable* Table = Result.Asset ? Result.Asset->StringTable.LoadSynchronous() : nullptr;
		ASSERT_THAT(IsNotNull(Table));
		ASSERT_THAT(IsTrue(Table->GetStringTable()->GetMetaData(TEXT("b"), TEXT("Context")).Contains(TEXT("One."))));
	}

	TEST_METHOD(BomAndCrlfPreserved)
	{
		const FString File = Write(TEXT("bom"), Source().Replace(TEXT("\n"), TEXT("\r\n")), true);
		ASSERT_THAT(IsNotNull(Import(File).Asset));
		TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *File);
		ASSERT_THAT(IsTrue(Bytes.Num() > 3 && Bytes[0] == 0xEF && Bytes[1] == 0xBB && Bytes[2] == 0xBF));
		const FString Text = FString(UTF8_TO_TCHAR(reinterpret_cast<const char*>(Bytes.GetData() + 3)));
		ASSERT_THAT(IsTrue(Text.Contains(TEXT("\r\n"))));
	}

	TEST_METHOD(SequenceCommandPathStored)
	{
		ULevelSequence* Sequence = SequenceFixture();
		const FString Body = FString::Printf(TEXT("<<sequence %s marker=Start to=End wait=true>>\nA: One. #line:a\n"), *Sequence->GetPathName());
		const FDirLabImportResult Result = Import(Write(TEXT("sequence"), Source(Body)), nullptr, true);
		ASSERT_THAT(IsNotNull(Result.Asset)); ASSERT_THAT(IsTrue(Result.Asset->Sequences.Contains(FSoftObjectPath(Sequence))));
	}

	TEST_METHOD(MarkerTypoFails)
	{
		ULevelSequence* Sequence = SequenceFixture();
		const FString Body = FString::Printf(TEXT("<<sequence %s marker=Typo to=End wait=true>>\nA: One. #line:a\n"), *Sequence->GetPathName());
		const FDirLabImportResult Result = Import(Write(TEXT("marker_typo"), Source(Body)), nullptr, true);
		ASSERT_THAT(IsNull(Result.Asset));
		ASSERT_THAT(IsTrue(Result.Report().Contains(TEXT("marker"))));
	}

	TEST_METHOD(UnknownBindingTagFails)
	{
		ULevelSequence* Sequence = SequenceFixture(TEXT("Other"));
		const FString Body = FString::Printf(TEXT("<<sequence %s marker=Start to=End wait=true>>\nSpeaker: One. #line:a\n"), *Sequence->GetPathName());
		const FDirLabImportResult Result = Import(Write(TEXT("binding_typo"), SourceWithArgs(TEXT("roles: \"Speaker\""), Body)), nullptr, true);
		ASSERT_THAT(IsNull(Result.Asset));
		ASSERT_THAT(IsTrue(Result.Report().Contains(TEXT("binding tag"))));
	}
};
#endif
