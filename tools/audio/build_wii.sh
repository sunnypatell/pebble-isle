#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# builds build/audio/wii/audiotest.dol in the devkitppc image (container removed after the run).
# then: python tools/dtest.py build/audio/wii/audiotest.dol --name audio --audio-dump --timeout 180
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && (pwd -W 2>/dev/null || pwd))"
IMAGE="$(sed -n 's/^IMAGE="\(.*\)"$/\1/p' "$ROOT/tools/build.sh")"
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/project" -w /project "$IMAGE" \
    make -f tools/audio/Makefile -j"${JOBS:-8}" "$@"
