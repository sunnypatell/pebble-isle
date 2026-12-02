#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# builds the native renderer from the platform-neutral audio core (no libogc).
# usage: tools/audio/build_native.sh && build/audio/render.exe [all|music|sfx|replica|stems|patches|bench]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CC="${CC:-C:/mingw64/bin/gcc}"
mkdir -p "$ROOT/build/audio"
# same float model as the wii build (-ffast-math), plus the warnings the game build uses
"$CC" -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
    -ffast-math -fno-strict-aliasing -I"$ROOT/src/core" \
    "$ROOT/tools/audio/render.c" \
    "$ROOT/src/core/audio_synth.c" "$ROOT/src/core/audio_sfx.c" "$ROOT/src/core/audio_seq.c" \
    "$ROOT/src/core/audio_score.c" "$ROOT/src/core/audio_mix.c" "$ROOT/src/core/audio_amb.c" \
    -lm -o "$ROOT/build/audio/render.exe"
echo "built $ROOT/build/audio/render.exe"
