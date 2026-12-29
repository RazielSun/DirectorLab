// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabDirectorFactory.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetData.h"
#include "DirLabDirectorAsset.h"
#include "DirLabEnvironment.h"
#include "DirLabImporter.h"
#include "DirLabScriptAsset.h"
#include "DirLabSettings.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/FeedbackContext.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectIterator.h"

bool FDirLabDirectorImportResult::HasErrors() const
{
	return Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Severity == ENodeLangSeverity::Error; });
}

FString FDirLabDirectorImportResult::Report() const
{
	TArray<FString> Lines;
	for (const FNodeLangDiagnostic& D : Diagnostics) Lines.Add(D.ToString());
	return FString::Join(Lines, TEXT("\n"));
}

namespace FDirLabDirectorImporter
{
	void AddError(FDirLabDirectorImportResult& Result, const FString& File, const FString& Message)
	{
		FNodeLangDiagnostic& D = Result.Diagnostics.AddDefaulted_GetRef();
		D.File = File;
		D.Line = 1;
		D.ByteColumn = 1;
		D.Message = Message;
	}

	bool SaveDirectorPackage(UPackage* Package, UObject* Asset)
	{
		const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(Package, Asset, *Filename, Args);
	}

	template <typename T>
	T* FindOrCreateDirectorObject(const FString& PackagePath, const FString& Name, bool& bCreated)
	{
		UPackage* Package = CreatePackage(*(PackagePath / Name));
		Package->FullyLoad();
		T* Object = FindObject<T>(Package, *Name);
		bCreated = Object == nullptr;
		if (!Object) Object = NewObject<T>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
		return Object;
	}

	TMap<FString, FString> ReadTable(UStringTable* Table)
	{
		TMap<FString, FString> Entries;
		Table->GetStringTable()->EnumerateSourceStrings([&Entries](const FString& Key, const FString& Source) { Entries.Add(Key, Source); return true; });
		return Entries;
	}

	void WriteTable(UStringTable* Table, const FString& Namespace, const TMap<FString, FString>& Entries)
	{
		FStringTableRef Mutable = Table->GetMutableStringTable();
		Mutable->SetNamespace(Namespace);
		Mutable->ClearSourceStrings();
		TArray<FString> Keys;
		Entries.GetKeys(Keys);
		Keys.Sort();
		for (const FString& Key : Keys) Mutable->SetSourceString(Key, Entries[Key], FString());
	}

	FString FullSourcePath(const UDirLabScriptAsset* Asset)
	{
#if WITH_EDITORONLY_DATA
		return Asset && !Asset->SourceFile.IsEmpty()
			? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Asset->SourceFile) : FString();
#else
		return FString();
#endif
	}

	void CollectDependentScripts(const FString& PackagePath, const FString& ConfigSource, TArray<UDirLabScriptAsset*>& Out)
	{
		const FString SourceRoot = FPaths::ConvertRelativePathToFull(FPaths::GetPath(ConfigSource));
		auto Add = [&](UDirLabScriptAsset* Asset)
		{
			if (!Asset || Asset->HasAnyFlags(RF_ClassDefaultObject) || Out.Contains(Asset)) return;
			if (!Asset->GetOutermost()->GetName().StartsWith(PackagePath + TEXT("/"))) return;
			const FString Source = FullSourcePath(Asset);
			if (!Source.IsEmpty() && FPaths::IsUnderDirectory(Source, SourceRoot)) Out.Add(Asset);
		};
		TArray<FAssetData> Assets;
		FAssetRegistryModule::GetRegistry().GetAssetsByPath(FName(*PackagePath), Assets, true);
		for (const FAssetData& Data : Assets)
		{
			if (Data.AssetClassPath == UDirLabScriptAsset::StaticClass()->GetClassPathName()) Add(Cast<UDirLabScriptAsset>(Data.GetAsset()));
		}
		for (TObjectIterator<UDirLabScriptAsset> It; It; ++It) Add(*It);
		Out.Sort([](const UDirLabScriptAsset& A, const UDirLabScriptAsset& B) { return A.GetPathName() < B.GetPathName(); });
	}
}

using namespace FDirLabDirectorImporter;

