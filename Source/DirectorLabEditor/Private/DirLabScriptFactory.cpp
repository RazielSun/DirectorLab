// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabScriptFactory.h"

#include "DirLabImporter.h"
#include "DirLabScriptAsset.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/FeedbackContext.h"
#include "UObject/Package.h"

UDirLabScriptFactory::UDirLabScriptFactory()
{
	SupportedClass = UDirLabScriptAsset::StaticClass();
	bCreateNew = false;
	bEditorImport = true;
	bText = false;
	Formats.Add(TEXT("ng;DirectorLab screenplay (*.dlg.ng)"));
}

bool UDirLabScriptFactory::FactoryCanImport(const FString& Filename)
{
	return Filename.EndsWith(TEXT(".dlg.ng"), ESearchCase::IgnoreCase);
}

UObject* UDirLabScriptFactory::FactoryCreateFile(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, const FString& Filename, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled)
{
	const FString PackagePath = FPackageName::GetLongPackagePath(InParent->GetOutermost()->GetName());
	const FDirLabImportResult Result = DirLabImporter::ImportFile(Filename, PackagePath, FDirLabImportOptions());
	if (Warn && !Result.Diagnostics.IsEmpty()) Warn->Log(Result.HasErrors() ? ELogVerbosity::Error : ELogVerbosity::Warning, Result.Report());
	return Result.Asset;
}

bool UDirLabScriptFactory::CanReimport(UObject* Object, TArray<FString>& OutFilenames)
{
	const UDirLabScriptAsset* Asset = Cast<UDirLabScriptAsset>(Object);
#if WITH_EDITORONLY_DATA
	if (Asset && !Asset->SourceFile.IsEmpty())
	{
		OutFilenames.Add(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Asset->SourceFile));
		return true;
	}
#endif
	return false;
}

void UDirLabScriptFactory::SetReimportPaths(UObject* Object, const TArray<FString>& NewReimportPaths)
{
#if WITH_EDITORONLY_DATA
	if (UDirLabScriptAsset* Asset = Cast<UDirLabScriptAsset>(Object); Asset && NewReimportPaths.Num() == 1)
	{
		Asset->SourceFile = NewReimportPaths[0];
		FPaths::MakePathRelativeTo(Asset->SourceFile, *FPaths::ProjectDir());
	}
#endif
}

EReimportResult::Type UDirLabScriptFactory::Reimport(UObject* Object)
{
	UDirLabScriptAsset* Asset = Cast<UDirLabScriptAsset>(Object);
	TArray<FString> Files;
	if (!Asset || !CanReimport(Asset, Files)) return EReimportResult::Failed;
	const FString PackagePath = FPackageName::GetLongPackagePath(Asset->GetOutermost()->GetName());
	return DirLabImporter::ImportFile(Files[0], PackagePath, FDirLabImportOptions(), Asset).Asset ? EReimportResult::Succeeded : EReimportResult::Failed;
}
