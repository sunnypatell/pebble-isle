#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
# full audio verification: native render + analysis, then the wii dol in headless dolphin
# and a comparison of dolphin's dsp dump against the native replica.
#   tools/audio/verify.sh            everything
#   tools/audio/verify.sh native     skip the dolphin part
set -euo pipefail
cd "$(dirname "$0")/../.."
bash tools/audio/build_native.sh >/dev/null
./build/audio/render.exe all | grep -E "^init|^music|^bench|host " || true
if [ "${1:-}" = "native" ]; then
    python tools/audio/analyze.py --clean
    exit 0
fi
bash tools/audio/build_wii.sh | grep -iE "warning|error" || true
# dolphin starts a new dump file when asnd switches the dsp from 32 to 48 khz, so keep the
# profile, take the big *dspdump1.wav ourselves, then drop the profile and sd image
python tools/dtest.py build/audio/wii/audiotest.dol --name audio --audio-dump --keep-profile --timeout 420 \
    | grep -vE "^$" || true
T=build/test/audio
big=$(ls -S "$T"/dolphin-user/Dump/Audio/*dspdump*.wav 2>/dev/null | head -1 || true)
[ -n "$big" ] && mv "$big" "$T/dsp48k.wav"
rm -rf "$T/dolphin-user" "$T/sd"
python tools/audio/analyze.py --wii --clean
