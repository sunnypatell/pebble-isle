#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# compiles inside the official devkitppc image. the container is removed after every run (--rm).
# usage: tools/build.sh [make args]   e.g. tools/build.sh GAME=splat OUT=build/splat
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))"
JOBS="${JOBS:-8}"
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/project" -w /project devkitpro/devkitppc make -j"$JOBS" "$@"
