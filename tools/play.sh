#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# launches the built game in your installed dolphin with your own settings; DOLPHIN=<path> names another one
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DOLPHIN="${DOLPHIN:-${LOCALAPPDATA:+$LOCALAPPDATA/Programs/Dolphin-x64/Dolphin.exe}}"
DOLPHIN="${DOLPHIN:-dolphin-emu}"
command -v "$DOLPHIN" > /dev/null || { echo "no dolphin at $DOLPHIN: set DOLPHIN to its program file" >&2; exit 1; }
"$DOLPHIN" -e "$ROOT/build/pebble-isle.dol" &
