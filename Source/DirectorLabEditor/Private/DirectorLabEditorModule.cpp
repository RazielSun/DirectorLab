// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabCommandlet.h"
#include "DirLabCook.h"
#include "DirLabDirectorAsset.h"
#include "DirLabScriptAsset.h"
#include "DirLabSettings.h"
#include "DirLabSubsystem.h"
#include "GameDelegates.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NodeLangSourceWatcher.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundSubmix.h"

DEFINE_LOG_CATEGORY_STATIC(LogDirectorLabEditor, Log, All);

int32 DirLabCollectCookPackages(const UDirLabSettings& Settings, TArray<FName>& PackagesToCook)
{
	int32 Added = 0;
	auto Add = [&PackagesToCook, &Added](const FSoftObjectPath& Path)
	{
		if (Path.IsNull() || !Path.GetLongPackageName().StartsWith(TEXT("/")) || Path.GetLongPackageName().StartsWith(TEXT("/Script/"))) return;
		const int32 Before = PackagesToCook.Num();
		PackagesToCook.AddUnique(Path.GetLongPackageFName());
		Added += PackagesToCook.Num() - Before;
	};
	Add(Settings.DirectorConfig.ToSoftObjectPath());
	// The scripts a world installs (the configured list and every script under the content root).
	TArray<FSoftObjectPath> Scripts;
	UDirLabSubsystem::GatherScriptPaths(Settings, Scripts);
	for (const FSoftObjectPath& Script : Scripts) Add(Script);
	Add(Settings.ChoiceWidgetClass);
	Add(Settings.SubtitleWidgetClass);
	// Loaded by the runtime from the settings at BeginPlay; null in a packaged game unless cooked.
	Add(Settings.RadioSubmix.ToSoftObjectPath());
	Add(Settings.BarkAttenuation.ToSoftObjectPath());
	for (const TPair<FName, TSoftObjectPtr<USoundConcurrency>>& Pair : Settings.ChannelConcurrency) Add(Pair.Value.ToSoftObjectPath());
	return Added;
}

/** Reimports the project's Director folder when its `.dlg.ng` or `.director.ng` sources change on disk. */
class FDirectorLabEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// The settings hold only soft references (a config object is no package), so the cooker never reached
		// the director config, the scripts, the UI widget classes or the voice routing assets; add them (sequences, string
		// tables and voice follow as soft references of the scripts).
		CookHandle = FGameDelegates::Get().GetModifyCookDelegate().AddLambda(
			[](TConstArrayView<const ITargetPlatform*>, TArray<FName>& PackagesToCook, TArray<FName>&)
			{
				const int32 Added = DirLabCollectCookPackages(*GetDefault<UDirLabSettings>(), PackagesToCook);
				UE_LOG(LogDirectorLabEditor, Display, TEXT("DirectorLab: %d package(s) from DirLabSettings added to the cook"), Added);
			});
		if (IsRunningCommandlet() || !GIsEditor) return;
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FDirectorLabEditorModule::CheckInstalledContent);
		Watcher = MakeUnique<FNodeLangSourceWatcher>(TArray<FString>{TEXT(".dlg.ng"), TEXT(".director.ng")});
		Watcher->OnSourcesChanged().AddRaw(this, &FDirectorLabEditorModule::OnSourcesChanged);
		Watcher->WatchDirectory(FPaths::ProjectDir() / TEXT("Director"));
	}

	virtual void ShutdownModule() override
	{
		FGameDelegates::Get().GetModifyCookDelegate().Remove(CookHandle);
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
		if (Watcher)
		{
			Watcher->OnSourcesChanged().RemoveAll(this);
			Watcher->Shutdown();
			Watcher.Reset();
		}
	}

private:
	FDelegateHandle CookHandle;
	FDelegateHandle PostEngineInitHandle;

	static FString ContentRoot()
	{
		FString Root = GetDefault<UDirLabSettings>()->ContentRoot.Path;
		while (Root.EndsWith(TEXT("/"))) Root.LeftChopInline(1);
		return Root.IsEmpty() ? FString(TEXT("/Game/Director")) : Root;
	}

	static bool FindStaleContent(TArray<FString>& OutProblems)
	{
		const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
		const UDirLabDirectorAsset* Config = Settings->DirectorConfig.LoadSynchronous();
		if (!Config) { OutProblems.Reset(); return false; }  // nothing installed: nothing to check
		TArray<FSoftObjectPath> Paths;
		UDirLabSubsystem::GatherScriptPaths(*Settings, Paths);
		TArray<const UDirLabScriptAsset*> Scripts;
		for (const FSoftObjectPath& Path : Paths) Scripts.Add(Cast<UDirLabScriptAsset>(Path.TryLoad()));
		return !UDirLabSubsystem::CheckContent(Config, Scripts, OutProblems);
	}

	/** A NodeLang update (bytecode, environment hash) or a function provider change makes imported content stale;
	 *  every scene would refuse to start. Reimport it here, or say exactly what to run. */
	void CheckInstalledContent()
	{
		TArray<FString> Problems;
		if (!FindStaleContent(Problems)) return;
		const FString Sources = FPaths::ProjectDir() / TEXT("Director");
		const bool bAuto = GetDefault<UDirLabSettings>()->bAutoReimportStaleContent && !FApp::IsUnattended() && FPaths::DirectoryExists(Sources);
		UE_LOG(LogDirectorLabEditor, Warning, TEXT("DirectorLab: %d imported asset(s) do not match the live expression environment:\n  %s"),
			Problems.Num(), *FString::Join(Problems, TEXT("\n  ")));
		if (bAuto)
		{
			const int32 Result = FDirLabCommandlet::RunImport(Sources, ContentRoot());
			TArray<FString> Remaining;
			if (Result == 0 && !FindStaleContent(Remaining))
			{
				UE_LOG(LogDirectorLabEditor, Display, TEXT("DirectorLab: stale content reimported from %s"), *Sources);
				return;
			}
		}
		UE_LOG(LogDirectorLabEditor, Error, TEXT("DirectorLab content is stale (every scene of it refuses to start). Reimport: UnrealEditor-Cmd %s -run=DirLab -mode=import (or touch a .dlg.ng in %s with the editor open)"),
			*FPaths::GetProjectFilePath(), *Sources);
	}

	void OnSourcesChanged(const TArray<FString>& Paths)
	{
		if (FNodeLangSourceWatcher::ReportDiagnostics(Paths) > 0) return;
		// Config changes affect every screenplay, so the whole folder is validated and committed together.
		const int32 Result = FDirLabCommandlet::RunImport(FPaths::ProjectDir() / TEXT("Director"), ContentRoot());
		UE_LOG(LogDirectorLabEditor, Display, TEXT("reimport of %d changed source(s) %s"), Paths.Num(), Result == 0 ? TEXT("succeeded") : TEXT("failed; assets unchanged"));
	}

	TUniquePtr<FNodeLangSourceWatcher> Watcher;
};

IMPLEMENT_MODULE(FDirectorLabEditorModule, DirectorLabEditor)
