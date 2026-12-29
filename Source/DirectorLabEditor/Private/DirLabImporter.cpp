// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabImporter.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "DirLabCore.h"
#include "DirLabDirectorAsset.h"
#include "DirLabSettings.h"
#include "DirLabFrontEnd.h"
#include "DirLabScriptAsset.h"
#include "HAL/FileManager.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "NodeLang.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "Sound/SoundWave.h"

DEFINE_LOG_CATEGORY_STATIC(LogDirLabImport, Log, All);

bool FDirLabImportResult::HasErrors() const
{
	return Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& Diagnostic) { return Diagnostic.Severity == ENodeLangSeverity::Error; });
}

FString FDirLabImportResult::Report() const
{
	TArray<FString> Lines;
	for (const FNodeLangDiagnostic& Diagnostic : Diagnostics) Lines.Add(Diagnostic.ToString());
	return FString::Join(Lines, TEXT("\n"));
}

namespace FDirLabImporter
{
	void AddImportError(FDirLabImportResult& Result, const FString& File, int32 Line, const FString& Message)
	{
		FNodeLangDiagnostic& Diagnostic = Result.Diagnostics.AddDefaulted_GetRef();
		Diagnostic.File = File;
		Diagnostic.Line = FMath::Max(1, Line);
		Diagnostic.ByteColumn = 1;
		Diagnostic.Message = Message;
	}

	bool SavePackageFile(UPackage* Package, UObject* Asset)
	{
		const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(Package, Asset, *Filename, Args);
	}

	template <typename T>
	T* FindOrCreate(const FString& PackagePath, const FString& Name, bool& bCreated)
	{
		UPackage* Package = CreatePackage(*(PackagePath / Name));
		Package->FullyLoad();
		T* Object = FindObject<T>(Package, *Name);
		bCreated = Object == nullptr;
		if (!Object) Object = NewObject<T>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
		return Object;
	}

	void CollectAstLines(const TArray<FDirLabAstStmt>& Body, TArray<const FDirLabAstStmt*>& Lines, TArray<const FDirLabAstOption*>& Options)
	{
		for (const FDirLabAstStmt& Statement : Body)
		{
			if (Statement.Kind == EDirLabAstKind::Line) Lines.Add(&Statement);
			for (const FDirLabAstOption& Option : Statement.Options) { Options.Add(&Option); CollectAstLines(Option.Body, Lines, Options); }
			for (const FDirLabAstBranch& Branch : Statement.Branches) CollectAstLines(Branch.Body, Lines, Options);
		}
	}

	/** 32-bit ids (8 hex digits; ids written before were 6). `Used` holds every id of the file and of the other
	 *  screenplays of its director set, so a generated id is unique across the set, not only inside the file. */
	FString MakeId(const FString& Node, const FString& Text, int32 Ordinal, TSet<FString>& Used)
	{
		for (int32 Salt = 0;; ++Salt)
		{
			const uint32 Hash = FCrc::StrCrc32(*(Node + TEXT("|") + Text + TEXT("|") + FString::FromInt(Ordinal) + TEXT("|") + FString::FromInt(Salt)));
			const FString Id = FString::Printf(TEXT("%08x"), Hash);
			if (!Used.Contains(Id)) { Used.Add(Id); return Id; }
		}
	}

	struct FInsertion { int32 Byte = 0; FString Text; };

