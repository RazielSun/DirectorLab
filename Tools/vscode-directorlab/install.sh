#!/usr/bin/env bash
# Installs the DirectorLab VS Code extension on Linux. It is a dialect of the NodeLang extension, so that one (and the
# nodelang CLI) is installed first; then npm ci, compile and link this one into ~/.vscode/extensions.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
NODELANG="${NODELANG_DIR:-$HERE/../../../UnrealNodeLang}"  # the plugin next to this one
[ -f "$NODELANG/Source/ThirdParty/NodeLangLibrary/editors/vscode/install.sh" ] || { echo "install: no UnrealNodeLang plugin at $NODELANG (set NODELANG_DIR)" >&2; exit 2; }
bash "$NODELANG/Source/ThirdParty/NodeLangLibrary/editors/vscode/install.sh"

( cd "$HERE" && npm ci && npm run compile )

EXTENSIONS="${VSCODE_EXTENSIONS:-$HOME/.vscode/extensions}"
rm -f "$EXTENSIONS"/local.directorlab-vscode-0.1.0  # the 0.2 link name, before the NodeLang split
rm -f "$EXTENSIONS/local.directorlab-vscode"  # the link name before the extension had a publisher
TARGET="$EXTENSIONS/razielsun.directorlab-vscode"
mkdir -p "$EXTENSIONS"
ln -sfn "$HERE" "$TARGET"
echo "installed: $TARGET -> $HERE"
echo "dirlab:    $(cd "$HERE/.." && pwd)/dirlab.sh (needs a built editor)"
