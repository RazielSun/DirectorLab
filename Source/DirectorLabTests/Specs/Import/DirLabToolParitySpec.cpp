// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS && WITH_EDITOR
#include "CQTest.h"
#include "DirLabCore.h"
#include "DirLabFrontEnd.h"
#include "DirLabToolJson.h"
#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace FDirLabToolParitySpecPrivate
{
	FString Fixture(const TCHAR* Name) { return FPaths::ConvertRelativePathToFull(IPluginManager::Get().FindPlugin(TEXT("DirectorLab"))->GetBaseDir() / TEXT("Fixtures") / Name); }
}

using namespace FDirLabToolParitySpecPrivate;

/** The tool's JSON lines are produced from the importer's own diagnostics: code, severity, file, line, column and message must round-trip. */
TEST_CLASS_WITH_FLAGS(FDirLabToolParitySpec, "DirectorLab.Import.ToolParity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(BadEnumLinesEqualImporterDiagnostics)
	{
		const FString File = Fixture(TEXT("Config/bad_enum.director.ng"));
		TArray<uint8> Bytes;
		ASSERT_THAT(IsTrue(FFileHelper::LoadFileToArray(Bytes, *File)));
		const FDirLabConfigCompileResult Result = DirLabCompileDirectorConfig(Bytes, File);
		ASSERT_THAT(IsFalse(Result.bOk));
		ASSERT_THAT(IsTrue(Result.Diagnostics.Num() > 0));
		TArray<FString> Lines;
		DirLabToolJson::DiagnosticLines(Result.Diagnostics).ParseIntoArrayLines(Lines);
		ASSERT_THAT(AreEqual(Result.Diagnostics.Num(), Lines.Num()));
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			const FNodeLangDiagnostic& Expected = Result.Diagnostics[Index];
			TSharedPtr<FJsonObject> Object;
			ASSERT_THAT(IsTrue(FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Lines[Index]), Object) && Object.IsValid()));
			ASSERT_THAT(AreEqual(DirLabToolJson::CodeFor(Expected), Object->GetStringField(TEXT("code"))));
			ASSERT_THAT(AreEqual(Expected.File, Object->GetStringField(TEXT("file"))));
			ASSERT_THAT(AreEqual(Expected.Line, static_cast<int32>(Object->GetNumberField(TEXT("line")))));
			ASSERT_THAT(AreEqual(Expected.ByteColumn, static_cast<int32>(Object->GetNumberField(TEXT("col")))));
			ASSERT_THAT(AreEqual(Expected.Message, Object->GetStringField(TEXT("message"))));
			ASSERT_THAT(AreEqual(Expected.Severity == ENodeLangSeverity::Error ? FString(TEXT("error")) : FString(TEXT("warning")), Object->GetStringField(TEXT("severity"))));
		}
	}

	TEST_METHOD(CodeIgnoresNamesAndNumbers)
	{
		FNodeLangDiagnostic A; A.Message = TEXT("unknown fact 'alpha' at 3");
		FNodeLangDiagnostic B; B.Message = TEXT("unknown fact 'beta' at 41");
		ASSERT_THAT(AreEqual(DirLabToolJson::CodeFor(A), DirLabToolJson::CodeFor(B)));
	}
};
#endif