	bool PlanIds(const TArray<uint8>& Bytes, const FString& File, const TSet<FString>& Reserved, TArray<FInsertion>& Insertions, int32& Count, FDirLabImportResult& Result)
	{
		FNodeLangDocument Document;
		TArray<FNodeLangDiagnostic> ParseDiagnostics;
		if (!FNodeLang::Parse(Bytes, File, Document, ParseDiagnostics)) return false;
		TSet<FString> Used = Reserved;
		int32 Ordinal = 0;
		for (const FNodeLangDecl& Decl : Document.Decls)
		{
			const FDirLabParseResult Body = DirLab::ParseScreenplayBody(Decl.Body.Text);
			if (Body.Doc.Nodes.IsEmpty()) continue;
			TArray<const FDirLabAstStmt*> Lines;
			TArray<const FDirLabAstOption*> Options;
			CollectAstLines(Body.Doc.Nodes[0].Body, Lines, Options);
			for (const FDirLabAstStmt* Line : Lines) if (!Line->Id.IsEmpty()) Used.Add(Line->Id);
			for (const FDirLabAstOption* Option : Options) if (!Option->Id.IsEmpty()) Used.Add(Option->Id);
			for (const FDirLabAstStmt* Line : Lines)
			{
				++Ordinal;
				if (!Line->Id.IsEmpty()) continue;
				const int32 FileLine = Document.LineMap.FileLineForBodyLine(Decl.Body, Line->SourceLine);
				const int32 Byte = Document.LineMap.LineEndByte(FileLine);
				if (Byte == INDEX_NONE) { AddImportError(Result, File, FileLine, TEXT("cannot map line id insertion")); return false; }
				Insertions.Add({Byte, TEXT(" #line:") + MakeId(Decl.Name, Line->Text, Ordinal, Used)});
			}
			for (const FDirLabAstOption* Option : Options)
			{
				++Ordinal;
				if (!Option->Id.IsEmpty()) continue;
				const int32 FileLine = Document.LineMap.FileLineForBodyLine(Decl.Body, Option->SourceLine);
				const int32 Byte = Document.LineMap.LineEndByte(FileLine);
				if (Byte == INDEX_NONE) { AddImportError(Result, File, FileLine, TEXT("cannot map option id insertion")); return false; }
				Insertions.Add({Byte, TEXT(" #line:") + MakeId(Decl.Name, Option->Text, Ordinal, Used)});
			}
		}
		Count = Insertions.Num();
		return true;
	}

	TArray<uint8> ApplyInsertions(const TArray<uint8>& Original, TArray<FInsertion> Insertions)
	{
		Insertions.Sort([](const FInsertion& A, const FInsertion& B) { return A.Byte > B.Byte; });
		TArray<uint8> Result = Original;
		for (const FInsertion& Insertion : Insertions)
		{
			FTCHARToUTF8 Utf8(*Insertion.Text);
			Result.Insert(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Insertion.Byte);
		}
		return Result;
	}

	bool ValidateSequences(const FDirLabScript& Script, const FString& File, FDirLabImportResult& Result, TMap<FSoftObjectPath, TSoftObjectPtr<ULevelSequence>>& Out)
	{
		for (int32 NodeIndex = 0; NodeIndex < Script.Nodes.Num(); ++NodeIndex)
		{
			const int32 End = Script.Nodes.IsValidIndex(NodeIndex + 1) ? Script.Nodes[NodeIndex + 1].FirstStep : Script.Steps.Num();
			for (int32 StepIndex = Script.Nodes[NodeIndex].FirstStep; StepIndex < End; ++StepIndex)
			{
				const FDirLabStep& Step = Script.Steps[StepIndex];
				if (Step.Type != EDirLabStepType::Command || Step.Name != TEXT("sequence")) continue;
				const FString* Text = Step.Args.Find(TEXT("0"));
				const FSoftObjectPath Path(Text ? *Text : FString());
				ULevelSequence* Sequence = Cast<ULevelSequence>(Path.TryLoad());
				if (!Sequence) { AddImportError(Result, File, Step.SourceLine, TEXT("sequence path does not resolve to ULevelSequence: ") + Path.ToString()); return false; }
				const FString* Marker = Step.Args.Find(TEXT("marker"));
				const FString* To = Step.Args.Find(TEXT("to"));
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				if (!Marker || !To || !MovieScene || MovieScene->FindMarkedFrameByLabel(*Marker) == INDEX_NONE || MovieScene->FindMarkedFrameByLabel(*To) == INDEX_NONE)
				{ AddImportError(Result, File, Step.SourceLine, TEXT("sequence marker or end marker is missing")); return false; }
				for (FName Role : Script.Nodes[NodeIndex].Rules.Roles)
					if (Sequence->FindBindingsByTag(Role).IsEmpty()) { AddImportError(Result, File, Step.SourceLine, TEXT("sequence binding tag is missing: ") + Role.ToString()); return false; }
				// The loaded object, not the text: a path that went through a redirector stores where the sequence is now.
				Out.Add(Path, TSoftObjectPtr<ULevelSequence>(Sequence));
			}
		}
		return true;
	}

