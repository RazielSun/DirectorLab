# 0.4.0 builds alone and passes every test on UE 5.9.0 and 5.8.4; the quick start runs in a clean project

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS, Linux 7.0, UE 5.9.0 and 5.8.4 (each with its bundled clang toolchain), python3
Commit: the 0.4.0 export in this repository's working tree, before it was committed; UnrealNodeLang 0.8.0 from its
repository

## Commands

From the root of this repository, once per engine, one after the other (two UnrealBuildTool runs at once collide on
their shared log file), each with a work folder of its own:

```bash
python3 Tools/check_plugin.py --engine <engine root> --with <UnrealNodeLang checkout> --work <work>
```

Strict includes (no unity build, no shared PCH), 5.9.0 only; `-Dependencies` hands BuildPlugin the plugin this one
needs:

```bash
<5.9.0 root>/Engine/Build/BatchFiles/RunUAT.sh BuildPlugin -Plugin=$PWD/DirectorLab.uplugin \
  -Dependencies=<UnrealNodeLang checkout>/UnrealNodeLang.uplugin -Package=<dir> -StrictIncludes -TargetPlatforms=Linux
```

Then the README quick start, literally, in a copy of the 5.9.0 work project (`PluginCheck.uproject`: the two plugins
and an empty game module):

1. and 2. `Director/story.director.ng` and `Director/gate.dlg.ng` written as the README gives them.
3. `Plugins/DirectorLab/Tools/dirlab.sh import` with `UE_ROOT` set.
4. `[/Script/DirectorLab.DirLabSettings] DirectorConfig=/Game/Director/story.story` in `Config/DefaultGame.ini` (what
   the Project Settings field writes).
5. No display was used, so instead of pressing Play: `UnrealEditor PluginCheck.uproject /Engine/Maps/Entry -game
   -nullrhi -ExecCmds="quickstart.run"`, where `quickstart.run` is a console command in the game module that binds the
   line logger of `docs/getting-started.md` section 3 and then runs, four seconds apart, `dirlab.play Gate.Reached`,
   `dirlab.list`, `dirlab.choose 1`, `dirlab.play Gate.Reached`, `dirlab.trace 10`.

Getting started sections 2 and 3: their C++ pasted as written into the game module (`DirectorLab` added to its
`Build.cs`), the editor target built; section 2's config and scene written and imported, and a console command that
spawns an actor and calls `ReportGateKnocked` with it.

## Result

- `check_plugin.py`, on both engines: `ok build: PluginCheckEditor Linux Development, PluginCheck Linux Development,
  PluginCheck Linux Shipping`, then `ok tests [DirectorLab.]: 314 of 314 passed, exit 0`.
- `BuildPlugin -StrictIncludes`: `BUILD SUCCESSFUL` for UnrealEditor, UnrealGame Development and UnrealGame Shipping.
  The first run failed in five files that relied on includes a unity build had pulled in (`GameFramework/Pawn.h`,
  `AssetRegistry/AssetData.h`, `UObject/Package.h`); they were added. The package holds `README.md`, `LICENSE`,
  `CHANGELOG.md`, `docs/`, `Fixtures/` and `Resources/Icon128.png`.
- Quick start step 3: exit 0; the import wrote a `#line:` id after each of the five lines and four assets
  (`story`, `gate`, `ST_gate`, `ST_story_Speakers`).
- Step 5, first run: nothing played, and `dirlab.trace` held no entry for the trigger. `QueryAvailable` said `no_rule`:
  an editor started with `-game` does not gather assets, so the scene under `ContentRoot` was never found. The plugin
  now scans its content root at install in every editor build (CHANGELOG 0.4.0). After the fix:

  ```
  quickstart> dirlab.play Gate.Reached
  Guard: Halt. Who goes there?
  DirectorLab conversations: 1
    /Game/Director/gate.gate:gate state Choice channel talk
  quickstart> dirlab.choose 1
  Guard: Nobody may pass.
  dirlab.choose 1: chosen
  quickstart> dirlab.play Gate.Reached
  0.040 Start     /Game/Director/gate.gate:gate
  0.040 Warn      /Game/Director/gate.gate:gate VoiceFallback:missing
  16.971 End      /Game/Director/gate.gate:gate Completed
  22.716 Reject   /Game/Director/gate.gate:gate once
  ```

  (`VoiceFallback:missing`: the project has no voice files, so lines use subtitle timing.)
- Getting started section 2, first run: the quick start's `gate` scene played instead of the page's, because both used
  the trigger `Gate.Reached`; the page's scene now has its own trigger, `Gate.Knocked`. Then:
  `Guard: The gate is shut. Come back at dawn.`, `Start` and `End ... Completed` for `gate_closed`.

## Not shown

- Win64 and Mac: neither was built for 0.4.0. 5.8.4: `check_plugin.py` only, no strict-includes build or quick start.
- No editor UI was looked at (`-nullrhi` throughout): the default subtitle and choice widgets were created
  (`DirectorLabUI: presenters shown`) but not seen, and Play in the editor (PIE) was not used.
- Getting started sections 4 to 6 (saves, a host, VS Code) were not run in this project; the specs cover saves and
  hosts, and the VS Code extension was tested in the project it is developed in.
- A cooked game.