bool DirLabDirectorImporter::CheckFile(const FString& SourceFile, int32 SubtitleRowPool, TArray<FNodeLangDiagnostic>& OutDiagnostics)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *SourceFile)) return false;
	FDirLabConfigCompileResult Compiled = DirLabCompileDirectorConfig(Bytes, SourceFile);
	OutDiagnostics = MoveTemp(Compiled.Diagnostics);
	if (!Compiled.bOk) return false;
	const int32 Pool = SubtitleRowPool >= 0 ? SubtitleRowPool : GetDefault<UDirLabSettings>()->SubtitleRowPool;
	return DirLabValidateSubtitleCapacity(Compiled.Config, Pool, SourceFile, OutDiagnostics);
}

FDirLabDirectorImportResult DirLabDirectorImporter::ImportFile(const FString& SourceFile, const FString& PackagePath, bool bSave, int32 SubtitleRowPool, UDirLabDirectorAsset* Existing)
{
	FDirLabDirectorImportResult Result;
	if (!SourceFile.EndsWith(TEXT(".director.ng"))) { AddError(Result, SourceFile, TEXT("not a .director.ng file")); return Result; }
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *SourceFile)) { AddError(Result, SourceFile, TEXT("cannot read source")); return Result; }
	FDirLabConfigCompileResult Compiled = DirLabCompileDirectorConfig(Bytes, SourceFile);
	Result.Diagnostics = MoveTemp(Compiled.Diagnostics);
	if (!Compiled.bOk) return Result;
	const int32 Pool = SubtitleRowPool >= 0 ? SubtitleRowPool : GetDefault<UDirLabSettings>()->SubtitleRowPool;
	if (!DirLabValidateSubtitleCapacity(Compiled.Config, Pool, SourceFile, Result.Diagnostics)) return Result;
	FNodeLangEnvironment Environment;
	FDirLabEnvironmentInfo EnvironmentInfo;
	if (!DirLabBuildEnvironment(Compiled.Config, Environment, EnvironmentInfo, Result.Diagnostics)) return Result;

	TArray<UDirLabScriptAsset*> DependentScripts;
	CollectDependentScripts(PackagePath, SourceFile, DependentScripts);
	for (UDirLabScriptAsset* Script : DependentScripts)
	{
		TArray<FNodeLangDiagnostic> ScriptDiagnostics;
		const FString ScriptSource = FullSourcePath(Script);
		if (!DirLabImporter::ValidateFile(ScriptSource, Compiled.Config, true, ScriptDiagnostics))
		{
			Result.Diagnostics.Append(MoveTemp(ScriptDiagnostics));
			return Result;
		}
	}

	FString Name = FPaths::GetCleanFilename(SourceFile);
	Name.RemoveFromEnd(TEXT(".director.ng"));
	TMap<FString, FString> Entries;
	for (const FDirLabSpeakerDef& Speaker : Compiled.Config.Speakers) Entries.Add(Speaker.Name.ToString(), Speaker.Display.IsEmpty() ? Speaker.Name.ToString() : Speaker.Display);

	// Everything above was in memory; objects are touched only from here, with the previous content kept for rollback.
	bool bAssetCreated = false;
	bool bTableCreated = false;
	UDirLabDirectorAsset* Asset = Existing ? Existing : FindOrCreateDirectorObject<UDirLabDirectorAsset>(PackagePath, Name, bAssetCreated);
	UStringTable* Table = FindOrCreateDirectorObject<UStringTable>(PackagePath, TEXT("ST_") + Name + TEXT("_Speakers"), bTableCreated);
	const FDirLabDirectorConfig PreviousConfig = Asset->Config;
	const TSoftObjectPtr<UStringTable> PreviousTable = Asset->SpeakerTable;
	const TMap<FString, FString> PreviousEntries = ReadTable(Table);
	const FString PreviousNamespace = Table->GetStringTable()->GetNamespace();

	Table->Modify();
	WriteTable(Table, UDirLabDirectorAsset::SpeakerNamespace(Name), Entries);
	Table->MarkPackageDirty();
	Asset->Modify();
	Asset->AssetFormatVersion = UDirLabDirectorAsset::CurrentAssetFormatVersion;
	Asset->EnvironmentInfo = EnvironmentInfo;
	Asset->Config = MoveTemp(Compiled.Config);
	Asset->SpeakerTable = Table;
#if WITH_EDITORONLY_DATA
	Asset->SourceFile = SourceFile;
	FPaths::MakePathRelativeTo(Asset->SourceFile, *FPaths::ProjectDir());