	FString ContextNotes(const FDirLabScript& Script, const TArray<TArray<int32>>& Previous, int32 LineIndex)
	{
		TArray<FString> Parts;
		for (int32 PreviousLine : Previous[LineIndex]) Parts.Add(TEXT("After ") + Script.Lines[PreviousLine].Speaker.ToString() + TEXT(": \"") + Script.Lines[PreviousLine].Text.Left(80) + TEXT("\""));
		return FString::Join(Parts, TEXT("; "));
	}

	/** Voice files: <Root>/<culture>/<line id>, or <Root>/<culture>/<script>/<line id> (a per-script folder keeps
	 *  two scripts' ids apart; it wins over the flat file when both exist). */
	TArray<FDirLabVoiceEntry> CollectVoice(const FDirLabScript& Script, const FString& ScriptName, FString Root)
	{
		TArray<FDirLabVoiceEntry> Result;
		Root.RemoveFromEnd(TEXT("/"));
		if (Root.IsEmpty() || !FPackageName::IsValidLongPackageName(Root)) return Result;
		TSet<FName> LineIds;
		for (const FDirLabLine& Line : Script.Lines) LineIds.Add(Line.Id);
		FARFilter Filter;
		Filter.PackagePaths.Add(FName(*Root));
		Filter.ClassPaths.Add(USoundWave::StaticClass()->GetClassPathName());
		Filter.bRecursivePaths = true;
		Filter.bRecursiveClasses = true;
		TArray<FAssetData> Assets;
		FAssetRegistryModule::GetRegistry().GetAssets(Filter, Assets);
		const FString Prefix = Root + TEXT("/");
		for (const FAssetData& Data : Assets)
		{
			const FString Package = Data.PackageName.ToString();
			if (!Package.StartsWith(Prefix)) continue;
			TArray<FString> Parts;
			Package.RightChop(Prefix.Len()).ParseIntoArray(Parts, TEXT("/"));
			const bool bPerScript = Parts.Num() == 3 && Parts[1].Equals(ScriptName, ESearchCase::IgnoreCase);
			if (Parts.Num() != 2 && !bPerScript) continue;
			const FString Culture = Parts[0];
			const FName LineId(*Parts.Last());
			if (Culture.IsEmpty() || !LineIds.Contains(LineId) || Data.AssetName != LineId) continue;
			if (FDirLabVoiceEntry* Existing = Result.FindByPredicate([&](const FDirLabVoiceEntry& E) { return E.LineId == LineId && E.Culture == Culture; }))
			{
				if (bPerScript) Existing->Sound = TSoftObjectPtr<USoundWave>(Data.GetSoftObjectPath());
				continue;
			}
			FDirLabVoiceEntry& Entry = Result.AddDefaulted_GetRef();
			Entry.LineId = LineId;
			Entry.Culture = Culture;
			Entry.Sound = TSoftObjectPtr<USoundWave>(Data.GetSoftObjectPath());
		}
		Result.Sort([](const FDirLabVoiceEntry& A, const FDirLabVoiceEntry& B)
		{
			if (A.Culture != B.Culture) return A.Culture < B.Culture;
			if (A.LineId != B.LineId) return A.LineId.LexicalLess(B.LineId);
			return A.Sound.ToString() < B.Sound.ToString();
		});
		return Result;
	}
}

using namespace FDirLabImporter;

TMap<FString, DirLabImporter::FIdSite> DirLabImporter::CollectIds(const FString& SourceFile)
{
	TMap<FString, FIdSite> Result;
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *SourceFile)) return Result;
	FNodeLangDocument Document;
	TArray<FNodeLangDiagnostic> Ignored;
	if (!FNodeLang::Parse(Bytes, SourceFile, Document, Ignored)) return Result;
	for (const FNodeLangDecl& Decl : Document.Decls)
	{
		const FDirLabParseResult Body = DirLab::ParseScreenplayBody(Decl.Body.Text);
		if (Body.Doc.Nodes.IsEmpty()) continue;
		TArray<const FDirLabAstStmt*> Lines;
		TArray<const FDirLabAstOption*> Options;
		CollectAstLines(Body.Doc.Nodes[0].Body, Lines, Options);
		auto Add = [&](const FString& Id, int32 BodyLine)
		{
			if (Id.IsEmpty() || Result.Contains(Id)) return;
			Result.Add(Id, FIdSite{ SourceFile, Document.LineMap.FileLineForBodyLine(Decl.Body, BodyLine) });
		};
		for (const FDirLabAstStmt* Line : Lines) Add(Line->Id, Line->SourceLine);
		for (const FDirLabAstOption* Option : Options) Add(Option->Id, Option->SourceLine);
	}
	return Result;
}

