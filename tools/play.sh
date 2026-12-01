#!/usr/bin/env bash
# launches the built game in your installed dolphin with your own settings
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DOLPHIN="${DOLPHIN:-$LOCALAPPDATA/Programs/Dolphin-x64/Dolphin.exe}"
"$DOLPHIN" -e "$ROOT/build/pebble-isle.dol" &
