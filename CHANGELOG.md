# DirectorLab changelog

## 0.4.0 — 2026-12-29

The first public release, in a repository of its own. Unreal Engine 5.8 and 5.9.

- The VS Code extension id is `razielsun.directorlab-vscode` (it was `local.directorlab-vscode`). `install.sh` and
  `install.ps1` remove the old install.
- Documentation for users: the README says what DirectorLab is for and who it is not for, compares it with Level
  Sequencer, Blueprint level scripts, State Tree and dialogue plugins, and records what was run on each engine;
  `docs/getting-started.md`; issue forms, a pull-request template, CI for the checks that need no engine
  (`Tools/check_headers.py`, a private-name scan, the VS Code extension tests); `Resources/Icon128.png`. Internal
  review markers and a map name from the project it was developed in left the comments and `docs/lifecycle.md`.
- **Scripts under `ContentRoot` are found in an editor started with `-game`.** That editor does not gather assets, so
  only the config was installed and every trigger was dropped silently (`no_rule`); the root is now scanned at install
  in every editor build. Found by running the quick start in a project of its own.
- Builds with `-StrictIncludes` (no unity build, no shared PCH): five files lacked an include.
- **Breaking: depends on UnrealNodeLang 0.8.0**, the NodeLang plugin under its new name: the descriptor names
  `UnrealNodeLang`, the modules depend on `UnrealNodeLang` and `UnrealNodeLangCompiler`. Assets keep loading (the plugin
  redirects `/Script/NodeLang*`).
- **MIT licence.** `LICENSE` added, and every source file names it.
- **Breaking: repeat control is redesigned.** Reimport the scripts.
  - `cooldown: [6, 12, 24]` with `cooldown_reset: S`: the author writes the pause after each start in a row. It replaces
    the computed growth. A step that can never be reached is an import warning.
  - `topic` with `topic_cooldown` closes a subject across rules and speakers.
  - `speaker_lost: continue|end` says what a scene does when its speaker is lost.
  - `FDirLabSaveState` is version 3 (`CooldownSteps`). Older saves load without their cooldown rows.
- **Asset format 3.** Assets of an older format, which name no version, are rejected with "reimport required" (the
  editor reimports them on startup). Before, such an asset passed as current.
- `dirlab.sh import` prints the diagnostics, as `dirlab.ps1` does, and a run without any output exits with 2.
- docs/format.md lists every rule argument.
- The VS Code extension finds `dirlab` in the plugin it is linked from when the workspace does not hold the plugin.
- **A delayed scene no longer holds its channel forever.** With no `expire` and an absent speaker it ends with
  `SpeakerLost` after `DirLabSettings::SpeakerWaitSeconds` (30 s; 0 = no limit).
- The sequence camera is saved and restored for the first local player, the one the engine's camera cuts drive.
- `DirectorLabTests` is an Editor module: the tests no longer build into game targets.
- `dirlab.sh` finds the project as the nearest folder above it with a `.uproject`; the environment dump the VS Code
  extension reads is the project's `Director/dirlab_env.json`.
- **Activation on request.** With `UDirLabSettings::bActivateOnRequest` a world stays dormant until
  `UDirLabSubsystem::Activate` or a `UDirLabDirectorComponent` on the game mode starts it; `Deactivate` stops it and keeps
  the narrative state.
- The VS Code extension is a NodeLang dialect: checks, the dialogue graph with its paths panel, `<<jump>>` navigation and
  completion of facts, enums and functions. One editor start per save serves the check and the graph (`dirlab analyze`).

The first public release; earlier versions were not published.
