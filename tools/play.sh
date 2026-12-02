#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# launches the built game in your installed dolphin with your own settings
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DOLPHIN="${DOLPHIN:-$LOCALAPPDATA/Programs/Dolphin-x64/Dolphin.exe}"
"$DOLPHIN" -e "$ROOT/build/pebble-isle.dol" &
