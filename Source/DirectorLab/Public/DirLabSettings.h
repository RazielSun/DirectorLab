// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "DirLabSettings.generated.h"

class UDirLabDirectorAsset;
class UDirLabScriptAsset;
class USoundSubmixBase;
class USoundConcurrency;
class USoundAttenuation;

UENUM(BlueprintType)
enum class EDirLabVoicePreload : uint8 { None, OnTrigger, OnLoad };

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "DirectorLab"))
class DIRECTORLAB_API UDirLabSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UDirLabSettings();
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
	virtual void PostInitProperties() override;
	/** Exactly one `.director.ng` asset per project; screenplays are validated against it. */
	UPROPERTY(Config, EditAnywhere, Category = "Assets") TSoftObjectPtr<UDirLabDirectorAsset> DirectorConfig;
	UPROPERTY(Config, EditAnywhere, Category = "Assets") TArray<TSoftObjectPtr<UDirLabScriptAsset>> ScriptAssets;
	/** Every script asset under ContentRoot is installed too (after ScriptAssets, by path), so a new `.dlg.ng`
	 *  plays once it is imported; ScriptAssets only orders or adds scripts outside the root. The cook takes them too. */
	UPROPERTY(Config, EditAnywhere, Category = "Assets") bool bCollectScriptsUnderRoot = true;
	/** Where `-run=DirLab -mode=import` and the editor's source watcher put the assets of <Project>/Director. */
	UPROPERTY(Config, EditAnywhere, Category = "Assets", meta = (ContentDir)) FDirectoryPath ContentRoot;
	/** Editor: at startup the installed content is checked against the live expression environment (NodeLang
	 *  bytecode, function providers); stale content is reimported from <Project>/Director. Off, or in an unattended
	 *  run (automation, build machine): an error names the stale assets and the command that fixes them. */
	UPROPERTY(Config, EditAnywhere, Category = "Assets") bool bAutoReimportStaleContent = true;
	UPROPERTY(Config, EditAnywhere, Category = "Timing") float TimeScale = 1.0f;
	UPROPERTY(Config, EditAnywhere, Category = "Timing") float SecondsPerCharacter = 0.055f;
	UPROPERTY(Config, EditAnywhere, Category = "Timing") float MinLineSeconds = 1.6f;
	UPROPERTY(Config, EditAnywhere, Category = "Timing") float LinePadding = 0.25f;
	/** A delayed scene without `expire` whose speaker is unavailable when the delay ends waits this long for them, then
	 *  ends with SpeakerLost and frees its channel slot; 0 = no limit. */
	UPROPERTY(Config, EditAnywhere, Category = "Timing", meta = (ClampMin = 0)) float SpeakerWaitSeconds = 30.0f;
	/** A line interrupted by a higher-priority scene starts over when its conversation resumes; off: it continues
	 *  mid-word from where the voice paused. A plain host Pause/Resume (pause menu) always continues. */
	UPROPERTY(Config, EditAnywhere, Category = "Timing") bool bRestartInterruptedLine = true;
	/** Seconds of blend when a scene's sequence hands the camera back to gameplay; 0 = cut. */
	UPROPERTY(Config, EditAnywhere, Category = "Camera", meta = (ClampMin = 0)) float CameraReturnBlend = 0.5f;
	/** A rule whose category maps to false here is never started (reject reason `category_disabled`). */
	UPROPERTY(Config, EditAnywhere, Category = "Categories") TMap<FName, bool> CategoryEnablement;
	UPROPERTY(Config, EditAnywhere, Category = "UI", meta = (ClampMin = 1)) int32 SubtitleRowPool = 4;
	/** DirectorLabUI: show the default choice widget for the first local player (a project with its own UI turns it off). */
	UPROPERTY(Config, EditAnywhere, Category = "UI") bool bShowDefaultChoiceUI = true;
	/** DirectorLabUI: show the default subtitles widget. */
	UPROPERTY(Config, EditAnywhere, Category = "UI") bool bShowDefaultSubtitles = true;
	/** A widget class (DirectorLabUI widget subclass or any widget implementing IDirLabPresenter) to use instead. */
	UPROPERTY(Config, EditAnywhere, Category = "UI", meta = (MetaClass = "/Script/UMG.UserWidget")) FSoftClassPath ChoiceWidgetClass;
	UPROPERTY(Config, EditAnywhere, Category = "UI", meta = (MetaClass = "/Script/UMG.UserWidget")) FSoftClassPath SubtitleWidgetClass;
	/** With no game host registered at BeginPlay, use the default host (player pawn listener, default staging,
	 *  script events as Blueprint events). A game host that registers later replaces it. */
	UPROPERTY(Config, EditAnywhere, Category = "Runtime") bool bUseDefaultHost = true;
	/** Off (default): every allowed world installs the assets at BeginPlay. On: an allowed world stays dormant
	 *  (no install, triggers rejected as runtime_disabled, no default host, no default presenters) until the game calls
	 *  UDirLabSubsystem::Activate, e.g. from the mode or the gameplay experience the session chose. */
	UPROPERTY(Config, EditAnywhere, Category = "Runtime") bool bActivateOnRequest = false;
	UPROPERTY(Config, EditAnywhere, Category = "Runtime", meta = (ClampMin = 1)) int32 MaxDeferredTriggers = 64;
	/** DirectorLab is network-safe but does not replicate the story; by default it does not run on a dedicated server
	 *  at all (no subsystem). On: it runs there headless (no presentation, no UI, the default host stages nobody). */
	UPROPERTY(Config, EditAnywhere, Category = "Runtime") bool bRunOnDedicatedServer = false;
	/** The maps DirectorLab runs on (no subsystem on any other map). Empty: every map. A world whose package is not a
	 *  map asset on disk (transient, /Temp, automation worlds) is never filtered. */
	UPROPERTY(Config, EditAnywhere, Category = "Runtime", meta = (AllowedClasses = "/Script/Engine.World")) TArray<FSoftObjectPath> Maps;
	/** True when Maps lets DirectorLab run in World (see Maps). */
	bool AllowsWorld(const UWorld& World) const;
	/** AllowsWorld on a world's package name (`/Game/Maps/Example`, a PIE `UEDPIE_0_` name, `/Engine/Transient`). */
	bool AllowsWorldPackage(const FString& PackageName) const;
	/** Persistent facts and the director's state (once, plays, cooldowns) survive OpenLevel through the game
	 *  instance (UDirLabPersistentState) and are applied to the next world's DirectorLab once its assets are installed. */
	UPROPERTY(Config, EditAnywhere, Category = "Runtime") bool bCarryStateAcrossLevels = true;
	/** Off (default): a scene loads its own sequences when it starts and releases them when it ends. On: every
	 *  sequence of every installed script loads at BeginPlay and stays loaded (the 0.1 behaviour). */
	UPROPERTY(Config, EditAnywhere, Category = "Runtime") bool bPreloadAllSequences = false;
	/** Import only: where the importer looks for <culture>/<line id> voice files. Playback does not depend on it. */
	UPROPERTY(Config, EditAnywhere, Category = "Voice") FDirectoryPath VoiceRoot;
	UPROPERTY(Config, EditAnywhere, Category = "Voice") TSoftObjectPtr<USoundSubmixBase> RadioSubmix;
	UPROPERTY(Config, EditAnywhere, Category = "Voice") TMap<FName, TSoftObjectPtr<USoundConcurrency>> ChannelConcurrency;
	UPROPERTY(Config, EditAnywhere, Category = "Voice") TSoftObjectPtr<USoundAttenuation> BarkAttenuation;
	UPROPERTY(Config, EditAnywhere, Category = "Voice") float VoicePadding = 0.25f;
	/** Seconds a line waits for its voice to load before it runs on the subtitle timing without voice. */
	UPROPERTY(Config, EditAnywhere, Category = "Voice", meta = (ClampMin = 0.1)) float VoiceLoadTimeout = 5.0f;
	UPROPERTY(Config, EditAnywhere, Category = "Voice") EDirLabVoicePreload Preload = EDirLabVoicePreload::OnTrigger;
	UPROPERTY(Config, EditAnywhere, Category = "Voice") bool bVoiceEnabled = true;
};