#endif
	Asset->MarkPackageDirty();
	for (UDirLabScriptAsset* Script : DependentScripts)
	{
		FDirLabImportOptions Options;
		Options.bWriteBackIds = false;
		// A config change recompiles the dependents without touching their ids; ids are checked when each screenplay
		// itself is imported or checked, so a collision elsewhere does not block the config.
		Options.bCheckIdsAcrossFiles = false;
		Options.bValidateSequences = true;
		Options.Config = &Asset->Config;
		const FDirLabImportResult ScriptResult = DirLabImporter::ImportFile(FullSourcePath(Script), PackagePath, Options, Script);
		Result.Diagnostics.Append(ScriptResult.Diagnostics);
		if (!ScriptResult.Asset)
		{
			WriteTable(Table, PreviousNamespace, PreviousEntries);
			Asset->Config = PreviousConfig;
			Asset->SpeakerTable = PreviousTable;
			AddError(Result, SourceFile, TEXT("dependent screenplay commit failed; previous config restored"));
			return Result;
		}
	}
	if (bSave && (!SaveDirectorPackage(Table->GetOutermost(), Table) || !SaveDirectorPackage(Asset->GetOutermost(), Asset)))
	{
		WriteTable(Table, PreviousNamespace, PreviousEntries);
		Asset->Config = PreviousConfig;
		Asset->SpeakerTable = PreviousTable;
		AddError(Result, SourceFile, TEXT("failed to save imported packages; previous content restored"));
		return Result;
	}
	if (bAssetCreated) FAssetRegistryModule::AssetCreated(Asset);
	if (bTableCreated) FAssetRegistryModule::AssetCreated(Table);
	Result.Asset = Asset;
	return Result;
}

UDirLabDirectorFactory::UDirLabDirectorFactory()
{
	SupportedClass = UDirLabDirectorAsset::StaticClass();
	bCreateNew = false;
	bEditorImport = true;
	bText = false;
	Formats.Add(TEXT("ng;DirectorLab config (*.director.ng)"));
}

bool UDirLabDirectorFactory::FactoryCanImport(const FString& Filename)
{
	return Filename.EndsWith(TEXT(".director.ng"), ESearchCase::IgnoreCase);
}

UObject* UDirLabDirectorFactory::FactoryCreateFile(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, const FString& Filename, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled)
{
	const FString PackagePath = FPackageName::GetLongPackagePath(InParent->GetOutermost()->GetName());
	const FDirLabDirectorImportResult Result = DirLabDirectorImporter::ImportFile(Filename, PackagePath, false);
	if (Warn && !Result.Diagnostics.IsEmpty()) Warn->Log(Result.HasErrors() ? ELogVerbosity::Error : ELogVerbosity::Warning, Result.Report());
	return Result.Asset;
}

bool UDirLabDirectorFactory::CanReimport(UObject* Object, TArray<FString>& OutFilenames)
{
#if WITH_EDITORONLY_DATA
	const UDirLabDirectorAsset* Asset = Cast<UDirLabDirectorAsset>(Object);
	if (Asset && !Asset->SourceFile.IsEmpty())
	{
		OutFilenames.Add(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Asset->SourceFile));
		return true;
	}
#endif
	return false;
}

void UDirLabDirectorFactory::SetReimportPaths(UObject* Object, const TArray<FString>& NewReimportPaths)
{
#if WITH_EDITORONLY_DATA
	if (UDirLabDirectorAsset* Asset = Cast<UDirLabDirectorAsset>(Object); Asset && NewReimportPaths.Num() == 1)
	{
		Asset->SourceFile = NewReimportPaths[0];
		FPaths::MakePathRelativeTo(Asset->SourceFile, *FPaths::ProjectDir());
	}
#endif
}

EReimportResult::Type UDirLabDirectorFactory::Reimport(UObject* Object)
{
	UDirLabDirectorAsset* Asset = Cast<UDirLabDirectorAsset>(Object);
	TArray<FString> Files;
	if (!Asset || !CanReimport(Asset, Files)) return EReimportResult::Failed;
	const FString PackagePath = FPackageName::GetLongPackagePath(Asset->GetOutermost()->GetName());
	return DirLabDirectorImporter::ImportFile(Files[0], PackagePath, false, -1, Asset).Asset ? EReimportResult::Succeeded : EReimportResult::Failed;
}
