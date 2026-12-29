// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabCommandlet.h"

#include "DirLabCanonicalDump.h"
#include "DirLabCore.h"
#include "DirLabDirectorAsset.h"
#include "DirLabDirectorFactory.h"
#include "DirLabScriptAsset.h"
#include "DirLabSettings.h"
#include "DirLabToolJson.h"
#include "DirLabFrontEnd.h"
#include "DirLabImporter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Internationalization/StringTable.h"
#include "ObjectTools.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogDirLabCommandlet, Log, All);

namespace FDirLabCommandlet
{
	FString Param(const FString& Params, const TCHAR* Name, const FString& Default = FString())
	{
		FString Value;
		return FParse::Value(*Params, *FString::Printf(TEXT("%s="), Name), Value, false) ? Value.TrimQuotes() : Default;
	}

	TArray<FString> FilesWithPattern(const FString& Path, const TCHAR* Pattern, const TCHAR* Suffix)
	{
		TArray<FString> Result;
		if (FPaths::FileExists(Path))
		{
			if (Path.EndsWith(Suffix)) Result.Add(FPaths::ConvertRelativePathToFull(Path));
		}
		else IFileManager::Get().FindFilesRecursive(Result, *Path, Pattern, true, false);
		Result.Sort();
		return Result;
	}

	TArray<FString> Files(const FString& Path) { return FilesWithPattern(Path, TEXT("*.dlg.ng"), TEXT(".dlg.ng")); }
	TArray<FString> ConfigFiles(const FString& Path) { return FilesWithPattern(Path, TEXT("*.director.ng"), TEXT(".director.ng")); }

