# DirectorLab

<p>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="License: MIT"></a>
  <img src="https://img.shields.io/badge/Unreal_Engine-5.8_%7C_5.9-313131.svg" alt="Unreal Engine 5.8 and 5.9">
  <img src="https://img.shields.io/badge/tested_on-Linux-lightgrey.svg" alt="Tested on Linux">
  <img src="https://img.shields.io/badge/version-0.4.0_beta-orange.svg" alt="Version 0.4.0 beta">
</p>

A story director for Unreal Engine: dialogue scenes, radio calls and combat callouts written as text. Game code reports
what happened (a *trigger*); the director picks a scene that fits (conditions, cooldowns, channels, priorities), plays its
lines, choices, voice and Level Sequence shots, and remembers what was said.

**Status:** beta, version 0.4.0, for Unreal Engine 5.8 and 5.9 (built and tested on Linux for this release; Win64 and
Mac were not built for it; see [What was run](#what-was-run)). The text formats and the C++ API may still change between
minor versions; breaking changes are marked in [CHANGELOG.md](CHANGELOG.md). Needs the
[UnrealNodeLang](https://github.com/RazielSun/UnrealNodeLang) plugin. License: [MIT](LICENSE).

<p align="center"><img src="docs/images/dialogue_graph.png" alt="A DirectorLab dialogue file in VS Code: on the left the .dlg.ng text with a trigger, options, a condition and jumps between nodes; in the middle the graph of its nodes; on the right every path through each node, option by option" width="100%"></p>

## Why

Most games that talk to the player end up with the same pile: a Level Sequence per cutscene, a Blueprint per trigger
volume that plays a sound and shows a subtitle, a hand-made "has this been said already" flag per line, and a second
system for combat barks that fights the first one for the speaker. DirectorLab is for projects that want that as one
thing, written as text:

- **Scenes are text files.** A `.dlg.ng` screenplay holds lines, choices, `<<if>>`, random variants, jumps, events and
  shots; a writer edits it in any editor, it diffs and merges like code, and `#line:` ids keep voice files and saves
  stable when the text changes.
- **Game code says what happened, not what to play.** `TriggerConcept("Gate.Reached")` or `TriggerWithRoles(...)`.
  The director chooses among the rules for that trigger by conditions on facts, `once`, `max_plays`, cooldowns per
  rule, speaker and topic, priority and specificity, and it says why it rejected the others (`dirlab.trace`).
- **One place decides who talks.** Channels (slots, queue, gap, hearing distance, radio), interruptions (drop, pause,
  resume, restart), story silence between story scenes: a callout cannot talk over the briefing by accident.
- **The rest of a scene comes with it.** Voice per culture found by line id, String Table localization, Level
  Sequence shots with markers, staging profiles (input, HUD, camera, AI hold, fades, skip), default subtitle and choice
  widgets, saves that never replay half a scene's consequences.
- **Checked before you press Play.** The importer and `Tools/dirlab.sh check` report unknown speakers, channels,
  facts and types with file and line; the VS Code extension shows them as you type and draws the dialogue graph.

It is **not for** projects that want to author dialogue in a node graph inside the editor (there is none; the graph in
VS Code is a view), linear cinematics with no branching or reactivity (Level Sequencer alone is simpler), or a game
that needs the story replicated from a server (each client runs its own). It ships no art, voice, maps or Blueprint
content. What else it does not do is under [Limitations](#limitations).

## Install

1. A C++ project (a Blueprint-only project gets a C++ class from **Tools > New C++ Class** first).
2. Put **both** plugins in `<Project>/Plugins/`:

   ```bash
   git clone https://github.com/RazielSun/UnrealNodeLang Plugins/UnrealNodeLang
   git clone https://github.com/RazielSun/DirectorLab Plugins/DirectorLab
   ```

   or unpack the releases there. Copy or clone them; do not symlink them, since UnrealBuildTool can fail on a plugin
   reached through a link. Plugins kept outside the project are listed in the `.uproject`'s
   `AdditionalPluginDirectories`. DirectorLab 0.4.0 needs UnrealNodeLang 0.8.0 or later.
3. Enable DirectorLab in the `.uproject` (or **Edit > Plugins > Gameplay > DirectorLab**); it enables UnrealNodeLang
   itself:

   ```json
   "Plugins": [ { "Name": "DirectorLab", "Enabled": true } ]
   ```

4. Only for C++ that uses DirectorLab types, add the module to your game module's `Build.cs`:

   ```csharp
   PublicDependencyModuleNames.AddRange(new string[] { "DirectorLab" });
   ```

5. Build the editor target. The test module is for editor targets only; a game build carries neither the specs nor
   `CQTest`.

## Quick start

With both plugins installed and the editor built:

1. `<Project>/Director/story.director.ng`, the one config of the project:

   ```
   #! nodelang 0.5 directorlab.config
   director(min_line_seconds: 1.6)
   talk = channel(slots: 1, queue: true)
   guard = speaker(display: "Guard", color: "#78d4ff")
   ```
2. `<Project>/Director/gate.dlg.ng`, a scene:

   ```
   #! nodelang 0.5 directorlab
   gate = node(trigger: Gate.Reached, channel: talk, once: true) """
   guard: Halt. Who goes there?
   -> A friend.
       guard: Then come in, friend.
   -> Nobody.
       guard: Nobody may pass.
   """
   ```
3. Import, with the editor closed: `Plugins/DirectorLab/Tools/dirlab.sh import` (Linux) or
   `Plugins\DirectorLab\Tools\dirlab.ps1 import` (Windows). Assets go to `/Game/Director`, and the import writes a
   `#line:` id after every line. While the editor is open, a saved file is reimported by itself.
4. *Project Settings > Plugins > DirectorLab*: set `Director Config` to the imported `story` asset.
5. Press Play and type `dirlab.play Gate.Reached` in the console, or call `TriggerConcept("Gate.Reached")` on the
   `DirectorLab Subsystem` from Blueprint or C++. The default widgets show the guard's line and the two options; a
   second trigger plays nothing (`once`), and `dirlab.trace` says why.

The same steps with C++ triggers, roles, facts, your own subtitles and saves are in
[docs/getting-started.md](docs/getting-started.md).

## Compared with what you would use otherwise

| | Level Sequencer | Blueprint level script / trigger volumes | State Tree (or Behavior Tree) | Dialogue plugins (Yarn Spinner, Ink, articy:draft, node-graph dialogue editors) | DirectorLab |
|---|---|---|---|---|---|
| Authoring | timeline in the editor | graphs per level or actor | graph asset in the editor | their own script or graph tool | text files (`.dlg.ng`, `.director.ng`), any editor; VS Code extension |
| Branching, choices | no (one timeline; branching by Blueprint) | by hand | yes, as states | yes, their core | yes: options, `<<if>>`, variants, jumps |
| Which scene plays when | the caller decides | the graph decides | transitions | the caller decides which node to run | rules: trigger, conditions, `once`, cooldowns, priority, specificity, with a decision trace |
| Two scenes at once (barks vs story) | by hand | by hand | one tree per agent | usually one dialogue at a time | channels, queues, interruptions, story silence |
| Voice, subtitles, localization | audio tracks, subtitles by hand | by hand | by hand | varies; usually your code | voice by line id per culture, String Tables, default widgets |
| Cutscene shots | its core | starts sequences | starts sequences | your code | `<<sequence>>` with markers, played by the scene |
| Saves | none | by hand | by hand | variable storage, your code | facts and counters saved; a cut-off scene replays |
| Checked before Play | no | Blueprint compile | asset compile | their own compiler | import and `dirlab check` with file and line |
| Status | part of the engine, stable | part of the engine | part of the engine | mature, large user bases | one author, beta |

Where the others are better. **Level Sequencer** is the right tool for an authored cinematic: animation, camera work and
timing are edited visually, and DirectorLab only starts a sequence and waits for markers in it. **Blueprint** is the
quickest way to make one door say one line, and every Unreal user already knows it. **State Tree** is built for agent
behaviour with editor debugging; DirectorLab does not drive AI, it only holds it while a scene runs. **Yarn Spinner,
Ink and articy:draft** have years of use, writer-friendly tools, large communities and, for articy, a full visual
editor and database; DirectorLab's format is smaller, has no standalone writing app, and one person maintains it. Pick
DirectorLab when the problem is *choosing and scheduling* many reactive scenes and barks in an Unreal game, not when
you need a writing tool. This comparison is by features, from each tool's public documentation; nothing was measured.

## Documentation

Read these in this order:

| Document | For |
|---|---|
| [docs/getting-started.md](docs/getting-started.md) | The first scene, triggers and roles from C++, facts, your own subtitles, saves, the VS Code extension |
| [docs/format.md](docs/format.md) | Every argument of `.dlg.ng` screenplays and the `.director.ng` config, and how rules are chosen |
| [docs/lifecycle.md](docs/lifecycle.md) | How a scene starts and ends, interruptions, saves, the staging contract for game code |
| [Fixtures/](Fixtures/) | Sample screenplays and configs the tests use (`Fixtures/Config/valid_sample.director.ng` uses every kind) |
| [CHANGELOG.md](CHANGELOG.md) | What changed per version; breaking changes are marked |
| [CONTRIBUTING.md](CONTRIBUTING.md), [AGENTS.md](AGENTS.md) | Working on the plugin: rules, build and test commands |

**Coding agents** in a project that uses DirectorLab: add a line to the project's own `AGENTS.md` / `CLAUDE.md` such as
"Dialogue: DirectorLab plugin; scenes are `Director/*.dlg.ng` text, read `Plugins/DirectorLab/docs/format.md` before
writing one and check it with `Plugins/DirectorLab/Tools/dirlab.sh check --json`; game code only fires triggers and
sets facts on `UDirLabSubsystem`". The plugin's own `AGENTS.md` is for working on the plugin itself.

## Using it without C++

- `DirLabSettings`: `DirectorConfig` (the imported `.director.ng`). Every imported `.dlg.ng` under `ContentRoot`
  (`/Game/Director`) is installed (`bCollectScriptsUnderRoot`); `ScriptAssets` orders them or adds scripts from elsewhere,
  and an import warns about a script no world would install. The cooker picks them up (and their sequences, String
  Tables and voice) by itself, and the voice routing assets `RadioSubmix`, `BarkAttenuation` and `ChannelConcurrency` too.
- Functions in conditions come from `IDirLabFunctionProvider`s (any number; a namespace gives `ns.fn()`); none is
  needed (facts and `has()` work without C++). A NodeLang or provider change makes imported content stale: the editor
  reimports it on startup, an unattended run logs the stale assets and the command (`-run=DirLab -mode=import`).
- No game host needed: with `bUseDefaultHost` the default host stages scenes (input, HUD, fade per profile for the
  local players taking part - their pawn is a role, else the listener's player; AI hold, damage and hide only in a
  standalone game, restored when the last scene holding them ends), uses the first local player's pawn as listener and
  treats every living actor as an available speaker. A C++ host (`IDirLabHost`) that registers replaces it; scenes the
  default host staged are still released by it.
- `Maps` limits DirectorLab to the listed maps (empty: every map); `bActivateOnRequest` keeps a world dormant until
  `Activate` or a `UDirLabDirectorComponent` on the game mode starts it.
- Multiplayer: network-safe, not replicated. Nothing runs on a dedicated server (`bRunOnDedicatedServer` to run
  headless there); each client and a listen server run their own story and stage only their local players. The choice
  and subtitle widgets belong to the first local player (split-screen).
- Saves: `Capture Save State` / `Apply Save State` (Blueprint, on `UDirLabSubsystem` or the game instance subsystem
  `UDirLabPersistentState`, which also works before a world exists), `Is Safe To Save` (false mid-scene with
  consequences ahead). Persistent facts and the director's counters survive `OpenLevel` (`bCarryStateAcrossLevels`).
  Once and cooldowns count a scene from its first line, so a scene that never played is never consumed, and a scene
  counts as played only when it completes or is skipped: cut off (player death, a lost speaker, a load) it plays again.
  `Reset DirectorLab For New Game` forgets the carried state.
- Memory: a scene loads its own sequences and the current culture's voice of its lines when it starts and releases
  them when it ends (`bPreloadAllSequences` loads every sequence at BeginPlay instead).
- Blueprint, on `UDirLabSubsystem`: `TriggerConcept`, `TriggerWithRoles` (roles, scene origin, speaker ids per role),
  `QueryAvailable` (would it start now: filters, budget, channel; for "talk" prompts), the staging contract
  (`OnStagingBeganEvent` / `OnStagingEndedEvent`, `IsActorStaged`, `IsLocalPlayerStaged`; docs/lifecycle.md), facts
  get/set, `OnScriptEventEvent` (every `<<event>>`), `OnLineStartedEvent`, `OnChoiceStartedEvent` /
  `OnChoiceEndedEvent`, `OnConversationStartedEvent` / `OnConversationEndedEvent`. On a conversation: `ChooseById`,
  `RequestSkip`, `SkipLine`, `GetChoiceView`, `GetLineView`.
- UI: module `DirectorLabUI` shows a default choice list (mouse, 1..9, arrows, Enter, gamepad) and subtitles (speaker
  name and colour, long lines in timed chunks) for the first local player; several open choices queue (each shows when
  the one before closes). Turn off with `bShowDefaultChoiceUI` / `bShowDefaultSubtitles`, or put your own widget
  classes in `ChoiceWidgetClass` / `SubtitleWidgetClass`.
- Seams: anything implementing `IDirLabPresenter` (`RegisterPresenter`) gets lines, choices and conversation start/end;
  actor components implementing `IDirLabPerformer` on a role's actor get the lines it says and listens to.
- Console: `dirlab.play <trigger>`, `dirlab.list`, `dirlab.choose <index from 0 | option id>`, `dirlab.stop`, `dirlab.trace [N]`,
  `dirlab.timescale <x>`.

## Tools

`Tools/dirlab.sh` (Linux) and `Tools/dirlab.ps1` / `Tools/dirlab.cmd` (Windows) are the one entry point for diagnostics
and preview data. They use the same DirectorLabCore compiler as import; there is no second screenplay parser.

```
Tools/dirlab.sh env-dump [dir]             environment dump (facts, enums, provider, signatures, hash)
Tools/dirlab.sh check --json <dir|file>    one JSON diagnostic per line; exit 0 clean, 1 on errors
Tools/dirlab.sh dump --json <file.dlg.ng>  node graph, variables, facts and path list
Tools/dirlab.sh import [dir]               writes assets and missing #line ids
Tools\dirlab.ps1 <same arguments>          Windows
```

The scripts find the project as the nearest folder above them with a `.uproject`, and the engine from `UE_ROOT` or the
project's `EngineAssociation` (`dirlab.ps1`: launcher builds in `HKLM\SOFTWARE\EpicGames\Unreal Engine\<version>`,
source builds in `HKCU\Software\Epic Games\Unreal Engine\Builds`). The engine log is `Saved/Logs/dirlab.log`
(`dirlab.ps1`: `Saved\Logs\dirlab-<mode>-<pid>.log`, one per run).

`check` of one `.dlg.ng` compiles it against its director set: the `.director.ng` of the nearest folder above it,
otherwise the project's imported `DirectorConfig`.

### Line ids

`#line:` ids are global across a director set (the folder of a `.director.ng` and everything under it): voice files are
found as `<VoiceRoot>/<culture>/<id>` and saves name lines by id. Import writes 8-hex-digit ids that no other screenplay
of the set uses; `check` (folder or file) and `import` report an id that two files declare, at every use after the first,
and `import` of a folder writes nothing until they are unique. Remove the repeated `#line:` and import again for a new id.
A voice file may also live at `<VoiceRoot>/<culture>/<script>/<id>`; it wins over the flat path.

A diagnostic line is `{"code","severity","file","line","col","length","message"}`, the shape of `nodelang check --json`.
The code is derived from the message template (quoted names and numbers are ignored); `length` is 0 because the importer
records a start position only. The `DirectorLab.Import.ToolParity` row checks the lines against the importer's own diagnostics.

`dirlab.sh env-dump > Director/dirlab_env.json` writes the facts, enums and functions the VS Code extension completes. Its
`hash` is the value stored in `EnvironmentInfo.Hash` of the imported assets; when the two differ, `check` and `dump` print
`warning: stale environment` on stderr: import again and refresh the file.

### VS Code

`Tools/vscode-directorlab/` is the DirectorLab dialect of the NodeLang extension (`razielsun.nodelang-vscode`, from
the [nodelang](https://github.com/RazielSun/nodelang) library, also carried by UnrealNodeLang under
`Source/ThirdParty/NodeLangLibrary/editors/vscode`): the `.dlg.ng` grammar, a dirlab checker registered through the
NodeLang API (`dirlab.sh check --json` for `.dlg.ng` / `.director.ng`; Problems, status bar and scheduling stay in
NodeLang), `<<jump>>` navigation, completion of facts, enums and functions, and the dialogue graph in the NodeLang
graph view (*NodeLang: Show Graph*), built from `dirlab.sh dump --json` after each save (one editor start, ~10 s).
First the file map — triggers → nodes (header args, path count) → the nodes their options and jumps reach; ▾ on a
node unfolds its flow: beats of lines, choices with one arrow per option, `<<if>>` true / false, random variants,
events and commands. `install.sh` (Linux) / `install.ps1` (Windows) install the NodeLang extension and CLI from the
UnrealNodeLang plugin next to this one first, then this one; `npm ci && npm test` runs its tests against recorded CLI
output. The extension is installed from source; it is not on the Marketplace or Open VSX. dirlab checks run one after
another, because each starts an editor.

## Modules

| Module | Type | Purpose |
|---|---|---|
| `DirectorLabCore` | Runtime | The screenplay and config compiler, values, environment; no world, no UObject state |
| `DirectorLab` | Runtime | The world subsystem, director, conversations, facts, saves, voice, sequences, default host |
| `DirectorLabUI` | Runtime | The default choice and subtitle widgets (UMG, built in C++, no assets) |
| `DirectorLabEditor` | Editor | Importer, asset factories, the `DirLab` commandlet behind `dirlab.sh` |
| `DirectorLabTests` | Editor | CQTest specs; editor targets only |

Runtime dependencies are engine modules plus UnrealNodeLang. The code is platform-neutral (no platform-specific code);
the descriptor lists no platforms.

## Limitations

- No dialogue editor inside Unreal: scenes are text, and the graph is a read-only view in VS Code.
- The category set is fixed (`story`, `squad`, `combat`, `ambient`).
- Not replicated: each client and listen server runs its own story; on a dedicated server it does not run by default.
- The default host covers single-player and local split-screen staging; AI hold, damage off and hiding work only in a
  standalone game. Anything else needs an `IDirLabHost` of your own.
- Every import, check and graph refresh starts an editor process (`-run=DirLab`), about ten seconds each.
- The VS Code extensions are installed from source, not from a registry.
- Mac is never built; Win64 was not built for 0.4.0 (see below).

## What was run

Unreal Engine 5.8 and 5.9 only; earlier engines are not checked.

| Engine, platform | Version, date | What ran |
|---|---|---|
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.4.0, 2026-12-29 | `python3 Tools/check_plugin.py --engine <root> --with <UnrealNodeLang>` from this repository, with UnrealNodeLang 0.8.0: editor, Development and Shipping game builds of a project holding only the two plugins, and every `DirectorLab.` spec: 314 of 314 passed on each engine. On 5.9.0 also `RunUAT BuildPlugin -StrictIncludes` (editor, Development, Shipping), the quick start in that project in a headless game (the guard's line, the choice, then `once`), and the getting-started C++ compiled and run ([proof](docs/proofs/2026-12-29-linux-check-plugin/README.md)) |
| VS Code extension, Linux | 0.4.0, 2026-12-29 | `npm ci && npm test` in `Tools/vscode-directorlab`: 15 of 15 |
| Win64, Mac | | not built for 0.4.0 |

## Test

Inside a project: build the editor target, then run the `DirectorLab.` automation tests (Session Frontend, or
`UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests DirectorLab.;Quit" -unattended -nullrhi`). On its own:
`python3 Tools/check_plugin.py --engine <engine root> --with <UnrealNodeLang plugin dir>` builds the plugin in a
throwaway project (editor, Development, Shipping) and runs every `DirectorLab.` spec. `python3 Tools/check_headers.py`
runs the checks that need no engine.

## License

MIT, see [LICENSE](LICENSE). Issues and pull requests: [CONTRIBUTING.md](CONTRIBUTING.md).
