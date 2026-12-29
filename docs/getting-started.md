# Getting started with DirectorLab

Install both plugins first ([README, Install](../README.md#install)). Paths below are relative to your project.

## 1. The first scene

Write the config and a scene, import them, point the settings at the config: the
[README quick start](../README.md#quick-start), steps 1 to 4. Then press Play and type `dirlab.play Gate.Reached`.

What happens: the trigger is queued; on its next tick the director looks at every rule whose `trigger` is
`Gate.Reached`, drops those whose filters fail (here none), picks the best, and starts a conversation in the `talk`
channel. The default subtitle widget shows `Guard: Halt. Who goes there?`, then the choice list. A second
`dirlab.play Gate.Reached` is rejected because of `once: true`; `dirlab.trace` prints the decision with its reason.

Check text without starting the game: `Plugins/DirectorLab/Tools/dirlab.sh check --json Director` prints one JSON
line per problem with file and line, and exits 1 when there are errors. After a change to the config it also
warns `stale environment` until you import again.

## 2. Triggers, roles and facts from C++

Add `"DirectorLab"` to your module's `PublicDependencyModuleNames`. A fact must be declared in the config before code
or a scene can use it, and a role names the actor that speaks a speaker's lines:

```
#! nodelang 0.5 directorlab.config
fact(name: gate_open, type: bool)
director(min_line_seconds: 1.6)
talk = channel(slots: 1, queue: true)
guard = speaker(display: "Guard", color: "#78d4ff")
```

```
#! nodelang 0.5 directorlab
gate_closed = node(trigger: Gate.Knocked, channel: talk, roles: [guard], when: "not $gate_open") """
guard: The gate is shut. Come back at dawn.
"""
```

```cpp
#include "DirLabSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

void ReportGateKnocked(AActor* Guard)
{
	UDirLabSubsystem* Director = Guard->GetWorld()->GetSubsystem<UDirLabSubsystem>();
	if (!Director)
	{
		return; // a dedicated server, a map not in DirLabSettings::Maps, or the plugin is disabled
	}
	Director->SetBoolFact(TEXT("gate_open"), false);
	TMap<FName, AActor*> Roles;
	Roles.Add(TEXT("guard"), Guard);
	Director->TriggerWithRoles(TEXT("Gate.Knocked"), Roles, FTransform::Identity, {});
}
```

`TriggerConcept(Name)` is the same without roles. `QueryAvailable` answers "would this start now?" without starting
anything, for an interaction prompt. Facts set from code are global; `fact('key', Role)` in a condition reads a fact
of a role's speaker. Every argument is in [format.md](format.md).

## 3. Your own subtitles

Turn off `bShowDefaultSubtitles` (and `bShowDefaultChoiceUI`) in *Project Settings > Plugins > DirectorLab*, then
either put your widget classes in `SubtitleWidgetClass` / `ChoiceWidgetClass`, bind the Blueprint events
`OnLineStartedEvent` / `OnChoiceStartedEvent` on the subsystem, or listen in C++:

```cpp
#include "DirLabLineView.h"
#include "DirLabSubsystem.h"
#include "Engine/World.h"

void LogDirectorLines(UWorld& World)
{
	if (UDirLabSubsystem* Director = World.GetSubsystem<UDirLabSubsystem>())
	{
		Director->OnLineStarted.AddLambda([](UDirLabConversation*, const FDirLabLineView& Line)
		{
			UE_LOG(LogTemp, Display, TEXT("%s: %s"), *Line.SpeakerDisplay.ToString(), *Line.Text.ToString());
		});
	}
}
```

Answer a choice with `UDirLabConversation::ChooseById` (option ids come in the choice view). For a HUD that is not a
widget, implement `IDirLabPresenter` and call `RegisterPresenter`.

## 4. Saves

`CaptureSaveState()` returns an `FDirLabSaveState` (a USTRUCT: put it in your `USaveGame`); `ApplySaveState(State,
Error)` restores it. Ask `IsSafeToSave(Rule)` first: it is false while a scene still has consequences ahead
(`<<set>>`, `<<event>>`, a jump out of its node). A scene cut off by a load is not counted as played, so it plays
again. Facts declared with `persist: true` and the director's counters also survive `OpenLevel` without a save.

## 5. A host of your own

The default host is enough for single-player and split-screen: it takes input, HUD and fades per staging profile and
treats every living actor as an available speaker. A game that needs more (its own speaker availability, AI that keeps
fighting, a camera system) implements `IDirLabHost` and registers it, or listens to the staging contract
(`OnStagingBegan` / `OnStagingEnded`); both are in [lifecycle.md](lifecycle.md#staging-contract).

## 6. VS Code

`Plugins/DirectorLab/Tools/vscode-directorlab/install.sh` (Linux) or `install.ps1` (Windows) installs the NodeLang
extension from the UnrealNodeLang plugin next to it, then this one. Open the project folder: `.dlg.ng` files get
highlighting, problems on save, `<<jump>>` navigation and *NodeLang: Show Graph*. Run
`Plugins/DirectorLab/Tools/dirlab.sh env-dump > Director/dirlab_env.json` once (and after a config change) for completion
of facts, enums and functions.
