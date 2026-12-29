# DirectorLab

- Do not include game-module headers.
- Never mutate host state except Sequencer playback.
- `.dlg.ng` and `.director.ng` are the only authoring formats.
- Runtime mutation happens only on the game thread.
- Tests live in `Source/DirectorLabTests/Specs/<Folder>/` and register `DirectorLab.<Folder>.*`.
