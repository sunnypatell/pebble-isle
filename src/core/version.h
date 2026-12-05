// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_VERSION_H
#define PI_VERSION_H

// single source of truth for authorship and build facts shown in-game (splash, about,
// pause menu, credits). PI_GIT is injected by the build (tools/build.sh, ci)
#define PI_TITLE      "Pebble Isle"
#define PI_VERSION    "1.0.0"
#define PI_AUTHOR     "Sunny Patel"
#define PI_YEAR       "2026"
#define PI_COPYRIGHT  "\xA9 " PI_YEAR " " PI_AUTHOR ". All rights reserved."
#define PI_COPYRIGHT_ASCII "(c) " PI_YEAR " " PI_AUTHOR ". All rights reserved."
#define PI_URL        "github.com/sunnypatell/pebble-isle"
#ifndef PI_GIT
#define PI_GIT        "dev"
#endif
#define PI_BUILD_DATE __DATE__   // e.g. "Dec  1 2026"

#endif