	bool CompileFile(const FString& File, const FDirLabDirectorConfig& Config, FDirLabScript& Out,
		TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *File)) return false;
		FDirLabCompileResult Result = DirLabCompileScreenplay(Bytes, File, Config);
		Out = MoveTemp(Result.Script);
		Diagnostics = MoveTemp(Result.Diagnostics);
		return Result.bOk;
	}

	/** Set by `-json`: diagnostics are collected for the output file instead of being logged. */
	TArray<FNodeLangDiagnostic>* GCollected = nullptr;

	void PrintDiagnostics(const TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		if (GCollected) { GCollected->Append(Diagnostics); return; }
		for (const FNodeLangDiagnostic& Diagnostic : Diagnostics) UE_LOG(LogDirLabCommandlet, Display, TEXT("%s"), *Diagnostic.ToString());
	}

	const FDirLabDirectorConfig* ProjectConfig(const UDirLabDirectorAsset*& OutAsset)
	{
		OutAsset = GetDefault<UDirLabSettings>()->DirectorConfig.LoadSynchronous();
		return OutAsset ? &OutAsset->Config : nullptr;
	}

	/** Warns when the environment the tool just built differs from the one stored in the reimported config asset. */
	void WarnIfStale(const FDirLabDirectorConfig& Config)
	{
		const UDirLabDirectorAsset* Asset = nullptr;
		ProjectConfig(Asset);
		FNodeLangEnvironment Environment;
		FDirLabEnvironmentInfo Info;
		TArray<FNodeLangDiagnostic> Ignored;
		if (!Asset || !DirLabBuildEnvironment(Config, Environment, Info, Ignored) || Asset->EnvironmentInfo.Hash == Info.Hash) return;
		UE_LOG(LogDirLabCommandlet, Warning, TEXT("stale environment: tool hash %016llx differs from the imported asset hash %016llx; reimport with -mode=import and refresh Director/dirlab_env.json"),
			Info.Hash, Asset->EnvironmentInfo.Hash);
	}

	bool WriteOutput(const FString& Output, const FString& Text)
	{
		if (Output.IsEmpty()) { UE_LOG(LogDirLabCommandlet, Error, TEXT("-out=<file> is required for this mode")); return false; }
		return FFileHelper::SaveStringToFile(Text, *Output, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	/** Compiles the folder's one `.director.ng` into a config; the same call the importer makes. */
	bool LoadConfig(const FString& Path, FDirLabDirectorConfig& OutConfig, TArray<FNodeLangDiagnostic>& Diagnostics)
	{
		const TArray<FString> Configs = ConfigFiles(Path);
		if (Configs.Num() != 1) return false;
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Configs[0])) return false;
		FDirLabConfigCompileResult Result = DirLabCompileDirectorConfig(Bytes, Configs[0]);
		Diagnostics.Append(Result.Diagnostics);
		OutConfig = MoveTemp(Result.Config);
		return Result.bOk;
	}

	int32 RunEnvDump(const FString& Path, const FString& Output)
	{
		FDirLabDirectorConfig Config;
		TArray<FNodeLangDiagnostic> Diagnostics;
		if (!LoadConfig(Path, Config, Diagnostics)) { PrintDiagnostics(Diagnostics); return 1; }
		FString Json, Hash;
		if (!DirLabToolJson::EnvironmentJson(Config, Json, Hash, Diagnostics)) { PrintDiagnostics(Diagnostics); return 1; }
		WarnIfStale(Config);
		return WriteOutput(Output, Json) ? 0 : 2;
	}

	int32 RunGraphDump(const FString& File, const FString& Output)
	{
		const UDirLabDirectorAsset* Asset = nullptr;
		FDirLabDirectorConfig Config;
		TArray<FNodeLangDiagnostic> Diagnostics;
		if (const FDirLabDirectorConfig* Loaded = ProjectConfig(Asset)) Config = *Loaded;
		FDirLabScript Script;
		const bool bOk = CompileFile(File, Config, Script, Diagnostics);
		if (!bOk) return WriteOutput(Output, DirLabToolJson::DiagnosticLines(Diagnostics)) ? 1 : 2;
		WarnIfStale(Config);
		return WriteOutput(Output, DirLabToolJson::GraphJson(Script, File, Config)) ? 0 : 2;
	}

	/** One screenplay (the VS Code check on open/save) is checked against its director set: the `.director.ng` of the
	 *  nearest folder above it, otherwise the project's imported config. Its ids are checked against the set's other files. */
	int32 RunCheckFile(const FString& File)
	{
		int32 Failures = 0;
		const FString Root = DirLabImporter::FindDirectorRoot(File);
		FDirLabDirectorConfig Config;
		bool bHaveConfig = false;
		if (!Root.IsEmpty())
		{
			TArray<FNodeLangDiagnostic> ConfigDiagnostics;
			bHaveConfig = LoadConfig(Root, Config, ConfigDiagnostics);
			// The config's own problems belong to the config file; report them only when they stop this check.
			if (!bHaveConfig) { PrintDiagnostics(ConfigDiagnostics); ++Failures; }
		}
		else
		{
			const UDirLabDirectorAsset* Asset = nullptr;
			if (const FDirLabDirectorConfig* Loaded = ProjectConfig(Asset)) { Config = *Loaded; bHaveConfig = true; }
			else UE_LOG(LogDirLabCommandlet, Display, TEXT("%s: warning: no .director.ng above this file and no project DirectorConfig; cross-references are unchecked"), *File);
		}
		FDirLabScript Script;
		TArray<FNodeLangDiagnostic> Diagnostics;
		bool bOk = CompileFile(File, Config, Script, Diagnostics);
		if (bOk && bHaveConfig) bOk = DirLabValidateScript(Script, Config, File, Diagnostics);
		if (bOk && !Root.IsEmpty())
		{
			// Only this file's collisions: the other files are listed first, so every repeat lands on this one.
			TArray<FString> Set = DirLabImporter::ScreenplaysUnder(Root);
			Set.RemoveAll([&File](const FString& Other) { return FPaths::IsSamePath(Other, File); });
			Set.Add(File);
			TArray<FNodeLangDiagnostic> Collisions;
			DirLabImporter::CheckIdsAcrossFiles(Set, Collisions);
			for (FNodeLangDiagnostic& Diagnostic : Collisions)
				if (FPaths::IsSamePath(Diagnostic.File, File)) { Diagnostics.Add(MoveTemp(Diagnostic)); bOk = false; }
		}
		if (!bOk) ++Failures;
		PrintDiagnostics(Diagnostics);
		if (bHaveConfig) WarnIfStale(Config);
		return Failures == 0 ? 0 : 1;
	}

	/** One editor start per save in VS Code: the single-file check's diagnostics and, when the
	 *  file compiles, the graph dump, as one JSON object {"schema":"dirlab.analyze/1","diagnostics":[...],"graph":{...}|null}.
	 *  Exit as `check`: 0 clean, 1 diagnostics, 2 tool problem. */
	int32 RunAnalyze(const FString& File, const FString& Output)
	{
		TArray<FNodeLangDiagnostic> Collected;
		GCollected = &Collected;
		const int32 Result = RunCheckFile(File);
		GCollected = nullptr;
		FString Graph = TEXT("null");
		const UDirLabDirectorAsset* Asset = nullptr;
		FDirLabDirectorConfig Config;
		if (const FDirLabDirectorConfig* Loaded = ProjectConfig(Asset)) Config = *Loaded;
		FDirLabScript Script;
		TArray<FNodeLangDiagnostic> Ignored; // already reported by the check above
		if (CompileFile(File, Config, Script, Ignored)) Graph = DirLabToolJson::GraphJson(Script, File, Config).TrimEnd();
		TArray<FString> Lines;
		for (const FNodeLangDiagnostic& Diagnostic : Collected) Lines.Add(DirLabToolJson::DiagnosticLine(Diagnostic));
		const FString Text = FString::Printf(TEXT("{\"schema\":\"dirlab.analyze/1\",\"diagnostics\":[%s],\"graph\":%s}\n"), *FString::Join(Lines, TEXT(",")), *Graph);
		return WriteOutput(Output, Text) ? Result : 2;
	}

	/** Checks the whole folder together: exactly one config, then every screenplay against it, then ids across the
	 *  screenplays. No writes. */
	int32 RunCheck(const FString& Path)
	{
		if (FPaths::FileExists(Path)) return RunCheckFile(FPaths::ConvertRelativePathToFull(Path));
		int32 Failures = 0;
		const TArray<FString> Configs = ConfigFiles(Path);
		FDirLabConfigCompileResult Config;
		bool bHaveConfig = false;
		if (Configs.Num() > 1)
		{
			UE_LOG(LogDirLabCommandlet, Display, TEXT("%s: error: found %d .director.ng files; exactly one is supported"), *Configs[1], Configs.Num());
			++Failures;
		}
		else if (Configs.Num() == 1)
		{
			TArray<uint8> Bytes;
			if (!FFileHelper::LoadFileToArray(Bytes, *Configs[0])) ++Failures;
			else
			{
				Config = DirLabCompileDirectorConfig(Bytes, Configs[0]);
				bHaveConfig = Config.bOk;
				if (Config.bOk) DirLabValidateSubtitleCapacity(Config.Config, GetDefault<UDirLabSettings>()->SubtitleRowPool, Configs[0], Config.Diagnostics);
				const bool bOk = !Config.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D) { return D.Severity == ENodeLangSeverity::Error; });
				bHaveConfig = bOk;
				if (!bOk) ++Failures;
				PrintDiagnostics(Config.Diagnostics);
			}
		}
		else UE_LOG(LogDirLabCommandlet, Display, TEXT("%s: warning: no .director.ng found; cross-references are unchecked"), *Path);
		for (const FString& File : Files(Path))
		{
			FDirLabScript Script;
			TArray<FNodeLangDiagnostic> Diagnostics;
			bool bOk = CompileFile(File, bHaveConfig ? Config.Config : FDirLabDirectorConfig(), Script, Diagnostics);
			if (bOk && bHaveConfig) bOk = DirLabValidateScript(Script, Config.Config, File, Diagnostics);
			if (!bOk) ++Failures;
			PrintDiagnostics(Diagnostics);
		}
		TArray<FNodeLangDiagnostic> Collisions;
		if (!DirLabImporter::CheckIdsAcrossFiles(Files(Path), Collisions)) ++Failures;
		PrintDiagnostics(Collisions);
		if (bHaveConfig) WarnIfStale(Config.Config);
		return Failures == 0 ? 0 : 1;
	}

	TArray<UDirLabScriptAsset*> FindOrphans(TConstArrayView<UDirLabScriptAsset*> Assets, const FString& SourceRoot)
	{
		TArray<UDirLabScriptAsset*> Orphans;
#if WITH_EDITORONLY_DATA
		const FString Root = FPaths::ConvertRelativePathToFull(SourceRoot);
		for (UDirLabScriptAsset* Asset : Assets)
		{
			if (!Asset || Asset->SourceFile.IsEmpty()) continue;
			const FString Source = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Asset->SourceFile);
			if (FPaths::IsUnderDirectory(Source, Root) && !FPaths::FileExists(Source)) Orphans.Add(Asset);
		}
