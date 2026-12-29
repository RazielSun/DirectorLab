#!/usr/bin/env bash
# dirlab: DirectorLab diagnostics and preview data from the same compiler the importer uses.
#
# Usage: dirlab.sh env-dump [dir]            environment facts, enums, provider, signatures and hash (JSON)
#        dirlab.sh check --json <dir|file>   one JSON diagnostic per line; exit 0 when clean, 1 on errors
#        dirlab.sh dump --json <file.dlg.ng>  node graph, variables and path list (JSON), or diagnostics lines on failure
#        dirlab.sh analyze --json <file.dlg.ng>  both in one editor start: {"schema":"dirlab.analyze/1","diagnostics","graph"}
#        dirlab.sh import [dir]              import the director set into the content root (writes assets and missing #line ids)
#
# Runs the DirLabCommandlet in UnrealEditor-Cmd. Output goes to stdout; engine log goes to Saved/Logs/dirlab.log.
# Exit: 0 ok, 1 diagnostics reported, 2 tool or engine problem.
set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# The project is the nearest folder above this script that holds a .uproject (as in dirlab.ps1).
PROJECT_ROOT="$SCRIPT_DIR"
UPROJECT=""
while [ "$PROJECT_ROOT" != "/" ]; do
  PROJECT_ROOT="$(dirname "$PROJECT_ROOT")"
  UPROJECT="$(find "$PROJECT_ROOT" -maxdepth 1 -name '*.uproject' 2>/dev/null | head -1)"
  [ -z "$UPROJECT" ] || break
done
[ -n "$UPROJECT" ] || { echo "dirlab: no .uproject above $SCRIPT_DIR" >&2; exit 2; }

usage() { sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2; }
[ $# -ge 1 ] || usage

absolute() { case "$1" in /*) printf '%s' "$1" ;; *) printf '%s/%s' "$PWD" "$1" ;; esac; }

MODE="$1"; shift
JSON=0
TARGET=""
for arg in "$@"; do
  case "$arg" in
    --json) JSON=1 ;;
    -*) echo "dirlab: unknown option '$arg'" >&2; usage ;;
    *) [ -z "$TARGET" ] && TARGET="$arg" || usage ;;
  esac
done
case "$MODE" in
  env-dump|import) TARGET="${TARGET:-$PROJECT_ROOT/Director}" ;;
  check|dump|analyze) [ "$JSON" -eq 1 ] || { echo "dirlab: $MODE requires --json" >&2; exit 2; }
              [ -n "$TARGET" ] || { [ "$MODE" = check ] && TARGET="$PROJECT_ROOT/Director" || usage; } ;;
  *) usage ;;
esac
TARGET="$(absolute "$TARGET")"

if [ -z "${UE_ROOT:-}" ]; then
  ASSOC="$(sed -n 's/.*"EngineAssociation"[^"]*"\([^"]*\)".*/\1/p' "$UPROJECT" | head -1)"
  UE_ROOT="$(sed -n "s|^UE_${ASSOC}=||p" ~/.config/Epic/UnrealEngine/Install.ini 2>/dev/null | head -1)"
fi
EDITOR_CMD="${UE_ROOT:-}/Engine/Binaries/Linux/UnrealEditor-Cmd"
[ -x "$EDITOR_CMD" ] || { echo "dirlab: no UnrealEditor-Cmd (set UE_ROOT)" >&2; exit 2; }

mkdir -p "$PROJECT_ROOT/Saved/Logs"
# One line per editor start (mode and target): tells how often tools pay the ~10 s start.
printf '%s %s %s\n' "$(date +%s)" "$MODE" "$TARGET" >>"$PROJECT_ROOT/Saved/Logs/dirlab_runs.log"
OUT="$(mktemp "$PROJECT_ROOT/Saved/Logs/dirlab_out.XXXXXX")"
trap 'rm -f "$OUT"' EXIT
FLAGS=()
[ "$JSON" -eq 1 ] && FLAGS+=(-json)
"$EDITOR_CMD" "$UPROJECT" -run=DirLabCommandlet "-mode=$MODE" "${FLAGS[@]}" "-path=$TARGET" "-out=$OUT" \
  -unattended -nullrhi -nosplash >"$PROJECT_ROOT/Saved/Logs/dirlab.log" 2>&1
RC=$?
if grep -q "stale environment" "$PROJECT_ROOT/Saved/Logs/dirlab.log"; then
  grep "stale environment" "$PROJECT_ROOT/Saved/Logs/dirlab.log" | head -1 | sed 's/^.*stale environment/dirlab: warning: stale environment/' >&2
fi
if [ "$MODE" = import ]; then
  # import writes no result file: its diagnostics are the commandlet's own log lines
  # (the engine repeats errors in its summary).
  sed -nE 's/^.*LogDirLabCommandlet: (Display|Warning|Error): //p' "$PROJECT_ROOT/Saved/Logs/dirlab.log" | awk '!seen[$0]++' >"$OUT"
fi
if [ ! -s "$OUT" ] && [ "$RC" -ne 0 ]; then
  echo "dirlab: commandlet failed (exit $RC); see Saved/Logs/dirlab.log" >&2
  exit 2
fi
cat "$OUT"
exit "$RC"
