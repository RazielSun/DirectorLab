# Contributing

- **Questions and bugs:** open an issue on GitHub. For a bug give both plugin versions (DirectorLab and
  UnrealNodeLang), the engine version, the platform and the smallest `.dlg.ng` and `.director.ng` that show it, plus
  the output of `Tools/dirlab.sh check --json` (`Tools\dirlab.ps1` on Windows) when it is about importing, or of
  `dirlab.trace 20` when a scene did or did not start.
- **Parser, NLX expressions, the nodelang CLI and the NodeLang VS Code extension** belong to
  [UnrealNodeLang](https://github.com/RazielSun/UnrealNodeLang) and the [nodelang](https://github.com/RazielSun/nodelang)
  library; DirectorLab only adds its dialect on top.

## Making a change

1. Read [AGENTS.md](AGENTS.md): the rules hold for people too.
2. Add a test in `Source/DirectorLabTests/Specs/<Folder>/` (it registers `DirectorLab.<Folder>.*`).
3. Run `python3 Tools/check_plugin.py --engine <engine root> --with <UnrealNodeLang plugin dir>` on Unreal Engine 5.8
   and 5.9, or say which one you have. It builds the plugin alone in a throwaway project (editor, Development,
   Shipping) and runs every `DirectorLab.` test. Also run `python3 Tools/check_headers.py`, and for the VS Code
   extension `npm ci && npm test` in `Tools/vscode-directorlab`.
4. Describe a visible change in [CHANGELOG.md](CHANGELOG.md), and in [docs/format.md](docs/format.md) or
   [docs/lifecycle.md](docs/lifecycle.md) when it changes the format or how scenes run.
5. In the pull request, say what you ran and what you could not check.

**Where a pull request goes.** This repository is exported from a private one, where DirectorLab is developed. Pull requests
are welcome: a merged one is applied there and comes back with the next export, so its commit here may be replaced by
the export's.

Contributions are licensed under [MIT](LICENSE). There is no CLA.
