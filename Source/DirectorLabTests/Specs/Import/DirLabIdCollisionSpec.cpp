// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS && WITH_EDITOR
#include "CQTest.h"
#include "DirLabImporter.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Support/DirLabTestUtils.h"

/** Line ids are global across a director set (the folder of a `.director.ng` and everything under it). */
namespace FDirLabIdCollisionSpecPrivate
{
	/** A fresh director set: <Saved>/DirectorLabIdTests/<guid>/set.director.ng. */
	FString NewSet()
	{
		const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DirectorLabIdTests") / FGuid::NewGuid().ToString());
		IFileManager::Get().MakeDirectory(*Dir, true);
		FFileHelper::SaveStringToFile(TEXT("#! nodelang 0.4 directorlab.config\n"), *(Dir / TEXT("set.director.ng")));
		return Dir;
	}

	FString Write(const FString& Dir, const FString& Name, const FString& Body)
	{
		const FString File = Dir / (Name + TEXT(".dlg.ng"));
		FFileHelper::SaveArrayToFile(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab\nstart = node() \"\"\"\n") + Body + TEXT("\"\"\"\n")), *File);
		return File;
	}

	FDirLabImportResult Import(const FString& File)
	{
		FDirLabImportOptions Options;
		Options.bValidateSequences = false;
		Options.bUseProjectConfig = false;
		return DirLabImporter::ImportFile(File, TEXT("/Engine/Transient/DirectorLabIdTests"), Options);
	}
}

using namespace FDirLabIdCollisionSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabIdCollisionSpec, "DirectorLab.Import.Ids", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	FString Set;

	BEFORE_EACH() { Set = NewSet(); }
	AFTER_EACH() { IFileManager::Get().DeleteDirectory(*Set, false, true); }

	TEST_METHOD(SetRootIsTheConfigFolder)
	{
		IFileManager::Get().MakeDirectory(*(Set / TEXT("sub")), true);
		const FString Nested = Write(Set / TEXT("sub"), TEXT("nested"), TEXT("A: One. #line:n1\n"));
		ASSERT_THAT(IsTrue(FPaths::IsSamePath(Set, DirLabImporter::FindDirectorRoot(Nested))));
		ASSERT_THAT(AreEqual(1, DirLabImporter::ScreenplaysUnder(Set).Num()));
	}

	TEST_METHOD(DuplicateAcrossFilesIsReportedOnTheLaterFile)
	{
		const FString First = Write(Set, TEXT("first"), TEXT("A: One. #line:dup\nA: Two. #line:own1\n"));
		const FString Second = Write(Set, TEXT("second"), TEXT("B: Other. #line:own2\nB: Same id. #line:dup\n"));
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsFalse(DirLabImporter::CheckIdsAcrossFiles({ First, Second }, Diagnostics)));
		ASSERT_THAT(AreEqual(1, Diagnostics.Num()));
		ASSERT_THAT(IsTrue(FPaths::IsSamePath(Second, Diagnostics[0].File)));
		ASSERT_THAT(AreEqual(4, Diagnostics[0].Line));
		ASSERT_THAT(IsTrue(Diagnostics[0].Message.Contains(TEXT("'dup'")) && Diagnostics[0].Message.Contains(TEXT("first.dlg.ng:3"))));
		TArray<FNodeLangDiagnostic> None;
		ASSERT_THAT(IsTrue(DirLabImporter::CheckIdsAcrossFiles({ First }, None)));
	}

	TEST_METHOD(ImportRejectsAnIdOfAnotherFile)
	{
		Write(Set, TEXT("owner"), TEXT("A: One. #line:shared\n"));
		const FString File = Write(Set, TEXT("intruder"), TEXT("B: Two. #line:shared\n"));
		FString Before; FFileHelper::LoadFileToString(Before, *File);
		const FDirLabImportResult Result = Import(File);
		FString After; FFileHelper::LoadFileToString(After, *File);
		ASSERT_THAT(IsNull(Result.Asset));
		ASSERT_THAT(IsTrue(Result.Report().Contains(TEXT("also used in owner.dlg.ng:3"))));
		ASSERT_THAT(AreEqual(Before, After));
	}

	TEST_METHOD(NewIdsAreLongAndUniqueAcrossTheSet)
	{
		const FString Owner = Write(Set, TEXT("owner"), TEXT("A: One. #line:a1b2c3d4\n"));
		const FString File = Write(Set, TEXT("fresh"), TEXT("B: Two.\nB: Three.\nB: Four.\n"));
		const FDirLabImportResult Result = Import(File);
		ASSERT_THAT(IsNotNull(Result.Asset));
		ASSERT_THAT(AreEqual(3, Result.NewIds));
		const TMap<FString, DirLabImporter::FIdSite> Ids = DirLabImporter::CollectIds(File);
		ASSERT_THAT(AreEqual(3, Ids.Num()));
		for (const TPair<FString, DirLabImporter::FIdSite>& Pair : Ids)
		{
			ASSERT_THAT(AreEqual(8, Pair.Key.Len()));
			for (const TCHAR C : Pair.Key) ASSERT_THAT(IsTrue(FChar::IsHexDigit(C)));
		}
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabImporter::CheckIdsAcrossFiles({ Owner, File }, Diagnostics)));
	}

	TEST_METHOD(LoneFileOutsideASetIsNotCrossChecked)
	{
		IFileManager::Get().Delete(*(Set / TEXT("set.director.ng")));
		Write(Set, TEXT("one"), TEXT("A: One. #line:same\n"));
		const FString File = Write(Set, TEXT("two"), TEXT("B: Two. #line:same\n"));
		ASSERT_THAT(IsFalse(FPaths::IsSamePath(DirLabImporter::FindDirectorRoot(File), Set)));
		ASSERT_THAT(IsNotNull(Import(File).Asset));
	}
};
#endif