#endif
		return Orphans;
	}

	/** Deletes the script assets (and their string tables) under Destination whose source under SourceRoot is gone. */
	void DeleteOrphans(const FString& SourceRoot, const FString& Destination)
	{
		IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
		Registry.ScanPathsSynchronous({Destination}, true);
		TArray<FAssetData> Found;
		Registry.GetAssetsByPath(FName(*Destination), Found, true);
		TArray<UDirLabScriptAsset*> Scripts;
		for (const FAssetData& Data : Found)
		{
			if (Data.IsInstanceOf<UDirLabScriptAsset>()) Scripts.Add(Cast<UDirLabScriptAsset>(Data.GetAsset()));
		}
		TArray<UObject*> Doomed;
		for (UDirLabScriptAsset* Orphan : FindOrphans(Scripts, SourceRoot))
		{
			UE_LOG(LogDirLabCommandlet, Display, TEXT("%s: its source %s is gone; deleting the asset"), *Orphan->GetPathName(), *Orphan->SourceFile);
			Doomed.Add(Orphan);
			if (UStringTable* Table = Orphan->StringTable.LoadSynchronous()) Doomed.Add(Table);
		}
		if (!Doomed.IsEmpty()) ObjectTools::DeleteObjectsUnchecked(Doomed);
	}

	int32 RunImport(const FString& Path, const FString& Destination)
	{
		const TArray<FString> Configs = ConfigFiles(Path);
		if (Configs.Num() != 1)
		{
			UE_LOG(LogDirLabCommandlet, Error, TEXT("%s: import requires exactly one .director.ng file; found %d"), *Path, Configs.Num());
			return 1;
		}
		TArray<uint8> ConfigBytes;
		if (!FFileHelper::LoadFileToArray(ConfigBytes, *Configs[0])) return 1;
		FDirLabConfigCompileResult StagedConfig = DirLabCompileDirectorConfig(ConfigBytes, Configs[0]);
		if (StagedConfig.bOk)
		{
			StagedConfig.bOk = DirLabValidateSubtitleCapacity(StagedConfig.Config,
				GetDefault<UDirLabSettings>()->SubtitleRowPool, Configs[0], StagedConfig.Diagnostics);
		}
		PrintDiagnostics(StagedConfig.Diagnostics);
		if (!StagedConfig.bOk) return 1;
		// Nothing is written while two screenplays of the set share an id.
		TArray<FNodeLangDiagnostic> Collisions;
		if (!DirLabImporter::CheckIdsAcrossFiles(Files(Path), Collisions)) { PrintDiagnostics(Collisions); return 1; }
		for (const FString& File : Files(Path))
		{
			TArray<FNodeLangDiagnostic> Diagnostics;
			if (!DirLabImporter::ValidateFile(File, StagedConfig.Config, true, Diagnostics))
			{
				PrintDiagnostics(Diagnostics);
				return 1;
			}
		}

		int32 Failures = 0;
		const UDirLabDirectorAsset* ImportedConfig = nullptr;
		const FString SourceRoot = FPaths::DirectoryExists(Path) ? Path : FPaths::GetPath(Path);
		auto DestinationFor = [&](const FString& File)
		{
			FString Relative = FPaths::GetPath(File);
			FPaths::MakePathRelativeTo(Relative, *(SourceRoot / TEXT("")));
			return Relative == TEXT(".") || Relative.IsEmpty() ? Destination : Destination / Relative;
		};
		for (const FString& File : Configs)
		{
			const FDirLabDirectorImportResult Result = DirLabDirectorImporter::ImportFile(File, DestinationFor(File), true);
			PrintDiagnostics(Result.Diagnostics);
			if (!Result.Asset) ++Failures;
			else if (!ImportedConfig) ImportedConfig = Result.Asset;
		}
		const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
		FString CollectRoot = Settings->ContentRoot.Path;
		while (CollectRoot.EndsWith(TEXT("/"))) CollectRoot.LeftChopInline(1);
		auto IsInstalled = [Settings, &CollectRoot](const UObject* Asset)
		{
			const FSoftObjectPath Soft(Asset);
			if (Settings->ScriptAssets.ContainsByPredicate([&Soft](const TSoftObjectPtr<UDirLabScriptAsset>& S) { return S.ToSoftObjectPath() == Soft; })) return true;
			return Settings->bCollectScriptsUnderRoot && !CollectRoot.IsEmpty() && Soft.GetLongPackageName().StartsWith(CollectRoot + TEXT("/"));
		};
		for (const FString& File : Files(Path))
		{
			FDirLabImportOptions Options;
			Options.bSave = true;
			if (ImportedConfig) Options.Config = &ImportedConfig->Config;
			const FDirLabImportResult Result = DirLabImporter::ImportFile(File, DestinationFor(File), Options);
			PrintDiagnostics(Result.Diagnostics);
			if (!Result.Asset) { ++Failures; continue; }
			// An imported screenplay no world installs would never play, silently.
			if (!IsInstalled(Result.Asset))
			{
				UE_LOG(LogDirLabCommandlet, Warning, TEXT("%s: imported as %s, but no world installs it: add it to DirLabSettings.ScriptAssets or import it under ContentRoot with bCollectScriptsUnderRoot"),
					*File, *Result.Asset->GetPathName());
			}
		}
		if (Failures == 0 && FPaths::DirectoryExists(Path)) DeleteOrphans(SourceRoot, Destination);
		return Failures == 0 ? 0 : 1;
	}

	int32 RunDump(const FString& Path, const FString& Output)
	{
		FDirLabScript Script;
		TArray<FNodeLangDiagnostic> Diagnostics;
		const UDirLabDirectorAsset* Config = GetDefault<UDirLabSettings>()->DirectorConfig.LoadSynchronous();
		if (!CompileFile(Path, Config ? Config->Config : FDirLabDirectorConfig(), Script, Diagnostics)) { PrintDiagnostics(Diagnostics); return 1; }
		return FFileHelper::SaveStringToFile(DirLabCanonicalDump(Script), *Output, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ? 0 : 1;
	}

	int32 RunPaths(const FString& Path, const FString& Output)
	{
		FDirLabScript Script;
		TArray<FNodeLangDiagnostic> Diagnostics;
		const UDirLabDirectorAsset* Config = GetDefault<UDirLabSettings>()->DirectorConfig.LoadSynchronous();
		if (!CompileFile(Path, Config ? Config->Config : FDirLabDirectorConfig(), Script, Diagnostics)) { PrintDiagnostics(Diagnostics); return 1; }
		FString Text;
		for (const FDirLabNodeEntry& Node : Script.Nodes)
		{
			const FDirLabPathReport Report = DirLab::EnumeratePaths(Script, Node.Title);
			Text += FString::Printf(TEXT("%s: %d path(s)\n"), *Node.Title.ToString(), Report.Paths.Num());
		}
		return FFileHelper::SaveStringToFile(Text, *Output) ? 0 : 1;
	}
}

