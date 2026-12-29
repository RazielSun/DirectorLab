// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "EditorReimportHandler.h"
#include "Factories/Factory.h"
#include "NodeLangDocument.h"
#include "DirLabDirectorFactory.generated.h"

class UDirLabDirectorAsset;

struct DIRECTORLABEDITOR_API FDirLabDirectorImportResult
{
	UDirLabDirectorAsset* Asset = nullptr;
	TArray<FNodeLangDiagnostic> Diagnostics;
	bool HasErrors() const;
	FString Report() const;
};

namespace DirLabDirectorImporter
{
	/** Parses and validates in memory first; the asset and its speaker String Table change only after that succeeded.
	 *  SubtitleRowPool < 0 reads the project setting. */
	DIRECTORLABEDITOR_API FDirLabDirectorImportResult ImportFile(const FString& SourceFile, const FString& PackagePath, bool bSave, int32 SubtitleRowPool = -1, UDirLabDirectorAsset* Existing = nullptr);
	/** Parse + capacity check only. */
	DIRECTORLABEDITOR_API bool CheckFile(const FString& SourceFile, int32 SubtitleRowPool, TArray<FNodeLangDiagnostic>& OutDiagnostics);
}

UCLASS(hidecategories = Object)
class UDirLabDirectorFactory : public UFactory, public FReimportHandler
{
	GENERATED_BODY()
public:
	UDirLabDirectorFactory();
	virtual bool FactoryCanImport(const FString& Filename) override;
	virtual UObject* FactoryCreateFile(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, const FString& Filename, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled) override;
	virtual bool CanReimport(UObject* Object, TArray<FString>& OutFilenames) override;
	virtual void SetReimportPaths(UObject* Object, const TArray<FString>& NewReimportPaths) override;
	virtual EReimportResult::Type Reimport(UObject* Object) override;
	virtual int32 GetPriority() const override { return ImportPriority; }
};