FString DirLabImporter::FindDirectorRoot(const FString& SourceFile)
{
	const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FString Dir = FPaths::GetPath(FPaths::ConvertRelativePathToFull(SourceFile));
	while (!Dir.IsEmpty())
	{
		TArray<FString> Configs;
		IFileManager::Get().FindFiles(Configs, *(Dir / TEXT("*.director.ng")), true, false);
		if (!Configs.IsEmpty()) return Dir;
		// Walk up only inside the project; a file elsewhere is checked against its own folder alone.
		if (FPaths::IsSamePath(Dir, Project) || !FPaths::IsUnderDirectory(Dir, Project)) break;
		const FString Parent = FPaths::GetPath(Dir);
		if (Parent.IsEmpty() || Parent == Dir) break;
		Dir = Parent;
	}
	return FString();
}

TArray<FString> DirLabImporter::ScreenplaysUnder(const FString& Root)
{
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*.dlg.ng"), true, false);
	for (FString& File : Files) File = FPaths::ConvertRelativePathToFull(File);
	Files.Sort();
	return Files;
}

namespace FDirLabImporter
{
	void AddIdCollision(TArray<FNodeLangDiagnostic>& Out, const FString& Id, const DirLabImporter::FIdSite& Here, const DirLabImporter::FIdSite& First)
	{
		FNodeLangDiagnostic& Diagnostic = Out.AddDefaulted_GetRef();
		Diagnostic.File = Here.File;
		Diagnostic.Line = FMath::Max(1, Here.Line);
		Diagnostic.ByteColumn = 1;
		Diagnostic.Message = FString::Printf(TEXT("line id '%s' is also used in %s:%d; ids are global across the director set (voice files and saves find lines by id). Remove this '#line:%s' and import again to get a new id"),
			*Id, *FPaths::GetCleanFilename(First.File), First.Line, *Id);
	}
}

bool DirLabImporter::CheckIdsAcrossFiles(TConstArrayView<FString> Files, TArray<FNodeLangDiagnostic>& OutDiagnostics)
{
	TMap<FString, FIdSite> Seen;
	bool bUnique = true;
	for (const FString& File : Files)
	{
		for (const TPair<FString, FIdSite>& Pair : CollectIds(File))
		{
			if (const FIdSite* First = Seen.Find(Pair.Key))
			{
				AddIdCollision(OutDiagnostics, Pair.Key, Pair.Value, *First);
				bUnique = false;
			}
			else Seen.Add(Pair.Key, Pair.Value);
		}
	}
	return bUnique;
}

bool DirLabImporter::CheckFile(const FString& SourceFile, TArray<FNodeLangDiagnostic>& OutDiagnostics)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *SourceFile)) return false;
	const UDirLabDirectorAsset* ConfigAsset = GetDefault<UDirLabSettings>()->DirectorConfig.LoadSynchronous();
	const FDirLabDirectorConfig EmptyConfig;
	FDirLabCompileResult Compile = DirLabCompileScreenplay(Bytes, SourceFile, ConfigAsset ? ConfigAsset->Config : EmptyConfig);
	OutDiagnostics = MoveTemp(Compile.Diagnostics);
	return Compile.bOk;
}

bool DirLabImporter::ValidateFile(const FString& SourceFile, const FDirLabDirectorConfig& Config,
	bool bValidateSequences, TArray<FNodeLangDiagnostic>& OutDiagnostics)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *SourceFile))
	{
		FDirLabImportResult Result;
		AddImportError(Result, SourceFile, 1, TEXT("cannot read source"));
		OutDiagnostics = MoveTemp(Result.Diagnostics);
		return false;
	}
	FDirLabCompileResult Compiled = DirLabCompileScreenplay(Bytes, SourceFile, Config);
	OutDiagnostics = MoveTemp(Compiled.Diagnostics);
	if (!Compiled.bOk || !DirLabValidateScript(Compiled.Script, Config, SourceFile, OutDiagnostics)) return false;
	if (bValidateSequences)
	{
		FDirLabImportResult Result;
		TMap<FSoftObjectPath, TSoftObjectPtr<ULevelSequence>> Sequences;
		if (!ValidateSequences(Compiled.Script, SourceFile, Result, Sequences))
		{
			OutDiagnostics.Append(MoveTemp(Result.Diagnostics));
			return false;
		}
	}
	return true;
}

