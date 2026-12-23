#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# compiles inside the official devkitppc image. the container is removed after every run (--rm).
# usage: tools/build.sh [make args]   e.g. tools/build.sh GAME=paint OUT=build/paint
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))"
JOBS="${JOBS:-4}"
# pinned by digest; .github/workflows uses the same image so ci and local builds match
IMAGE="devkitpro/devkitppc@sha256:04bab308c032848c1ca5a09c02b4aaa4d505efd7996aab05b9a4eb15231b2868"
GIT_HASH="$(git -C "$ROOT" rev-parse --short=7 HEAD 2>/dev/null || echo dev)"
# the about screen shows the commit's own date, so a commit builds the same bytes on any day
EPOCH="$(git -C "$ROOT" log -1 --format=%ct 2>/dev/null || date +%s)"
# make runs as the owner of the project folder: on linux everything in build/ would belong to root otherwise
MSYS_NO_PATHCONV=1 docker run --rm -e SOURCE_DATE_EPOCH="$EPOCH" -v "$ROOT:/project" -w /project "$IMAGE" \
    bash -c 'exec setpriv --reuid "$(stat -c %u .)" --regid "$(stat -c %g .)" --clear-groups "$@"' build \
    make -j"$JOBS" PI_GIT="$GIT_HASH" "$@"