using namespace FDirLabCommandlet;

UDirLabCommandlet::UDirLabCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UDirLabCommandlet::Main(const FString& Params)
{
	const FString Mode = Param(Params, TEXT("mode"));
	FString Path = Param(Params, TEXT("path"), FPaths::ProjectDir() / TEXT("Director"));
	if (FPaths::IsRelative(Path)) Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Path);
	const bool bJson = FParse::Param(*Params, TEXT("json"));
	if (Mode == TEXT("env-dump")) return RunEnvDump(Path, Param(Params, TEXT("out")));
	if (Mode == TEXT("check") && bJson)
	{
		TArray<FNodeLangDiagnostic> Collected;
		GCollected = &Collected;
		const int32 Result = RunCheck(Path);
		GCollected = nullptr;
		return WriteOutput(Param(Params, TEXT("out")), DirLabToolJson::DiagnosticLines(Collected)) ? Result : 2;
	}
	if (Mode == TEXT("check")) return RunCheck(Path);
	if (Mode == TEXT("dump") && bJson) return RunGraphDump(Path, Param(Params, TEXT("out")));
	if (Mode == TEXT("analyze") && bJson) return RunAnalyze(Path, Param(Params, TEXT("out")));
	if (Mode == TEXT("import"))
	{
		// The editor's watcher imports into ContentRoot; a different default here would install two asset sets.
		FString Root = GetDefault<UDirLabSettings>()->ContentRoot.Path;
		while (Root.EndsWith(TEXT("/"))) Root.LeftChopInline(1);
		return RunImport(Path, Param(Params, TEXT("dest"), Root.IsEmpty() ? FString(TEXT("/Game/Director")) : Root));
	}
	if (Mode == TEXT("dump")) return RunDump(Path, Param(Params, TEXT("out")));
	if (Mode == TEXT("paths")) return RunPaths(Path, Param(Params, TEXT("out")));
	UE_LOG(LogDirLabCommandlet, Error, TEXT("unknown -mode=%s (import, dump, paths, check, analyze, env-dump)"), *Mode);
	return 2;
}