FDirLabImportResult DirLabImporter::ImportFile(const FString& SourceFile, const FString& PackagePath, const FDirLabImportOptions& Options, UDirLabScriptAsset* Existing)
{
	FDirLabImportResult Result;
	if (!SourceFile.EndsWith(TEXT(".dlg.ng"))) { AddImportError(Result, SourceFile, 1, TEXT("not a .dlg.ng file")); return Result; }
	TArray<uint8> Original;
	if (!FFileHelper::LoadFileToArray(Original, *SourceFile)) { AddImportError(Result, SourceFile, 1, TEXT("cannot read source")); return Result; }
	const FDirLabDirectorConfig* Config = Options.Config;
	if (!Config && Options.bUseProjectConfig)
	{
		const UDirLabDirectorAsset* ConfigAsset = GetDefault<UDirLabSettings>()->DirectorConfig.LoadSynchronous();
		if (ConfigAsset) Config = &ConfigAsset->Config;
	}
	const FDirLabDirectorConfig EmptyConfig;
	const FDirLabDirectorConfig& CompileConfig = Config ? *Config : EmptyConfig;
	FDirLabCompileResult Initial = DirLabCompileScreenplay(Original, SourceFile, CompileConfig);
	Result.Diagnostics = Initial.Diagnostics;
	if (!Initial.bOk) return Result;
	// The other screenplays of the director set own their ids; this file may neither repeat nor be given one of them.
	TSet<FString> Reserved;
	if (Options.bCheckIdsAcrossFiles)
	{
		const FString Root = DirLabImporter::FindDirectorRoot(SourceFile);
		const FString Self = FPaths::ConvertRelativePathToFull(SourceFile);
		if (!Root.IsEmpty())
		{
			TMap<FString, DirLabImporter::FIdSite> Others;
			for (const FString& Other : DirLabImporter::ScreenplaysUnder(Root))
			{
				if (FPaths::IsSamePath(Other, Self)) continue;
				for (const TPair<FString, DirLabImporter::FIdSite>& Pair : DirLabImporter::CollectIds(Other)) Others.FindOrAdd(Pair.Key, Pair.Value);
			}
			bool bCollides = false;
			for (const TPair<FString, DirLabImporter::FIdSite>& Pair : DirLabImporter::CollectIds(SourceFile))
			{
				if (const DirLabImporter::FIdSite* First = Others.Find(Pair.Key)) { AddIdCollision(Result.Diagnostics, Pair.Key, Pair.Value, *First); bCollides = true; }
			}
			if (bCollides) return Result;
			Others.GetKeys(Reserved);
		}
	}
	TArray<FInsertion> Insertions;
	if (Options.bWriteBackIds && !PlanIds(Original, SourceFile, Reserved, Insertions, Result.NewIds, Result)) return Result;
	const TArray<uint8> FinalBytes = ApplyInsertions(Original, Insertions);
	FDirLabCompileResult Final = DirLabCompileScreenplay(FinalBytes, SourceFile, CompileConfig);
	Result.Diagnostics = Final.Diagnostics;
	if (!Final.bOk) return Result;
	if (Config)
	{
		if (!DirLabValidateScript(Final.Script, *Config, SourceFile, Final.Diagnostics)) { Result.Diagnostics = Final.Diagnostics; return Result; }
	}
	else
	{
		FNodeLangDiagnostic& Warning = Final.Diagnostics.AddDefaulted_GetRef();
		Warning.Severity = ENodeLangSeverity::Warning;
		Warning.File = SourceFile;
		Warning.Line = 1;
		Warning.ByteColumn = 1;
		Warning.Message = TEXT("no director config is set; channel, category, pool, profile and speaker references are unchecked");
	}
	Result.Diagnostics = Final.Diagnostics;
	const FString VoiceRoot = Options.bOverrideVoiceRoot ? Options.VoiceRootOverride : GetDefault<UDirLabSettings>()->VoiceRoot.Path;
	FString ScriptName = FPaths::GetCleanFilename(SourceFile);
	ScriptName.RemoveFromEnd(TEXT(".dlg.ng"));
	TArray<FDirLabVoiceEntry> Voice = CollectVoice(Final.Script, ScriptName, VoiceRoot);
	TMap<FSoftObjectPath, TSoftObjectPtr<ULevelSequence>> Sequences;
	if (Options.bValidateSequences && !ValidateSequences(Final.Script, SourceFile, Result, Sequences)) return Result;
	if (!Insertions.IsEmpty())
	{
		// Only a write-back needs a writable source (a synced, not checked-out Perforce file imports fine as long as
		// every line already has its id).
		if (IFileManager::Get().IsReadOnly(*SourceFile))
		{
			AddImportError(Result, SourceFile, 1, FString::Printf(TEXT("source is read-only and %d line id(s) must be written into it; check it out (or make it writable) and import again"), Insertions.Num()));
			return Result;
		}
		const FString Temp = SourceFile + TEXT(".tmp");
		if (!FFileHelper::SaveArrayToFile(FinalBytes, *Temp) || !IFileManager::Get().Move(*SourceFile, *Temp, true, true, false, true))
		{
			IFileManager::Get().Delete(*Temp);
			AddImportError(Result, SourceFile, 1, TEXT("atomic source write failed"));
			return Result;
		}
		Result.bWroteBack = true;
	}
	FString Name = FPaths::GetCleanFilename(SourceFile);
	Name.RemoveFromEnd(TEXT(".dlg.ng"));
	bool bAssetCreated = false;
	UDirLabScriptAsset* Asset = Existing ? Existing : FindOrCreate<UDirLabScriptAsset>(PackagePath, Name, bAssetCreated);
	bool bTableCreated = false;
	UStringTable* Table = FindOrCreate<UStringTable>(PackagePath, TEXT("ST_") + Name, bTableCreated);
	Table->Modify();
	FStringTableRef Mutable = Table->GetMutableStringTable();
	Mutable->SetNamespace(Name);
	Mutable->ClearSourceStrings();
	Mutable->ClearMetaData();
	const TArray<TArray<int32>> Previous = DirLab::ComputePreviousLines(Final.Script);
	for (int32 Index = 0; Index < Final.Script.Lines.Num(); ++Index)
	{
		const FDirLabLine& Line = Final.Script.Lines[Index];
		Mutable->SetSourceString(Line.Id.ToString(), Line.Text, ContextNotes(Final.Script, Previous, Index));
		Mutable->SetMetaData(Line.Id.ToString(), TEXT("Speaker"), Line.Speaker.ToString());
		Mutable->SetMetaData(Line.Id.ToString(), TEXT("Context"), ContextNotes(Final.Script, Previous, Index));
	}
	Table->MarkPackageDirty();
	Asset->Modify();
	Asset->AssetFormatVersion = UDirLabScriptAsset::CurrentAssetFormatVersion;
	Asset->EnvironmentInfo = Final.EnvironmentInfo;
	Asset->Script = MoveTemp(Final.Script);
	Asset->StringTable = Table;
	Asset->Sequences = MoveTemp(Sequences);
	// The runtime resolves <<sequence>> by the text as written; the soft reference behind it follows renames and the cook.
	Asset->SequenceRefs.Reset();
	for (const FDirLabStep& Step : Asset->Script.Steps)
	{
		if (Step.Type != EDirLabStepType::Command || Step.Name != TEXT("sequence")) continue;
		const FString* Text = Step.Args.Find(TEXT("0"));
		if (const TSoftObjectPtr<ULevelSequence>* Ref = Text ? Asset->Sequences.Find(FSoftObjectPath(*Text)) : nullptr) Asset->SequenceRefs.Add(*Text, *Ref);
	}
	Asset->Voice = MoveTemp(Voice);
#if WITH_EDITORONLY_DATA
	Asset->SourceFile = SourceFile;
	FPaths::MakePathRelativeTo(Asset->SourceFile, *FPaths::ProjectDir());
#endif
	Asset->MarkPackageDirty();
	Asset->RebuildSnapshot();
	if (bAssetCreated) FAssetRegistryModule::AssetCreated(Asset);
	if (bTableCreated) FAssetRegistryModule::AssetCreated(Table);
	if (Options.bSave && (!SavePackageFile(Table->GetOutermost(), Table) || !SavePackageFile(Asset->GetOutermost(), Asset)))
	{
		AddImportError(Result, SourceFile, 1, TEXT("failed to save imported packages"));
		return Result;
	}
	Result.Asset = Asset;
	return Result;
}
